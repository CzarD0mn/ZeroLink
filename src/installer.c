#define _GNU_SOURCE
#include "installer.h"

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "paths.h"
#include "util.h"

const component_t COMPONENTS[COMPONENT_COUNT] = {
    {"pat", "Pat (Winlink client)", "install-pat.sh", "pat", "Downloads the official .deb from GitHub"},
    {"ardop", "ARDOP modem (ardopcf)", "install-ardop.sh", "ardopcf", "Builds ardopcf from source (~5 min)"},
    {"mercury", "Mercury HF modem", "install-mercury.sh", "mercury", "Builds Mercury from source (slow on a CM0)"},
    {"ax25", "AX.25 (Dire Wolf)", "install-ax25.sh", "direwolf", "Dire Wolf + ax25-tools from Debian"},
    {"hamlib", "Hamlib rig control", "install-hamlib.sh", "rigctld", "rigctld from Debian, for CAT PTT and QSY"},
    {"permissions", "Device permissions", "setup-permissions.sh", NULL,
     "Adds you to audio/dialout/gpio groups + CM108 udev rule"},
    {"font", "Boot console font", "setup-console-font.sh", NULL,
     "Makes Terminus 6x12 the default so 53x14 fits the LCD"},
    {"display", "External display helper", "setup-display.sh", NULL,
     "Moves the console to HDMI when a display is plugged in"},
};

int component_by_key(const char *key)
{
    for (int i = 0; i < COMPONENT_COUNT; i++)
        if (!strcmp(key, COMPONENTS[i].key)) return i;
    return -1;
}

int component_installed(int i)
{
    if (!COMPONENTS[i].binary) return -1;
    char *p = which(COMPONENTS[i].binary);
    free(p);
    return p != NULL;
}

int install_run(const char *const keys[], int nkeys)
{
    strv a;
    sv_init(&a);
    if (geteuid() != 0) {
        char *sudo = which("sudo");
        if (sudo) {
            sv_take(&a, sudo);
            sv_push(&a, "--preserve-env=ZEROLINK_VERSIONS_FILE");
        }
    }
    sv_push(&a, "bash");
    if (nkeys == 1 && strcmp(keys[0], "all") != 0) {
        int i = component_by_key(keys[0]);
        if (i < 0) {
            fprintf(stderr, "unknown component %s\n", keys[0]);
            sv_free(&a);
            return 2;
        }
        sv_pushf(&a, "%s/%s", path_scripts_dir(), COMPONENTS[i].script);
    } else {
        sv_pushf(&a, "%s/install-all.sh", path_scripts_dir());
        for (int i = 0; i < nkeys; i++)
            if (strcmp(keys[i], "all") != 0) sv_push(&a, keys[i]);
    }
    char *cmd = sv_shell_join(&a);
    printf("\n$ %s\n\n", cmd);
    fflush(stdout);
    free(cmd);
    pid_t pid = fork();
    int rc = 127;
    if (pid == 0) {
        signal(SIGINT, SIG_DFL);
        signal(SIGPIPE, SIG_DFL);
        execvp(a.v[0], a.v);
        perror(a.v[0]);
        _exit(127);
    } else if (pid > 0) {
        /* The script owns Ctrl-C while it runs. */
        void (*old)(int) = signal(SIGINT, SIG_IGN);
        int st;
        if (waitpid(pid, &st, 0) == pid) rc = WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st);
        signal(SIGINT, old);
    }
    sv_free(&a);
    return rc;
}
