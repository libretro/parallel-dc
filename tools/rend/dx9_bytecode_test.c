/* The Direct3D 9 renderer's bytecode (core/rend/dx9/dx9_dxbc.inc), on the
 * processor: shader model 2's set does with a vertex and with a pixel what
 * shader model 3's does, and is one a card of shader model 2 takes. C89, any
 * host, no Direct3D.
 *
 *   dx9_bytecode_test [pixels a state]
 *
 * - Every shader of model 2 within the rules: ps_2_0's 64 arithmetic and 32
 *   texture instructions, 12 registers, 32 constants, 4 texture reads one
 *   on the other's result, its swizzles, nothing of a later model's; vs_2_0's
 *   256 instructions and 12 registers.
 * - The vertex shaders of the two models put the same vertices in the same
 *   places, bit for bit.
 * - Every state a polygon can be in - no texture, one, one through the
 *   palette, a bump map; the four shading instructions, the fog controls,
 *   offset colour, shadow, trilinear pass, clamping, punch-through, the depth
 *   prepass, red and blue exchanged - drawn by both, with constants made as
 *   the renderer makes them (dx9_sm2.h), of random colours, texels, depths
 *   and fog tables: the same pixels kept, and colours that are the same but
 *   for what the last bits of a float are.
 * - A frame's draws with 16 bit indexes (dx9_index16.h): the same triangles, the
 *   same way round, of 200000 vertices.
 * And how far off the colours are with a card's 24 bit floats (ATI's first of
 * shader model 2 have those) is said: no more than two steps of 255. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "rend/dx9/dx9_sm2.h"
#include "rend/dx9/dx9_index16.h"

typedef unsigned int dx9_dxbc_word;
#include "rend/dx9/dx9_dxbc.inc"

#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))
#define VERTEX_SHADERS 3
#define FIRST_POLYGON 5	/* (after the modifier volumes' and the picture's) */

static int failed;

static void fail(const char *what, int shader)
{
	if (failed++ < 20)
		printf("  FAIL: %s (shader %d)\n", what, shader);
}

/* ---- The machine ---- */

enum { R_TEMP, R_INPUT, R_CONST, R_TEXTURE, R_RASTOUT, R_ATTROUT, R_OUTPUT, R_COLOROUT = 8, R_SAMPLER = 10, R_MISC = 17 };

typedef struct machine
{
	float r[32][4], v[16][4], t[8][4], c[256][4], o[16][4], pos[4], attr[2][4], misc[4], color[4];
	int killed;
	int half;			/* 24 bit floats: 16 of mantissa */
	/* the textures: a texel, the palette, the fog's table as either model has it */
	float texel[4];
	float palette[1024][4];
	float fog[128][2];	/* the entry and the next, 0 to 1 */
	int model;
} machine;

static float rounded(const machine *m, float x)
{
	int e;
	double f;
	if (!m->half || x == 0.f || x != x || x - x != 0.f)
		return x;
	f = frexp(x, &e);
	return (float)ldexp(floor(f * 131072.0 + 0.5), e - 17);
}

static int type_of(dx9_dxbc_word p) { return (int)(((p >> 28) & 7) | ((p >> 8) & 0x18)); }
static int number_of(dx9_dxbc_word p) { return (int)(p & 0x7ff); }

static float *place(machine *m, dx9_dxbc_word p, int pixel)
{
	const int n = number_of(p);
	switch (type_of(p))
	{
	case R_TEMP: return m->r[n];
	case R_INPUT: return m->v[n];
	case R_CONST: return m->c[n];
	case R_TEXTURE: return m->t[n];
	case R_RASTOUT: return m->pos;
	case R_ATTROUT: return m->attr[n];
	case R_OUTPUT: return m->o[n];
	case R_COLOROUT: return m->color;
	case R_MISC: return m->misc;
	}
	(void)pixel;
	fail("a register this does not know", type_of(p));
	return m->misc;
}

