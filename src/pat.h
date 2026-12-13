/* Integration with Pat, the Winlink client for Linux (tested: v1.1.0).
 * ZeroLink keeps Pat's config.json in step with its settings, posts mail
 * with `pat compose`, runs `pat connect <url>`, and lists gateways with
 * `pat rmslist`. Mercury is reached through Pat's VARA HF transport,
 * because Mercury speaks the VARA TCP TNC protocol. */
#ifndef ZL_PAT_H
#define ZL_PAT_H

#include <cJSON.h>

#include "config.h"

#define PAT_RIG_NAME "zerolink"

enum { TR_ARDOP, TR_MERCURY, TR_AX25, TR_TELNET, TR_COUNT };

typedef struct {
    const char *name;   /* ZeroLink transport key */
    const char *title;
    const char *scheme; /* Pat URL scheme */
    const char *mode;   /* `pat rmslist -m` filter, NULL for none */
    int service;        /* modem to run first, -1 for none */
} transport_t;

extern const transport_t TRANSPORTS[TR_COUNT];
int transport_by_name(const char *name);

const char *pat_binary(void); /* cached; NULL if not installed */
void pat_binary_reset(void);

cJSON *pat_config_load(void);           /* empty object if missing */
int pat_config_save(const cJSON *pat);  /* mode 0600: holds the password */
cJSON *pat_config_ensure(void);         /* lets Pat write defaults first */
void pat_apply_settings(cJSON *pat, const config_t *c);
int pat_sync(const config_t *c);
char *pat_get_password(void);
int pat_set_password(const char *pw);

void pat_connect_url(int transport, const char *target, const config_t *c, const char *freq,
                     char *out, size_t n);
int url_freq(const char *url, char *out, size_t n);
/* ignore_busy: ZeroLink has listened already (listen.h), so Pat shouldn't
 * wait on ardopcf's busy detector, which voice trips too. */
void pat_connect_argv(const char *url, int send_only, int ignore_busy, strv *out);
int pat_account_prompt(const char *partial); /* "Answer [..]:" at the end */

/* Connect attempts before giving up (connect.tries, 1..CONNECT_TRIES_MAX).
 * ARDOP (Pat's connect_requests) and AX.25 (Dire Wolf's RETRY) count the
 * tries themselves; Mercury has no such setting, so ZeroLink stops a call
 * that hasn't connected after tries x MERCURY_TRY_SECONDS. */
#define CONNECT_TRIES_MAX 30
#define MERCURY_TRY_SECONDS 30
int connect_tries(const config_t *c);
int connect_time_limit(const config_t *c, int transport); /* seconds, 0 = none */
int pat_line_connected(const char *line); /* Pat's "Connected to ..." */

typedef struct {
    char call[16], grid[12], dist[12], mode[32], dial[20], url[200];
} gateway_t;

int parse_rmslist(const char *text, gateway_t **out);
int pat_rmslist(int transport, const config_t *c, const char *band, gateway_t **out, char **raw);
void gateway_label(const gateway_t *g, char *out, size_t n);

int pat_compose(const strv *to, const char *subject, const char *body, const strv *cc,
                int p2p_only, char *msg, size_t n);

#endif
