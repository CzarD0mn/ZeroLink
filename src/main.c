/* ZeroLink: a pocket Winlink client for the M5Stack CardputerZero and
 * other small Linux machines. See README.md. */
#define _GNU_SOURCE
#include <locale.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "about.h"
#include "demo.h"
#include "desktop.h"
#include "fbdev.h"
#include "fbterm.h"
#include "installer.h"
#include "listen.h"
#include "paths.h"
#include "pat.h"
#include "report.h"
#include "sysinfo.h"
#include "zl.h"

#ifndef ZL_VERSION
#define ZL_VERSION "0.2.0"
#endif

static void usage(FILE *f)
{
    fputs("usage: zerolink [--demo] [--fb[=DEV] | --tty] [command]\n"
          "\n"
          "  (no command)       start the UI\n"
          "  --demo             use a throwaway sandbox with sample mail\n"
          "  --fb[=/dev/fbN]    draw on the framebuffer (automatic from the CardputerZero launcher)\n"
          "  --tty              use this terminal even without one being detected\n"
          "  about              version, build, project address, installed tools, device\n"
          "  doctor             installed tools, sound cards, ports, displays, problems\n"
          "  install [all|COMPONENT...]\n"
          "                     run the helper install scripts (uses sudo); components:\n"
          "                     pat ardop mercury ax25 hamlib permissions,\n"
          "                     hamlib-latest (Hamlib 4.7.2+ with the QMX and X6200 models)\n"
          "  desktop [remove]   add (or remove) ZeroLink in your desktop's application menu\n"
          "                     (LXDE, GNOME, KDE...; ~/.local/share/applications)\n"
          "  listen             show what is on the frequency (data, voice, nothing); never transmits\n"
          "  modem start|stop|status|cmd [ardop|mercury|ax25|rig]\n"
          "  report             save versions, device info, settings and logs to one file\n"
          "                     (~/zerolink-report-DATE.txt; passwords left out) to send for help\n"
          "  sync               write ZeroLink settings into Pat's config.json\n"
          "  version            print the version\n",
          f);
}

static int cmd_modem(int argc, char **argv)
{
    if (argc < 1) {
        usage(stderr);
        return 2;
    }
    const char *action = argv[0];
    int which[SVC_COUNT], n = 0;
    for (int i = 1; i < argc; i++) {
        int s = svc_by_name(argv[i]);
        if (s < 0) {
            fprintf(stderr, "unknown modem '%s' (ardop, mercury, ax25, rig)\n", argv[i]);
            return 2;
        }
        which[n++] = s;
    }
    if (!n)
        for (int i = 0; i < SVC_COUNT; i++) which[n++] = i;
    int rc = 0;
    char msg[256];
    for (int i = 0; i < n; i++) {
        int s = which[i];
        if (!strcmp(action, "status")) {
            printf("%-8s %s\n", SERVICES[s].name, svc_state_name(svc_state(&ZL.cfg, s)));
        } else if (!strcmp(action, "start")) {
            if (svc_start(&ZL.cfg, s, msg, sizeof msg) < 0) rc = 1;
            else if (svc_wait_ready(&ZL.cfg, s, 15000)) scopy(msg + strlen(msg), sizeof msg - strlen(msg), " (ready)");
            puts(msg);
        } else if (!strcmp(action, "stop")) {
            svc_stop(s, msg, sizeof msg);
            puts(msg);
        } else if (!strcmp(action, "cmd")) {
            write_generated_configs(&ZL.cfg);
            strv a;
            sv_init(&a);
            build_argv(s, &ZL.cfg, NULL, &a);
            char *line = sv_shell_join(&a);
            puts(line);
            free(line);
            sv_free(&a);
        } else {
            usage(stderr);
            return 2;
        }
    }
    return rc;
}

static volatile sig_atomic_t g_stop;
static void on_int(int sig)
{
    (void)sig;
    g_stop = 1;
}

/* What the busy check hears, until Ctrl-C. Receives only, and leaves the
 * radio and the modems alone. */
