/* See mtl_overlay.h (and vulkan/vk_osd.c, whose pictures these are) */
#include <string.h>
#include "mtl_overlay.h"
#include "types.h"
#include "hw/pvr/Renderer_if.h"

typedef struct mtl_overlay_picture
{
	mtl_image *image;
	bool shown;
} mtl_overlay_picture;
static mtl_overlay_picture vmus[4];
static mtl_overlay_picture crosshairs[4];

bool mtl_overlay_init(void)
{
	int i;
	for (i = 0; i < 4; i++)
	{
		vmus[i].image = mtl_image_take(MTL_POOL_32, VMU_SCREEN_WIDTH, VMU_SCREEN_HEIGHT, 1);
		crosshairs[i].image = mtl_image_take(MTL_POOL_32, LIGHTGUN_CROSSHAIR_SIZE, LIGHTGUN_CROSSHAIR_SIZE, 1);
		if (vmus[i].image == NULL || crosshairs[i].image == NULL)
			return false;
	}
	return true;
}

/* (the images are the pool's, which goes after this) */
void mtl_overlay_term(void)
{
	memset(vmus, 0, sizeof(vmus));
	memset(crosshairs, 0, sizeof(crosshairs));
}

void mtl_overlay_prepare(void)
{
	int i, n;
	for (i = 0; i < 4; i++)
	{
		vmu_screen_params_t *param = &vmu_screen_params[i];
		/* a new picture from the game, if there is one */
		const bool changed = vmu_lcd_refresh(i);
		const u8 *src = vmu_lcd_pixels(i);
		u8 pixels[VMU_SCREEN_HEIGHT * VMU_SCREEN_WIDTH * 4];
		u8 *dst = pixels;
		if (!param->vmu_screen_display || src == NULL)
		{
			vmus[i].shown = false;
			continue;
		}
		if (vmus[i].shown && !changed && !param->vmu_screen_needs_update)
			continue;
		for (n = 0; n < VMU_SCREEN_HEIGHT * VMU_SCREEN_WIDTH; n++, dst += 4)
		{
			const bool on = *src++ != 0;
			dst[0] = on ? param->vmu_pixel_on_R : param->vmu_pixel_off_R;
			dst[1] = on ? param->vmu_pixel_on_G : param->vmu_pixel_off_G;
			dst[2] = on ? param->vmu_pixel_on_B : param->vmu_pixel_off_B;
			dst[3] = 0xff;
		}
		vmus[i].shown = mtl_image_write(vmus[i].image, pixels);
		if (vmus[i].shown)
			param->vmu_screen_needs_update = false;
	}

	for (i = 0; i < 4; i++)
	{
		lightgun_params_t *gun = &lightgun_params[i];
		u8 pixels[LIGHTGUN_CROSSHAIR_SIZE * LIGHTGUN_CROSSHAIR_SIZE * 4];
		u8 *dst = pixels;
		const u8 *src = lightgun_img_crosshair;
		const u8 *colour;
		if (gun->offscreen || gun->colour == 0)
		{
			crosshairs[i].shown = false;
			continue;
		}
		if (crosshairs[i].shown && !gun->dirty)
			continue;
		colour = &lightgun_palette[gun->colour * 3];
		for (n = 0; n < LIGHTGUN_CROSSHAIR_SIZE * LIGHTGUN_CROSSHAIR_SIZE; n++, dst += 4)
		{
			const bool on = *src++ != 0;
			dst[0] = on ? colour[0] : 0;
			dst[1] = on ? colour[1] : 0;
			dst[2] = on ? colour[2] : 0;
			dst[3] = on ? 0xff : 0;
		}
		crosshairs[i].shown = mtl_image_write(crosshairs[i].image, pixels);
		if (crosshairs[i].shown)
			gun->dirty = false;
	}
}

bool mtl_overlay_shown(void)
{
	int i;
	for (i = 0; i < 4; i++)
		if (vmus[i].shown || crosshairs[i].shown)
			return true;
	return false;
}

/* (the pictures' first line is their bottom one, as the other renderers
 * draw them) */
void mtl_overlay_draw(void)
{
	const int width = (int)mtlc.view_width, height = (int)mtlc.view_height;
	int i;
	for (i = 0; i < 4; i++)
	{
		const vmu_screen_params_t *param = &vmu_screen_params[i];
		const float w = (float)(VMU_SCREEN_WIDTH * param->vmu_screen_size_mult);
		const float h = (float)(VMU_SCREEN_HEIGHT * param->vmu_screen_size_mult);
		const bool right = param->vmu_screen_position == UPPER_RIGHT || param->vmu_screen_position == LOWER_RIGHT;
		const bool lower = param->vmu_screen_position == LOWER_LEFT || param->vmu_screen_position == LOWER_RIGHT;
		if (!vmus[i].shown)
			continue;
		mtlc_draw_quad(vmus[i].image->texture, MTLC_SAMPLER_POINT, MTL_QUAD_CONSTANT, param->vmu_screen_opacity / 255.f,
				right ? width - w : 0.f, lower ? height - h : 0.f, w, h, 0.f, 1.f, 1.f, 0.f);
	}

	for (i = 0; i < 4; i++)
	{
		const float size = LIGHTGUN_CROSSHAIR_SIZE;
		/* (the game's 640x480 is in the middle of a widescreen picture) */
		const float sidebar = (width - height * 4.f / 3.f) / 2;
		if (!crosshairs[i].shown)
			continue;
		mtlc_draw_quad(crosshairs[i].image->texture, MTLC_SAMPLER_POINT, MTL_QUAD_ALPHA, 1.f,
				sidebar + lightgun_params[i].x * height / 480 - size / 2, lightgun_params[i].y * height / 480 - size / 2,
				size, size, 0.f, 1.f, 1.f, 0.f);
	}
}