static void source(machine *m, dx9_dxbc_word p, float *to, int pixel)
{
	const float *from = place(m, p, pixel);
	const unsigned modifier = (p >> 24) & 15;
	int i;
	for (i = 0; i < 4; i++)
	{
		float x = from[(p >> (16 + 2 * i)) & 3];
		if (modifier == 11 || modifier == 12)
			x = (float)fabs(x);
		if (modifier == 1 || modifier == 12)
			x = -x;
		else if (modifier != 0 && modifier != 11)
			fail("a source modifier this does not know", (int)modifier);
		to[i] = x;
	}
}

static void sample(const machine *m, int sampler, const float *at, float *to)
{
	int x;
	if (sampler == 0)
		memcpy(to, m->texel, sizeof(m->texel));
	else if (sampler == 1)
	{
		x = (int)floor(at[0] * 1024.f);
		memcpy(to, m->palette[x < 0 ? 0 : x > 1023 ? 1023 : x], 4 * sizeof(float));
	}
	else
	{
		x = (int)floor(at[0] * 128.f);
		x = x < 0 ? 0 : x > 127 ? 127 : x;
		if (m->model == 2)
		{
			to[0] = m->fog[x][1];
			to[1] = m->fog[x][0];
			to[2] = to[3] = 1.f;
		}
		else
		{
			to[0] = to[1] = to[2] = 0.f;
			to[3] = at[1] < 0.5f ? m->fog[x][1] : m->fog[x][0];
		}
	}
}

static int compared(unsigned how, float a, float b)
{
	switch (how)
	{
	case 1: return a > b;
	case 2: return a == b;
	case 3: return a >= b;
	case 4: return a < b;
	case 5: return a != b;
	default: return a <= b;
	}
}

static void run(machine *m, const dx9_dxbc_word *w)
{
	const int pixel = (*w >> 16) == 0xffff;
	int skipping = 0, depth = 0;	/* (branches not taken: from which depth on) */
	m->killed = 0;
	for (w++; *w != 0x0000ffffu; w += 1 + ((*w >> 24) & 15))
	{
		const unsigned op = *w & 0xffff;
		const int words = (int)((*w >> 24) & 15);
		float a[4][4], out[4];
		float *to;
		int i, n;
		if (op == 40 || op == 41)
		{
			depth++;
			if (skipping)
				continue;
			source(m, w[1], a[0], pixel);
			source(m, w[words], a[1], pixel);
			if (op == 40)
				fail("a branch on a boolean", 0);
			if (!compared((*w >> 16) & 7, a[0][0], a[1][0]))
				skipping = depth;
			continue;
		}
		if (op == 42)
		{
			if (skipping == depth)
				skipping = 0;
			else if (!skipping)
				skipping = depth;
			continue;
		}
		if (op == 43)
		{
			if (skipping == depth)
				skipping = 0;
			depth--;
			continue;
		}
		if (skipping || op == 31)
			continue;
		if (op == 81)
		{
			memcpy(m->c[number_of(w[1])], &w[2], 4 * sizeof(float));
			continue;
		}
		if (op == 65)
		{
			to = place(m, w[1], pixel);
			for (i = 0; i < 4; i++)
				if (((w[1] >> (16 + i)) & 1) && to[i] < 0.f)
					m->killed = 1;
			continue;
		}
		n = op == 66 || op == 95 ? 1 : words - 1;
		for (i = 0; i < n; i++)
			source(m, w[2 + i], a[i], pixel);
		switch (op)
		{
		case 1: memcpy(out, a[0], sizeof(out)); break;
		case 2: for (i = 0; i < 4; i++) out[i] = a[0][i] + a[1][i]; break;
		case 4: for (i = 0; i < 4; i++) { const float p = a[0][i] * a[1][i]; out[i] = rounded(m, p) + a[2][i]; } break;
		case 5: for (i = 0; i < 4; i++) out[i] = a[0][i] * a[1][i]; break;
		case 6: for (i = 0; i < 4; i++) out[i] = 1.f / a[0][0]; break;
		case 8: for (i = 0; i < 4; i++) out[i] = a[0][0] * a[1][0] + a[0][1] * a[1][1] + a[0][2] * a[1][2]; break;
		case 10: for (i = 0; i < 4; i++) out[i] = a[0][i] < a[1][i] ? a[0][i] : a[1][i]; break;
		case 11: for (i = 0; i < 4; i++) out[i] = a[0][i] >= a[1][i] ? a[0][i] : a[1][i]; break;
		case 12: for (i = 0; i < 4; i++) out[i] = a[0][i] < a[1][i] ? 1.f : 0.f; break;
		case 13: for (i = 0; i < 4; i++) out[i] = a[0][i] >= a[1][i] ? 1.f : 0.f; break;
		case 18: for (i = 0; i < 4; i++) { const float d = a[1][i] - a[2][i]; out[i] = a[0][i] * d + a[2][i]; } break;
		case 19: for (i = 0; i < 4; i++) out[i] = a[0][i] - (float)floor(a[0][i]); break;
		case 35: for (i = 0; i < 4; i++) out[i] = (float)fabs(a[0][i]); break;
		case 37: out[0] = (float)cos(a[0][0]); out[1] = (float)sin(a[0][0]); out[2] = out[3] = 0.f; break;
		case 66: case 95: sample(m, number_of(w[3]), a[0], out); break;
		case 88: for (i = 0; i < 4; i++) out[i] = a[0][i] >= 0.f ? a[1][i] : a[2][i]; break;
		case 90: for (i = 0; i < 4; i++) out[i] = a[0][0] * a[1][0] + a[0][1] * a[1][1] + a[2][0]; break;
		default: fail("an instruction this does not know", (int)op); return;
		}
		to = place(m, w[1], pixel);
		for (i = 0; i < 4; i++)
			if ((w[1] >> (16 + i)) & 1)
			{
				float x = rounded(m, out[i]);
				if ((w[1] >> 20) & 1)
					x = x < 0.f ? 0.f : x > 1.f ? 1.f : x;
				to[i] = x;
			}
	}
}