static int cmd_listen(void)
{
    static listen_t l;
    char msg[256];
    if (listen_open(&l, &ZL.cfg, msg, sizeof msg) < 0) {
        fprintf(stderr, "zerolink: %s\n", msg);
        return 1;
    }
    signal(SIGINT, on_int);
    signal(SIGTERM, on_int);
    puts("Listening (Ctrl-C stops). Nothing is transmitted.");
    int was = -1, rc = 0;
    while (!g_stop) {
        usleep(100000);
        if (listen_poll(&l, msg, sizeof msg) < 0) {
            fprintf(stderr, "zerolink: %s\n", msg);
            rc = 1;
            break;
        }
        if (l.b.frames < BUSY_WIN || (int)l.b.now == was) continue;
        was = (int)l.b.now;
        char d[96], when[16];
        time_t t = time(NULL);
        strftime(when, sizeof when, "%H:%M:%S", localtime(&t));
        busy_describe(&l.b, d, sizeof d);
        printf("%s  %-5s %s\n", when, l.b.now == HEAR_DATA ? "BUSY" : "ok", d);
        fflush(stdout);
    }
    listen_close(&l);
    return rc;
}

static int g_demo; /* --demo: no menu-entry offer */

static void start_hook(void)
{
    if (!*cfg_callsign(&ZL.cfg)) first_run();
    /* On a desktop, offer a menu entry once (the package can't ship one). */
    if (desktop_session() && !fbterm_active() && !desktop_entry_present() &&
        !cfg_bool(&ZL.cfg, "ui.desktop_offered") && !g_demo) {
        cfg_set_bool(&ZL.cfg, "ui.desktop_offered", 1);
        cfg_save(&ZL.cfg);
        if (ui_confirm("Add ZeroLink to this desktop's application menu, so it starts without opening a "
                       "terminal first? (Settings > Menu entry changes it later.)",
                       "Menu entry")) {
            char m[ZL_PATH + 64];
            desktop_entry_install(m, sizeof m);
            ui_message(m, "Menu entry");
        }
    }
}

/* SIGTERM/SIGHUP while the UI runs: leave like Quit does. */
static void terminate_hook(void)
{
    ui_end();
    if (cfg_bool(&ZL.cfg, "ui.stop_modems_on_exit")) svc_stop_all();
    cfg_free(&ZL.cfg);
    exit(0);
}

static int run_ui(void *unused)
{
    (void)unused;
    setlocale(LC_ALL, ""); /* again: the framebuffer host may have set a UTF-8 locale */
    ui_hooks_t hooks = {zl_header, zl_sidebar, zl_refresh, 2000, zl_layout_pref};
    zl_refresh();
    ui_init(&hooks);
    ui_on_terminate(terminate_hook);
    ui_run(home_new(), start_hook);
    ui_end();
    if (cfg_bool(&ZL.cfg, "ui.stop_modems_on_exit")) svc_stop_all();
    return 0;
}

/* The CardputerZero launcher starts apps with the LCD framebuffer and no
 * terminal: draw on the framebuffer ourselves. Anywhere with a terminal
 * (SSH, the uConsole, the Linux console) use it as it is. */
static int want_framebuffer(int force)
{
    if (force) return force > 0;
    const char *l = getenv("APPLAUNCH_LINUX_FBDEV_DEVICE");
    if (l && *l) return 1;
    return !isatty(0) && !isatty(1) && fbdev_available();
}

