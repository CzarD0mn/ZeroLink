#define _GNU_SOURCE
#include "config.h"

#include <ctype.h>
#include <regex.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "paths.h"

const char *const PTT_METHODS[PTT_COUNT] = {"vox", "rts", "dtr", "cm108", "gpio", "rigctld"};
const char *const PTT_HELP[PTT_COUNT] = {
    "Radio keys itself (VOX, SignaLink)",
    "Serial RTS line (Digirig, most cables)",
    "Serial DTR line",
    "CM108/CM119 sound chip GPIO (AIOC)",
    "Pi GPIO pin (BCM numbering)",
    "CAT via Hamlib rigctld",
};

/* Built-in defaults. Files written by older versions gain new keys. */
static const char DEFAULTS[] =
    "{"
    "\"station\": {\"callsign\": \"\", \"locator\": \"\"},"
    "\"audio\": {\"capture\": \"auto\", \"playback\": \"auto\", \"scan\": \"usb\","
    "          \"in_level\": -1, \"out_level\": -1},"
    "\"ptt\": {\"method\": \"vox\", \"device\": \"/dev/ttyUSB0\", \"gpio_pin\": 17, \"cm108_gpio\": 3},"
    "\"rig\": {\"enabled\": false, \"radio\": \"\", \"model\": 1, \"device\": \"auto\", \"baud\": 0, \"port\": 4532,"
    "        \"data_mode\": true},"
    "\"ardop\": {\"port\": 8515, \"bandwidth\": 500, \"extra_args\": \"\"},"
    "\"mercury\": {\"port\": 8300, \"broadcast_port\": 8100, \"bandwidth\": 2300, \"extra_args\": \"\"},"
    "\"connect\": {\"tries\": 10},"
    "\"busy\": {\"wait\": true, \"clear_seconds\": 8},"
    "\"ax25\": {\"modem\": 1200, \"agw_port\": 8000, \"kiss_port\": 8001, \"extra_args\": \"\"},"
    "\"ui\": {\"stop_modems_on_exit\": true, \"last_transport\": \"ardop\","
    "        \"layout\": \"auto\", \"lcd_font\": \"6x12\", \"monitor_font\": \"auto\"},"
    "\"profile\": \"\", \"profiles\": {},"
    "\"last_target\": {},"
    "\"favorites\": []"
    "}";

void json_merge(cJSON *dst, const cJSON *src)
{
    const cJSON *item;
    cJSON_ArrayForEach(item, src)
    {
        cJSON *cur = cJSON_GetObjectItemCaseSensitive(dst, item->string);
        if (cur && cJSON_IsObject(cur) && cJSON_IsObject(item)) {
            json_merge(cur, item);
        } else {
            cJSON *copy = cJSON_Duplicate(item, 1);
            if (cur) cJSON_ReplaceItemInObjectCaseSensitive(dst, item->string, copy);
            else cJSON_AddItemToObject(dst, item->string, copy);
        }
    }
}

void cfg_init_defaults(config_t *c)
{
    c->root = cJSON_Parse(DEFAULTS);
    if (!c->root) abort(); /* DEFAULTS is a compile-time constant */
}

int cfg_load(config_t *c, const char *path)
{
    scopy(c->path, sizeof c->path, path ? path : path_config_file());
    cfg_init_defaults(c);
    char *data = read_file(c->path, NULL);
    if (!data) return 0;
    cJSON *file = cJSON_Parse(data);
    free(data);
    if (!file || !cJSON_IsObject(file)) {
        /* Keep the broken file for inspection and start from defaults. */
        char bad[ZL_PATH + 8];
        snprintf(bad, sizeof bad, "%s.bad", c->path);
        rename(c->path, bad);
        cJSON_Delete(file);
        return -1;
    }
    json_merge(c->root, file);
    cJSON_Delete(file);
    return 0;
}

/* ---- station profiles ---------------------------------------------- */

/* What a profile holds: the radio and its interface. The callsign, mail,
 * favorites and display settings belong to the station, not the radio. */
static const char *const PROFILE_KEYS[] = {"audio", "ptt", "rig", "ardop.bandwidth", "mercury.bandwidth",
                                           "ax25.modem", "connect", NULL};

const char *profile_active(const config_t *c) { return cfg_str(c, "profile", ""); }

static cJSON *profiles(config_t *c)
{
    cJSON *p = cfg_node(c, "profiles");
    if (!cJSON_IsObject(p)) {
        cfg_set_node(c, "profiles", cJSON_CreateObject());
        p = cfg_node(c, "profiles");
    }
    return p;
}

int profile_names(const config_t *c, strv *out)
{
    const cJSON *it, *p = cfg_node(c, "profiles");
    cJSON_ArrayForEach(it, p) if (cJSON_IsObject(it) && it->string) sv_push(out, it->string);
    return out->n;
}

int profile_exists(const config_t *c, const char *name)
{
    return cJSON_IsObject(cJSON_GetObjectItemCaseSensitive(cfg_node(c, "profiles"), name));
}

