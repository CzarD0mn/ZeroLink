#include "font.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#include "util.h"

const char *const FONT_SIZE_NAMES[FONT_SIZE_COUNT] = {"6x12", "8x16", "12x24", "16x32"};
static const char *const FONT_FILES[FONT_SIZE_COUNT] = {
    "Uni2-Terminus12x6.psf.gz", "Uni2-Terminus16.psf.gz", "Uni2-Terminus24x12.psf.gz",
    "Uni2-Terminus32x16.psf.gz"};

/* The classic 5x7 "glcdfont" shapes (public domain), ASCII 32..126,
 * column-major, LSB = top row. Used only if no console font is installed. */
static const uint8_t FONT5X7[95][5] = {
    {0x00,0x00,0x00,0x00,0x00},{0x00,0x00,0x5F,0x00,0x00},{0x00,0x07,0x00,0x07,0x00},{0x14,0x7F,0x14,0x7F,0x14},
    {0x24,0x2A,0x7F,0x2A,0x12},{0x23,0x13,0x08,0x64,0x62},{0x36,0x49,0x56,0x20,0x50},{0x00,0x08,0x07,0x03,0x00},
    {0x00,0x1C,0x22,0x41,0x00},{0x00,0x41,0x22,0x1C,0x00},{0x2A,0x1C,0x7F,0x1C,0x2A},{0x08,0x08,0x3E,0x08,0x08},
    {0x00,0x80,0x70,0x30,0x00},{0x08,0x08,0x08,0x08,0x08},{0x00,0x00,0x60,0x60,0x00},{0x20,0x10,0x08,0x04,0x02},
    {0x3E,0x51,0x49,0x45,0x3E},{0x00,0x42,0x7F,0x40,0x00},{0x72,0x49,0x49,0x49,0x46},{0x21,0x41,0x49,0x4D,0x33},
    {0x18,0x14,0x12,0x7F,0x10},{0x27,0x45,0x45,0x45,0x39},{0x3C,0x4A,0x49,0x49,0x31},{0x41,0x21,0x11,0x09,0x07},
    {0x36,0x49,0x49,0x49,0x36},{0x46,0x49,0x49,0x29,0x1E},{0x00,0x00,0x14,0x00,0x00},{0x00,0x40,0x34,0x00,0x00},
    {0x00,0x08,0x14,0x22,0x41},{0x14,0x14,0x14,0x14,0x14},{0x00,0x41,0x22,0x14,0x08},{0x02,0x01,0x59,0x09,0x06},
    {0x3E,0x41,0x5D,0x59,0x4E},{0x7C,0x12,0x11,0x12,0x7C},{0x7F,0x49,0x49,0x49,0x36},{0x3E,0x41,0x41,0x41,0x22},
    {0x7F,0x41,0x41,0x41,0x3E},{0x7F,0x49,0x49,0x49,0x41},{0x7F,0x09,0x09,0x09,0x01},{0x3E,0x41,0x41,0x51,0x73},
    {0x7F,0x08,0x08,0x08,0x7F},{0x00,0x41,0x7F,0x41,0x00},{0x20,0x40,0x41,0x3F,0x01},{0x7F,0x08,0x14,0x22,0x41},
    {0x7F,0x40,0x40,0x40,0x40},{0x7F,0x02,0x1C,0x02,0x7F},{0x7F,0x04,0x08,0x10,0x7F},{0x3E,0x41,0x41,0x41,0x3E},
    {0x7F,0x09,0x09,0x09,0x06},{0x3E,0x41,0x51,0x21,0x5E},{0x7F,0x09,0x19,0x29,0x46},{0x26,0x49,0x49,0x49,0x32},
    {0x03,0x01,0x7F,0x01,0x03},{0x3F,0x40,0x40,0x40,0x3F},{0x1F,0x20,0x40,0x20,0x1F},{0x3F,0x40,0x38,0x40,0x3F},
    {0x63,0x14,0x08,0x14,0x63},{0x03,0x04,0x78,0x04,0x03},{0x61,0x59,0x49,0x4D,0x43},{0x00,0x7F,0x41,0x41,0x41},
    {0x02,0x04,0x08,0x10,0x20},{0x00,0x41,0x41,0x41,0x7F},{0x04,0x02,0x01,0x02,0x04},{0x40,0x40,0x40,0x40,0x40},
    {0x00,0x03,0x07,0x08,0x00},{0x20,0x54,0x54,0x78,0x40},{0x7F,0x28,0x44,0x44,0x38},{0x38,0x44,0x44,0x44,0x28},
    {0x38,0x44,0x44,0x28,0x7F},{0x38,0x54,0x54,0x54,0x18},{0x00,0x08,0x7E,0x09,0x02},{0x18,0xA4,0xA4,0x9C,0x78},
    {0x7F,0x08,0x04,0x04,0x78},{0x00,0x44,0x7D,0x40,0x00},{0x20,0x40,0x40,0x3D,0x00},{0x7F,0x10,0x28,0x44,0x00},
    {0x00,0x41,0x7F,0x40,0x00},{0x7C,0x04,0x78,0x04,0x78},{0x7C,0x08,0x04,0x04,0x78},{0x38,0x44,0x44,0x44,0x38},
    {0xFC,0x18,0x24,0x24,0x18},{0x18,0x24,0x24,0x18,0xFC},{0x7C,0x08,0x04,0x04,0x08},{0x48,0x54,0x54,0x54,0x24},
    {0x04,0x04,0x3F,0x44,0x24},{0x3C,0x40,0x40,0x20,0x7C},{0x1C,0x20,0x40,0x20,0x1C},{0x3C,0x40,0x30,0x40,0x3C},
    {0x44,0x28,0x10,0x28,0x44},{0x4C,0x90,0x90,0x90,0x7C},{0x44,0x64,0x54,0x4C,0x44},{0x00,0x08,0x36,0x41,0x00},
    {0x00,0x00,0x77,0x00,0x00},{0x00,0x41,0x36,0x08,0x00},{0x02,0x01,0x02,0x04,0x02},
};

