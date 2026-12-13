/* Soft-modem services: ardopcf, Mercury, Dire Wolf (AX.25), rigctld.
 * Each runs detached with output in <state>/logs/<name>.log and its PID
 * in <state>/run/<name>.pid, so it survives a UI restart. Only one
 * sound-card modem can own the radio audio, so starting one stops the
 * others. */
#ifndef ZL_MODEMS_H
#define ZL_MODEMS_H

#include "config.h"
#include "radios.h"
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
/* Add a line to a service's log. */
void svc_log(int svc, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
int svc_installed(int svc);
int svc_pid(int svc); /* 0 if not running */
int svc_ready(const config_t *c, int svc);
svc_state_t svc_state(const config_t *c, int svc);
/* 0 ok. Starting rigctld checks that the radio answers, trying the
 * profile's fallback Hamlib model and the radio's other serial ports, and
 * saves a fallback model that worked. */
int svc_start(config_t *c, int svc, char *msg, size_t n);
void svc_stop(int svc, char *msg, size_t n);
void svc_stop_all(void);
int svc_wait_ready(const config_t *c, int svc, int timeout_ms);
char *svc_tail(int svc, int lines); /* last lines of the log, malloc'd */
int svc_active_audio(void); /* running sound-card modem or -1 */


/* ---- radio and sound card (CAT through our rigctld) ------------------ */

/* The chosen radio profile, NULL for none / a custom Hamlib model. */
const radio_t *cfg_radio(const config_t *c);
/* Audio device to hand the modems: the configured one, or for "auto" the
 * best USB sound card (the radio's, by its profile). -1 if auto found none
 * (out = "default"). */
int audio_device(const config_t *c, int capture, char *out, size_t n);
/* CAT port: the configured one, or for "auto" the radio's by-id port. */
int rig_port(const config_t *c, char *out, size_t n);
int rig_baud(const config_t *c); /* 0 = Hamlib's default */
/* Put the radio in its data mode before an HF connect (rigctld running).
 * 1 = not wanted (rig control off, or the setting is off), 0 = done,
 * -1 = failed; what happened goes in out. */
int rig_prepare_data_mode(const config_t *c, char *out, size_t n);
/* Tune the radio to khz (dial frequency; "" = leave it) and, for HF, put it
 * in its data mode. Starts rigctld if needed; needs no modem and never keys
 * the radio. Refuses while the radio is transmitting. 0 with the frequency
 * ("7103.500 kHz") in out, 1 = rig control is off, -1 = failed, the reason
 * in out. *was_hz (may be NULL) gets the old frequency if it was changed,
 * else 0. */
int rig_tune(config_t *c, const char *khz, int hf, long long *was_hz, char *out, size_t n);
/* Start rigctld if needed and describe what the radio says: VFO, mode. */
int rig_report(config_t *c, char *out, size_t n);

#endif
