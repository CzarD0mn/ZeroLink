#define _GNU_SOURCE
#include "rigctl.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include "util.h"

static int g_sock = -1;
static char g_err[160];
static char g_last[1024]; /* the whole text of the last reply */
static int g_timeout = 1500;

void rig_set_timeout(int ms) { g_timeout = ms > 0 ? ms : 1500; }

const char *rig_error(void) { return g_err; }
int rig_connected(void) { return g_sock >= 0; }

static int tcp_connect(int port)
{
    int s = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (s < 0) return -1;
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons((uint16_t)port)};
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (connect(s, (struct sockaddr *)&a, sizeof a) < 0) {
        close(s);
        return -1;
    }
    int one = 1;
    setsockopt(s, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
    return s;
}

int rig_open(int port, int wait_ms)
{
    rig_close();
    long long end = now_ms() + wait_ms;
    for (;;) {
        g_sock = tcp_connect(port);
        if (g_sock >= 0) return 0;
        if (now_ms() >= end) break;
        usleep(100000);
    }
    snprintf(g_err, sizeof g_err, "rigctld is not answering on port %d", port);
    return -1;
}

void rig_close(void)
{
    if (g_sock >= 0) close(g_sock);
    g_sock = -1;
}

/* Send one command, read the reply up to "RPRT n". */
int rig_cmd(const char *cmd, char *reply, size_t rsz)
{
    if (reply && rsz) reply[0] = 0;
    if (g_sock < 0) {
        snprintf(g_err, sizeof g_err, "not connected to rigctld");
        return -1;
    }
    char buf[128];
    int n = snprintf(buf, sizeof buf, "+%s\n", cmd); /* extended response protocol */
    if (send(g_sock, buf, (size_t)n, MSG_NOSIGNAL) != n) {
        snprintf(g_err, sizeof g_err, "rigctld write failed");
        rig_close();
        return -1;
    }
    size_t got = 0;
    char acc[1024];
    for (;;) {
        struct pollfd p = {.fd = g_sock, .events = POLLIN};
        if (poll(&p, 1, g_timeout) <= 0) {
            snprintf(g_err, sizeof g_err, "no reply from the radio to '%s'", cmd);
            rig_close(); /* a late reply would confuse the next command */
            return -1;
        }
        ssize_t r = recv(g_sock, acc + got, sizeof acc - 1 - got, 0);
        if (r <= 0) {
            snprintf(g_err, sizeof g_err, "rigctld closed the connection");
            rig_close();
            return -1;
        }
        got += (size_t)r;
        acc[got] = 0;
        char *rp = strstr(acc, "RPRT ");
        if (rp && strchr(rp, '\n')) {
            int code = atoi(rp + 5);
            snprintf(g_last, sizeof g_last, "%s", acc);
            if (reply && rsz) {
                /* value lines are "Name: value" in extended mode; the first line echoes the command */
                char *line = strchr(acc, '\n');
                while (line && line < rp) {
                    char *next = strchr(line + 1, '\n');
                    char *colon = strchr(line + 1, ':');
                    if (colon && (!next || colon < next) && colon < rp) {
                        const char *v = colon + 1;
                        while (*v == ' ') v++;
                        size_t L = (size_t)((next ? next : rp) - v);
                        if (L >= rsz) L = rsz - 1;
                        memcpy(reply, v, L);
                        reply[L] = 0;
                        break;
                    }
                    line = next;
                }
            }
            if (code) snprintf(g_err, sizeof g_err, "Hamlib error %d on '%s'", code, cmd);
            return code;
        }
        if (got >= sizeof acc - 1) {
            snprintf(g_err, sizeof g_err, "reply to '%s' too long", cmd);
            rig_close();
            return -1;
        }
    }
}

long long rig_get_freq(void)
{
    char v[64];
    if (rig_cmd("f", v, sizeof v)) return -1;
    return atoll(v);
}

int rig_set_freq(long long hz)
{
    char c[48];
    snprintf(c, sizeof c, "F %lld", hz);
    return rig_cmd(c, NULL, 0);
}

int rig_get_mode(char *mode, size_t msz, int *passband)
{
    char v[64];
    int r = rig_cmd("m", v, sizeof v); /* "Mode: PKTUSB" then "Passband: 3000" */
    if (r) return r;
    const char *pb = strstr(g_last, "Passband:");
    v[strcspn(v, " \r\n")] = 0;
    snprintf(mode, msz, "%s", v);
    if (passband) *passband = pb ? atoi(pb + 9) : 0;
    return 0;
}

int rig_set_mode(const char *mode, int passband)
{
    char c[48];
    snprintf(c, sizeof c, "M %s %d", mode, passband);
    return rig_cmd(c, NULL, 0);
}

int rig_ptt_off(void) { return rig_cmd("T 0", NULL, 0); }

int rig_ptt_get(void)
{
    char v[64] = "";
    if (rig_cmd("t", v, sizeof v) || !*v) return -1;
    return atoi(v) != 0; /* 2, 3 = keyed for mic or data */
}

int rig_probe(long long *hz)
{
    long long f = rig_get_freq();
    if (f <= 0) return -1;
    if (hz) *hz = f;
    return 0;
}

int rig_data_mode(const char *want, int passband, char *out, size_t n)
{
    int pb = passband > 0 ? passband : 3000;
    char got[24] = "";
    int rc = rig_set_mode(want, pb);
    if (rc && rig_connected()) { /* no filter of that width: the radio's default */
        pb = 0;
        rc = rig_set_mode(want, 0);
    }
    if (rc == 0 && rig_get_mode(got, sizeof got, NULL) == 0 && !strcmp(got, want)) {
        if (pb) snprintf(out, n, "%s %d Hz", want, pb);
        else snprintf(out, n, "%s", want);
        return 0;
    }
    if (!rig_connected()) {
        snprintf(out, n, "%s", g_err);
        return -1;
    }
    if (strcmp(want, "USB")) { /* no data mode on this radio: plain USB, widest passband */
        static const int pbw[] = {3000, 2900, 2800, 2700, 2400, 0};
        for (size_t i = 0; i < sizeof pbw / sizeof *pbw; ++i)
            if (rig_set_mode("USB", pbw[i]) == 0) {
                if (pbw[i]) snprintf(out, n, "USB %d Hz (radio has no %s)", pbw[i], want);
                else snprintf(out, n, "USB (radio has no %s)", want);
                return 0;
            }
    }
    snprintf(out, n, "could not set %s: %s", want, g_err);
    return -1;
}
