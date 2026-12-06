#include "patch_manager.h"

/* MK-51058 V1.005. FPS Unlock: docs/patch-jgr.md */

static const pdc_patch_write_t *fps_unlock(unsigned fps, size_t *count)
{
	(void)fps;
	*count = 0;
	return NULL;
}

static unsigned cpu_percent(unsigned fps)
{
	(void)fps;
	return 100;
}

const pdc_patch_title_t pdc_patch_title_jgr =
{
	"MK-51058", "V1.005", "patch_jgr_fps_unlock",
	fps_unlock, cpu_percent, NULL, NULL, NULL, NULL, NULL, NULL
};
