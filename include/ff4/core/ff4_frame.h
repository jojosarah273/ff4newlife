/* Logical framebuffer: the game renders ONCE at its native resolution and the
 * platform presents that image scaled to any window/fullscreen size.
 * This is the architecture every modern SNES port uses (Zelda3, Ship of
 * Harkinian, SM64 ports): no per-object window coordinates, no letterbox
 * blind spots, and widescreen is just a wider framebuffer.
 */
#ifndef FF4_FRAME_H
#define FF4_FRAME_H

#include <stdint.h>
#include <stddef.h>

#define FF4_FRAME_NATIVE_W 256
#define FF4_FRAME_NATIVE_H 224
#define FF4_FRAME_WIDE_W   384   /* 12:7, close to 16:9 */

typedef struct {
    int w, h;
    uint32_t *px;                /* ARGB8888, w*h */
} FF4_Frame;

int  ff4_frame_init(FF4_Frame *f, int w, int h);
void ff4_frame_free(FF4_Frame *f);
void ff4_frame_clear(FF4_Frame *f, uint32_t argb);

/* Viewport from the environment:
 *   FF4_VIEWW=256  native 4:3      FF4_VIEWW=384  widescreen (default)
 *   FF4_VIEWW=0    native          FF4_VIEWH overrides the height
 * Tests set FF4_VIEWW=256 so their 256x224 crops stay valid. */
void ff4_frame_viewport(int *w, int *h);

static inline void ff4_frame_px(FF4_Frame *f, int x, int y, uint32_t argb)
{
    if ((unsigned)x < (unsigned)f->w && (unsigned)y < (unsigned)f->h)
        f->px[(size_t)y * f->w + x] = argb;
}

/* Copy a w x h ARGB block (stride = w) into the frame at (x,y), clipped. */
void ff4_frame_blit(FF4_Frame *f, int x, int y, const uint32_t *src,
                    int w, int h);

#endif