/* Where shader model 3's @w has what @usage and @index name, among its inputs (@type 1) or outputs (6); -1: nowhere */
static int declared(const dx9_dxbc_word *w, int type, unsigned usage, unsigned index)
{
	for (w++; *w != 0x0000ffffu; w += 1 + ((*w >> 24) & 15))
		if ((*w & 0xffff) == 31 && type_of(w[2]) == type && (w[1] & 31) == usage && ((w[1] >> 16) & 15) == index)
			return number_of(w[2]);
	return -1;
}

/* ---- Shader model 2's rules ---- */

static void rules(const dx9_dxbc_word *w, int shader, int *arithmetic_of, int *texture_of)
{
	const int pixel = (*w >> 16) == 0xffff;
	int arithmetic = 0, textures = 0;
	int level[32];	/* how many texture reads what is in a register came through */
	int i;
	memset(level, 0, sizeof(level));
	if ((*w & 0xffff) != 0x0200)
		fail("another model", shader);
	for (w++; *w != 0x0000ffffu; w += 1 + ((*w >> 24) & 15))
	{
		const unsigned op = *w & 0xffff;
		const int words = (int)((*w >> 24) & 15);
		int deepest = 0;
		if (op == 0xfffe)
			fail("a comment", shader);
		if (op == 31)
			continue;
		if (op == 81)
		{
			if (number_of(w[1]) > (pixel ? 31 : 255))
				fail("a constant past the last", shader);
			continue;
		}
		if (op == 66)
			textures++;
		else
			arithmetic += op == 18 ? 2 : op == 37 ? 8 : 1;
		if (pixel ? op == 91 || op == 92 || op == 93 || op == 95 || (op >= 38 && op <= 46) || op == 94
				: op >= 38 && op <= 46)
			fail("an instruction shader model 2 has not", shader);
		for (i = op == 65 ? 1 : 2; i <= words; i++)
		{
			const int type = type_of(w[i]), n = number_of(w[i]);
			const unsigned swizzle = (w[i] >> 16) & 0xff;
			if (type == R_CONST && n > (pixel ? 31 : 255))
				fail("a constant past the last", shader);
			if (type == R_TEMP && n > 11)
				fail("a register past the last", shader);
			if (type == R_MISC)
				fail("a pixel's place read", shader);
			if (type == R_TEMP && level[n & 31] > deepest)
				deepest = level[n & 31];
			if (pixel && op != 65 && type != R_SAMPLER && swizzle != 0xe4 && swizzle != 0xc9 && swizzle != 0xd2 && swizzle != 0x1b
					&& swizzle != 0x00 && swizzle != 0x55 && swizzle != 0xaa && swizzle != 0xff)
				fail("a swizzle ps_2_0 has not", shader);
		}
		if (op == 65)
			continue;
		if (type_of(w[1]) == R_TEMP)
		{
			const int n = number_of(w[1]);
			if (n > 11)
				fail("a register past the last", shader);
			if (op == 66 && ++deepest > 4)
				fail("a texture read past the fourth on another's result", shader);
			/* (what else is in the register stays) */
			if (((w[1] >> 16) & 15) != 15 && level[n & 31] > deepest)
				deepest = level[n & 31];
			level[n & 31] = deepest;
		}
	}
	if (arithmetic > (pixel ? 64 : 256) || textures > (pixel ? 32 : 0))
		fail("too many instructions", shader);
	*arithmetic_of = arithmetic;
	*texture_of = textures;
}

