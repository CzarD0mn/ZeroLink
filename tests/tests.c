/* ZeroLink unit tests. Run from the tests/ directory (`make test` does).
 *
 * Everything runs in a throwaway sandbox: HOME and the XDG directories
 * point into a temporary directory, so nothing touches the real config.
 * When run under the name "rigctld" (through a symlink) this binary acts
 * as a fake rigctld that just listens on its -t port; the service test
 * uses that. */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <fcntl.h>
#include <linux/input.h>
#include <libgen.h>
#include <netinet/in.h>
#include <signal.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../src/about.h"
#include "../src/busy.h"
#include "../src/config.h"
#include "../src/demo.h"
#include "../src/fbdev.h"
#include "../src/fbterm.h"
#include "../src/font.h"
#include "../src/installer.h"
#include "../src/kbd.h"
#include "../src/desktop.h"
#include "../src/devices.h"
#include "../src/radios.h"
#include "../src/rigctl.h"
#include "../src/mailbox.h"
#include "../src/mixer.h"
#include "../src/modems.h"
#include "../src/pat.h"
#include "../src/report.h"
#include "../src/paths.h"
#include "../src/sysinfo.h"
#include "../src/util.h"

static int failures, checks;
static const char *current;

#define CHECK(cond)                                                                  \
    do {                                                                             \
        checks++;                                                                    \
        if (!(cond)) {                                                               \
            failures++;                                                              \
            fprintf(stderr, "FAIL %s:%d [%s]: %s\n", __FILE__, __LINE__, current, #cond); \
        }                                                                            \
    } while (0)
#define CHECK_STR(a, b)                                                              \
    do {                                                                             \
        const char *a_ = (a), *b_ = (b);                                             \
        checks++;                                                                    \
        if (!a_ || !b_ || strcmp(a_, b_)) {                                          \
            failures++;                                                              \
            fprintf(stderr, "FAIL %s:%d [%s]: %s == \"%s\", got \"%s\"\n", __FILE__,  \
                    __LINE__, current, #a, b_ ? b_ : "(null)", a_ ? a_ : "(null)");  \
        }                                                                            \
    } while (0)
#define CONTAINS(hay, needle)                                                        \
    do {                                                                             \
        const char *hay_ = (hay);                                                    \
        CHECK(hay_ && strstr(hay_, (needle)));                                       \
    } while (0)

static char sandbox[ZL_PATH];
static int process_alive(int pid);

static int sv_index(const strv *a, const char *s)
{
    for (int i = 0; i < a->n; i++)
        if (!strcmp(a->v[i], s)) return i;
    return -1;
}

static int sv_has(const strv *a, const char *s) { return sv_index(a, s) >= 0; }

static const char *sv_after(const strv *a, const char *flag)
{
    int i = sv_index(a, flag);
    return i >= 0 && i + 1 < a->n ? a->v[i + 1] : NULL;
}

/* A fresh default config with a callsign and PTT method. */
static void test_cfg(config_t *c, const char *ptt)
{
    cfg_init_defaults(c);
    cfg_set_str(c, "station.callsign", "K1ABC");
    cfg_set_str(c, "ptt.method", ptt);
    cfg_set_str(c, "audio.capture", "plughw:1,0");
    cfg_set_str(c, "audio.playback", "plughw:1,0");
}

static int free_port(void)
{
    int s = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    socklen_t len = sizeof a;
    bind(s, (struct sockaddr *)&a, sizeof a);
    getsockname(s, (struct sockaddr *)&a, &len);
    close(s);
    return ntohs(a.sin_port);
}

/* ---- util ---------------------------------------------------------- */

static void test_util(void)
{
    current = "util";
    strv a;
    sv_init(&a);
    shell_split("-H \"DRIVELEVEL 90\" 'a b' c\\ d e", &a);
    CHECK(a.n == 5);
    if (a.n == 5) {
        CHECK_STR(a.v[1], "DRIVELEVEL 90");
        CHECK_STR(a.v[2], "a b");
        CHECK_STR(a.v[3], "c d");
    }
    sv_clear(&a);
    split_addresses("W1AW, a@b.org;K1ABC  ", &a);
    CHECK(a.n == 3);
    if (a.n == 3) {
        CHECK_STR(a.v[0], "W1AW");
        CHECK_STR(a.v[1], "a@b.org");
        CHECK_STR(a.v[2], "K1ABC");
    }
    sv_free(&a);

    char buf[8];
    scopy(buf, sizeof buf, "truncated text");
    CHECK_STR(buf, "truncat");
    long v;
    CHECK(str_to_int(" 42 ", &v) == 0 && v == 42);
    CHECK(str_to_int("4x", &v) != 0);

    char *out = NULL;
    char *argv[] = {"cat", NULL};
    CHECK(run_capture(argv, "hello\n", &out, 5000) == 0);
    CHECK_STR(out, "hello\n");
    free(out);
}

/* ---- config -------------------------------------------------------- */

static void test_config(void)
{
    current = "config";
    char path[ZL_PATH];
    path_join(path, sizeof path, sandbox, "cfgtest/config.json");

    config_t c;
    cfg_load(&c, path);
    CHECK(cfg_int(&c, "ardop.port", 0) == 8515);
    CHECK_STR(cfg_callsign(&c), "");
    cfg_set_str(&c, "station.callsign", "k1abc");
    CHECK(cfg_save(&c) == 0);
    cfg_free(&c);

    config_t again;
    cfg_load(&again, path);
    CHECK_STR(cfg_callsign(&again), "K1ABC");
    CHECK(cfg_int(&again, "mercury.port", 0) == 8300);
    cfg_free(&again);

    /* An old file without newer keys gains the defaults. */
    write_file(path, "{\"station\": {\"callsign\": \"W1AW\"}}", 33, 0644);
    cfg_load(&c, path);
    CHECK_STR(cfg_callsign(&c), "W1AW");
    CHECK_STR(cfg_str(&c, "station.locator", "x"), "");
    CHECK(cfg_int(&c, "ax25.agw_port", 0) == 8000);
    CHECK_STR(cfg_str(&c, "ui.layout", ""), "auto");
    cfg_free(&c);

    /* A corrupt file is set aside, not lost. */
    write_file(path, "{not json", 9, 0644);
    CHECK(cfg_load(&c, path) < 0);
    CHECK_STR(cfg_callsign(&c), "");
    char bad[ZL_PATH];
    snprintf(bad, sizeof bad, "%s.bad", path);
    CHECK(is_file(bad));
    cfg_free(&c);

    /* Problems. */
    strv p;
    sv_init(&p);
    cfg_init_defaults(&c);
    cfg_problems(&c, &p);
    CHECK(sv_has(&p, "Callsign not set"));
    sv_clear(&p);
    cfg_set_str(&c, "station.callsign", "W1AW");
    CHECK(cfg_problems(&c, &p) == 0);
    cfg_set_str(&c, "ptt.method", "rigctld");
    CHECK(cfg_problems(&c, &p) == 1 && strstr(p.v[0], "rigctld"));
    sv_free(&p);
    cfg_free(&c);

    /* Validation. */
    const char *good_calls[] = {"W1AW", "K1ABC", "N0CALL-10", "VE3ABC", "2E0XYZ", "DB0DFR"};
    for (size_t i = 0; i < sizeof good_calls / sizeof *good_calls; i++) CHECK(valid_callsign(good_calls[i]));
    const char *bad_calls[] = {"", "HELLO", "W1AW-16", "W1 AW"};
    for (size_t i = 0; i < sizeof bad_calls / sizeof *bad_calls; i++) CHECK(!valid_callsign(bad_calls[i]));
    const char *good_locs[] = {"", "FN31", "fn31pr", "EM12ab34"};
    for (size_t i = 0; i < sizeof good_locs / sizeof *good_locs; i++) CHECK(valid_locator(good_locs[i]));
    CHECK(!valid_locator("ZZ99"));

    /* Deep merge. */
    cJSON *dst = cJSON_Parse("{\"a\": {\"b\": 1, \"c\": 2}, \"d\": 3}");
    cJSON *src = cJSON_Parse("{\"a\": {\"b\": 9}}");
    json_merge(dst, src);
    CHECK(cJSON_GetObjectItem(cJSON_GetObjectItem(dst, "a"), "b")->valueint == 9);
    CHECK(cJSON_GetObjectItem(cJSON_GetObjectItem(dst, "a"), "c")->valueint == 2);
    CHECK(cJSON_GetObjectItem(dst, "d")->valueint == 3);
    cJSON_Delete(dst);
    cJSON_Delete(src);
}

/* ---- mailbox ------------------------------------------------------- */

static void test_b2f(void)
{
    current = "b2f";
    message_t m;
    CHECK(msg_read("fixtures/pat-compose.b2f", &m) == 0);
    CHECK_STR(msg_subject(&m), "Test subj");
    CHECK_STR(msg_sender(&m), "N0CALL");
    CHECK_STR(msg_mid(&m), "VYB2SD3RWTLP");
    CHECK_STR(strip_smtp(msg_header(&m, "To")), "someone@example.com");
    CHECK_STR(msg_header(&m, "Cc"), "N0TEST");
    CHECK_STR(m.body, "Hello from ZeroLink\nline 2\n");
    CHECK(m.date != 0);
    char *r = msg_render(&m);
    CONTAINS(r, "Subj: Test subj");
    free(r);
    msg_free(&m);

    /* Attachments, including binary data. */
    const char body[] = "See attached\r\n";
    const unsigned char att[] = {0, 1, 'b', 'i', 'n', 0xff};
    sbuf b;
    sb_init(&b);
    sb_printf(&b, "Mid: ABC123\r\nBody: %zu\r\nFile: %zu photo.jpg\r\nFrom: W1AW\r\nSubject: pic\r\nTo: N0CALL\r\n\r\n",
              sizeof body - 1, sizeof att);
    sb_puts(&b, body);
    sb_puts(&b, "\r\n");
    sb_putn(&b, (const char *)att, sizeof att);
    CHECK(b2f_parse((unsigned char *)b.s, b.len, &m) == 0);
    CHECK_STR(m.body, "See attached\n");
    CHECK(m.natt == 1);
    if (m.natt == 1) {
        CHECK_STR(m.att[0].name, "photo.jpg");
        CHECK(m.att[0].len == sizeof att && !memcmp(m.att[0].data, att, sizeof att));
        char dir[ZL_PATH], file[ZL_PATH];
        path_join(dir, sizeof dir, sandbox, "saved");
        CHECK(msg_save_attachments(&m, dir) == 1);
        path_join(file, sizeof file, dir, "photo.jpg");
        size_t len = 0;
        char *data = read_file(file, &len);
        CHECK(data && len == sizeof att && !memcmp(data, att, sizeof att));
        free(data);
    }
    msg_free(&m);

    /* A truncated attachment must not over-read. */
    CHECK(b2f_parse((unsigned char *)b.s, b.len - 3, &m) == 0);
    CHECK(m.natt == 1 && m.att[0].len == sizeof att - 3);
    msg_free(&m);
    sb_free(&b);

    /* UTF-8 body, and the Latin-1 fallback. */
    const char *utf = "Mid: X\r\nBody: 7\r\nContent-Type: text/plain; charset=UTF-8\r\n\r\nGr\xc3\xbc\xc3\x9f" "e";
    CHECK(b2f_parse((const unsigned char *)utf, strlen(utf), &m) == 0);
    CHECK_STR(m.body, "Gr\xc3\xbc\xc3\x9f" "e");
    msg_free(&m);
    char *u = to_utf8("Gr\xfc\xdf" "e", 5);
    CHECK_STR(u, "Gr\xc3\xbc\xc3\x9f" "e");
    free(u);

    /* Round trip through the demo writer, and reply quoting. */
    size_t len;
    char *raw = make_b2f("MID1", "W1AW", "N0CALL", "Hi", "2026/12/08 10:00", "a\nb", &len);
    CHECK(b2f_parse((unsigned char *)raw, len, &m) == 0);
    CHECK_STR(msg_sender(&m), "W1AW");
    CHECK_STR(msg_subject(&m), "Hi");
    CHECK_STR(m.body, "a\nb\n");
    char date[32];
    msg_date_short(&m, date, sizeof date);
    CHECK_STR(date, "12/08 10:00");
    char *q = msg_quote(&m);
    CONTAINS(q, "> a\n> b");
    free(q);
    msg_free(&m);
    free(raw);
}

static void put_msg(const char *call, const char *folder, const char *mid, const char *date)
{
    char dir[ZL_PATH], file[ZL_PATH], name[64];
    size_t len;
    mbox_dir(call, folder, dir, sizeof dir);
    mkdirs(dir, 0755);
    snprintf(name, sizeof name, "%s.b2f", mid);
    path_join(file, sizeof file, dir, name);
    char *raw = make_b2f(mid, "W1AW", call, "s", date, "x", &len);
    write_file(file, raw, len, 0644);
    free(raw);
}

static void test_folders(void)
{
    current = "folders";
    put_msg("N0CALL", "in", "M0", "2026/12/01 10:00");
    put_msg("N0CALL", "in", "M1", "2026/12/02 10:00");
    CHECK(mbox_count("N0CALL", "in") == 2);
    msglist_t l;
    CHECK(mbox_list("N0CALL", "in", &l) == 2);
    if (l.n == 2) {
        CHECK_STR(msg_mid(&l.v[0]), "M1"); /* newest first */
        CHECK_STR(msg_mid(&l.v[1]), "M0");
        CHECK(mbox_move(&l.v[0], "N0CALL", "archive") == 0);
        CHECK(mbox_count("N0CALL", "in") == 1 && mbox_count("N0CALL", "archive") == 1);
        CHECK(mbox_delete(&l.v[1]) == 0);
        CHECK(mbox_count("N0CALL", "in") == 0);
    }
    msglist_free(&l);
    CHECK(mbox_list("N0CALL", "sent", &l) == 0);
    msglist_free(&l);
}

/* ---- pat ----------------------------------------------------------- */

static cJSON *obj(cJSON *o, const char *k) { return cJSON_GetObjectItem(o, k); }
static const char *ostr(cJSON *o, const char *k)
{
    cJSON *v = obj(o, k);
    return cJSON_IsString(v) ? v->valuestring : NULL;
}

static void test_pat_settings(void)
{
    current = "pat settings";
    char *text = read_file("fixtures/pat-1.1.0-default-config.json", NULL);
    CHECK(text != NULL);
    if (!text) return;
    cJSON *def = cJSON_Parse(text);
    free(text);
    cJSON *pat = cJSON_Duplicate(def, 1);

    config_t c;
    test_cfg(&c, "vox");
    cfg_set_str(&c, "station.locator", "en52");
    pat_apply_settings(pat, &c);
    CHECK_STR(ostr(pat, "mycall"), "K1ABC");
    CHECK_STR(ostr(pat, "locator"), "EN52");
    CHECK_STR(ostr(obj(pat, "ardop"), "addr"), "localhost:8515");
    CHECK(obj(obj(obj(pat, "ardop"), "arq_bandwidth"), "Max")->valueint == 500);
    CHECK_STR(ostr(obj(pat, "varahf"), "addr"), "localhost:8300");
    CHECK_STR(ostr(obj(pat, "ax25"), "engine"), "agwpe");
    CHECK_STR(ostr(obj(pat, "agwpe"), "addr"), "localhost:8000");
    CHECK(!obj(obj(pat, "hamlib_rigs"), PAT_RIG_NAME));
    CHECK(cJSON_IsFalse(obj(obj(pat, "ardop"), "ptt_ctrl")));
    CHECK(obj(obj(pat, "ardop"), "connect_requests")->valueint == 10);
    cfg_set_int(&c, "connect.tries", 4);
    pat_apply_settings(pat, &c);
    CHECK(obj(obj(pat, "ardop"), "connect_requests")->valueint == 4);
    /* Keys ZeroLink does not manage are kept. */
    CHECK(cJSON_Compare(obj(pat, "connect_aliases"), obj(def, "connect_aliases"), 1));

    /* Rig control on, PTT through rigctld: Pat keys the rig for ARDOP. */
    cfg_set_bool(&c, "rig.enabled", 1);
    cfg_set_str(&c, "ptt.method", "rigctld");
    pat_apply_settings(pat, &c);
    cJSON *rig = obj(obj(pat, "hamlib_rigs"), PAT_RIG_NAME);
    CHECK(rig && !strcmp(ostr(rig, "address"), "localhost:4532") && !strcmp(ostr(rig, "network"), "tcp"));
    CHECK(cJSON_IsTrue(obj(obj(pat, "ardop"), "ptt_ctrl")));
    CHECK_STR(ostr(obj(pat, "ardop"), "rig"), PAT_RIG_NAME);
    CHECK(cJSON_IsFalse(obj(obj(pat, "varahf"), "ptt_ctrl"))); /* Mercury keys PTT itself */
    cfg_set_bool(&c, "rig.enabled", 0);
    pat_apply_settings(pat, &c);
    CHECK(!obj(obj(pat, "hamlib_rigs"), PAT_RIG_NAME));

    /* Saving keeps the password private. */
    CHECK(pat_config_save(pat) == 0);
    CHECK(pat_set_password("s3cret") == 0);
    char *pw = pat_get_password();
    CHECK_STR(pw, "s3cret");
    free(pw);
    struct stat st;
    CHECK(stat(path_pat_config(), &st) == 0 && (st.st_mode & 0777) == 0600);

    cJSON_Delete(pat);
    cJSON_Delete(def);
    cfg_free(&c);
}

static void test_mixer(void)
{
    current = "mixer";
    char *text = read_file("fixtures/amixer-cm108.txt", NULL);
    CHECK(text != NULL);
    if (!text) return;
    mixctl_t *c;
    int n = mixer_parse(text, &c);
    free(text);
    CHECK(n == 3);
    if (n == 3) {
        CHECK_STR(c[0].name, "Speaker");
        CHECK(c[0].pvol && !c[0].cvol && c[0].ppct == 100);
        CHECK_STR(c[1].name, "Mic");
        CHECK(c[1].pvol && c[1].cvol && c[1].ppct == 0 && c[1].cpct == 100);
        CHECK(c[2].agc && c[2].agc_on && !c[2].pvol);
        CHECK(mixer_pick(c, n, 1) == 1); /* input: Mic's capture side */
        CHECK(mixer_pick(c, n, 0) == 0); /* output: Speaker, never Mic's loopback */
    }
    free(c);

    /* A codec with a common (both-way) volume and a plain capture control. */
    n = mixer_parse("Simple mixer control 'PCM',1\n  Capabilities: volume volume-joined\n"
                    "  Limits: 0 - 31\n  Mono: 20 [65%] [-5.50dB]\n"
                    "Simple mixer control 'Capture',0\n  Capabilities: cvolume cswitch\n"
                    "  Capture channels: Mono\n  Limits: Capture 0 - 63\n  Mono: Capture 10 [16%] [on]\n", &c);
    CHECK(n == 2);
    if (n == 2) {
        CHECK(c[0].index == 1 && c[0].ppct == 65);
        CHECK(c[1].cvol && !c[1].pvol && c[1].cpct == 16);
        CHECK(mixer_pick(c, n, 1) == 1);
        CHECK(mixer_pick(c, n, 0) == -1); /* PCM is both ways here: could be a loopback, leave it */
    }
    free(c);
    CHECK(mixer_parse("", &c) == 0);
    free(c);

    char card[32];
    mixer_card("plughw:CARD=Device,DEV=0", card, sizeof card);
    CHECK_STR(card, "Device");
    mixer_card("plughw:1,0", card, sizeof card);
    CHECK_STR(card, "1");
    mixer_card("hw:QMX", card, sizeof card);
    CHECK_STR(card, "QMX");
    mixer_card("default", card, sizeof card);
    CHECK_STR(card, "");

    config_t cfg;
    test_cfg(&cfg, "vox");
    CHECK(cfg_level(&cfg, 1) == LEVEL_UNSET && cfg_level(&cfg, 0) == LEVEL_UNSET);
    cfg_set_int(&cfg, "audio.in_level", 140);
    CHECK(cfg_level(&cfg, 1) == 100);
    cfg_free(&cfg);

    CHECK(peak_dbfs(32767) == 0);
    CHECK(peak_dbfs(16384) == -6);
    CHECK(peak_dbfs(3277) == -20);
    CHECK(peak_dbfs(0) == -99);
    meter_t m;
    memset(&m, 0, sizeof m);
    short s[] = {100, -32768, 2000, 32767, -5};
    meter_feed(&m, s, 5);
    CHECK(m.peak == 32768 && m.clips == 2);
}

static void test_profiles(void)
{
    current = "profiles";
    config_t c;
    test_cfg(&c, "vox");
    char path[ZL_PATH];
    snprintf(path, sizeof path, "%s/profiles.json", sandbox);
    scopy(c.path, sizeof c.path, path);
    strv n;
    sv_init(&n);
    CHECK(profile_names(&c, &n) == 0);
    CHECK_STR(profile_active(&c), "");

    /* A QMX on VOX, saved; then a Digirig with CM108 PTT. */
    cfg_set_str(&c, "audio.capture", "plughw:CARD=QMX,DEV=0");
    cfg_set_int(&c, "audio.in_level", 40);
    cfg_set_int(&c, "connect.tries", 5);
    CHECK(profile_save_as(&c, "QMX") == 0);
    CHECK_STR(profile_active(&c), "QMX");
    CHECK(profile_save_as(&c, "") < 0);

    cfg_set_str(&c, "audio.capture", "plughw:CARD=Device,DEV=0");
    cfg_set_int(&c, "audio.in_level", 25);
    cfg_set_str(&c, "ptt.method", "cm108");
    cfg_set_int(&c, "ardop.bandwidth", 2000);
    cfg_set_str(&c, "station.callsign", "K1ABC");
    CHECK(profile_save_as(&c, "Digirig") == 0);

    CHECK(profile_use(&c, "QMX") == 0);
    CHECK_STR(cfg_str(&c, "audio.capture", ""), "plughw:CARD=QMX,DEV=0");
    CHECK(cfg_int(&c, "audio.in_level", 0) == 40);
    CHECK_STR(cfg_str(&c, "ptt.method", ""), "vox");
    CHECK(cfg_int(&c, "ardop.bandwidth", 0) == 500);
    CHECK(cfg_int(&c, "connect.tries", 0) == 5);
    CHECK_STR(cfg_callsign(&c), "K1ABC"); /* the station's, not the radio's */
    CHECK(profile_use(&c, "nope") < 0);

    /* Saving updates the active profile. */
    cfg_set_int(&c, "audio.in_level", 35);
    CHECK(cfg_save(&c) == 0);
    CHECK(profile_use(&c, "Digirig") == 0);
    CHECK(cfg_int(&c, "audio.in_level", 0) == 25);
    CHECK_STR(cfg_str(&c, "ptt.method", ""), "cm108");
    CHECK(profile_use(&c, "QMX") == 0);
    CHECK(cfg_int(&c, "audio.in_level", 0) == 35);

    /* An older profile without a key leaves the current value. */
    cJSON_DeleteItemFromObject(cJSON_GetObjectItem(cfg_node(&c, "profiles"), "Digirig"), "connect");
    CHECK(profile_use(&c, "Digirig") == 0);
    CHECK(cfg_int(&c, "connect.tries", 0) == 5);

    CHECK(profile_rename(&c, "Digirig", "QMX") < 0); /* taken */
    CHECK(profile_rename(&c, "Digirig", "IC-705") == 0);
    CHECK_STR(profile_active(&c), "IC-705");
    CHECK(profile_exists(&c, "IC-705") && !profile_exists(&c, "Digirig"));
    CHECK(profile_names(&c, &n) == 2);
    sv_free(&n);
    CHECK(profile_delete(&c, "IC-705") == 0);
    CHECK_STR(profile_active(&c), "");
    CHECK(profile_delete(&c, "IC-705") < 0);

    /* It survives a reload. */
    CHECK(cfg_save(&c) == 0);
    config_t again;
    CHECK(cfg_load(&again, path) == 0);
    CHECK(profile_exists(&again, "QMX") && !profile_exists(&again, "IC-705"));
    cfg_free(&again);
    cfg_free(&c);
}

static void test_desktop(void)
{
    current = "desktop entry";
    char *t = desktop_entry_text("/usr/bin/zerolink", "/usr/share/zerolink/zerolink.png");
    CONTAINS(t, "[Desktop Entry]\nType=Application\n");
    CONTAINS(t, "\nExec=/usr/bin/zerolink\n");
    CONTAINS(t, "\nTerminal=true\n");
    CONTAINS(t, "\nIcon=/usr/share/zerolink/zerolink.png\n");
    free(t);
    t = desktop_entry_text("/home/k1abc/my apps/zerolink", "mail-send-receive");
    CONTAINS(t, "\nExec=\"/home/k1abc/my apps/zerolink\"\n");
    free(t);

    char p[ZL_PATH], want[ZL_PATH];
    desktop_entry_path(p, sizeof p);
    snprintf(want, sizeof want, "%s/applications/zerolink.desktop", getenv("XDG_DATA_HOME"));
    CHECK_STR(p, want);
    char m[ZL_PATH + 64];
    CHECK(desktop_entry_install(m, sizeof m) == 0);
    char *f = read_file(p, NULL);
    CHECK(f != NULL);
    if (f) CONTAINS(f, "Exec=");
    free(f);
    CHECK(desktop_entry_present());
    CHECK(desktop_entry_remove(m, sizeof m) == 0 && !is_file(p));
}

/* A modem's readiness is read from /proc/net/tcp: connecting to check
 * would take ardopcf's one host session away from Pat. */
static void test_port_listening(void)
{
    current = "port listening";
    const char *t =
        "  sl  local_address rem_address   st tx_queue rx_queue tr tm->when retrnsmt   uid  timeout inode\n"
        "   0: 0100007F:2143 00000000:0000 0A 00000000:00000000 00:00000000 00000000  1000        0 1\n"
        "   1: 0100007F:2144 0100007F:B1A2 01 00000000:00000000 00:00000000 00000000  1000        0 2\n";
    CHECK(net_tcp_listening(t, 8515));  /* 0x2143 listening */
    CHECK(!net_tcp_listening(t, 8516)); /* 0x2144 only an established connection */
    CHECK(!net_tcp_listening(t, 8300));
    CHECK(net_tcp_listening("   0: 00000000000000000000000001000000:20AC 00000000000000000000000000000000:0000 0A x\n", 8364));
    CHECK(!net_tcp_listening("", 8515));

    int port = free_port();
    int s = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0);
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons((unsigned short)port),
                            .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    CHECK(bind(s, (struct sockaddr *)&a, sizeof a) == 0 && listen(s, 4) == 0);
    CHECK(port_listening(port));
    CHECK(accept(s, NULL, NULL) < 0); /* the check made no connection */
    close(s);
    CHECK(!port_listening(port));
}

static void test_connect_tries(void)
{
    current = "connect tries";
    config_t c;
    test_cfg(&c, "vox");
    CHECK(connect_tries(&c) == 10);
    CHECK(connect_time_limit(&c, TR_MERCURY) == 10 * MERCURY_TRY_SECONDS);
    CHECK(connect_time_limit(&c, TR_ARDOP) == 0); /* Pat counts ARDOP's tries */
    CHECK(connect_time_limit(&c, TR_AX25) == 0);  /* Dire Wolf's RETRY */
    CHECK(connect_time_limit(&c, TR_TELNET) == 0);
    cfg_set_int(&c, "connect.tries", 0);
    CHECK(connect_tries(&c) == 1);
    cfg_set_int(&c, "connect.tries", 500);
    CHECK(connect_tries(&c) == CONNECT_TRIES_MAX);
    cfg_free(&c);

    CHECK(pat_line_connected("2026/12/09 01:02:03 Connected to K1ABC-10 (VARA HF)"));
    CHECK(pat_line_connected("Connected to K1ABC-10 (ardop)"));
    CHECK(!pat_line_connected("2026/12/09 01:02:03 Disconnected from K1ABC-10"));
    CHECK(!pat_line_connected("Connecting to K1ABC-10 (varahf)..."));
    CHECK(!pat_line_connected("Unable to establish connection to remote: dial timeout"));
}

/* ---- busy check ---------------------------------------------------- */

static unsigned long long g_rnd = 12345;
static double rnd(void) /* 0..1, the same on every machine */
{
    g_rnd = g_rnd * 6364136223846793005ULL + 1442695040888963407ULL;
    return (double)(g_rnd >> 40) / (double)(1 << 24);
}
static double gauss(void)
{
    double s = 0;
    for (int i = 0; i < 12; i++) s += rnd();
    return s - 6;
}

typedef enum { S_NOISE, S_CARRIER, S_CW, S_FSK, S_PSK, S_OFDM, S_VOICE } sound_t;

/* Feed `sec` seconds of a signal in noise. Returns the seconds it read as data. */
static double hear(busy_t *b, sound_t what, double sec)
{
    static double ph, ph2[64], f;
    long n = (long)(sec * BUSY_RATE);
    double data = 0, pitch = 120, amp = 0, want = 0;
    int sign = 1;
    for (long i = 0; i < n; i++) {
        double t = (double)i / BUSY_RATE, v = 0;
        switch (what) {
        case S_CARRIER: v = sin(2 * M_PI * 1100 * t) * 3000; break;
        case S_CW: v = (i / 800) % 2 ? 0 : sin(2 * M_PI * 700 * t) * 3000; break;
        case S_FSK: /* 4 tones, 100 baud, 500 Hz wide */
            if (i % 120 == 0) f = 1350 + 100 * (int)(rnd() * 4);
            v = sin(ph += 2 * M_PI * f / BUSY_RATE) * 3000;
            break;
        case S_PSK: /* 31 baud reversals with a shaped envelope */
            if (i % 384 == 0 && rnd() < 0.5) sign = -sign;
            v = sign * sin(M_PI * (double)(i % 384) / 384) * sin(2 * M_PI * 1500 * t) * 3000;
            break;
        case S_OFDM: /* 12 carriers, 42 baud */
            for (int k = 0; k < 12; k++) {
                if (i % 288 == 0) ph2[k] = (int)(rnd() * 4) * M_PI / 2;
                v += sin(2 * M_PI * (1250 + 41.7 * k) * t + ph2[k]) * 1000;
            }
            break;
        case S_VOICE: /* harmonics of a gliding pitch, a new syllable every 0.2 s */
            if (i % 2400 == 0) {
                want = rnd() < 0.25 ? 0 : 400 + 2500 * rnd();
                f = 90 + 130 * rnd();
            }
            amp += (want - amp) * 0.002;
            pitch += (f - pitch) * 0.0004;
            ph += 2 * M_PI * pitch / BUSY_RATE;
            for (int k = 2; k < 20; k++) v += sin(k * ph) * amp / (1 + 0.2 * k);
            break;
        default: break;
        }
        short s = (short)(v + gauss() * 300);
        busy_feed(b, &s, 1);
        if (b->now == HEAR_DATA) data += 1.0 / BUSY_RATE;
    }
    return data;
}

static void test_busy(void)
{
    current = "busy check";
    static busy_t b;
    char d[96];
    static const sound_t data[] = {S_CW, S_FSK, S_PSK, S_OFDM};
    for (size_t i = 0; i < sizeof data / sizeof *data; i++) {
        busy_init(&b);
        CHECK(hear(&b, S_NOISE, 3) == 0);
        CHECK(hear(&b, data[i], 4) > 2.5);
        CHECK(b.now == HEAR_DATA && busy_clear_seconds(&b) < 1);
        busy_describe(&b, d, sizeof d);
        CHECK(starts_with(d, "data signal near "));
        /* Clear once it has been gone long enough, not before. */
        hear(&b, S_NOISE, 3);
        CHECK(busy_clear_seconds(&b) < BUSY_CLEAR_MIN);
        hear(&b, S_NOISE, 7);
        CHECK(b.now == HEAR_QUIET && busy_clear_seconds(&b) >= BUSY_CLEAR_MIN);
    }
    /* Noise, a steady carrier and voice never hold a call. */
    busy_init(&b);
    CHECK(hear(&b, S_NOISE, 20) == 0);
    busy_init(&b);
    hear(&b, S_NOISE, 2);
    hear(&b, S_CARRIER, 2); /* its start can look like a keyed tone */
    CHECK(hear(&b, S_CARRIER, 15) == 0 && b.now == HEAR_CARRIER);
    busy_init(&b);
    hear(&b, S_NOISE, 2);
    CHECK(hear(&b, S_VOICE, 30) < 1.5);
    CHECK(b.voice_frame > 0);
    busy_init(&b); /* a closed squelch: pure silence */
    short z[1200] = {0};
    for (int i = 0; i < 80; i++) busy_feed(&b, z, 1200);
    CHECK(b.now == HEAR_QUIET && busy_clear_seconds(&b) > 7.5);

    config_t c;
    test_cfg(&c, "vox");
    CHECK(busy_wait_on(&c) && busy_clear_needed(&c) == 8);
    cfg_set_bool(&c, "busy.wait", 0);
    cfg_set_int(&c, "busy.clear_seconds", 1);
    CHECK(!busy_wait_on(&c) && busy_clear_needed(&c) == BUSY_CLEAR_MIN);
    cfg_set_int(&c, "busy.clear_seconds", 900);
    CHECK(busy_clear_needed(&c) == BUSY_CLEAR_MAX);
    cfg_free(&c);
}

static void test_connect_urls(void)
{
    current = "connect urls";
    config_t c;
    test_cfg(&c, "vox");
    char url[256], f[32];
    pat_connect_url(TR_ARDOP, "w1aw-10", &c, "", url, sizeof url);
    CHECK_STR(url, "ardop:///W1AW-10?bw=500MAX");
    pat_connect_url(TR_MERCURY, "DB0DFR", &c, "7050.3", url, sizeof url);
    CHECK_STR(url, "varahf:///DB0DFR?bw=2300"); /* no rig control: no freq */
    pat_connect_url(TR_AX25, "K1ABC-10", &c, "", url, sizeof url);
    CHECK_STR(url, "ax25+agwpe:///K1ABC-10");
    pat_connect_url(TR_TELNET, "", &c, "", url, sizeof url);
    CHECK_STR(url, "telnet");
    cfg_set_bool(&c, "rig.enabled", 1);
    pat_connect_url(TR_MERCURY, "DB0DFR", &c, "7050.3", url, sizeof url);
    CHECK_STR(url, "varahf:///DB0DFR?bw=2300&freq=7050.3");
    CHECK(url_freq(url, f, sizeof f) && !strcmp(f, "7050.3"));

    strv a;
    sv_init(&a);
    pat_connect_argv("telnet", 1, 0, &a);
    CHECK(a.n >= 3 && sv_has(&a, "--send-only") && !strcmp(a.v[a.n - 2], "connect") &&
          !strcmp(a.v[a.n - 1], "telnet"));
    CHECK(!sv_has(&a, "--ignore-busy"));
    sv_free(&a);
    sv_init(&a);
    pat_connect_argv("ardop:///K1ABC-10", 0, 1, &a);
    CHECK(sv_has(&a, "--ignore-busy") && !strcmp(a.v[a.n - 2], "connect")); /* a global option: before the command */
    sv_free(&a);

    CHECK(pat_account_prompt("blah\nAnswer [c(ontinue), a(bort)]: "));
    CHECK(!pat_account_prompt("Connecting to W1AW-10..."));
    cfg_free(&c);
}

static void test_rmslist(void)
{
    current = "rmslist";
    char *text = read_file("fixtures/rmslist.txt", NULL);
    CHECK(text != NULL);
    if (!text) return;
    gateway_t *g = NULL;
    int n = parse_rmslist(text, &g);
    CHECK(n == 4);
    if (n == 4) {
        CHECK_STR(g[0].call, "DB0DFR");
        CHECK_STR(g[1].call, "DM6TS-10");
        CHECK_STR(g[2].call, "8P6BWS");
        CHECK_STR(g[3].call, "4F1PUZ-10");
        CHECK_STR(g[0].dial, "7050.3");
        CHECK_STR(g[0].mode, "Mercury");
        CHECK_STR(g[1].mode, "Mercury 500");
        CHECK_STR(g[3].dial, "145220.0");
        char f[32], label[64];
        CHECK(url_freq(g[2].url, f, sizeof f) && !strcmp(f, "7090.5"));
        gateway_label(&g[0], label, sizeof label);
        CHECK(starts_with(label, "DB0DFR"));
    }
    free(g);
    free(text);
}

/* ---- modems -------------------------------------------------------- */

static void test_argv(void)
{
    current = "modem argv";
    config_t c;
    strv a;
    sv_init(&a);

    test_cfg(&c, "vox");
    build_argv(SVC_ARDOP, &c, "ardopcf", &a);
    CHECK(a.n >= 3 && !strcmp(a.v[a.n - 3], "8515") && !strcmp(a.v[a.n - 2], "plughw:1,0") &&
          !strcmp(a.v[a.n - 1], "plughw:1,0"));
    CHECK(!sv_has(&a, "-p"));
    sv_clear(&a);
    cfg_set_str(&c, "ptt.method", "rts");
    build_argv(SVC_ARDOP, &c, "ardopcf", &a);
    CHECK(sv_has(&a, "-p"));
    sv_clear(&a);
    cfg_set_str(&c, "ptt.method", "gpio");
    cfg_set_int(&c, "ptt.gpio_pin", 27);
    build_argv(SVC_ARDOP, &c, "ardopcf", &a);
    CHECK_STR(sv_after(&a, "-g"), "27");
    sv_clear(&a);
    cfg_set_str(&c, "ptt.method", "vox");
    cfg_set_str(&c, "ardop.extra_args", "-H \"DRIVELEVEL 90\"");
    build_argv(SVC_ARDOP, &c, "ardopcf", &a);
    CHECK(sv_has(&a, "DRIVELEVEL 90"));
    CHECK(sv_index(&a, "-H") >= 0 && sv_index(&a, "-H") < sv_index(&a, "8515")); /* options first */
    sv_clear(&a);
    cfg_free(&c);

    test_cfg(&c, "vox");
    build_argv(SVC_MERCURY, &c, "mercury", &a);
    CHECK(a.n >= 2 && !strcmp(a.v[0], "mercury") && !strcmp(a.v[1], "-C"));
    CHECK_STR(sv_after(&a, "-x"), "alsa");
    CHECK_STR(sv_after(&a, "-p"), "8300");
    CHECK_STR(sv_after(&a, "-b"), "8100");
    CHECK_STR(sv_after(&a, "-i"), "plughw:1,0");
    sv_clear(&a);

    build_argv(SVC_RIG, &c, "rigctld", &a);
    char *j = sv_join(&a, " ");
    CHECK_STR(j, "rigctld -m 1 -t 4532 -T 127.0.0.1"); /* dummy rig: no port */
    free(j);
    sv_clear(&a);
    cfg_set_int(&c, "rig.model", 3073);
    cfg_set_int(&c, "rig.baud", 19200);
    build_argv(SVC_RIG, &c, "rigctld", &a);
    CHECK_STR(sv_after(&a, "-r"), "/dev/ttyUSB0");
    CHECK_STR(sv_after(&a, "-s"), "19200");
    sv_free(&a);
    cfg_free(&c);
}

static void test_generated_configs(void)
{
    current = "generated configs";
    config_t c;
    char *s;

    test_cfg(&c, "vox");
    s = mercury_ini(&c);
    CONTAINS(s, "method = none");
    free(s);
    cfg_set_str(&c, "ptt.method", "dtr");
    cfg_set_str(&c, "ptt.device", "/dev/ttyUSB1");
    s = mercury_ini(&c);
    CONTAINS(s, "method = serial");
    CONTAINS(s, "device = /dev/ttyUSB1");
    CONTAINS(s, "line = dtr");
    free(s);
    cfg_set_str(&c, "ptt.method", "cm108");
    s = mercury_ini(&c);
    CONTAINS(s, "cm108_gpio = 3");
    free(s);
    cfg_set_str(&c, "ptt.method", "gpio");
    s = mercury_ini(&c);
    CONTAINS(s, "gpio_line = 17");
    free(s);
    cfg_set_str(&c, "ptt.method", "rigctld");
    s = mercury_ini(&c);
    CONTAINS(s, "hamlib_model = 2");
    CONTAINS(s, "device = 127.0.0.1:4532");
    free(s);
    cfg_free(&c);

    test_cfg(&c, "rts");
    s = direwolf_conf(&c);
    CONTAINS(s, "MYCALL K1ABC");
    CONTAINS(s, "PTT /dev/ttyUSB0 RTS");
    CONTAINS(s, "AGWPORT 8000");
    CONTAINS(s, "MODEM 1200");
    CONTAINS(s, "RETRY 10\n");
    free(s);
    cfg_set_int(&c, "connect.tries", 3);
    s = direwolf_conf(&c);
    CONTAINS(s, "RETRY 3\n");
    free(s);
    cfg_set_str(&c, "ptt.method", "vox");
    s = direwolf_conf(&c);
    CHECK(s && !strstr(s, "PTT"));
    free(s);
    cfg_set_str(&c, "ptt.method", "cm108");
    cfg_set_str(&c, "ptt.device", "/dev/hidraw0");
    s = direwolf_conf(&c);
    CONTAINS(s, "PTT CM108 /dev/hidraw0");
    free(s);
    cfg_set_str(&c, "ptt.method", "rigctld");
    s = direwolf_conf(&c);
    CONTAINS(s, "PTT RIG 2 localhost:4532");
    free(s);
    cfg_free(&c);
}

/* Start and stop "rigctld" (this binary through a symlink). */
static void test_service(const char *self)
{
    current = "service lifecycle";
    char bindir[ZL_PATH], fake[ZL_PATH];
    path_join(bindir, sizeof bindir, sandbox, "bin");
    mkdirs(bindir, 0755);
    path_join(fake, sizeof fake, bindir, "rigctld");
    CHECK(symlink(self, fake) == 0);
    char *path = xasprintf("%s:%s", bindir, getenv("PATH") ? getenv("PATH") : "/usr/bin:/bin");
    setenv("PATH", path, 1);
    free(path);

    config_t c;
    test_cfg(&c, "vox");
    cfg_set_int(&c, "rig.port", free_port());
    char msg[256] = "";
    CHECK(svc_state(&c, SVC_RIG) == ST_STOPPED);
    int rc = svc_start(&c, SVC_RIG, msg, sizeof msg);
    CHECK(rc == 0);
    if (rc) fprintf(stderr, "  start: %s\n", msg);
    CHECK(svc_wait_ready(&c, SVC_RIG, 5000));
    CHECK(svc_state(&c, SVC_RIG) == ST_READY);
    char pf[ZL_PATH];
    int pid = svc_pid(SVC_RIG);
    CHECK(pid > 0);
    snprintf(pf, sizeof pf, "%s/rig.pid", path_run_dir());
    CHECK(is_file(pf));
    svc_stop(SVC_RIG, msg, sizeof msg);
    CHECK(svc_pid(SVC_RIG) == 0);
    CHECK(!is_file(pf));
    CHECK(pid <= 0 || !process_alive(pid));
    if (pid > 0 && process_alive(pid)) { /* say what it was doing */
        char p[64];
        snprintf(p, sizeof p, "/proc/%d/stat", pid);
        char *st = read_file(p, NULL);
        fprintf(stderr, "  still running after svc_stop: %s", st ? st : "(no stat)\n");
        free(st);
    }
    cfg_free(&c);
}

/* Gone, or a zombie waiting for whatever init the system has to reap it. */
static int process_alive(int pid)
{
    char p[64], st[512];
    snprintf(p, sizeof p, "/proc/%d/stat", pid);
    FILE *f = fopen(p, "r");
    if (!f) return 0;
    size_t n = fread(st, 1, sizeof st - 1, f);
    fclose(f);
    st[n] = 0;
    char *rp = strrchr(st, ')');
    return !(rp && rp[1] == ' ' && rp[2] == 'Z');
}


/* ---- CardputerZero keyboard ---------------------------------------- */

static int tr(int code, int builtin, int mods)
{
    kbev_t e;
    if (!kbd_translate(code, builtin, mods, &e)) return -1;
    return e.key == KB_CHAR ? e.ch : 1000 + e.key;
}

static void test_keyboard(void)
{
    current = "keyboard";
    /* The stock keymap from a real device: 32 Sym entries. */
    CHECK(kbd_load_keymap("fixtures/tca8418_keypad_m5stack_keymap.map") == 32);
    CHECK(kbd_keymap_from_file());
    CHECK(tr(43, 1, 0) == '^');  /* Sym+6 on the keypad ... */
    CHECK(tr(43, 0, 0) == '\\'); /* ... is a backslash on a USB keyboard */
    CHECK(tr(26, 1, 0) == '!');
    CHECK(tr(26, 0, 0) == '[');
    CHECK(tr(53, 1, 0) == '(');
    CHECK(tr(94, 1, 0) == ')');
    CHECK(tr(92, 1, 0) == '/');
    CHECK(tr(27, 1, 0) == '@');
    CHECK(tr(KEY_A, 1, 0) == 'a');
    CHECK(tr(KEY_A, 1, KB_SHIFT) == 'A');
    CHECK(tr(KEY_1, 0, KB_SHIFT) == '!');
    CHECK(tr(KEY_UP, 1, 0) == 1000 + KB_UP);       /* fn+F */
    CHECK(tr(KEY_PAGEDOWN, 1, 0) == 1000 + KB_PGDN); /* fn+M */
    CHECK(tr(KEY_ESC, 1, 0) == 1000 + KB_ESC);
    /* Without the file the same table is built in. */
    CHECK(kbd_load_keymap("fixtures/no-such-keymap.map") == 0);
    CHECK(!kbd_keymap_from_file());
    CHECK(tr(43, 1, 0) == '^');
    CHECK(kbd_is_builtin_name("tca8418_keypad"));
    CHECK(kbd_is_builtin_name("M5Stack CardputerZero Keyboard"));
    CHECK(!kbd_is_builtin_name("Logitech USB Keyboard"));

    /* Events through a FIFO (a nameless device = the keypad). */
    char fifo[ZL_PATH];
    path_join(fifo, sizeof fifo, sandbox, "kbd.fifo");
    CHECK(mkfifo(fifo, 0600) == 0);
    setenv("ZEROLINK_KEYMAP", "fixtures/tca8418_keypad_m5stack_keymap.map", 1);
    CHECK(kbd_open(fifo) == 1);
    CHECK(kbd_builtin(0));
    int w = open(fifo, O_WRONLY);
    struct input_event ev[] = {
        {.type = EV_KEY, .code = KEY_LEFTSHIFT, .value = 1}, {.type = EV_KEY, .code = KEY_A, .value = 1},
        {.type = EV_KEY, .code = KEY_A, .value = 0},         {.type = EV_KEY, .code = KEY_LEFTSHIFT, .value = 0},
        {.type = EV_KEY, .code = 92, .value = 1},            {.type = EV_KEY, .code = 92, .value = 0},
        {.type = EV_KEY, .code = KEY_ESC, .value = 1},       {.type = EV_KEY, .code = KEY_ESC, .value = 2},
        {.type = EV_KEY, .code = KEY_ESC, .value = 0},
    };
    CHECK(write(w, ev, sizeof ev) == (ssize_t)sizeof ev);
    kbev_t out[16];
    int n = kbd_read(0, out, 16);
    CHECK(n == 4);
    if (n == 4) {
        CHECK(out[0].key == KB_CHAR && out[0].ch == 'A');
        CHECK(out[1].key == KB_CHAR && out[1].ch == '/');
        CHECK(out[2].key == KB_ESC_HOLDING);
        CHECK(out[3].key == KB_ESC); /* short press: back, on release */
    }
    kbev_t hold;
    CHECK(!kbd_tick(&hold));
    close(w);
    kbd_close();
    unsetenv("ZEROLINK_KEYMAP");
}

/* ---- framebuffer mode ---------------------------------------------- */

static void test_font(void)
{
    current = "font";
    font_t f;
    font_builtin(&f);
    CHECK(f.w == 6 && f.h == 9);
    const uint8_t *a = font_glyph(&f, 'A');
    int bits = 0;
    for (int i = 0; i < f.h; i++) bits += a[i] != 0;
    CHECK(bits > 4);
    CHECK(font_glyph(&f, 0x2500) == font_glyph(&f, '-')); /* box drawing stand-ins */
    CHECK(font_glyph(&f, 0x2502) == font_glyph(&f, '|'));
    CHECK(font_glyph(&f, 0x250c) == font_glyph(&f, '+'));
    CHECK(font_glyph(&f, 0x4e2d) == font_glyph(&f, '?'));
    font_free(&f);

    if (is_file("/usr/share/consolefonts/Uni2-Terminus16.psf.gz")) {
        CHECK(font_load_size(&f, "8x16") == 0);
        CHECK(f.w == 8 && f.h == 16 && f.nmap > 200);
        CHECK(font_glyph(&f, 0x2500) != font_glyph(&f, '-')); /* has real box drawing */
        CHECK(font_glyph(&f, 0x00fc) != font_glyph(&f, '?')); /* u umlaut */
        font_free(&f);
        CHECK(font_load_size(&f, "6x12") == 0 && f.w == 6 && f.h == 12);
        font_free(&f);
    } else {
        printf("  (console fonts not installed: skipped Terminus checks)\n");
    }
    CHECK(font_load_size(&f, "7x13") < 0);
}

static void test_pick(void)
{
    current = "cell size";
    int size, scale;
    fbterm_pick(320, 170, 0, "6x12", "auto", &size, &scale); /* the LCD: 53x14 */
    CHECK(size == 0 && scale == 1);
    fbterm_pick(320, 170, 0, "8x16", "auto", &size, &scale); /* 40x10 */
    CHECK(size == 1 && scale == 1);
    fbterm_pick(1920, 1080, 1, "6x12", "auto", &size, &scale); /* 16x32: 120x33 */
    CHECK(size == 3 && scale == 1);
    fbterm_pick(1280, 720, 1, "6x12", "auto", &size, &scale); /* 12x24: 106x30 */
    CHECK(size == 2 && scale == 1);
    fbterm_pick(3840, 2160, 1, "6x12", "auto", &size, &scale); /* 16x32 doubled: 120x33 */
    CHECK(size == 3 && scale == 2);
    fbterm_pick(800, 480, 1, "6x12", "auto", &size, &scale); /* 8x16: 100x30 */
    CHECK(size == 1 && scale == 1);
    fbterm_pick(1920, 1080, 1, "6x12", "12x24", &size, &scale); /* forced */
    CHECK(size == 2 && scale == 1);
}

static void test_fbfile(void)
{
    current = "framebuffer file";
    char spec[ZL_PATH + 32];
    snprintf(spec, sizeof spec, "%s/fb.raw:170x320:16", sandbox); /* a portrait panel */
    setenv("ZEROLINK_FB_FILE", spec, 1);
    CHECK(fbdev_available());
    fbdev_t fb;
    CHECK(fbdev_open(&fb, "auto") == 0);
    CHECK(fb.rotate && fbdev_width(&fb) == 320 && fbdev_height(&fb) == 170 && !fb.is_external);
    fbdev_fill(&fb, 0, 0, 1, 1, 0xff0000); /* drawing (0,0) = panel (169,0) */
    CHECK(((uint16_t *)fb.mem)[169] == 0xf800);
    fbdev_fill(&fb, 319, 169, 1, 1, 0x0000ff); /* drawing (319,169) = panel (0,319) */
    CHECK(((uint16_t *)fb.mem)[319 * 170] == 0x001f);
    fbdev_close(&fb);
    unsetenv("ZEROLINK_FB_FILE");
}

/* ---- radios, devices, rigctld ----------------------------------------- */

static char devroot[ZL_PATH];

static void put_text(const char *rel, const char *text)
{
    char p[ZL_PATH];
    path_join(p, sizeof p, devroot, rel);
    write_file(p, text, strlen(text), 0644);
}

static void dev_link(const char *name, const char *target)
{
    char p[ZL_PATH];
    snprintf(p, sizeof p, "%s/dev/serial/by-id/%s", devroot, name);
    if (symlink(target, p)) perror("symlink");
}

/* A CardputerZero with a QMX and a Digirig plugged in (QSO-Zero's fixture),
 * plus what `arecord -L` says on a PipeWire system. */
static void make_devroot(void)
{
    path_join(devroot, sizeof devroot, sandbox, "devroot");
    char p[ZL_PATH];
    snprintf(p, sizeof p, "%s/dev/serial/by-id", devroot);
    mkdirs(p, 0755);
    snprintf(p, sizeof p, "%s/proc/asound", devroot);
    mkdirs(p, 0755);
    put_text("dev/ttyUSB0", "");
    put_text("dev/ttyACM0", "");
    put_text("dev/ttyACM1", "");
    put_text("dev/serial0", "");
    dev_link("usb-Silicon_Labs_CP2102N_USB_to_UART_Bridge_Controller_a1b2-if00-port0", "../../ttyUSB0");
    dev_link("usb-QRP_Labs_QMX_Transceiver_0001-if00", "../../ttyACM0");
    put_text("proc/asound/cards",
             " 0 [ES8388Audio    ]: simple-card - ES8388-Audio\n                      ES8388-Audio\n"
             " 1 [vc4hdmi        ]: vc4-hdmi - vc4-hdmi\n                      vc4-hdmi\n"
             " 2 [QMX            ]: USB-Audio - QMX Transceiver\n                      QRP Labs QMX Transceiver at usb-3f980000.usb-1.2, high speed\n"
             " 3 [Device         ]: USB-Audio - USB Audio Device\n                      C-Media Electronics Inc. USB Audio Device at usb-3f980000.usb-1.3, full speed\n");
    put_text("proc/asound/pcm",
             "00-00: ES8388 HiFi es8388-hifi-0 : ES8388 HiFi es8388-hifi-0 : playback 1 : capture 1\n"
             "01-00: MAI PCM i2s-hifi-0 : MAI PCM i2s-hifi-0 : playback 1\n"
             "02-00: USB Audio : USB Audio : playback 1 : capture 1\n"
             "03-00: USB Audio : USB Audio : playback 1 : capture 1\n");
    put_text("alsa-L-capture.txt", "null\n    Discard all samples\npipewire\n    PipeWire Sound Server\n"
                                   "default\n    Default ALSA Output (currently PipeWire Media Server)\n"
                                   "hw:CARD=QMX,DEV=0\n    QMX Transceiver, USB Audio\n");
    setenv("ZEROLINK_DEVROOT", devroot, 1);
}

static int find_label(const dev_opt_t *o, int n, const char *label)
{
    for (int i = 0; i < n; i++)
        if (!strcmp(o[i].label, label)) return i;
    return -1;
}

static void test_radios(void)
{
    current = "radios";
    int n;
    const radio_t *r = radio_list(&n);
    CHECK(n >= 8);
    for (int i = 0; i < n; i++) {
        CHECK(r[i].model > 1000 && r[i].baud > 0 && r[i].notes && *r[i].notes);
        /* the data-mode rule: PKTUSB, or USB for a radio that needs it */
        CHECK(!strcmp(r[i].data_mode, "PKTUSB") || !strcmp(r[i].data_mode, "USB"));
        CHECK(radio_find(r[i].id) == &r[i]);
    }
    const radio_t *q = radio_find("qmx");
    CHECK(q && q->model == 2057 && q->fallback == 2028 && !strcmp(q->data_mode, "USB") && q->passband == 3200);
    CHECK(radio_find("ic705") && radio_find("ic705")->model == 3085);
    CHECK(radio_find("nope") == NULL && radio_find("") == NULL);
}

static void test_devices(void)
{
    current = "devices";
    dev_opt_t o[DEV_MAX];
    int n = dev_serial_list(devroot, "pick for me", o, DEV_MAX);
    CHECK(n == 4); /* auto, ttyACM0 (QMX), ttyACM1, ttyUSB0 (Digirig); not serial0 */
    CHECK(!strcmp(o[0].value, "auto") && o[0].kind == DEVK_AUTO);
    int q = find_label(o, n, "/dev/ttyACM0"), u = find_label(o, n, "/dev/ttyUSB0");
    CHECK(q > 0 && starts_with(o[q].value, "/dev/serial/by-id/usb-QRP_Labs") && strstr(o[q].desc, "QRP Labs QMX"));
    CHECK(u > 0 && !strcmp(o[u].desc, "Silicon Labs CP2102N USB to UART Bridge Controller a1b2"));
    CHECK(find_label(o, n, "/dev/serial0") < 0);

    char out[160];
    CHECK(dev_serial_auto(devroot, radio_find("qmx")->serial_hint, "/dev/ttyACM0", out, sizeof out) == 0);
    CHECK(strstr(out, "QMX") != NULL);
    CHECK(dev_serial_auto(devroot, radio_find("g90")->serial_hint, "/dev/ttyUSB0", out, sizeof out) == 0);
    CHECK(strstr(out, "CP2102N") != NULL);
    CHECK(dev_serial_auto(devroot, NULL, "/dev/ttyUSB0", out, sizeof out) == 0 && !strcmp(out, "/dev/ttyUSB0"));
    char sn[64];
    dev_short_name(devroot, out, sn, sizeof sn);
    CHECK_STR(sn, "ttyUSB0");

    /* Audio scan: only what the filter asks for. */
    n = dev_audio_list(devroot, 1, SCAN_USB, "best USB card", o, DEV_MAX);
    CHECK(n == 3 && o[0].kind == DEVK_AUTO); /* auto, Device, QMX */
    CHECK(find_label(o, n, "QMX (input)") > 0 && find_label(o, n, "Device (input)") > 0);
    q = find_label(o, n, "QMX (input)");
    CHECK(q > 0 && !strcmp(o[q].value, "plughw:CARD=QMX,DEV=0") && strstr(o[q].desc, "USB in: QRP Labs QMX"));
    u = find_label(o, n, "Device (input)");
    CHECK(u > 0 && strstr(o[u].desc, "C-Media USB Audio Device")); /* "Electronics Inc." trimmed */
    n = dev_audio_list(devroot, 1, SCAN_USB | SCAN_BUILTIN, NULL, o, DEV_MAX);
    CHECK(n == 3 && o[n - 1].kind == DEVK_BUILTIN && !strcmp(o[n - 1].label, "ES8388Audio (input)"));
    n = dev_audio_list(devroot, 1, SCAN_HDMI, NULL, o, DEV_MAX);
    CHECK(n == 0); /* HDMI has no input */
    n = dev_audio_list(devroot, 0, SCAN_HDMI, NULL, o, DEV_MAX);
    CHECK(n == 1 && o[0].kind == DEVK_HDMI && !strcmp(o[0].value, "plughw:CARD=vc4hdmi,DEV=0"));
    n = dev_audio_list(devroot, 1, SCAN_SOFT, NULL, o, DEV_MAX);
    CHECK(n == 2 && find_label(o, n, "pipewire (input)") >= 0 && find_label(o, n, "default (input)") >= 0);
    CHECK(find_label(o, n, "null (input)") < 0);
    n = dev_audio_list(devroot, 1, 0, NULL, o, DEV_MAX);
    CHECK(n == 0);

    /* Automatic choice: the radio's codec, the output on the same card. */
    CHECK(dev_audio_auto(devroot, radio_find("qmx")->audio_hint, 1, NULL, out, sizeof out) == 0);
    CHECK_STR(out, "plughw:CARD=QMX,DEV=0");
    CHECK(dev_audio_auto(devroot, radio_find("g90")->audio_hint, 1, NULL, out, sizeof out) == 0);
    CHECK_STR(out, "plughw:CARD=Device,DEV=0");
    CHECK(dev_audio_auto(devroot, NULL, 0, "QMX", out, sizeof out) == 0);
    CHECK_STR(out, "plughw:CARD=QMX,DEV=0");
    CHECK(dev_audio_present(devroot, "plughw:CARD=QMX,DEV=0", 1));
    CHECK(!dev_audio_present(devroot, "plughw:CARD=IC705,DEV=0", 1));
    CHECK(dev_audio_present(devroot, "plughw:1,0", 1)); /* can't tell: let ALSA try */
    dev_short_name(devroot, "plughw:CARD=QMX,DEV=0", sn, sizeof sn);
    CHECK_STR(sn, "QMX");

    char f[64];
    CHECK(dev_scan_parse("usb,hdmi") == (SCAN_USB | SCAN_HDMI));
    CHECK(dev_scan_parse("") == SCAN_DEFAULT);
    dev_scan_format(SCAN_USB | SCAN_SOFT, f, sizeof f);
    CHECK_STR(f, "usb,software");

    /* The modems get the radio's devices when everything is "auto". */
    config_t c;
    test_cfg(&c, "rigctld");
    cfg_set_str(&c, "audio.capture", "auto");
    cfg_set_str(&c, "audio.playback", "auto");
    cfg_set_bool(&c, "rig.enabled", 1);
    cfg_set_str(&c, "rig.radio", "qmx");
    cfg_set_int(&c, "rig.model", 2057);
    strv a;
    sv_init(&a);
    build_argv(SVC_ARDOP, &c, "ardopcf", &a);
    CHECK(a.n >= 2 && !strcmp(a.v[a.n - 2], "plughw:CARD=QMX,DEV=0") && !strcmp(a.v[a.n - 1], "plughw:CARD=QMX,DEV=0"));
    sv_clear(&a);
    build_argv(SVC_RIG, &c, "rigctld", &a);
    CHECK_STR(sv_after(&a, "-m"), "2057");
    CHECK(sv_after(&a, "-r") && strstr(sv_after(&a, "-r"), "usb-QRP_Labs_QMX"));
    CHECK_STR(sv_after(&a, "-s"), "115200");
    CHECK_STR(sv_after(&a, "-T"), "127.0.0.1");
    sv_free(&a);
    char *ini = mercury_ini(&c);
    CONTAINS(ini, "input_device = plughw:CARD=QMX,DEV=0");
    free(ini);
    /* Same port for RTS PTT and CAT is a problem. */
    strv p;
    sv_init(&p);
    cfg_set_str(&c, "ptt.method", "rts");
    cfg_set_str(&c, "ptt.device", "/dev/ttyUSB0");
    cfg_set_str(&c, "rig.device", "/dev/ttyUSB0");
    CHECK(cfg_problems(&c, &p) == 1 && strstr(p.v[0], "share"));
    sv_free(&p);
    cfg_free(&c);
}

/* rigctld probing with the fake: a QMX on Hamlib 4.5 (no model 2057) falls
 * back to the TS-480 backend and remembers it; data mode falls back to USB. */
static void test_rig(void)
{
    current = "rig control";
    char cfgpath[ZL_PATH];
    path_join(cfgpath, sizeof cfgpath, sandbox, "rigtest/config.json");
    config_t c;
    cfg_load(&c, cfgpath);
    cfg_set_str(&c, "station.callsign", "K1ABC");
    cfg_set_bool(&c, "rig.enabled", 1);
    cfg_set_str(&c, "rig.radio", "qmx");
    cfg_set_int(&c, "rig.model", 2057);
    cfg_set_int(&c, "rig.port", free_port());
    setenv("FAKE_RIG_DEAD_MODEL", "2057", 1);
    char msg[256] = "";
    int rc = svc_start(&c, SVC_RIG, msg, sizeof msg);
    CHECK(rc == 0);
    if (rc) fprintf(stderr, "  rig start: %s\n", msg);
    CONTAINS(msg, "14.074000 MHz");
    CHECK(cfg_int(&c, "rig.model", 0) == 2028); /* the fallback that answered */
    config_t saved;
    cfg_load(&saved, cfgpath);
    CHECK(cfg_int(&saved, "rig.model", 0) == 2028);
    cfg_free(&saved);

    char out[160];
    CHECK(rig_prepare_data_mode(&c, out, sizeof out) == 0); /* QMX: USB 3200 */
    CHECK_STR(out, "USB 3200 Hz");
    CHECK(rig_report(&c, out, sizeof out) == 0);
    CONTAINS(out, "VFO 14.074000 MHz");
    CONTAINS(out, "mode USB, 3200 Hz");
    cfg_set_bool(&c, "rig.data_mode", 0);
    CHECK(rig_prepare_data_mode(&c, out, sizeof out) == 1);
    cfg_set_bool(&c, "rig.data_mode", 1);
    svc_stop(SVC_RIG, msg, sizeof msg);

    /* Picking a station tunes the radio: rigctld starts by itself, no modem
     * runs, and nothing is keyed. */
    char rlog[ZL_PATH];
    path_join(rlog, sizeof rlog, sandbox, "rig-commands");
    setenv("FAKE_RIG_LOG", rlog, 1);
    setenv("FAKE_RIG_PTT", "0", 1);
    long long was = -1;
    CHECK(rig_tune(&c, "7103.5", 1, &was, out, sizeof out) == 0);
    CHECK_STR(out, "7103.500 kHz");
    CHECK(was == 14074000);
    CHECK(svc_pid(SVC_RIG) != 0);
    for (int i = 0; i < SVC_AUDIO_COUNT; i++) CHECK(svc_pid(i) == 0);
    CHECK(rig_report(&c, out, sizeof out) == 0);
    CONTAINS(out, "VFO 7.103500 MHz");
    CHECK(rig_tune(&c, "7103.5", 1, &was, out, sizeof out) == 0 && was == 0); /* there already */
    char *sent = read_file(rlog, NULL);
    CONTAINS(sent, "F 7103500");
    CHECK(sent && !strstr(sent, "T ")); /* never a PTT command */
    free(sent);
    svc_stop(SVC_RIG, msg, sizeof msg);
    setenv("FAKE_RIG_PTT", "1", 1); /* on the air: hands off the VFO */
    CHECK(rig_tune(&c, "10145", 1, &was, out, sizeof out) == -1 && was == 0);
    CONTAINS(out, "transmitting");
    sent = read_file(rlog, NULL);
    CHECK(sent && !strstr(sent, "F 10145000"));
    free(sent);
    svc_stop(SVC_RIG, msg, sizeof msg);
    unsetenv("FAKE_RIG_PTT");
    unsetenv("FAKE_RIG_LOG");
    cfg_set_bool(&c, "rig.enabled", 0);
    CHECK(rig_tune(&c, "7103.5", 1, NULL, out, sizeof out) == 1 && svc_pid(SVC_RIG) == 0);
    cfg_set_bool(&c, "rig.enabled", 1);

    /* A radio with no data mode and a 2.7 kHz widest filter. */
    setenv("FAKE_RIG_NO_PKT", "1", 1);
    cfg_set_str(&c, "rig.radio", "g90");
    cfg_set_int(&c, "rig.model", 3088);
    CHECK(svc_start(&c, SVC_RIG, msg, sizeof msg) == 0);
    CHECK(rig_prepare_data_mode(&c, out, sizeof out) == 0);
    CHECK_STR(out, "USB 2700 Hz (radio has no PKTUSB)");
    CHECK(rig_open((int)cfg_int(&c, "rig.port", 0), 1000) == 0);
    CHECK(rig_set_freq(7101000) == 0 && rig_get_freq() == 7101000);
    rig_close();
    svc_stop(SVC_RIG, msg, sizeof msg);
    unsetenv("FAKE_RIG_NO_PKT");

    /* Nothing answers: a clear error, rigctld not left running. */
    setenv("FAKE_RIG_DEAD_MODEL", "3088", 1);
    CHECK(svc_start(&c, SVC_RIG, msg, sizeof msg) < 0);
    CONTAINS(msg, "did not answer");
    CHECK(svc_pid(SVC_RIG) == 0);
    unsetenv("FAKE_RIG_DEAD_MODEL");

    /* Hamlib 4.5.5 lists no QMX model: ZeroLink doesn't try 2057 at all (it
     * would answer here, nothing is dead) and uses the TS-480 backend. */
    setenv("FAKE_HAMLIB_MODELS", "1 2 1020 2028 3087 3088", 1);
    setenv("FAKE_HAMLIB_VERSION", "4.5.5", 1);
    hamlib_forget();
    CHECK(hamlib_has_model(2028) == 1);
    CHECK(hamlib_has_model(2057) == 0);
    char hv[64];
    CHECK(hamlib_check(hv, sizeof hv) == 0);
    CHECK_STR(hv, "4.5.5, no QMX X6200");
    CHECK(component_installed(component_by_key("hamlib-latest")) == 0);
    cfg_set_str(&c, "rig.radio", "qmx");
    cfg_set_int(&c, "rig.model", 2057);
    CHECK(svc_start(&c, SVC_RIG, msg, sizeof msg) == 0);
    CHECK(cfg_int(&c, "rig.model", 0) == 2028);
    char *log = svc_tail(SVC_RIG, 40);
    CONTAINS(log, "Hamlib 4.5.5 has no model 2057; install Hamlib 4.7.2");
    free(log);
    svc_stop(SVC_RIG, msg, sizeof msg);

    /* After `zerolink install hamlib-latest`: 4.7.2 has both models, and the
     * QMX goes back from the saved TS-480 fallback to its own model. */
    setenv("FAKE_HAMLIB_MODELS", "1 2 1020 2028 2057 3087 3088 3091", 1);
    setenv("FAKE_HAMLIB_VERSION", "4.6.2", 1);
    hamlib_forget();
    CHECK(hamlib_check(hv, sizeof hv) == 1);
    CHECK_STR(hv, "4.6.2");
    setenv("FAKE_HAMLIB_VERSION", "4.7.2", 1);
    CHECK(hamlib_check(hv, sizeof hv) == 2);
    CHECK(component_installed(component_by_key("hamlib-latest")) == 1);
    CHECK(svc_start(&c, SVC_RIG, msg, sizeof msg) == 0);
    CHECK(cfg_int(&c, "rig.model", 0) == 2057);
    cfg_load(&saved, cfgpath);
    CHECK(cfg_int(&saved, "rig.model", 0) == 2057);
    cfg_free(&saved);
    svc_stop(SVC_RIG, msg, sizeof msg);

    /* A Hamlib with neither model: say what to install, start nothing. */
    setenv("FAKE_HAMLIB_MODELS", "1 2", 1);
    hamlib_forget();
    CHECK(svc_start(&c, SVC_RIG, msg, sizeof msg) < 0);
    CONTAINS(msg, "Install Hamlib 4.7.2");
    CHECK(svc_pid(SVC_RIG) == 0);
    unsetenv("FAKE_HAMLIB_MODELS");
    unsetenv("FAKE_HAMLIB_VERSION");
    hamlib_forget();
    cfg_free(&c);
}

/* A fake rigctld speaking the extended response protocol ("+f" ->
 * "get_freq:\nFrequency: 14074000\nRPRT 0\n"). FAKE_RIG_DEAD_MODEL=N:
 * with -m N the radio "does not answer" (RPRT -5, Hamlib's timeout).
 * FAKE_RIG_NO_PKT=1: the radio has no data mode (M PKTUSB -> RPRT -1). */
static int fake_rigctld(int argc, char **argv)
{
    /* -l lists FAKE_HAMLIB_MODELS (nothing if unset: "can't tell"), --version
     * says FAKE_HAMLIB_VERSION, like the real ones. */
    if (argc > 1 && !strcmp(argv[1], "-l")) {
        const char *ms = getenv("FAKE_HAMLIB_MODELS");
        if (!ms) return 0;
        printf("initrigs4_dummy: _init called\n Rig #  Mfg                    Model                   Version\n");
        for (char *e; *ms; ms = e) {
            long m = strtol(ms, &e, 10);
            if (e == ms) break;
            printf("%6ld  Fake                   Rig %ld                20250101.0      Stable\n", m, m);
        }
        return 0;
    }
    if (argc > 1 && !strcmp(argv[1], "--version")) {
        const char *v = getenv("FAKE_HAMLIB_VERSION");
        printf("rigctld Hamlib %s 2026-01-01T00:00:00Z SHA=0 64-bit\n", v ? v : "4.5.5");
        return 0;
    }
    int port = 0, model = 0;
    for (int i = 1; i + 1 < argc; i++) {
        if (!strcmp(argv[i], "-t")) port = atoi(argv[i + 1]);
        if (!strcmp(argv[i], "-m")) model = atoi(argv[i + 1]);
    }
    const char *dead = getenv("FAKE_RIG_DEAD_MODEL");
    int is_dead = dead && atoi(dead) == model;
    int no_pkt = getenv("FAKE_RIG_NO_PKT") != NULL;
    int s = socket(AF_INET, SOCK_STREAM, 0);
    int one = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons((uint16_t)port),
                            .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    if (bind(s, (struct sockaddr *)&a, sizeof a) || listen(s, 4)) return 1;
    alarm(30);
    const char *cmdlog = getenv("FAKE_RIG_LOG"), *ptt = getenv("FAKE_RIG_PTT");
    long long freq = 14074000;
    char mode[16] = "USB";
    int pb = 2400;
    for (;;) {
        int c = accept(s, NULL, NULL);
        if (c < 0) continue;
        FILE *in = fdopen(c, "r");
        char line[128], out[256];
        while (in && fgets(line, sizeof line, in)) {
            line[strcspn(line, "\r\n")] = 0;
            const char *cmd = line[0] == '+' ? line + 1 : line;
            FILE *lf = cmdlog ? fopen(cmdlog, "a") : NULL;
            if (lf) {
                fprintf(lf, "%s\n", cmd);
                fclose(lf);
            }
            if (is_dead) snprintf(out, sizeof out, "RPRT -5\n");
            else if (!strcmp(cmd, "f")) snprintf(out, sizeof out, "get_freq:\nFrequency: %lld\nRPRT 0\n", freq);
            else if (!strcmp(cmd, "t") && ptt) snprintf(out, sizeof out, "get_ptt:\nPTT: %s\nRPRT 0\n", ptt);
            else if (!strcmp(cmd, "m")) snprintf(out, sizeof out, "get_mode:\nMode: %s\nPassband: %d\nRPRT 0\n", mode, pb);
            else if (!strncmp(cmd, "F ", 2)) {
                freq = atoll(cmd + 2);
                snprintf(out, sizeof out, "set_freq: %s\nRPRT 0\n", cmd + 2);
            } else if (!strncmp(cmd, "M ", 2)) {
                char m[16] = "";
                int w = 0;
                sscanf(cmd + 2, "%15s %d", m, &w);
                if (no_pkt && !strncmp(m, "PKT", 3)) snprintf(out, sizeof out, "set_mode: %s\nRPRT -1\n", cmd + 2);
                else if (w > 2700 && !strcmp(m, "USB") && no_pkt) /* this radio's widest USB filter is 2700 */
                    snprintf(out, sizeof out, "set_mode: %s\nRPRT -1\n", cmd + 2);
                else {
                    snprintf(mode, sizeof mode, "%s", m);
                    pb = w ? w : 2400;
                    snprintf(out, sizeof out, "set_mode: %s\nRPRT 0\n", cmd + 2);
                }
            } else snprintf(out, sizeof out, "RPRT -4\n");
            if (write(c, out, strlen(out)) < 0) break;
        }
        if (in) fclose(in);
        else close(c);
    }
}

/* ---- Hamlib version and models ------------------------------------- */

static void test_hamlib(void)
{
    current = "hamlib";
    int m[8];
    const char *list = "initrigs4_dummy: _init called\n"
                       " Rig #  Mfg                    Model                   Version         Status      Macro\n"
                       "     1  Hamlib                 Dummy                   20221128.0      Stable      RIG_MODEL_DUMMY\n"
                       "  2057  QRPLabs                QMX                     20250515.2      Beta        RIG_MODEL_QRPLABS_QMX\n"
                       "  3091  Xiegu                  X6200                   20250517.1      Stable      RIG_MODEL_X6200\n";
    CHECK(hamlib_parse_list(list, m, 8) == 3);
    CHECK(m[0] == 1 && m[1] == 2057 && m[2] == 3091);
    CHECK(hamlib_parse_list("", m, 8) == 0);
    CHECK(hamlib_parse_list(list, m, 2) == 2);

    CHECK(version_cmp("4.7.2", "4.7.2") == 0);
    CHECK(version_cmp("4.6.2", "4.7.2") < 0);
    CHECK(version_cmp("4.10", "4.7.2") > 0);
    CHECK(version_cmp("4.7", "4.7.0") == 0);
    CHECK(version_cmp("4.7.2~rc1", "4.7.2") == 0);
    CHECK(version_cmp("5.0", "4.7.2") > 0);

    /* The installer script and ZeroLink agree on the version and models. */
    char *env = read_file("../scripts/versions.env", NULL);
    CHECK(env != NULL);
    if (env) {
        CONTAINS(env, "HAMLIB_VERSION=\"" HAMLIB_LATEST "\"");
        char want[64] = "", *p = strstr(env, "HAMLIB_REQUIRED_MODELS=\"");
        for (int i = 0; i < HAMLIB_MUST_COUNT; i++) {
            const radio_t *r = radio_find(HAMLIB_MUST[i]);
            CHECK(r != NULL);
            if (r) snprintf(want + strlen(want), sizeof want - strlen(want), "%s%d", i ? " " : "", r->model);
        }
        CHECK(p != NULL);
        if (p) {
            p += strlen("HAMLIB_REQUIRED_MODELS=\"");
            CHECK(!strncmp(p, want, strlen(want)) && p[strlen(want)] == '"');
        }
        free(env);
    }
    /* The store listing's version is the Makefile's (ZL_VERSION, before any
     * "~rc1" / "~git..." a package build adds). */
    char *ab = read_file("../app-builder.json", NULL);
    CHECK(ab != NULL);
    if (ab) {
        char want[64];
        snprintf(want, sizeof want, "\"version\": \"%.*s\"", (int)strcspn(ZL_VERSION, "~+-"), ZL_VERSION);
        CONTAINS(ab, want);
        CONTAINS(ab, "\"package_name\": \"zerolink\"");
        free(ab);
    }
    CHECK(component_by_key("hamlib-latest") >= 0);
    CHECK_STR(COMPONENTS[component_by_key("hamlib-latest")].arg, "--latest");
}

/* ---- sysinfo ------------------------------------------------------- */

static void test_sysinfo(void)
{
    current = "sysinfo";
    char *text = read_file("fixtures/arecord-l.txt", NULL);
    CHECK(text != NULL);
    if (!text) return;
    audiodev_t *d = NULL;
    int n = parse_aplay_list(text, &d);
    CHECK(n == 2);
    if (n == 2) {
        char a[32];
        audiodev_alsa(&d[0], a, sizeof a);
        CHECK_STR(a, "plughw:0,0");
        audiodev_alsa(&d[1], a, sizeof a);
        CHECK_STR(a, "plughw:1,0");
        CONTAINS(d[1].name, "USB Audio Device");
    }
    free(d);
    free(text);
}

static void test_about(void)
{
    current = "about";
    CHECK_STR(about_channel("test"), "test build");
    CHECK_STR(about_channel("rc"), "release candidate");
    CHECK_STR(about_channel("release"), "release");
    CHECK_STR(about_channel(""), "built from source");
    char v[64];
    about_base_version("0.2.0~git20261213.0432.1fde222", v, sizeof v);
    CHECK_STR(v, "0.2.0");
    about_base_version("0.2.0~rc1", v, sizeof v);
    CHECK_STR(v, "0.2.0");
    about_base_version("0.2.0", v, sizeof v);
    CHECK_STR(v, "0.2.0");
    char *t = about_text();
    CHECK(strstr(t, "github.com/CzarD0mn/ZeroLink\n") != NULL);
    CHECK(strstr(t, "\n  commit ") != NULL);
    CHECK(strstr(t, "\n  Hamlib ") != NULL);
    CHECK(strstr(t, "\nDevice:\n  ") != NULL);
    free(t);
}

static void test_report(void)
{
    current = "report";
    CHECK_STR(report_tail("a\nb\nc\n", 2), "b\nc\n");
    CHECK_STR(report_tail("a\nb\nc", 2), "b\nc");
    CHECK_STR(report_tail("a\nb\n", 5), "a\nb\n");
    CHECK_STR(report_tail("", 3), "");

    cJSON *j = cJSON_Parse("{\"mycall\":\"K1ABC\",\"secure_login_password\":\"s3cret\","
                           "\"ax25\":{\"Password\":\"x\",\"port\":\"wl2k\"},\"empty_password\":\"\"}");
    report_redact(j);
    char *js = cJSON_PrintUnformatted(j);
    CHECK(strstr(js, "s3cret") == NULL);
    CONTAINS(js, "\"secure_login_password\":\"(hidden)\"");
    CONTAINS(js, "\"Password\":\"(hidden)\"");
    CONTAINS(js, "\"empty_password\":\"\"");
    CONTAINS(js, "\"mycall\":\"K1ABC\"");
    free(js);
    cJSON_Delete(j);

    /* A NUL in a command's output or a log must not cut the report short (the
     * Raspberry Pi's device-tree model ends with one). */
    sbuf nb;
    sb_init(&nb);
    report_putn(&nb, "\0Pi 5\0\0rev 1\0", 14);
    CHECK_STR(nb.s, "Pi 5rev 1");
    sb_free(&nb);
    {
        char p[ZL_PATH];
        mkdirs(path_log_dir(), 0755);
        snprintf(p, sizeof p, "%s/nul-test.log", path_log_dir());
        write_file(p, "before\0after\n", 13, 0644);
        config_t c;
        test_cfg(&c, "");
        char *r = report_build(&c, "doctor says hi\n");
        CONTAINS(r, "$ uname -a");
        CONTAINS(r, "doctor says hi");
        CONTAINS(r, "beforeafter");
        free(r);
        cfg_free(&c);
        unlink(p);
    }

    /* An install's output is kept in logs/install-<component>.log. Only as
     * root: otherwise install_run goes through sudo. */
    if (geteuid() == 0) {
        char dir[ZL_PATH], p[ZL_PATH];
        snprintf(dir, sizeof dir, "%s/fake-scripts", sandbox);
        mkdirs(dir, 0755);
        int a = component_by_key("ardop");
        CHECK(a >= 0);
        snprintf(p, sizeof p, "%s/%s", dir, COMPONENTS[a].script);
        const char *sh = "echo building ardopcf\necho 'cc: fatal error: Killed signal terminated program cc1' >&2\nexit 2\n";
        write_file(p, sh, strlen(sh), 0755);
        setenv("ZEROLINK_SCRIPTS", dir, 1);
        paths_init();
        const char *k[] = {"ardop"};
        fflush(stdout);
        int saved = dup(1), nul = open("/dev/null", O_WRONLY);
        dup2(nul, 1);
        int rc = install_run(k, 1);
        fflush(stdout);
        dup2(saved, 1);
        close(saved);
        close(nul);
        CHECK(rc == 2);
        install_log_path("ardop", p, sizeof p);
        CONTAINS(p, "/logs/install-ardop.log");
        char *log = read_file(p, NULL);
        CHECK(log != NULL);
        if (log) {
            CONTAINS(log, "building ardopcf");
            CONTAINS(log, "Killed signal");
            CONTAINS(log, "# exit status 2");
        }
        free(log);
        unsetenv("ZEROLINK_SCRIPTS");
        paths_init();

        config_t c;
        test_cfg(&c, "");
        char *r = report_build(&c, "doctor says hi\n");
        CONTAINS(r, "doctor says hi");
        CONTAINS(r, "install-ardop.log");
        CONTAINS(r, "Killed signal");
        CONTAINS(r, "===== device =====");
        free(r);
        cfg_free(&c);
    }
}

int main(int argc, char **argv)
{
    char *base = basename(argv[0]);
    if (!strcmp(base, "rigctld")) return fake_rigctld(argc, argv);

    char self[ZL_PATH];
    ssize_t sl = readlink("/proc/self/exe", self, sizeof self - 1);
    if (sl <= 0) return 2;
    self[sl] = 0;

    snprintf(sandbox, sizeof sandbox, "%s/zerolink-test-XXXXXX", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp");
    if (!mkdtemp(sandbox)) {
        perror("mkdtemp");
        return 2;
    }
    const char *dirs[][2] = {{"HOME", "home"}, {"XDG_CONFIG_HOME", "config"},
                             {"XDG_DATA_HOME", "data"}, {"XDG_STATE_HOME", "state"}};
    for (size_t i = 0; i < sizeof dirs / sizeof *dirs; i++) {
        char p[ZL_PATH];
        path_join(p, sizeof p, sandbox, dirs[i][1]);
        mkdirs(p, 0755);
        setenv(dirs[i][0], p, 1);
    }
    unsetenv("ZEROLINK_PAT_CONFIG");
    unsetenv("ZEROLINK_PAT_MBOX");
    paths_init();
    paths_ensure();

    test_util();
    test_config();
    test_b2f();
    test_folders();
    test_pat_settings();
    test_connect_urls();
    test_connect_tries();
    test_busy();
    test_mixer();
    test_profiles();
    test_desktop();
    test_port_listening();
    test_rmslist();
    test_argv();
    test_generated_configs();
    test_sysinfo();
    test_hamlib();
    make_devroot();
    test_radios();
    test_devices();
    test_keyboard();
    test_font();
    test_pick();
    test_fbfile();
    test_service(self);
    test_rig();
    test_about();
    test_report();

    char *rm[] = {"rm", "-rf", sandbox, NULL};
    char *out = NULL;
    run_capture(rm, NULL, &out, 10000);
    free(out);

    printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
