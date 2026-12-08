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
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../src/config.h"
#include "../src/demo.h"
#include "../src/fbdev.h"
#include "../src/fbterm.h"
#include "../src/font.h"
#include "../src/kbd.h"
#include "../src/mailbox.h"
#include "../src/modems.h"
#include "../src/pat.h"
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
#define CONTAINS(hay, needle) CHECK((hay) && strstr((hay), (needle)))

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
    pat_connect_argv("telnet", 1, &a);
    CHECK(a.n >= 3 && sv_has(&a, "--send-only") && !strcmp(a.v[a.n - 2], "connect") &&
          !strcmp(a.v[a.n - 1], "telnet"));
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
    CHECK_STR(j, "rigctld -m 1 -t 4532");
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

static int fake_rigctld(int argc, char **argv)
{
    int port = 0;
    for (int i = 1; i + 1 < argc; i++)
        if (!strcmp(argv[i], "-t")) port = atoi(argv[i + 1]);
    int s = socket(AF_INET, SOCK_STREAM, 0);
    int one = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons((uint16_t)port),
                            .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    if (bind(s, (struct sockaddr *)&a, sizeof a) || listen(s, 4)) return 1;
    sleep(20);
    return 0;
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
    test_rmslist();
    test_argv();
    test_generated_configs();
    test_sysinfo();
    test_keyboard();
    test_font();
    test_pick();
    test_fbfile();
    test_service(self);

    char *rm[] = {"rm", "-rf", sandbox, NULL};
    char *out = NULL;
    run_capture(rm, NULL, &out, 10000);
    free(out);

    printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