/* ---- Random ---- */

static unsigned seed = 0x2d2dc1u;
static unsigned random_word(void)
{
	seed ^= seed << 13;
	seed ^= seed >> 17;
	seed ^= seed << 5;
	return seed;
}
static float random_unit(void) { return (float)(random_word() >> 8) / 16777215.f; }
static float random_byte(void) { return (float)(random_word() & 255) / 255.f; }

/* ---- The vertices ---- */

static void vertices(int count)
{
	static machine m3, m2;
	static const char * const what[] = { "position", "colour", "offset colour", "texture coordinates", "1/w" };
	int shader, n, i;
	for (shader = 0; shader < VERTEX_SHADERS; shader++)
	{
		const dx9_dxbc_word *w3 = &dx9_sm3_words[dx9_sm3_at[shader]], *w2 = &dx9_sm2_words[dx9_sm2_at[shader]];
		const int position = declared(w3, R_OUTPUT, 0, 0), color = declared(w3, R_OUTPUT, 10, 0),
				offset = declared(w3, R_OUTPUT, 10, 1), uv = declared(w3, R_OUTPUT, 5, 0), inverse = declared(w3, R_OUTPUT, 5, 1);
		for (n = 0; n < count; n++)
		{
			float *of3[5];
			float *of2[5];
			memset(&m3, 0, sizeof(m3));
			for (i = 0; i < 16; i++)
				m3.v[i / 4][i % 4] = i < 4 ? random_unit() * 1000.f - 200.f : random_unit();
			/* (1/w: of any size, and behind the eye, where the modifier volumes' go) */
			m3.v[0][2] = (float)pow(10.0, random_unit() * 12.f - 6.f) * ((random_word() & 15) == 0 && shader == 1 ? -1.f : 1.f);
			m3.c[0][0] = 2.f / 640.f;
			m3.c[0][1] = -2.f / 480.f;
			m3.c[0][2] = 1.f;
			m3.c[1][0] = -1.f;
			m3.c[1][1] = 1.f;
			m3.c[2][0] = -1.f / 640.f;
			m3.c[2][1] = 1.f / 480.f;
			m3.c[3][0] = (float)pow(10.0, random_unit() * 6.f - 3.f);
			m3.c[3][1] = 1.f;
			m2 = m3;
			run(&m3, w3);
			run(&m2, w2);
			of3[0] = m3.o[position];
			of2[0] = m2.pos;
			of3[1] = color < 0 ? NULL : m3.o[color];
			of2[1] = m2.attr[0];
			of3[2] = offset < 0 ? NULL : m3.o[offset];
			of2[2] = m2.attr[1];
			of3[3] = uv < 0 ? NULL : m3.o[uv];
			of2[3] = m2.o[0];
			of3[4] = inverse < 0 ? NULL : m3.o[inverse];
			of2[4] = m2.o[1];
			for (i = 0; i < 5; i++)
				if (of3[i] != NULL && !(shader == 1 && m3.v[0][2] < 0.f && i != 0)
						&& memcmp(of3[i], of2[i], i == 0 || i < 3 ? 16 : i == 3 ? 8 : 4) != 0)
				{
					/* (nowhere is nowhere: 0, 0, 0 and a w behind the eye) */
					if (i == 0 && shader == 1 && m3.v[0][2] < 0.f && of2[0][0] == 0.f && of2[0][1] == 0.f && of2[0][2] == 0.f
							&& of2[0][3] < 0.f && of3[0][0] == 0.f && of3[0][1] == 0.f && of3[0][2] == 0.f && of3[0][3] < 0.f)
						continue;
					fail(what[i], shader);
				}
		}
	}
	printf("vertex shaders: %d vertices each, the same places\n", count);
}

