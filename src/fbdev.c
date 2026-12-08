#define _GNU_SOURCE
#include "fbdev.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

int fbdev_external_connected(void)
{
    DIR *d = opendir("/sys/class/drm");
    if (!d) return 0;
    struct dirent *e;
    int on = 0;
    while ((e = readdir(d)) && !on) {
        if (!strstr(e->d_name, "-HDMI-") && !strstr(e->d_name, "-DP-")) continue;
        char p[300], st[32] = "";
        snprintf(p, sizeof p, "/sys/class/drm/%s/status", e->d_name);
        FILE *f = fopen(p, "r");
        if (!f) continue;
        if (fgets(st, sizeof st, f) && !strncmp(st, "connected", 9)) on = 1;
        fclose(f);
    }
    closedir(d);
    return on;
}

/* The kernel's name for a framebuffer ("vc4drmfb", the LCD driver, ...). */
static void fb_name(const char *path, char *out, size_t n)
{
    out[0] = 0;
    char real[64] = "";
    ssize_t k = readlink(path, real, sizeof real - 1); /* e.g. /dev/fb_lcd -> fb1 */
    if (k > 0) real[k] = 0;
    const char *src = k > 0 ? real : path;
    const char *base = strrchr(src, '/');
    base = base ? base + 1 : src;
    char p[128];
    snprintf(p, sizeof p, "/sys/class/graphics/%s/name", base);
    FILE *f = fopen(p, "r");
    if (f) {
        if (fgets(out, (int)n, f)) out[strcspn(out, "\n")] = 0;
        fclose(f);
    }
}

/* ZEROLINK_FB_FILE=path:WxH[:bpp] */
static int fb_try_file(fbdev_t *fb, const char *spec)
{
    char path[256];
    int w = 0, h = 0, bpp = 16;
    const char *c = strchr(spec, ':');
    if (!c || (size_t)(c - spec) >= sizeof path) return -1;
    memcpy(path, spec, (size_t)(c - spec));
    path[c - spec] = 0;
    if (sscanf(c + 1, "%dx%d:%d", &w, &h, &bpp) < 2 || w <= 0 || h <= 0) return -1;
    if (bpp != 16 && bpp != 24 && bpp != 32) return -1;
    memset(fb, 0, sizeof *fb);
    fb->fd = open(path, O_RDWR | O_CREAT, 0644);
    if (fb->fd < 0) return -1;
    fb->w = w;
    fb->h = h;
    fb->bpp = bpp;
    fb->stride = w * bpp / 8;
    fb->len = (size_t)fb->stride * (size_t)h;
    if (ftruncate(fb->fd, (off_t)fb->len) < 0) {
        close(fb->fd);
        return -1;
    }
    fb->mem = mmap(NULL, fb->len, PROT_READ | PROT_WRITE, MAP_SHARED, fb->fd, 0);
    if (fb->mem == MAP_FAILED) {
        fb->mem = NULL;
        close(fb->fd);
        return -1;
    }
    snprintf(fb->path, sizeof fb->path, "%s", path);
    snprintf(fb->name, sizeof fb->name, "test file");
    fb->rotate = fb->h > fb->w;
    fb->is_external = w > 480 || h > 480;
    return 0;
}

static int fb_try(fbdev_t *fb, const char *path)
{
    memset(fb, 0, sizeof *fb);
    fb->fd = open(path, O_RDWR | O_CLOEXEC);
    if (fb->fd < 0) return -1;
    struct fb_var_screeninfo v;
    struct fb_fix_screeninfo f;
    if (ioctl(fb->fd, FBIOGET_VSCREENINFO, &v) || ioctl(fb->fd, FBIOGET_FSCREENINFO, &f) || !v.xres ||
        !v.yres || (v.bits_per_pixel != 16 && v.bits_per_pixel != 24 && v.bits_per_pixel != 32)) {
        close(fb->fd);
        fb->fd = -1;
        return -1;
    }
    fb->w = (int)v.xres;
    fb->h = (int)v.yres;
    fb->bpp = (int)v.bits_per_pixel;
    fb->stride = (int)f.line_length;
    fb->len = (size_t)f.line_length * v.yres_virtual;
    fb->mem = mmap(NULL, fb->len, PROT_READ | PROT_WRITE, MAP_SHARED, fb->fd, 0);
    if (fb->mem == MAP_FAILED) {
        fb->mem = NULL;
        close(fb->fd);
        fb->fd = -1;
        return -1;
    }
    snprintf(fb->path, sizeof fb->path, "%s", path);
    fb_name(path, fb->name, sizeof fb->name);
    fb->rotate = fb->h > fb->w; /* a 170x320 panel is used landscape */
    return 0;
}

