#include "patch_manager.h"

/* T1401N V1.000. FPS Unlock: docs/patch-sc.md */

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

const pdc_patch_title_t pdc_patch_title_sc =
{
	"T1401N", "V1.000", "patch_sc_fps_unlock",
	fps_unlock, cpu_percent, NULL, NULL, NULL
};