/* ---- The pixels ---- */

static float to_byte(float x)
{
	return (float)floor((x < 0.f ? 0.f : x > 1.f ? 1.f : x) * 255.f + 0.5f);
}

static void pixels(int count, int half)
{
	static machine m3, m2;
	static float frame[DX9SM2_FrameConstants][4];
	unsigned long total = 0, steps = 0, killed = 0, killed_apart = 0;
	float most = 0.f, most_step = 0.f;
	unsigned state;
	int drawn[DX9SM2_Polygons];
	int i, n, k;
	memset(drawn, 0, sizeof(drawn));
	memset(&m3, 0, sizeof(m3));
	m3.model = 3;
	/* a state: the kind (2 bits), then the flags, and the depth prepass */
	for (state = 0; state < (4u << (DX9B_Count + 1)); state++)
	{
		int kind = (int)(state & 3);
		unsigned flags = (state >> 2) & ((1u << DX9B_Count) - 1);
		const int prepass = (int)((state >> (2 + DX9B_Count)) & 1);
		dx9_sm2_constants constants;
		float params[4];
		int which, kind3;
		/* (the clip is scissor rectangles; the prepass is of no punch-through polygon; a bump map is a texture's format) */
		if (((flags >> DX9B_ClipInside) & 1) || (prepass && ((flags >> DX9B_AlphaTest) & 1))
				|| (kind == 3) != (((flags >> DX9B_BumpMap) & 1) != 0) || (kind == 2 && ((flags >> DX9B_SwapRB) & 1))
				|| (kind == 0 && (((flags >> DX9B_TriLinear) & 1) || ((flags >> DX9B_SwapRB) & 1))))
			continue;
		kind3 = kind == 3 ? 1 : kind;
		if (kind == 3)
			kind = DX9SM2_Texture;
		for (n = 0; n < count; n++)
		{
			const dx9_dxbc_word *w3 = &dx9_sm3_words[dx9_sm3_at[FIRST_POLYGON + kind3]], *w2;
			float w;
			int color, offset, inverse;
			if (n % 8 == 0)
			{
				/* another frame, another polygon */
				for (i = 0; i < DX9SM2_FrameConstants; i++)
					for (k = 0; k < 4; k++)
						frame[i][k] = random_byte();
				for (k = 0; k < 4; k++)
					if (frame[0][k] > frame[1][k])
						frame[0][k] = frame[1][k];
				frame[DX9SM2_FrameParams][0] = ((float)(random_word() & 255) - 0.5f) / 255.f;
				frame[DX9SM2_FrameParams][1] = (float)pow(2.0, floor(random_unit() * 16.f) - 8.f) * (1.f + (float)(random_word() & 127) / 128.f);
				frame[DX9SM2_FrameParams][2] = (float)(random_word() & 255) / 256.f;
				params[0] = 0.25f * (float)(random_word() & 3);
				params[1] = ((float)((random_word() & 63) * 16) + 0.5f) / 1024.f;
				params[2] = prepass ? 0.998039216f : 0.f;
				params[3] = 0.f;
				for (i = 0; i < 128; i++)
				{
					m3.fog[i][0] = random_byte();
					m3.fog[i][1] = random_byte();
				}
				/* (as games have it, each entry's next the next one's own: a depth that falls on the other
				 * side of an entry's edge in fewer bits is then the same fog) */
				for (i = 0; half && i < 127; i++)
					m3.fog[i][1] = m3.fog[i + 1][0];
				for (i = 0; i < 1024; i++)
					for (k = 0; k < 4; k++)
						m3.palette[i][k] = random_byte();
			}
			for (i = 0; i < 4; i++)
			{
				m3.texel[i] = kind == 2 ? (i == 3 ? random_byte() : 0.f)
						: kind3 == 1 && (flags >> DX9B_BumpMap) & 1 ? (float)(random_word() & 15) / 15.f : random_unit();
				if (i == 3 && (random_word() & 3) == 0)
					m3.texel[i] = kind == 2 ? 0.f : 1.f;
			}
			color = declared(w3, R_INPUT, 10, 0);
			offset = declared(w3, R_INPUT, 10, 1);
			inverse = declared(w3, R_INPUT, 5, 1);
			memset(m3.v, 0, sizeof(m3.v));
			/* (the depth times the density: from under 1 to over 256, whole table entries among them) */
			w = (float)pow(2.0, random_unit() * 10.f - 1.f) / frame[DX9SM2_FrameParams][1];
			if ((random_word() & 7) == 0)
				w = (float)(16 + (random_word() & 15)) / 16.f * (float)(1 << (random_word() & 7)) / frame[DX9SM2_FrameParams][1];
			m2 = m3;
			for (k = 0; k < 4; k++)
			{
				const float c = (random_word() & 7) == 0 ? 1.f : random_unit(), s = random_unit();
				m3.v[color][k] = m2.v[0][k] = c;
				if (offset >= 0)
					m3.v[offset][k] = s;
				m2.v[1][k] = s;
			}
			m3.v[inverse][0] = m3.v[inverse][1] = m3.v[inverse][2] = m3.v[inverse][3] = 1.f / w;
			/* what the renderer sets: shader model 3's... */
			memcpy(m3.c, frame, sizeof(frame));
			memset(m3.c[5], 0, sizeof(m3.c[5]));
			memcpy(m3.c[6], params, sizeof(params));
			for (i = 0; i < 16; i++)
				m3.c[8 + i / 4][i % 4] = (float)((flags >> i) & 1);
			/* ...and shader model 2's */
			which = dx9_sm2_polygon(kind, flags, params, frame, &constants);
			drawn[which]++;
			memcpy(m2.c[DX9SM2_FirstConstant], &constants, sizeof(constants));
			memset(m2.c[DX9SM2_FogConstant], 0, sizeof(m2.c[0]));
			m2.c[DX9SM2_FogConstant][0] = frame[DX9SM2_FrameParams][1];
			m2.c[DX9SM2_FogConstant][3] = 1.f;
			memcpy(m2.c[DX9SM2_StepsConstant], dx9_sm2_steps, sizeof(dx9_sm2_steps));
			memset(m2.t, 0, sizeof(m2.t));
			m2.t[1][0] = m2.t[1][1] = m2.t[1][2] = m2.t[1][3] = 1.f / w;
			m2.model = 2;
			m2.half = half;
			w2 = &dx9_sm2_words[dx9_sm2_at[FIRST_POLYGON + which]];
			run(&m3, w3);
			run(&m2, w2);
			total++;
			killed += m3.killed != 0;
			if (m3.killed != m2.killed)
			{
				killed_apart++;
				continue;
			}
			if (m3.killed)
				continue;
			for (k = 0; k < 4; k++)
			{
				const float x = m3.color[k] < 0.f ? 0.f : m3.color[k] > 1.f ? 1.f : m3.color[k];
				const float y = m2.color[k] < 0.f ? 0.f : m2.color[k] > 1.f ? 1.f : m2.color[k];
				const float by = (float)fabs(x - y), step = (float)fabs(to_byte(x) - to_byte(y));
				if (by > most || by != by)
				{
					most = by;
					if (!half && by > 1e-4f)
						printf("  kind %d flags %05x prepass %d component %d: %g, and %g\n", kind, flags, prepass, k, x, y);
				}
				if (step > 0.f)
					steps++;
				if (step > most_step)
					most_step = step;
			}
		}
	}
	printf("pixels%s: %lu, %lu of them discarded (%lu by one model alone); a colour %g off at most, "
			"%lu components of %lu another of 255 steps, by %g at most\n", half ? " with 24 bit floats" : "", total, killed,
			killed_apart, most, steps, total * 4, most_step);
	/* (a fog coefficient is a whole number of 256: where a depth is on the edge of two, one model can have the next) */
	if (half ? most_step > 2.f || killed_apart > total / 1000
			: !(most <= 1e-4f) || killed_apart != 0)
		fail("not the pixels shader model 3 draws", 0);
	for (i = 0; i < DX9SM2_Polygons; i++)
		if (drawn[i] == 0)
			fail("a shader no state is drawn with", i);
}