void font_free(font_t *f)
{
    free(f->data);
    free(f->map_cp);
    free(f->map_glyph);
    memset(f, 0, sizeof *f);
}

/* Cell 6x9: 5 px + 1 gap, 7 rows + descender row + 1 gap. */
void font_builtin(font_t *f)
{
    memset(f, 0, sizeof *f);
    f->w = 6;
    f->h = 9;
    f->pitch = 1;
    f->nglyph = 95;
    f->builtin = 1;
    scopy(f->name, sizeof f->name, "builtin");
    f->data = xcalloc(95 * 9, 1);
    for (int g = 0; g < 95; g++)
        for (int col = 0; col < 5; col++)
            for (int row = 0; row < 8; row++)
                if (FONT5X7[g][col] & (1 << row)) f->data[g * 9 + row] |= (uint8_t)(0x80 >> col);
    f->nmap = 95;
    f->map_cp = xmalloc(95 * sizeof *f->map_cp);
    f->map_glyph = xmalloc(95 * sizeof *f->map_glyph);
    for (int g = 0; g < 95; g++) {
        f->map_cp[g] = (uint32_t)(32 + g);
        f->map_glyph[g] = g;
    }
}

static unsigned char *gz_read_all(const char *path, size_t *len)
{
    gzFile gz = gzopen(path, "rb");
    if (!gz) return NULL;
    size_t cap = 65536, n = 0;
    unsigned char *buf = xmalloc(cap);
    for (;;) {
        if (n == cap) buf = xrealloc(buf, cap *= 2);
        int r = gzread(gz, buf + n, (unsigned)(cap - n));
        if (r <= 0) break;
        n += (size_t)r;
    }
    gzclose(gz);
    *len = n;
    return buf;
}

typedef struct {
    uint32_t cp;
    int glyph;
} pair_t;

static int pair_cmp(const void *a, const void *b)
{
    uint32_t x = ((const pair_t *)a)->cp, y = ((const pair_t *)b)->cp;
    return x < y ? -1 : x > y;
}

