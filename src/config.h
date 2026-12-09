/* ZeroLink settings: a JSON tree merged over built-in defaults. */
#ifndef ZL_CONFIG_H
#define ZL_CONFIG_H

#include <cJSON.h>
#include <stddef.h>

#include "util.h"

typedef struct {
    cJSON *root;
    char path[ZL_PATH];
} config_t;

#define PTT_COUNT 6
extern const char *const PTT_METHODS[PTT_COUNT];
extern const char *const PTT_HELP[PTT_COUNT];

int cfg_load(config_t *c, const char *path); /* path NULL = default location */
void cfg_init_defaults(config_t *c);
int cfg_save(const config_t *c);
void cfg_free(config_t *c);

cJSON *cfg_node(const config_t *c, const char *dotted);
const char *cfg_str(const config_t *c, const char *dotted, const char *def);
long cfg_int(const config_t *c, const char *dotted, long def);
int cfg_bool(const config_t *c, const char *dotted);
void cfg_set_str(config_t *c, const char *dotted, const char *v);
void cfg_set_int(config_t *c, const char *dotted, long v);
void cfg_set_bool(config_t *c, const char *dotted, int v);
void cfg_set_node(config_t *c, const char *dotted, cJSON *v); /* takes ownership */

/* Upper-cased, trimmed callsign (static buffer). */
const char *cfg_callsign(const config_t *c);
int cfg_problems(const config_t *c, strv *out);

/* Station profiles: named copies of the radio settings (audio devices and
 * levels, PTT, rig control, modem bandwidths, connect tries), for an
 * operator with more than one radio. The active one ("profile") is kept up
 * to date by cfg_save; profile_use copies one back into the settings. */
const char *profile_active(const config_t *c); /* "" = none */
int profile_names(const config_t *c, strv *out);
int profile_exists(const config_t *c, const char *name);
int profile_save_as(config_t *c, const char *name); /* snapshot + make active */
int profile_use(config_t *c, const char *name);
int profile_rename(config_t *c, const char *from, const char *to);
int profile_delete(config_t *c, const char *name);

int valid_callsign(const char *call);
int valid_locator(const char *loc);

/* Recursively merge src into dst (objects merge, everything else replaces). */
void json_merge(cJSON *dst, const cJSON *src);

#endif