static void snapshot_into(const config_t *c, const char *name)
{
    cJSON *snap = cJSON_CreateObject();
    for (int i = 0; PROFILE_KEYS[i]; i++) {
        const cJSON *v = cfg_node(c, PROFILE_KEYS[i]);
        if (!v) continue;
        /* "a.b" is kept as a nested object, like in the settings */
        const char *dot = strchr(PROFILE_KEYS[i], '.');
        if (!dot) {
            cJSON_AddItemToObject(snap, PROFILE_KEYS[i], cJSON_Duplicate(v, 1));
            continue;
        }
        char top[32];
        snprintf(top, sizeof top, "%.*s", (int)(dot - PROFILE_KEYS[i]), PROFILE_KEYS[i]);
        cJSON *o = cJSON_GetObjectItemCaseSensitive(snap, top);
        if (!o) o = cJSON_AddObjectToObject(snap, top);
        cJSON_AddItemToObject(o, dot + 1, cJSON_Duplicate(v, 1));
    }
    cJSON *p = profiles((config_t *)c);
    if (cJSON_GetObjectItemCaseSensitive(p, name)) cJSON_ReplaceItemInObjectCaseSensitive(p, name, snap);
    else cJSON_AddItemToObject(p, name, snap);
}

int profile_save_as(config_t *c, const char *name)
{
    if (!name || !*name || strlen(name) > 40) return -1;
    snapshot_into(c, name);
    cfg_set_str(c, "profile", name);
    return 0;
}

int profile_use(config_t *c, const char *name)
{
    const cJSON *snap = cJSON_GetObjectItemCaseSensitive(cfg_node(c, "profiles"), name);
    if (!cJSON_IsObject(snap)) return -1;
    for (int i = 0; PROFILE_KEYS[i]; i++) {
        char key[64];
        snprintf(key, sizeof key, "%s", PROFILE_KEYS[i]);
        const cJSON *v = snap;
        for (char *save = NULL, *part = strtok_r(key, ".", &save); part && v; part = strtok_r(NULL, ".", &save))
            v = cJSON_GetObjectItemCaseSensitive(v, part);
        if (!v) continue; /* an older profile: keep what's there */
        cJSON *d = cJSON_Duplicate(v, 1);
        cJSON *cur = cfg_node(c, PROFILE_KEYS[i]);
        /* objects merge over the defaults, so settings added later exist */
        if (cJSON_IsObject(d) && cJSON_IsObject(cur)) {
            json_merge(cur, d);
            cJSON_Delete(d);
        } else {
            cfg_set_node(c, PROFILE_KEYS[i], d);
        }
    }
    cfg_set_str(c, "profile", name);
    return 0;
}

int profile_rename(config_t *c, const char *from, const char *to)
{
    if (!to || !*to || strlen(to) > 40 || profile_exists(c, to)) return -1;
    cJSON *p = profiles(c);
    cJSON *snap = cJSON_DetachItemFromObjectCaseSensitive(p, from);
    if (!snap) return -1;
    cJSON_AddItemToObject(p, to, snap);
    if (!strcmp(profile_active(c), from)) cfg_set_str(c, "profile", to);
    return 0;
}

int profile_delete(config_t *c, const char *name)
{
    cJSON *p = profiles(c);
    if (!cJSON_GetObjectItemCaseSensitive(p, name)) return -1;
    if (!strcmp(profile_active(c), name)) cfg_set_str(c, "profile", "");
    cJSON_DeleteItemFromObjectCaseSensitive(p, name);
    return 0;
}

int cfg_save(const config_t *c)
{
    /* The active profile follows changes to the radio settings. */
    const char *act = profile_active(c);
    if (*act && profile_exists(c, act)) {
        char name[64];
        scopy(name, sizeof name, act);
        snapshot_into(c, name);
    }
    char *text = cJSON_Print(c->root);
    if (!text) return -1;
    size_t l = strlen(text);
    char *withnl = xmalloc(l + 2);
    memcpy(withnl, text, l);
    withnl[l] = '\n';
    withnl[l + 1] = 0;
    int rc = write_file_atomic(c->path, withnl, l + 1, 0644);
    free(withnl);
    cJSON_free(text);
    return rc;
}

void cfg_free(config_t *c)
{
    cJSON_Delete(c->root);
    c->root = NULL;
}

/* Walk "a.b.c"; with create, make missing objects. Returns the parent of
 * the last component and sets *leaf to it. */
static cJSON *walk(cJSON *root, const char *dotted, int create, char *leaf, size_t leafn)
{
    char buf[256];
    scopy(buf, sizeof buf, dotted);
    char *last = strrchr(buf, '.');
    cJSON *node = root;
    if (last) {
        *last = 0;
        scopy(leaf, leafn, last + 1);
        char *save = NULL;
        for (char *p = strtok_r(buf, ".", &save); p; p = strtok_r(NULL, ".", &save)) {
            cJSON *next = cJSON_GetObjectItemCaseSensitive(node, p);
            if (!next || !cJSON_IsObject(next)) {
                if (!create) return NULL;
                if (next) cJSON_DeleteItemFromObjectCaseSensitive(node, p);
                next = cJSON_AddObjectToObject(node, p);
            }
            node = next;
        }
    } else {
        scopy(leaf, leafn, buf);
    }
    return node;
}

