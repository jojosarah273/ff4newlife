#include "ff4/core/ff4_frame.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

int ff4_frame_init(FF4_Frame *f, int w, int h)
{
    if (!f || w <= 0 || h <= 0)
        return -1;
    f->px = calloc((size_t)w * h, sizeof(uint32_t));
    if (!f->px)
        return -1;
    f->w = w;
    f->h = h;
    return 0;
}

void ff4_frame_free(FF4_Frame *f)
{
    if (f) {
        free(f->px);
        f->px = NULL;
        f->w = f->h = 0;
    }
}

void ff4_frame_clear(FF4_Frame *f, uint32_t argb)
{
    if (!f || !f->px)
        return;
    for (size_t i = 0, n = (size_t)f->w * f->h; i < n; ++i)
        f->px[i] = argb;
}

void ff4_frame_viewport(int *w, int *h)
{
    const char *env = getenv("FF4_VIEWW");
    /* Interactive default is widescreen; capture/test runs (FF4_SHOT) keep the
     * native 256x224 so every existing guard compares the same geometry. */
    int vw = env ? atoi(env)
                 : (getenv("FF4_SHOT") ? FF4_FRAME_NATIVE_W : FF4_FRAME_WIDE_W);
    const char *envh = getenv("FF4_VIEWH");
    int vh = envh ? atoi(envh) : FF4_FRAME_NATIVE_H;

    if (vw <= 0)
        vw = FF4_FRAME_NATIVE_W;
    if (vh <= 0)
        vh = FF4_FRAME_NATIVE_H;
    *w = vw;
    *h = vh;
}

void ff4_frame_blit(FF4_Frame *f, int x, int y, const uint32_t *src,
                    int w, int h)
{
    if (!f || !f->px || !src)
        return;
    for (int j = 0; j < h; ++j) {
        int fy = y + j;

        if ((unsigned)fy >= (unsigned)f->h)
            continue;
        for (int i = 0; i < w; ++i) {
            int fx = x + i;

            if ((unsigned)fx < (unsigned)f->w)
                f->px[(size_t)fy * f->w + fx] = src[(size_t)j * w + i];
        }
    }
}
