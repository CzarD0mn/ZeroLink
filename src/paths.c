#define _GNU_SOURCE
#include "paths.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "util.h"

static char cfg_dir[ZL_PATH], cfg_file[ZL_PATH], state_dir[ZL_PATH], log_dir[ZL_PATH],
    run_dir[ZL_PATH], pat_cfg[ZL_PATH], pat_mbox[ZL_PATH], scripts[ZL_PATH];

static void xdg(char *out, const char *var, const char *fallback, const char *leaf)
{
    const char *v = getenv(var);
    if (v && *v) {
        snprintf(out, ZL_PATH, "%s/%s", v, leaf);
    } else {
        const char *home = getenv("HOME");
        snprintf(out, ZL_PATH, "%s/%s/%s", home ? home : "/tmp", fallback, leaf);
    }
}

static void find_scripts(void)
{
    const char *env = getenv("ZEROLINK_SCRIPTS");
    char buf[ZL_PATH];
    if (env && *env) {
        scopy(scripts, sizeof scripts, env);
        return;
    }
    char exe[ZL_PATH];
    ssize_t n = readlink("/proc/self/exe", exe, sizeof exe - 1);
    if (n > 0) {
        exe[n] = 0;
        char *slash = strrchr(exe, '/');
        if (slash) *slash = 0;
        /* build/zerolink -> ../scripts ; PREFIX/bin -> PREFIX/share/zerolink/scripts */
        const char *rel[] = {"../scripts", "scripts", "../share/zerolink/scripts", NULL};
        for (int i = 0; rel[i]; i++) {
            snprintf(buf, sizeof buf, "%s/%s/lib/common.sh", exe, rel[i]);
            if (is_file(buf)) {
                snprintf(buf, sizeof buf, "%s/%s", exe, rel[i]);
                char *real = realpath(buf, NULL);
                scopy(scripts, sizeof scripts, real ? real : buf);
                free(real);
                return;
            }
        }
    }
    const char *sys[] = {"/usr/local/share/zerolink/scripts", "/usr/share/zerolink/scripts", NULL};
    for (int i = 0; sys[i]; i++) {
        snprintf(buf, sizeof buf, "%s/lib/common.sh", sys[i]);
        if (is_file(buf)) {
            scopy(scripts, sizeof scripts, sys[i]);
            return;
        }
    }
    scopy(scripts, sizeof scripts, sys[0]);
}

void paths_init(void)
{
    xdg(cfg_dir, "XDG_CONFIG_HOME", ".config", "zerolink");
    snprintf(cfg_file, sizeof cfg_file, "%s/config.json", cfg_dir);
    xdg(state_dir, "XDG_STATE_HOME", ".local/state", "zerolink");
    snprintf(log_dir, sizeof log_dir, "%s/logs", state_dir);
    snprintf(run_dir, sizeof run_dir, "%s/run", state_dir);
    const char *pc = getenv("ZEROLINK_PAT_CONFIG");
    if (pc && *pc) scopy(pat_cfg, sizeof pat_cfg, pc);
    else xdg(pat_cfg, "XDG_CONFIG_HOME", ".config", "pat/config.json");
    const char *pm = getenv("ZEROLINK_PAT_MBOX");
    if (pm && *pm) scopy(pat_mbox, sizeof pat_mbox, pm);
    else xdg(pat_mbox, "XDG_DATA_HOME", ".local/share", "pat/mailbox");
    find_scripts();
}

const char *path_config_dir(void) { return cfg_dir; }
const char *path_config_file(void) { return cfg_file; }
const char *path_state_dir(void) { return state_dir; }
const char *path_log_dir(void) { return log_dir; }
const char *path_run_dir(void) { return run_dir; }
const char *path_pat_config(void) { return pat_cfg; }
const char *path_pat_mbox(void) { return pat_mbox; }
const char *path_scripts_dir(void) { return scripts; }

void paths_ensure(void)
{
    mkdirs(cfg_dir, 0755);
    mkdirs(log_dir, 0755);
    mkdirs(run_dir, 0755);
}
