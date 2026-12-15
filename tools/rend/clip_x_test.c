/* The columns a frame's pixel clip leaves drawn (core/rend/transform_matrix.c,
 * transform_matrix_clip_x), with and without a title's wide picture.
 *
 *   sh tools/rend/clip_x_test.sh
 *
 * The stage's opening in Soulcalibur is a window that opens out of a line,
 * and the pixel clip is that window. At 4:3 it is where the game puts it;
 * with a wide picture (settings.rend.WideScreenWindow) the edges at the
 * game's sides are the picture's, and the others are as far from the
 * middle as the picture is wider. A render to a texture is the game's. */
#include <stdio.h>
#include <math.h>
#include <string.h>
#include "rend/transform_matrix.h"

settings_t settings;
int screen_width, screen_height;
u8 *rend_pvr_regs;

static int failed;

#define CHECK(c) do { if (!(c)) { printf("clip_x_test: FAIL line %d: %s\n", __LINE__, #c); failed++; } } while (0)

/* A picture @w by 480, the game's 640 in its middle (what calc makes of
 * the scissor with no scaling), and a clip of columns @lo to @hi */
static void run(int w, int num, int den, int wide, int rtt, int lo, int hi, float *x, float *width)
{
	transform_matrix_t m;
	rend_context rc;

	memset(&rc, 0, sizeof(rc));
	rc.fb_X_CLIP.min = (u32)lo;
	rc.fb_X_CLIP.max = (u32)hi;
	rc.isRTT = rtt != 0;
	screen_width = w;
	screen_height = 480;
	settings.rend.WideScreenNum = num;
	settings.rend.WideScreenDen = den;
	settings.rend.WideScreenWindow = wide != 0;
	transform_matrix_init(&m, false);
	m.rc = &rc;
	m.dc_viewport.x = 640.f;
	m.dc_viewport.y = 480.f;
	xform_set(&m.scissor, 1.f, 1.f, 1.f, (float)(w - 640) / 2.f, 0.f, 0.f);
	transform_matrix_clip_x(&m, x, width);
}

int main(void)
{
	static const struct { int w, num, den; } shape[3] = { { 853, 4, 3 }, { 1120, 7, 4 }, { 1707, 8, 3 } };
	float x, width;
	int s;

	/* the game's own: the 4:3 columns, wide or not (nothing wide to draw) */
	run(640, 1, 1, 0, 0, 240, 399, &x, &width);
	CHECK(x == 240.f && width == 160.f);
	for (s = 0; s < 3; s++)
	{
		const float side = (float)(shape[s].w - 640) / 2.f;
		const float k = (float)shape[s].num / (float)shape[s].den;

		/* the option's off: the game's columns in the middle */
		run(shape[s].w, shape[s].num, shape[s].den, 0, 0, 240, 399, &x, &width);
		CHECK(fabs(x - (240.f + side)) < 0.01f && fabs(width - 160.f) < 0.01f);
		/* a window of the picture: its sides as far from the middle as the picture is wider */
		run(shape[s].w, shape[s].num, shape[s].den, 1, 0, 240, 399, &x, &width);
		CHECK(fabs(x - (side + 320.f + (240.f - 320.f) * k)) < 0.01f);
		CHECK(fabs(width - 160.f * k) < 0.01f);
		/* the whole screen: the whole picture */
		run(shape[s].w, shape[s].num, shape[s].den, 1, 0, 0, 639, &x, &width);
		CHECK(x == 0.f && fabs(width - (float)shape[s].w) < 0.01f);
		/* an edge at the game's side goes to the picture's, the other moves */
		run(shape[s].w, shape[s].num, shape[s].den, 1, 0, 0, 299, &x, &width);
		CHECK(x == 0.f && fabs(width - (side + 320.f + (300.f - 320.f) * k)) < 0.01f);
		run(shape[s].w, shape[s].num, shape[s].den, 1, 0, 300, 639, &x, &width);
		CHECK(fabs(x - (side + 320.f + (300.f - 320.f) * k)) < 0.01f
				&& fabs(x + width - (float)shape[s].w) < 0.01f);
		/* a render to a texture is the game's */
		run(shape[s].w, shape[s].num, shape[s].den, 1, 1, 100, 299, &x, &width);
		CHECK(fabs(x - (100.f + side)) < 0.01f && fabs(width - 200.f) < 0.01f);
	}
	if (failed)
		return 1;
	printf("clip_x_test: ok\n");
	return 0;
}