/* ---- Indexes of 16 bits ---- */

#define INDEXES 60000
static void indexes(void)
{
	static unsigned list[INDEXES];
	static unsigned short copies[2][INDEXES];
	unsigned long triangles = 0, parts = 0, second = 0;
	int round, copy;
	for (round = 0; round < 400; round++)
	{
		const int strip = round & 1;
		const unsigned most = (round & 6) == 0 ? 2 + random_word() % 9 : (round & 6) == 2 ? 0xffff : 0xffffffffu;
		const unsigned count = (3 + random_word() % (round < 200 ? 300 : INDEXES - 3)) / 3 * 3;
		unsigned v = random_word() % 140000, at = 0, i, wanted;
		/* polygons, one after another, joined by triangles of no size; or triangles sorted, of one long polygon */
		for (i = 0; i < count; i++)
		{
			list[i] = strip ? v : v + (i / 3 * 7919) % 30000 + i % 3;
			if (strip && (random_word() & 15) != 0)
				v++;
		}
		for (copy = 0; copy < 2; copy++)
			dx9_index16_copy(copies[copy], list, count, copy);
		wanted = 0;		/* (the next triangle to come) */
		while (count - at >= 3)
		{
			dx9_index_part part;
			dx9_index_part_of(list + at, count - at, strip, most, &part);
			parts++;
			second += part.second != 0;
			if (part.count < 3 || part.count > count - at || (strip ? part.count - 2 : part.count / 3) > most || part.high > 0xffff)
			{
				fail("a part the card does not take", round);
				return;
			}
			for (i = 0; i < (strip ? part.count - 2 : part.count / 3); i++, wanted++)
			{
				const unsigned from = strip ? wanted : wanted * 3, to = at + (strip ? i : i * 3);
				int k;
				/* (a strip's part starts the way round the whole strip has that triangle) */
				if (from != to || (strip && (at & 1)))
				{
					fail("a triangle left out, drawn twice or turned round", round);
					return;
				}
				for (k = 0; k < 3; k++)
				{
					const unsigned index = copies[part.second != 0][to + (unsigned)k];
					if (part.base + index != list[from + (unsigned)k] || index < part.low || index > part.high)
					{
						fail("another vertex", round);
						return;
					}
				}
				triangles++;
			}
			if (part.next >= count - at)
				break;
			at += part.next;
		}
		if (wanted != (strip ? count - 2 : count / 3))
			fail("triangles left out", round);
	}
	printf("16 bit indexes: %lu triangles in %lu draws, %lu of them of the second copy, each as it was\n", triangles, parts, second);
	if (second == 0)
		fail("no draw of the second copy", 0);
}

int main(int argc, char **argv)
{
	const int count = argc > 1 ? atoi(argv[1]) : 16;
	int i, arithmetic, textures;
	printf("shader model 2, instructions (arithmetic + texture):");
	for (i = 0; i < COUNT(dx9_sm2_at); i++)
	{
		rules(&dx9_sm2_words[dx9_sm2_at[i]], i, &arithmetic, &textures);
		printf(" %d+%d", arithmetic, textures);
	}
	printf("\n");
	for (i = 0; i < COUNT(dx9_sm3_at); i++)
		if ((dx9_sm3_words[dx9_sm3_at[i]] & 0xffff) != 0x0300)
			fail("another model", i);
	indexes();
	vertices(count * 1000);
	pixels(count, 0);
	pixels(count, 1);
	if (failed)
	{
		printf("dx9_bytecode_test: %d failed\n", failed);
		return 1;
	}
	printf("dx9_bytecode_test: passed\n");
	return 0;
}