int main(int argc, char **argv)
{
    setlocale(LC_ALL, "");
    signal(SIGPIPE, SIG_IGN);
    int i = 1, demo = 0, fb_force = 0;
    const char *fbdev = "auto";
    for (; i < argc && argv[i][0] == '-'; i++) {
        if (!strcmp(argv[i], "--demo")) demo = 1;
        else if (!strcmp(argv[i], "--fb")) fb_force = 1;
        else if (!strncmp(argv[i], "--fb=", 5)) {
            fb_force = 1;
            fbdev = argv[i] + 5;
        } else if (!strcmp(argv[i], "--tty")) fb_force = -1;
        else if (!strcmp(argv[i], "--version") || !strcmp(argv[i], "-V")) {
            puts("ZeroLink " ZL_VERSION);
            return 0;
        } else if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) {
            usage(stdout);
            return 0;
        } else {
            fprintf(stderr, "unknown option %s\n", argv[i]);
            usage(stderr);
            return 2;
        }
    }
    g_demo = demo;
    if (demo) {
        const char *root = demo_setup();
        if (!root) {
            perror("demo sandbox");
            return 1;
        }
        fprintf(stderr, "Demo sandbox: %s\n", root);
    }
    paths_init();
    paths_ensure();
    if (cfg_load(&ZL.cfg, NULL) < 0) fprintf(stderr, "zerolink: settings file was unreadable; set aside as .bad\n");

    const char *cmd = i < argc ? argv[i] : NULL;
    int rc = 0;
    if (cmd && !strcmp(cmd, "version")) {
        puts("ZeroLink " ZL_VERSION);
    } else if (cmd && !strcmp(cmd, "about")) {
        char *t = about_text();
        fputs(t, stdout);
        free(t);
    } else if (cmd && !strcmp(cmd, "doctor")) {
        char *r = doctor_report(&ZL.cfg);
        fputs(r, stdout);
        free(r);
        strv p;
        sv_init(&p);
        rc = cfg_problems(&ZL.cfg, &p) ? 1 : 0;
        sv_free(&p);
    } else if (cmd && !strcmp(cmd, "install")) {
        const char *all[] = {"all"};
        int n = argc - i - 1;
        for (int k = 0; k < n; k++)
            if (strcmp(argv[i + 1 + k], "all") && component_by_key(argv[i + 1 + k]) < 0) {
                fprintf(stderr, "unknown component '%s'\n", argv[i + 1 + k]);
                return 2;
            }
        rc = n ? install_run((const char *const *)argv + i + 1, n) : install_run(all, 1);
    } else if (cmd && !strcmp(cmd, "desktop")) {
        char m[ZL_PATH + 64];
        const char *a = i + 1 < argc ? argv[i + 1] : "";
        if (*a && strcmp(a, "remove")) {
            usage(stderr);
            return 2;
        }
        rc = (*a ? desktop_entry_remove(m, sizeof m) : desktop_entry_install(m, sizeof m)) ? 1 : 0;
        cfg_set_bool(&ZL.cfg, "ui.desktop_offered", 1);
        cfg_save(&ZL.cfg);
        fprintf(rc ? stderr : stdout, "%s\n", m);
    } else if (cmd && !strcmp(cmd, "report")) {
        char *d = doctor_report(&ZL.cfg), out[ZL_PATH];
        rc = report_save(&ZL.cfg, d, out, sizeof out) ? 1 : 0;
        free(d);
        if (rc)
            fprintf(stderr, "zerolink: cannot write %s\n", out);
        else
            printf("Saved %s\nIt holds your callsign and settings (no passwords). Send it to whoever is helping.\n", out);
    } else if (cmd && !strcmp(cmd, "listen")) {
        rc = cmd_listen();
    } else if (cmd && !strcmp(cmd, "modem")) {
        rc = cmd_modem(argc - i - 1, argv + i + 1);
    } else if (cmd && !strcmp(cmd, "sync")) {
        if (!pat_binary()) {
            fputs("pat is not installed\n", stderr);
            rc = 1;
        } else {
            rc = pat_sync(&ZL.cfg) ? 1 : 0;
            write_generated_configs(&ZL.cfg);
            printf("Updated %s\n", path_pat_config());
        }
    } else if (cmd) {
        fprintf(stderr, "unknown command '%s'\n", cmd);
        usage(stderr);
        rc = 2;
    } else {
        int fb = want_framebuffer(fb_force);
        if (fb) {
            rc = fbterm_run(fbdev, "auto", run_ui, NULL);
            if (rc < 0) {
                fprintf(stderr, "zerolink: cannot open the framebuffer %s (in the video group?)\n", fbdev);
                if (!isatty(0) || fb_force > 0) return 1;
                fb = 0; /* fall back to this terminal */
                rc = 0;
            }
        }
        if (!fb) {
            if (!isatty(0) || !isatty(1)) {
                fputs("zerolink: the UI needs a terminal or a framebuffer (--fb)\n", stderr);
                return 2;
            }
            rc = run_ui(NULL);
        }
    }
    cfg_free(&ZL.cfg);
    pat_binary_reset();
    return rc;
}
