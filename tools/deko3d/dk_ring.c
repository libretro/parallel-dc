/* The deko3d renderer's ring (core/rend/deko3d/dk_context.c), on the
 * stand-in library: a frame whose commands fill their memory goes on after
 * the GPU has done its first part, and draws the rest from the vertices it
 * put in the ring before. What later frames take is none of that memory
 * until the frame is done.
 *   tools/deko3d/dk_small.sh builds and runs it */
#include <stdio.h>
#include <string.h>
#include "types.h"
#include <libretro.h>
#include "rend/TexCache.h"
#include "rend/deko3d/dk_context.h"
#include "dk_mock.h"
#include "lr_contexts.h"

#define GEOMETRY 0x10000u
#define TAKE 0x4000u

/* The core's, as far as dk_context.c asks for them */
settings_t settings;
const f32 D_Adjust_LoD_Bias[16] = { 0.f };
static void RETRO_CALLCONV log_none(enum retro_log_level level, const char *fmt, ...) { (void)level; (void)fmt; }
retro_log_printf_t log_cb = log_none;

static unsigned sync_index;
static uint32_t get_index(void *h) { (void)h; return sync_index; }
static uint32_t get_mask(void *h) { (void)h; return 7; }
static void set_image(void *h, const struct retro_deko3d_image *i, const DkFence *f) { (void)h; (void)i; (void)f; }
static void wait_index(void *h) { (void)h; }

int main(void)
{
	struct retro_hw_render_interface_deko3d iface;
	DkDeviceMaker maker;
	DkGpuAddr geometry, at;
	u32 slot, taken = 0;
	int bad = 0;
	memset(&iface, 0, sizeof(iface));
	iface.set_image = set_image;
	iface.get_sync_index = get_index;
	iface.get_sync_index_mask = get_mask;
	iface.wait_sync_index = wait_index;
	dkDeviceMakerDefaults(&maker);
	iface.device = dkDeviceCreate(&maker);
	if (!lr_dk_init(&iface) || !dkc_begin() || dkc_ring_take(GEOMETRY, 16, &geometry) == NULL)
		return 2;
	dkc_set_geometry(geometry, GEOMETRY, geometry, 0, geometry);
	/* what room() does for a frame out of commands */
	dkc_finish();
	slot = dkc.slot;
	dkc_submit(false);
	dkc_begin();
	while (taken < 2 * dkc.ring.size)
	{
		if (dkc_ring_take(TAKE, 16, &at) == NULL)
			return 2;
		taken += TAKE;
		bad |= dkc.slots[slot].pending && at < geometry + GEOMETRY && geometry < at + TAKE;
	}
	lr_dk_term();
	dkDeviceDestroy(iface.device);
	printf("dk_ring: %s\n", bad ? "FAIL: vertices a frame still draws from were given out again" : "a frame keeps its vertices");
	return bad;
}
