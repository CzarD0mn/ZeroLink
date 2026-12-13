/* `zerolink report`: versions, device, doctor, settings and logs in one
 * text file (passwords left out), to send when something goes wrong. */
#ifndef ZL_REPORT_H
#define ZL_REPORT_H

#include <cJSON.h>
#include <stddef.h>

#include "config.h"
#include "util.h"

/* doctor: the `zerolink doctor` text to include (may be NULL). */
char *report_build(const config_t *c, const char *doctor);
/* Writes ~/zerolink-report-<date>.txt; the path goes to out. 0 on success. */
int report_save(const config_t *c, const char *doctor, char *out, size_t n);
/* Helpers (tested): the last lines of a text; blank "password" values. */
const char *report_tail(const char *text, int lines);
void report_redact(cJSON *j);
/* Append n bytes, dropping NULs (one would end the report early). */
void report_putn(sbuf *b, const char *s, size_t n);

#endif
