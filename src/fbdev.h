/* Linux framebuffer output, chosen the way the CardputerZero launcher apps
 * (QSO-Zero) do it: an HDMI/DP monitor if one is connected, else the LCD the
 * launcher names in APPLAUNCH_LINUX_FBDEV_DEVICE, else the smallest
 * framebuffer. A portrait panel (170x320) is drawn rotated to landscape.
 *
 * Testing without hardware: ZEROLINK_FB_FILE=path:WxH[:bpp] maps a plain
 * file as the framebuffer (created if missing). */
#ifndef ZL_FBDEV_H
#define ZL_FBDEV_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    int fd;
    int w, h;        /* physical pixels */
    int bpp, stride;
    int rotate;      /* panel is portrait: we draw landscape, rotated 90 CW */
    int is_external; /* HDMI/DP */
    uint8_t *mem;
    size_t len;
    char path[64], name[40];
} fbdev_t;

/* "auto", or a device path. 0 on success. */
int fbdev_open(fbdev_t *fb, const char *want);
void fbdev_close(fbdev_t *fb);
/* Width/height as drawn (landscape after rotation). */
int fbdev_width(const fbdev_t *fb);
int fbdev_height(const fbdev_t *fb);
/* Fill a rectangle in drawing coordinates with 0xRRGGBB. */
void fbdev_fill(fbdev_t *fb, int x, int y, int w, int h, uint32_t rgb);
/* Draw a 1-bit glyph: bits row-major, MSB first, `pitch` bytes a row,
 * each source pixel scaled to scale x scale; bold overstrikes by a pixel. */
void fbdev_glyph(fbdev_t *fb, int x, int y, const uint8_t *bits, int gw, int gh, int pitch, int scale,
                 uint32_t fg, uint32_t bg, int bold);
/* 1 if an HDMI or DP monitor is connected (DRM connector status). */
int fbdev_external_connected(void);
/* Is there any framebuffer at all (or a test file)? */
int fbdev_available(void);

#endif
