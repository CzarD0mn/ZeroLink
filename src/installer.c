#define _GNU_SOURCE
#include "installer.h"

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "paths.h"
#include "radios.h"
#include "sysinfo.h"
#include "util.h"

const component_t COMPONENTS[COMPONENT_COUNT] = {
    {"pat", "Pat (Winlink client)", "install-pat.sh", "pat", "Downloads the official .deb from GitHub", NULL},
    {"ardop", "ARDOP modem (ardopcf)", "install-ardop.sh", "ardopcf", "Builds ardopcf from source (~5 min)", NULL},
    {"mercury", "Mercury HF modem", "install-mercury.sh", "mercury", "Builds Mercury from source (slow on a CM0)", NULL},
    {"ax25", "AX.25 (Dire Wolf)", "install-ax25.sh", "direwolf", "Dire Wolf + ax25-tools from Debian", NULL},
    {"hamlib", "Hamlib rig control", "install-hamlib.sh", "rigctld", "rigctld from Debian, for CAT PTT and QSY", NULL},
    {"hamlib-latest", "Hamlib " HAMLIB_LATEST " (latest)", "install-hamlib.sh", "rigctld",
     "Hamlib " HAMLIB_LATEST "+ with QMX + X6200 models, from backports or built (slow)", "--latest"},
    {"permissions", "Device permissions", "setup-permissions.sh", NULL,
     "Adds you to audio/dialout/gpio groups + CM108 udev rule", NULL},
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
    if (!strcmp(COMPONENTS[i].key, "hamlib-latest")) return hamlib_check(NULL, 0) == 2;
    char *p = which(COMPONENTS[i].binary);
    free(p);
    return p != NULL;
}

void install_log_path(const char *what, char *out, size_t n)
{
    snprintf(out, n, "%s/install-%s.log", path_log_dir(), what && *what ? what : "all");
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
        if (COMPONENTS[i].arg) sv_push(&a, COMPONENTS[i].arg);
    } else {
        sv_pushf(&a, "%s/install-all.sh", path_scripts_dir());
        for (int i = 0; i < nkeys; i++)
            if (strcmp(keys[i], "all") != 0) sv_push(&a, keys[i]);
    }
    /* Everything the script prints goes to the screen and to
     * logs/install-<component>.log, so a failed build can be looked at
     * (and sent along with `zerolink report`) afterwards. */
    char logp[ZL_PATH];
    install_log_path(nkeys == 1 ? keys[0] : "all", logp, sizeof logp);
    mkdirs(path_log_dir(), 0755);
    FILE *lf = fopen(logp, "w");
    char *cmd = sv_shell_join(&a);
    printf("\n$ %s\n\n", cmd);
    fflush(stdout);
    if (lf) {
        char when[32];
        time_t now = time(NULL);
        strftime(when, sizeof when, "%Y-%m-%d %H:%M:%S %Z", localtime(&now));
        fprintf(lf, "# ZeroLink %s, %s\n$ %s\n\n", ZL_VERSION, when, cmd);
        fflush(lf);
    }
    free(cmd);
    int pfd[2] = {-1, -1};
    if (lf && pipe(pfd) < 0) pfd[0] = pfd[1] = -1;
    pid_t pid = fork();
    int rc = 127;
    if (pid == 0) {
        signal(SIGINT, SIG_DFL);
        signal(SIGPIPE, SIG_DFL);
        if (pfd[1] >= 0) { /* stdin stays the terminal: sudo can still ask */
            dup2(pfd[1], 1);
            dup2(pfd[1], 2);
            close(pfd[0]);
            close(pfd[1]);
        }
        execvp(a.v[0], a.v);
        perror(a.v[0]);
        _exit(127);
    } else if (pid > 0) {
        /* The script owns Ctrl-C while it runs. */
        void (*old)(int) = signal(SIGINT, SIG_IGN);
        if (pfd[0] >= 0) {
            close(pfd[1]);
            char buf[4096];
            ssize_t r;
            while ((r = read(pfd[0], buf, sizeof buf)) != 0) {
                if (r < 0) {
                    if (errno == EINTR) continue;
                    break;
                }
                fwrite(buf, 1, (size_t)r, stdout);
                fflush(stdout);
                fwrite(buf, 1, (size_t)r, lf);
                fflush(lf);
            }
            close(pfd[0]);
        }
        int st;
        if (waitpid(pid, &st, 0) == pid) rc = WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st);
        signal(SIGINT, old);
    } else if (pfd[0] >= 0) {
        close(pfd[0]);
        close(pfd[1]);
    }
    if (lf) {
        fprintf(lf, "\n# exit status %d\n", rc);
        fclose(lf);
        if (rc != 0) printf("\nThe full output is in %s\n(`zerolink report` collects it with the other logs.)\n", logp);
    }
    sv_free(&a);
    return rc;
}

const char *const HAMLIB_MUST[HAMLIB_MUST_COUNT] = {"qmx", "x6200"};
static const char *const MUST_LABEL[HAMLIB_MUST_COUNT] = {"QMX", "X6200"};

int version_cmp(const char *a, const char *b)
{
    for (;;) {
        char *ea, *eb;
        long x = strtol(a, &ea, 10), y = strtol(b, &eb, 10);
        if (x != y) return x < y ? -1 : 1;
        int ma = *ea == '.', mb = *eb == '.'; /* stop at "~rc1", "-1", the end */
        if (!ma && !mb) return 0;
        a = ma ? ea + 1 : "";
        b = mb ? eb + 1 : "";
    }
}

int hamlib_check(char *out, size_t n)
{
    char *v = tool_version("rigctld");
    if (!v) {
        if (out && n) snprintf(out, n, "missing");
        return -1;
    }
    char lacks[64] = "";
    for (int i = 0; i < HAMLIB_MUST_COUNT; i++) {
        const radio_t *r = radio_find(HAMLIB_MUST[i]);
        if (r && hamlib_has_model(r->model) != 1) {
            size_t L = strlen(lacks);
            snprintf(lacks + L, sizeof lacks - L, "%s%s", L ? " " : "", MUST_LABEL[i]);
        }
    }
    int rc = *lacks ? 0 : version_cmp(v, HAMLIB_LATEST) >= 0 ? 2 : 1;
    if (out && n) {
        if (rc) snprintf(out, n, "%s", v);
        else snprintf(out, n, "%s, no %s", v, lacks);
    }
    free(v);
    return rc;
}
