/* Bitmap fonts for the framebuffer mode: the system's Terminus console
 * fonts (PSF1/PSF2, gzipped, from Debian's console-setup-linux) with their
 * Unicode tables, or a built-in 5x7 ASCII font as a last resort. */
#ifndef ZL_FONT_H
#define ZL_FONT_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    int w, h, pitch;     /* glyph size in pixels; bytes per row */
    int nglyph;
    uint8_t *data;       /* nglyph * h * pitch bytes, rows MSB first */
    uint32_t *map_cp;    /* sorted code points ... */
    int *map_glyph;      /* ... and their glyph numbers */
    int nmap;
    int builtin;
    char name[32];       /* "8x16", "builtin" */
} font_t;

/* Sizes offered, smallest first ("6x12", "8x16", "12x24", "16x32"). */
#define FONT_SIZE_COUNT 4
extern const char *const FONT_SIZE_NAMES[FONT_SIZE_COUNT];

/* Load the Terminus font of that size from $ZEROLINK_FONT_DIR or
 * /usr/share/consolefonts. 0 ok, -1 not found. */
int font_load_size(font_t *f, const char *size);
int font_load_file(font_t *f, const char *path);
void font_builtin(font_t *f); /* never fails */
void font_free(font_t *f);
/* Glyph bits for a code point (with ASCII stand-ins for missing box
 * drawing, arrows and the like, then '?'). */
const uint8_t *font_glyph(const font_t *f, uint32_t cp);

#endif
