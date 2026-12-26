/* core/rend/dx9/dx9_dxbc.inc: the Direct3D 9 renderer's shaders
 * (dx9_shaders.hlsl) in shader model 3 and in shader model 2, compiled with
 * the d3dcompiler_47.dll given. See kernels_dx9.sh. Built with mingw-w64 and
 * run under wine. C89.
 *
 *   dx9_dxbc_make.exe d3dcompiler_47.dll dx9_shaders.hlsl NOTE OUT
 *
 * NOTE is a line for the file's head: what it was made of. */
#define COBJMACROS
#include <windows.h>
#include <d3d9.h>
#include <d3dcompiler.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* What each is of the source: the shader, its profile, its macros. In the
 * order of dx9_shaders.h's enums, vertex shaders and then pixel shaders.
 * (kernels_dx9.sh sums the lines from here to the end of the table.)
 * SHADERS */
typedef struct make_shader
{
	const char *name;
	const char *profile;
	const char *define;
	const char *texture, *palette, *bump, *fog, *discard;
} make_shader;
static const make_shader make_sm3[] = {
	{ "vertices", "vs_3_0", "DX9_VS_MAIN" },
	{ "positions alone", "vs_3_0", "DX9_VS_MODVOL" },
	{ "a picture's corners", "vs_3_0", "DX9_VS_QUAD" },
	{ "modifier volumes", "ps_3_0", "DX9_PS_MODVOL" },
	{ "a picture", "ps_3_0", "DX9_PS_QUAD" },
	{ "plain", "ps_3_0", "DX9_PS_POLYGON", "0", "0" },
	{ "textured", "ps_3_0", "DX9_PS_POLYGON", "1", "0" },
	{ "paletted", "ps_3_0", "DX9_PS_POLYGON", "1", "1" }
};
#define MAKE_POLYGONS(discard) \
	{ "plain", "ps_2_0", "DX9_PS_POLYGON", "0", "0", "0", "0", discard }, \
	{ "textured", "ps_2_0", "DX9_PS_POLYGON", "1", "0", "0", "0", discard }, \
	{ "paletted", "ps_2_0", "DX9_PS_POLYGON", "1", "1", "0", "0", discard }, \
	{ "bump mapped", "ps_2_0", "DX9_PS_POLYGON", "1", "0", "1", "0", discard }, \
	{ "plain, the fog's table", "ps_2_0", "DX9_PS_POLYGON", "0", "0", "0", "1", discard }, \
	{ "textured, the fog's table", "ps_2_0", "DX9_PS_POLYGON", "1", "0", "0", "1", discard }, \
	{ "paletted, the fog's table", "ps_2_0", "DX9_PS_POLYGON", "1", "1", "0", "1", discard }, \
	{ "bump mapped, the fog's table", "ps_2_0", "DX9_PS_POLYGON", "1", "0", "1", "1", discard }, \
	{ "the fog alone", "ps_2_0", "DX9_PS_POLYGON", "0", "0", "0", "2", discard }
static const make_shader make_sm2[] = {
	{ "vertices", "vs_2_0", "DX9_VS_MAIN" },
	{ "positions alone", "vs_2_0", "DX9_VS_MODVOL" },
	{ "a picture's corners", "vs_2_0", "DX9_VS_QUAD" },
	{ "modifier volumes", "ps_2_0", "DX9_PS_MODVOL" },
	{ "a picture", "ps_2_0", "DX9_PS_QUAD" },
	MAKE_POLYGONS("0"),
	MAKE_POLYGONS("1")
};
/* END */

#define MAKE_COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))
#define MAKE_WORDS 65535

static DWORD make_words[MAKE_WORDS];

