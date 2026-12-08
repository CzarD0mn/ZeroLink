#define _GNU_SOURCE
#include "demo.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "util.h"

char *make_b2f(const char *mid, const char *from, const char *to, const char *subject,
               const char *date, const char *body, size_t *len)
{
    sbuf crlf;
    sb_init(&crlf);
    for (const char *p = body; *p; p++) {
        if (*p == '\n') sb_putc(&crlf, '\r');
        sb_putc(&crlf, *p);
    }
    sb_puts(&crlf, "\r\n");
    sbuf b;
    sb_init(&b);
    sb_printf(&b,
              "Mid: %s\r\nBody: %zu\r\nContent-Transfer-Encoding: 8bit\r\n"
              "Content-Type: text/plain; charset=ISO-8859-1\r\nDate: %s\r\nFrom: %s\r\nMbo: %s\r\n"
              "Subject: %s\r\nTo: %s\r\nType: Private\r\n\r\n",
              mid, crlf.len, date, from, from, subject, to);
    sb_putn(&b, crlf.s, crlf.len);
    sb_free(&crlf);
    if (len) *len = b.len;
    return sb_steal(&b);
}

static const struct {
    const char *folder, *mid, *from, *subject, *date, *body;
} SAMPLES[] = {
    {"in", "DEMO00000001", "W1AW", "Welcome to Winlink", "2026/12/07 18:02",
     "This is a sample message shown in ZeroLink's demo mode.\n\nReal mail arrives when you "
     "connect to a gateway with ARDOP, Mercury or AX.25 packet.\n\n73!"},
    {"in", "DEMO00000002", "SERVICE", "Daily propagation report", "2026/12/08 06:00",
     "SFI 142  A 8  K 2\n40m: good day/night\n20m: good day\n80m: fair night"},
    {"in", "DEMO00000004", "KD9XYZ", "Net reminder: Thursday 19:00", "2026/12/06 12:30",
     "Reminder: the Winlink practice net is Thursday at 19:00 local.\nPlease check in via "
     "your nearest RMS gateway.\n\n- Net control"},
    {"out", "DEMO00000003", "N0CALL", "Checking in from the field", "2026/12/08 09:41",
     "Net control,\n\nN0CALL checking in via the CardputerZero.\nAll well."},
};

const char *demo_setup(void)
{
    static char root[ZL_PATH];
    char tmpl[] = "/tmp/zerolink-demo-XXXXXX";
    if (!mkdtemp(tmpl)) return NULL;
    scopy(root, sizeof root, tmpl);
    char buf[ZL_PATH];
    snprintf(buf, sizeof buf, "%s/config", root);
    setenv("XDG_CONFIG_HOME", buf, 1);
    snprintf(buf, sizeof buf, "%s/state", root);
    setenv("XDG_STATE_HOME", buf, 1);
    snprintf(buf, sizeof buf, "%s/data", root);
    setenv("XDG_DATA_HOME", buf, 1);
    for (size_t i = 0; i < sizeof SAMPLES / sizeof SAMPLES[0]; i++) {
        snprintf(buf, sizeof buf, "%s/data/pat/mailbox/N0CALL/%s", root, SAMPLES[i].folder);
        mkdirs(buf, 0755);
        snprintf(buf + strlen(buf), sizeof buf - strlen(buf), "/%s.b2f", SAMPLES[i].mid);
        size_t len;
        const char *to = strcmp(SAMPLES[i].folder, "out") ? "N0CALL" : "W1AW";
        char *msg = make_b2f(SAMPLES[i].mid, SAMPLES[i].from, to, SAMPLES[i].subject, SAMPLES[i].date,
                             SAMPLES[i].body, &len);
        write_file(buf, msg, len, 0644);
        free(msg);
    }
    snprintf(buf, sizeof buf, "%s/config/zerolink/config.json", root);
    mkdirs_for(buf, 0755);
    const char *cfg = "{\"station\": {\"callsign\": \"N0CALL\", \"locator\": \"FN31pr\"}}\n";
    write_file(buf, cfg, strlen(cfg), 0644);
    return root;
}