static void add_pair(pair_t **v, int *n, int *cap, uint32_t cp, int glyph)
{
    if (*n == *cap) *v = xrealloc(*v, (size_t)(*cap = *cap ? *cap * 2 : 512) * sizeof **v);
    (*v)[(*n)++] = (pair_t){cp, glyph};
}

/* Decode one UTF-8 sequence; returns bytes used (0 = invalid). */
static int utf8_dec(const unsigned char *s, size_t len, uint32_t *cp)
{
    if (!len) return 0;
    if (s[0] < 0x80) { *cp = s[0]; return 1; }
    int n = (s[0] & 0xe0) == 0xc0 ? 2 : (s[0] & 0xf0) == 0xe0 ? 3 : (s[0] & 0xf8) == 0xf0 ? 4 : 0;
    if (!n || (size_t)n > len) return 0;
    uint32_t c = s[0] & (0x7f >> n);
    for (int i = 1; i < n; i++) {
        if ((s[i] & 0xc0) != 0x80) return 0;
        c = (c << 6) | (s[i] & 0x3f);
    }
    *cp = c;
    return n;
}

static void finish_map(font_t *f, pair_t *v, int n)
{
    if (!n) { /* no Unicode table: glyph number = code point */
        int cap = 0;
        free(v);
        v = NULL;
        for (int g = 0; g < f->nglyph && g < 256; g++) add_pair(&v, &n, &cap, (uint32_t)g, g);
    }
    qsort(v, (size_t)n, sizeof *v, pair_cmp);
    f->map_cp = xmalloc((size_t)(n ? n : 1) * sizeof *f->map_cp);
    f->map_glyph = xmalloc((size_t)(n ? n : 1) * sizeof *f->map_glyph);
    int k = 0;
    for (int i = 0; i < n; i++) {
        if (k && f->map_cp[k - 1] == v[i].cp) continue; /* first glyph wins */
        f->map_cp[k] = v[i].cp;
        f->map_glyph[k++] = v[i].glyph;
    }
    f->nmap = k;
    free(v);
}

int font_load_file(font_t *f, const char *path)
{
    memset(f, 0, sizeof *f);
    size_t len = 0;
    unsigned char *b = gz_read_all(path, &len); /* also reads uncompressed files */
    if (!b) return -1;
    pair_t *v = NULL;
    int n = 0, cap = 0;
    if (len >= 32 && b[0] == 0x72 && b[1] == 0xb5 && b[2] == 0x4a && b[3] == 0x86) { /* PSF2 */
        uint32_t hdr[8];
        memcpy(hdr, b, sizeof hdr);
        uint32_t hsize = hdr[2], flags = hdr[3], count = hdr[4], csize = hdr[5], h = hdr[6], w = hdr[7];
        size_t pitch = (w + 7) / 8;
        if (!w || !h || w > 64 || h > 128 || csize != pitch * h || count > 65536 ||
            (size_t)hsize + (size_t)count * csize > len) {
            free(b);
            return -1;
        }
        f->w = (int)w;
        f->h = (int)h;
        f->pitch = (int)pitch;
        f->nglyph = (int)count;
        f->data = xmalloc((size_t)count * csize);
        memcpy(f->data, b + hsize, (size_t)count * csize);
        if (flags & 1) { /* Unicode table: per glyph UTF-8 code points, 0xFE starts a sequence, 0xFF ends */
            size_t p = hsize + (size_t)count * csize;
            for (uint32_t g = 0; g < count && p < len; g++) {
                int in_seq = 0;
                while (p < len && b[p] != 0xff) {
                    if (b[p] == 0xfe) {
                        in_seq = 1;
                        p++;
                        continue;
                    }
                    uint32_t cp;
                    int used = utf8_dec(b + p, len - p, &cp);
                    if (!used) {
                        p++;
                        continue;
                    }
                    if (!in_seq) add_pair(&v, &n, &cap, cp, (int)g);
                    p += (size_t)used;
                }
                p++;
            }
        }
    } else if (len >= 4 && b[0] == 0x36 && b[1] == 0x04) { /* PSF1 */
        int mode = b[2], h = b[3], count = (mode & 1) ? 512 : 256;
        if (!h || (size_t)4 + (size_t)count * (size_t)h > len) {
            free(b);
            return -1;
        }
        f->w = 8;
        f->h = h;
        f->pitch = 1;
        f->nglyph = count;
        f->data = xmalloc((size_t)count * (size_t)h);
        memcpy(f->data, b + 4, (size_t)count * (size_t)h);
        if (mode & 0x06) { /* Unicode table of uint16, 0xFFFE sequence, 0xFFFF end */
            size_t p = 4 + (size_t)count * (size_t)h;
            for (int g = 0; g < count && p + 1 < len; g++) {
                int in_seq = 0;
                for (; p + 1 < len; p += 2) {
                    unsigned u = b[p] | (unsigned)b[p + 1] << 8;
                    if (u == 0xffff) {
                        p += 2;
                        break;
                    }
                    if (u == 0xfffe) in_seq = 1;
                    else if (!in_seq) add_pair(&v, &n, &cap, u, g);
                }
            }
        }
    } else {
        free(b);
        return -1;
    }
    free(b);
    finish_map(f, v, n);
    snprintf(f->name, sizeof f->name, "%dx%d", f->w, f->h);
    return 0;
}