cJSON *cfg_node(const config_t *c, const char *dotted)
{
    char leaf[128];
    cJSON *parent = walk(c->root, dotted, 0, leaf, sizeof leaf);
    return parent ? cJSON_GetObjectItemCaseSensitive(parent, leaf) : NULL;
}

const char *cfg_str(const config_t *c, const char *dotted, const char *def)
{
    cJSON *n = cfg_node(c, dotted);
    return cJSON_IsString(n) ? n->valuestring : def;
}

long cfg_int(const config_t *c, const char *dotted, long def)
{
    cJSON *n = cfg_node(c, dotted);
    if (cJSON_IsNumber(n)) return (long)n->valuedouble;
    if (cJSON_IsBool(n)) return cJSON_IsTrue(n);
    if (cJSON_IsString(n)) {
        long v;
        if (str_to_int(n->valuestring, &v) == 0) return v;
    }
    return def;
}

int cfg_bool(const config_t *c, const char *dotted)
{
    cJSON *n = cfg_node(c, dotted);
    if (cJSON_IsBool(n)) return cJSON_IsTrue(n);
    if (cJSON_IsNumber(n)) return n->valuedouble != 0;
    return 0;
}

void cfg_set_node(config_t *c, const char *dotted, cJSON *v)
{
    char leaf[128];
    cJSON *parent = walk(c->root, dotted, 1, leaf, sizeof leaf);
    if (cJSON_GetObjectItemCaseSensitive(parent, leaf))
        cJSON_ReplaceItemInObjectCaseSensitive(parent, leaf, v);
    else
        cJSON_AddItemToObject(parent, leaf, v);
}

void cfg_set_str(config_t *c, const char *d, const char *v) { cfg_set_node(c, d, cJSON_CreateString(v ? v : "")); }
void cfg_set_int(config_t *c, const char *d, long v) { cfg_set_node(c, d, cJSON_CreateNumber((double)v)); }
void cfg_set_bool(config_t *c, const char *d, int v) { cfg_set_node(c, d, cJSON_CreateBool(v)); }

const char *cfg_callsign(const config_t *c)
{
    static char buf[32];
    char tmp[32];
    scopy(tmp, sizeof tmp, cfg_str(c, "station.callsign", ""));
    scopy(buf, sizeof buf, str_trim(tmp));
    str_upper(buf);
    return buf;
}

static int match(const char *pattern, int flags, const char *s)
{
    regex_t re;
    if (regcomp(&re, pattern, REG_EXTENDED | REG_NOSUB | flags) != 0) return 0;
    int ok = regexec(&re, s, 0, NULL, 0) == 0;
    regfree(&re);
    return ok;
}

int valid_callsign(const char *call)
{
    char buf[32];
    scopy(buf, sizeof buf, call);
    char *t = str_trim(buf);
    str_upper(t);
    return *t && match("^[A-Z0-9]{1,3}[0-9][A-Z0-9]{0,4}(-([0-9]|1[0-5]))?$", 0, t);
}

int valid_locator(const char *loc)
{
    char buf[32];
    scopy(buf, sizeof buf, loc);
    char *t = str_trim(buf);
    return !*t || match("^[A-R]{2}[0-9]{2}([A-X]{2}([0-9]{2})?)?$", REG_ICASE, t);
}

int cfg_problems(const config_t *c, strv *out)
{
    int before = out->n;
    const char *call = cfg_callsign(c);
    if (!*call) sv_push(out, "Callsign not set");
    else if (!valid_callsign(call)) sv_pushf(out, "Callsign '%s' looks invalid", call);
    if (!valid_locator(cfg_str(c, "station.locator", ""))) sv_push(out, "Grid locator looks invalid");
    const char *m = cfg_str(c, "ptt.method", "");
    int known = 0;
    for (int i = 0; i < PTT_COUNT; i++) known |= strcmp(m, PTT_METHODS[i]) == 0;
    if (!known) sv_pushf(out, "Unknown PTT method '%s'", m);
    if (strcmp(m, "rigctld") == 0 && !cfg_bool(c, "rig.enabled"))
        sv_push(out, "PTT is rigctld but rig control is off");
    /* Two programs on one serial port: the modem's RTS/DTR line and rigctld's CAT. */
    const char *pd = cfg_str(c, "ptt.device", ""), *rd = cfg_str(c, "rig.device", "auto");
    if (cfg_bool(c, "rig.enabled") && (!strcmp(m, "rts") || !strcmp(m, "dtr")) && *pd && !strcmp(pd, rd))
        sv_pushf(out, "PTT %s and rig CAT share %s: set PTT to rigctld", m, pd);
    if (cfg_bool(c, "rig.enabled") && cfg_int(c, "rig.model", 1) == 1 && *cfg_str(c, "rig.radio", ""))
        sv_push(out, "Radio chosen but the Hamlib model is 1 (dummy)");
    return out->n - before;
}
