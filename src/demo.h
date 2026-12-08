/* A throwaway sandbox with sample settings and mail, for trying the UI
 * on a desktop or for screenshots, without touching real Pat data. */
#ifndef ZL_DEMO_H
#define ZL_DEMO_H

#include <stddef.h>

/* B2F bytes for a simple text message (malloc'd, length in *len). */
char *make_b2f(const char *mid, const char *from, const char *to, const char *subject,
               const char *date, const char *body, size_t *len);
/* Point XDG_* at a new temp directory with sample data. Returns its path. */
const char *demo_setup(void);

#endif