int font_load_size(font_t *f, const char *size)
{
    const char *dir = getenv("ZEROLINK_FONT_DIR");
    if (!dir || !*dir) dir = "/usr/share/consolefonts";
    for (int i = 0; i < FONT_SIZE_COUNT; i++) {
        if (strcmp(size, FONT_SIZE_NAMES[i])) continue;
        char p[ZL_PATH];
        path_join(p, sizeof p, dir, FONT_FILES[i]);
        if (font_load_file(f, p) == 0) {
            scopy(f->name, sizeof f->name, size);
            return 0;
        }
    }
    return -1;
}

static int lookup(const font_t *f, uint32_t cp)
{
    int lo = 0, hi = f->nmap - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (f->map_cp[mid] == cp) return f->map_glyph[mid];
        if (f->map_cp[mid] < cp) lo = mid + 1;
        else hi = mid - 1;
    }
    return -1;
}

/* ASCII stand-ins for what a small font may not have. */
static uint32_t stand_in(uint32_t cp)
{
    if (cp >= 0x2500 && cp <= 0x257f) { /* box drawing */
        static const uint32_t horiz[] = {0x2500, 0x2501, 0x2504, 0x2505, 0x2508, 0x2509, 0x254c, 0x254d, 0x2550};
        static const uint32_t vert[] = {0x2502, 0x2503, 0x2506, 0x2507, 0x250a, 0x250b, 0x254e, 0x254f, 0x2551};
        for (size_t i = 0; i < sizeof horiz / sizeof *horiz; i++)
            if (cp == horiz[i]) return '-';
        for (size_t i = 0; i < sizeof vert / sizeof *vert; i++)
            if (cp == vert[i]) return '|';
        return '+';
    }
    switch (cp) {
    case 0x00a0: return ' ';
    case 0x2018: case 0x2019: return '\'';
    case 0x201c: case 0x201d: return '"';
    case 0x2013: case 0x2014: return '-';
    case 0x2022: case 0x00b7: return '*';
    case 0x2026: return '.';
    case 0x203a: case 0x2192: case 0x25b6: case 0x25ba: return '>';
    case 0x2039: case 0x2190: case 0x25c0: case 0x25c4: return '<';
    case 0x2191: case 0x25b2: return '^';
    case 0x2193: case 0x25bc: return 'v';
    case 0x2588: case 0x2591: case 0x2592: case 0x2593: return '#';
    case 0x00b0: return 'o';
    }
    return 0;
}

const uint8_t *font_glyph(const font_t *f, uint32_t cp)
{
    int g = lookup(f, cp);
    if (g < 0) {
        uint32_t alt = stand_in(cp);
        if (alt) g = lookup(f, alt);
    }
    if (g < 0 && cp > 0x7f) {
        g = lookup(f, 0xfffd);
        if (g < 0) g = lookup(f, '?');
    }
    if (g < 0) g = lookup(f, ' ');
    if (g < 0 || g >= f->nglyph) g = 0;
    return f->data + (size_t)g * (size_t)f->h * (size_t)f->pitch;
}
