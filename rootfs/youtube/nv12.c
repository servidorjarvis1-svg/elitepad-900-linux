/*
 * Mesa's GBM has no NV12 in its table of formats, and Chromium on X11 asks for
 * it before it shows the frames of the hardware decoder. Importing them does
 * work, so say yes. LD_PRELOAD it into Chromium only.
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <gbm.h>

int gbm_device_is_format_supported(struct gbm_device *gbm, uint32_t format, uint32_t usage)
{
	static int (*real)(struct gbm_device *, uint32_t, uint32_t);

	if (!real)
		real = dlsym(RTLD_NEXT, "gbm_device_is_format_supported");
	return format == GBM_FORMAT_NV12 || (real && real(gbm, format, usage));
}
