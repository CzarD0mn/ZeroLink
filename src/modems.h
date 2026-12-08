/* Soft-modem services: ardopcf, Mercury, Dire Wolf (AX.25), rigctld.
 * Each runs detached with output in <state>/logs/<name>.log and its PID
 * in <state>/run/<name>.pid, so it survives a UI restart. Only one
 * sound-card modem can own the radio audio, so starting one stops the
 * others. */
#ifndef ZL_MODEMS_H
#define ZL_MODEMS_H

#include "config.h"
#include "util.h"

enum { SVC_ARDOP, SVC_MERCURY, SVC_AX25, SVC_RIG, SVC_COUNT };
#define SVC_AUDIO_COUNT 3 /* the first three use the sound card */

typedef struct {
    const char *name, *title, *binary, *component, *port_key;
} svc_spec_t;

extern const svc_spec_t SERVICES[SVC_COUNT];

typedef enum { ST_MISSING, ST_STOPPED, ST_STARTING, ST_READY } svc_state_t;
const char *svc_state_name(svc_state_t s);

int svc_by_name(const char *name);
void build_argv(int svc, const config_t *c, const char *binary, strv *out);
char *mercury_ini(const config_t *c);
char *direwolf_conf(const config_t *c);
void mercury_ini_path(char *out, size_t n);
void direwolf_conf_path(char *out, size_t n);
void write_generated_configs(const config_t *c);

void svc_logfile(int svc, char *out, size_t n);
int svc_installed(int svc);
int svc_pid(int svc); /* 0 if not running */
int svc_ready(const config_t *c, int svc);
svc_state_t svc_state(const config_t *c, int svc);
int svc_start(const config_t *c, int svc, char *msg, size_t n); /* 0 ok */
void svc_stop(int svc, char *msg, size_t n);
void svc_stop_all(void);
int svc_wait_ready(const config_t *c, int svc, int timeout_ms);
char *svc_tail(int svc, int lines); /* last lines of the log, malloc'd */
int svc_active_audio(void); /* running sound-card modem or -1 */

#endif
