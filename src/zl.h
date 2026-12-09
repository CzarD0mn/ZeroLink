/* ZeroLink application state shared by the screens. */
#ifndef ZL_ZL_H
#define ZL_ZL_H

#include "config.h"
#include "mailbox.h"
#include "modems.h"
#include "ui.h"

typedef struct {
    config_t cfg;
    /* Status cached by zl_refresh() so drawing never blocks. */
    svc_state_t svc[SVC_COUNT];
    int count_in, count_out;
    int displays;
    char display_names[64];
} zl_t;

extern zl_t ZL;

void zl_refresh(void);     /* re-read modem, mailbox and display status */
void zl_save(void);        /* save settings, regenerate modem configs, sync Pat */
const char *zl_call(void); /* callsign or NOCALL */
int zl_layout_pref(void);
void zl_header(char *buf, size_t n);
void zl_sidebar(WINDOW *w, int h, int wd);

/* Screens */
screen_t *home_new(void);
screen_t *textview_new(const char *title, char *text); /* takes ownership */
screen_t *logview_new(int svc);
screen_t *folder_new(const char *folder);
screen_t *message_new(const char *path, const char *folder);
screen_t *compose_new(const char *to, const char *subject, const char *body);
screen_t *connect_new(void);
screen_t *session_new(const char *url, int service, int send_only);
screen_t *modems_new(void);
screen_t *setup_new(void);
screen_t *settings_new(void);
screen_t *audiodevs_new(void); /* scan sound devices, with filters */
screen_t *advanced_new(void);
screen_t *levels_new(int capture); /* audio in/out levels and input meter */
void first_run(void);
char *doctor_report(const config_t *c);
void edit_connect_tries(void); /* the connect.tries picker (Connect and Settings) */
void install_components(const char *const keys[], int n);
attr_t state_attr(svc_state_t s);

#endif