int fbdev_available(void)
{
    if (getenv("ZEROLINK_FB_FILE")) return 1;
    for (int i = 0; i < 4; i++) {
        char p[32];
        snprintf(p, sizeof p, "/dev/fb%d", i);
        if (access(p, F_OK) == 0) return 1;
    }
    return 0;
}

int fbdev_open(fbdev_t *fb, const char *want)
{
    const char *test = getenv("ZEROLINK_FB_FILE");
    if (test && *test) return fb_try_file(fb, test);
    if (want && *want && strcmp(want, "auto")) return fb_try(fb, want);

    int ext = fbdev_external_connected();
    /* Started from the CardputerZero launcher: it names the LCD. A connected
     * monitor still wins (large layout). */
    const char *launcher_fb = getenv("APPLAUNCH_LINUX_FBDEV_DEVICE");
    if (launcher_fb && *launcher_fb && !ext && fb_try(fb, launcher_fb) == 0) return 0;

    /* Classify every framebuffer by size: small = the LCD. */
    int lcd = -1, big = -1;
    for (int i = 0; i < 4; i++) {
        char p[32];
        snprintf(p, sizeof p, "/dev/fb%d", i);
        fbdev_t t;
        if (fb_try(&t, p)) continue;
        int small = t.w <= 480 && t.h <= 480;
        if (small && lcd < 0) lcd = i;
        if (!small && big < 0) big = i;
        fbdev_close(&t);
    }
    int pick = ext && big >= 0 ? big : (lcd >= 0 ? lcd : big);
    char p[32];
    if (pick >= 0) {
        snprintf(p, sizeof p, "/dev/fb%d", pick);
        if (fb_try(fb, p) == 0) {
            fb->is_external = pick == big;
            return 0;
        }
    }
    /* The monitor's framebuffer failed: fall back to the LCD rather than not starting. */
    if (launcher_fb && *launcher_fb && fb_try(fb, launcher_fb) == 0) return 0;
    if (lcd >= 0 && lcd != pick) {
        snprintf(p, sizeof p, "/dev/fb%d", lcd);
        if (fb_try(fb, p) == 0) return 0;
    }
    return -1;
}

void fbdev_close(fbdev_t *fb)
{
    if (fb->mem) munmap(fb->mem, fb->len);
    if (fb->fd > 0) close(fb->fd);
    fb->mem = NULL;
    fb->fd = -1;
}

int fbdev_width(const fbdev_t *fb) { return fb->rotate ? fb->h : fb->w; }
int fbdev_height(const fbdev_t *fb) { return fb->rotate ? fb->w : fb->h; }

static inline void put_px(fbdev_t *fb, int x, int y, uint32_t rgb)
{
    int px = x, py = y;
    if (fb->rotate) { /* drawing (x, y) -> panel, rotated 90 degrees clockwise */
        px = fb->w - 1 - y;
        py = x;
    }
    if (px < 0 || py < 0 || px >= fb->w || py >= fb->h) return;
    uint8_t *row = fb->mem + (size_t)py * (size_t)fb->stride;
    if (fb->bpp == 16) {
        uint16_t c = (uint16_t)(((rgb >> 8) & 0xf800) | ((rgb >> 5) & 0x07e0) | ((rgb >> 3) & 0x001f));
        ((uint16_t *)row)[px] = c;
    } else if (fb->bpp == 32) {
        ((uint32_t *)row)[px] = rgb;
    } else {
        uint8_t *q = row + px * 3;
        q[0] = rgb & 255;
        q[1] = (rgb >> 8) & 255;
        q[2] = (rgb >> 16) & 255;
    }
}

void fbdev_fill(fbdev_t *fb, int x, int y, int w, int h, uint32_t rgb)
{
    if (!fb->mem) return;
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++) put_px(fb, x + i, y + j, rgb);
}

#define BIT(src, c) ((src)[(c) >> 3] & (0x80 >> ((c) & 7)))

void fbdev_glyph(fbdev_t *fb, int x, int y, const uint8_t *bits, int gw, int gh, int pitch, int scale,
                 uint32_t fg, uint32_t bg, int bold)
{
    if (!fb->mem) return;
    for (int r = 0; r < gh; r++) {
        const uint8_t *src = bits + (size_t)r * (size_t)pitch;
        for (int c = 0; c < gw; c++) {
            /* bold: overstrike one pixel to the right */
            int on = BIT(src, c) || (bold && c > 0 && BIT(src, c - 1));
            uint32_t col = on ? fg : bg;
            for (int sy = 0; sy < scale; sy++)
                for (int sx = 0; sx < scale; sx++) put_px(fb, x + c * scale + sx, y + r * scale + sy, col);
        }
    }
}