/* One set: each shader's words after the last one's, and where each starts */
static int make_set(pD3DCompile compile, const char *source, size_t length, const char *model,
		const make_shader *shaders, int count, FILE *out)
{
	unsigned at[64];
	unsigned used = 0;
	unsigned k;
	int i;
	for (i = 0; i < count; i++)
	{
		const make_shader *s = &shaders[i];
		D3D_SHADER_MACRO macros[8];
		ID3DBlob *blob = NULL, *errors = NULL;
		const DWORD *w;
		size_t words, n;
		int m = 0;
#define MAKE_MACRO(name, value) do { if ((value) != NULL) { macros[m].Name = (name); macros[m++].Definition = (value); } } while (0)
		MAKE_MACRO("DX9_SM", model);
		MAKE_MACRO(s->define, "1");
		MAKE_MACRO("pp_Texture", s->texture);
		MAKE_MACRO("pp_Palette", s->palette);
		MAKE_MACRO("pp_Bump", s->bump);
		MAKE_MACRO("pp_Fog", s->fog);
		MAKE_MACRO("pp_Discard", s->discard);
		macros[m].Name = NULL;
		macros[m].Definition = NULL;
		/* (a shader that is more than its model takes is refused here) */
		if (FAILED(compile(source, length, NULL, macros, NULL, "main", s->profile, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0,
				&blob, &errors)) || blob == NULL)
		{
			fprintf(stderr, "dx9_dxbc_make: %s (%s): %s\n", s->name, s->profile,
					errors != NULL ? (const char *)ID3D10Blob_GetBufferPointer(errors) : "not compiled");
			return 0;
		}
		w = (const DWORD *)ID3D10Blob_GetBufferPointer(blob);
		words = ID3D10Blob_GetBufferSize(blob) / 4;
		at[i] = used;
		for (n = 0; n < words; n++)
		{
			/* (without the comments: the constants' names, the compiler's own) */
			while (n > 0 && (w[n] & 0x8000FFFF) == D3DSIO_COMMENT)
				n += 1 + (w[n] >> 16);
			if (used >= MAKE_WORDS)
				return 0;
			make_words[used++] = w[n];
			if (n > 0 && w[n] == 0x0000FFFF)
				break;
			/* (an instruction's own words, whatever they look like) */
			if (n > 0)
				for (k = (w[n] >> 24) & 15; k > 0 && used < MAKE_WORDS; k--)
					make_words[used++] = w[++n];
		}
		ID3D10Blob_Release(blob);
	}
	fprintf(out, "/* Shader model %s: %d shaders */\nstatic const dx9_dxbc_word dx9_sm%s_words[%u] = {\n", model, count, model, used);
	for (i = 0; i < count; i++)
	{
		const unsigned end = i + 1 < count ? at[i + 1] : used;
		fprintf(out, "/* %s */\n", shaders[i].name);
		for (k = at[i]; k < end; k++)
			fprintf(out, "0x%08lx%s%s", (unsigned long)make_words[k], k + 1 < used ? "," : "",
					(k - at[i]) % 10 == 9 || k + 1 == end ? "\n" : "");
	}
	fprintf(out, "};\nstatic const unsigned short dx9_sm%s_at[%d] = {\n", model, count);
	for (i = 0; i < count; i++)
		fprintf(out, "%u%s", at[i], i + 1 < count ? ", " : "\n};\n");
	return 1;
}

int main(int argc, char **argv)
{
	HMODULE module;
	pD3DCompile compile;
	FILE *f;
	char *source;
	long length;
	int ok;
	if (argc != 5)
		return 2;
	module = LoadLibraryA(argv[1]);
	compile = module ? (pD3DCompile)(void (*)(void))GetProcAddress(module, "D3DCompile") : NULL;
	f = fopen(argv[2], "rb");
	if (compile == NULL || f == NULL)
	{
		fprintf(stderr, "dx9_dxbc_make: no D3DCompile in %s, or no %s\n", argv[1], argv[2]);
		return 1;
	}
	fseek(f, 0, SEEK_END);
	length = ftell(f);
	fseek(f, 0, SEEK_SET);
	source = (char *)malloc((size_t)length + 1);
	if (source == NULL || fread(source, 1, (size_t)length, f) != (size_t)length)
		return 1;
	fclose(f);
	f = fopen(argv[4], "wb");
	if (f == NULL)
		return 1;
	fprintf(f, "/* The Direct3D 9 renderer's shaders (dx9_shaders.hlsl) as bytecode, in\n"
			" * shader model 3 and in shader model 2, by dx9_shaders.h's enums. Made by\n"
			" * tools/rend/kernels_dx9.sh; not to be edited.\n * %s */\n", argv[3]);
	ok = make_set(compile, source, (size_t)length, "3", make_sm3, MAKE_COUNT(make_sm3), f)
			&& make_set(compile, source, (size_t)length, "2", make_sm2, MAKE_COUNT(make_sm2), f);
	if (fclose(f) != 0 || !ok)
		return 1;
	printf("dx9_dxbc_make: %d shaders of model 3, %d of model 2\n", MAKE_COUNT(make_sm3), MAKE_COUNT(make_sm2));
	return 0;
}
