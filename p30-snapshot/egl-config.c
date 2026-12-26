// SPDX-License-Identifier: GPL-2.0-only
#include <EGL/egl.h>
#include <stdlib.h>
#include <string.h>

// Do not propagate the Snapshot override to child processes.
__attribute__((constructor)) static void local_only(void)
{
    const char *path = getenv("LD_PRELOAD");
    if (path && !strcmp(path, "/usr/lib/p30-snapshot/egl-config.so"))
        unsetenv("LD_PRELOAD");
}

// GTK 4.24 leaves EGL_RENDERABLE_TYPE at its ES1 default. The P30 Mesa
// build offers ES2/ES3 and desktop GL, but no ES1 window configurations.
static EGLBoolean EGLAPIENTRY choose(EGLDisplay display, const EGLint *attrs,
                                     EGLConfig *configs, EGLint size, EGLint *count)
{
    EGLint copy[32];
    unsigned i = 0;
    if (attrs && attrs[0] == EGL_SURFACE_TYPE && attrs[1] == EGL_WINDOW_BIT &&
        attrs[2] == EGL_COLOR_BUFFER_TYPE && attrs[3] == EGL_RGB_BUFFER) {
        while (i < 28 && attrs[i] != EGL_NONE && attrs[i] != EGL_RENDERABLE_TYPE)
            i += 2;
        if (i < 28 && attrs[i] == EGL_NONE) {
            memcpy(copy, attrs, i * sizeof(*copy));
            copy[i++] = EGL_RENDERABLE_TYPE;
            copy[i++] = EGL_OPENGL_ES2_BIT;
            copy[i] = EGL_NONE;
            attrs = copy;
        }
    }
    return eglChooseConfig(display, attrs, configs, size, count);
}

// libepoxy exposes the entry point as a function pointer.
PFNEGLCHOOSECONFIGPROC epoxy_eglChooseConfig = choose;
