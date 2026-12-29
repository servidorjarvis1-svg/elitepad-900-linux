/*
 * XQueryBestCursor() returns 0x0 on an X server without a hardware cursor
 * (modesetting on simpledrm). LWJGL 2 makes its blank cursor with that size
 * and stops with BadValue. Answer with the size that was asked for instead.
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <X11/Xlib.h>

Status XQueryBestCursor(Display *dpy, Drawable d, unsigned int w, unsigned int h,
			unsigned int *rw, unsigned int *rh)
{
	static Status (*real)(Display *, Drawable, unsigned int, unsigned int,
			      unsigned int *, unsigned int *);
	Status ret;

	if (!real)
		real = dlsym(RTLD_NEXT, "XQueryBestCursor");
	ret = real ? real(dpy, d, w, h, rw, rh) : 0;
	if (!ret || !*rw || !*rh) {
		*rw = w;
		*rh = h;
		ret = 1;
	}
	return ret;
}
