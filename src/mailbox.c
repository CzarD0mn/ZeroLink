#define _GNU_SOURCE
#include "mailbox.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#include "paths.h"

const char *const FOLDERS[4] = {"in", "out", "sent", "archive"};

const char *folder_title(const char *f)
{
    if (!strcmp(f, "in")) return "Inbox";
    if (!strcmp(f, "out")) return "Outbox";
    if (!strcmp(f, "sent")) return "Sent";
    if (!strcmp(f, "archive")) return "Archive";
    return f;
}

static int valid_utf8(const unsigned char *s, size_t n)
{
    size_t i = 0;
    while (i < n) {
        unsigned char c = s[i];
        int extra;
        if (c < 0x80) extra = 0;
        else if ((c & 0xE0) == 0xC0 && c >= 0xC2) extra = 1;
        else if ((c & 0xF0) == 0xE0) extra = 2;
        else if ((c & 0xF8) == 0xF0 && c <= 0xF4) extra = 3;
        else return 0;
        for (int k = 1; k <= extra; k++)
            if (i + (size_t)k >= n || (s[i + (size_t)k] & 0xC0) != 0x80) return 0;
        i += (size_t)extra + 1;
    }
    return 1;
}

char *to_utf8(const char *data, size_t len)
{
    const unsigned char *s = (const unsigned char *)data;
    if (valid_utf8(s, len)) return xstrndup(data, len);
    sbuf b;
    sb_init(&b);
    for (size_t i = 0; i < len; i++) {
        unsigned char c = s[i];
        if (c < 0x80) {
            sb_putc(&b, (char)c);
        } else {
            sb_putc(&b, (char)(0xC0 | (c >> 6)));
            sb_putc(&b, (char)(0x80 | (c & 0x3F)));
        }
    }
    return sb_steal(&b);
}

/* Strip \r from CRLF. */
static void crlf_to_lf(char *s)
{
    char *w = s;
    for (char *r = s; *r; r++) {
        if (*r == '\r' && r[1] == '\n') continue;
        *w++ = *r;
    }
    *w = 0;
}

static const unsigned char *find(const unsigned char *hay, size_t n, const char *needle)
{
    size_t k = strlen(needle);
    if (k > n) return NULL;
    for (size_t i = 0; i + k <= n; i++)
        if (memcmp(hay + i, needle, k) == 0) return hay + i;
    return NULL;
}

static time_t parse_date(const char *s)
{
    struct tm tm;
    if (!s) return 0;
    memset(&tm, 0, sizeof tm);
    if (!strptime(s, "%Y/%m/%d %H:%M", &tm)) return 0;
    tm.tm_isdst = -1;
    return timegm(&tm);
}

int b2f_parse(const unsigned char *raw, size_t len, message_t *m)
{
    char keep[ZL_PATH];
    scopy(keep, sizeof keep, m->path);
    memset(m, 0, sizeof *m);
    scopy(m->path, sizeof m->path, keep);

    const unsigned char *sep = find(raw, len, "\r\n\r\n");
    size_t seplen = 4;
    if (!sep) {
        sep = find(raw, len, "\n\n");
        seplen = 2;
    }
    size_t headlen = sep ? (size_t)(sep - raw) : len;
    const unsigned char *rest = sep ? sep + seplen : raw + len;
    size_t restlen = (size_t)(raw + len - rest);

    /* Headers are ASCII/Latin-1. */
    char *head = to_utf8((const char *)raw, headlen);
    crlf_to_lf(head);
    int cap = 16;
    m->hdr = xcalloc((size_t)cap, sizeof(header_t));
    char *save = NULL;
    for (char *line = strtok_r(head, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        if ((line[0] == ' ' || line[0] == '\t') && m->nhdr) {
            header_t *h = &m->hdr[m->nhdr - 1];
            char *joined = xasprintf("%s %s", h->val, str_trim(line));
            free(h->val);
            h->val = joined;
            continue;
        }
        char *colon = strchr(line, ':');
        if (!colon) continue;
        *colon = 0;
        if (m->nhdr == cap) {
            cap *= 2;
            m->hdr = xrealloc(m->hdr, (size_t)cap * sizeof(header_t));
        }
        m->hdr[m->nhdr].key = xstrdup(str_trim(line));
        m->hdr[m->nhdr].val = xstrdup(str_trim(colon + 1));
        m->nhdr++;
    }
    free(head);

    long body_len = (long)restlen;
    const char *bl = msg_header(m, "Body");
    if (bl) {
        long v;
        if (str_to_int(bl, &v) == 0 && v >= 0 && (size_t)v <= restlen) body_len = v;
    }
    m->body = to_utf8((const char *)rest, (size_t)body_len);
    crlf_to_lf(m->body);

    size_t pos = (size_t)body_len;
    for (int i = 0; i < m->nhdr; i++) {
        if (strcasecmp(m->hdr[i].key, "File")) continue;
        char *spec = m->hdr[i].val;
        char *sp = strchr(spec, ' ');
        long size;
        char num[32];
        scopy(num, sizeof num, spec);
        if (sp && (size_t)(sp - spec) < sizeof num) num[sp - spec] = 0;
        if (str_to_int(num, &size) < 0 || size < 0) continue;
        if (pos + 2 <= restlen && rest[pos] == '\r' && rest[pos + 1] == '\n') pos += 2;
        size_t avail = pos < restlen ? restlen - pos : 0;
        size_t take = (size_t)size < avail ? (size_t)size : avail;
        m->att = xrealloc(m->att, (size_t)(m->natt + 1) * sizeof(attachment_t));
        attachment_t *a = &m->att[m->natt++];
        a->name = xstrdup(sp ? sp + 1 : "attachment");
        a->size = (size_t)size;
        a->len = take;
        a->data = xmalloc(take + 1);
        if (take) memcpy(a->data, rest + pos, take);
        pos += (size_t)size;
    }
    m->date = parse_date(msg_header(m, "Date"));
    return 0;
}

int msg_read(const char *path, message_t *m)
{
    size_t len;
    char *raw = read_file(path, &len);
    if (!raw) return -1;
    scopy(m->path, sizeof m->path, path);
    b2f_parse((unsigned char *)raw, len, m);
    free(raw);
    return 0;
}

void msg_free(message_t *m)
{
    for (int i = 0; i < m->nhdr; i++) {
        free(m->hdr[i].key);
        free(m->hdr[i].val);
    }
    for (int i = 0; i < m->natt; i++) {
        free(m->att[i].name);
        free(m->att[i].data);
    }
    free(m->hdr);
    free(m->att);
    free(m->body);
    m->hdr = NULL;
    m->att = NULL;
    m->body = NULL;
    m->nhdr = m->natt = 0;
}

const char *msg_header(const message_t *m, const char *name)
{
    for (int i = 0; i < m->nhdr; i++)
        if (!strcasecmp(m->hdr[i].key, name)) return m->hdr[i].val;
    return NULL;
}

const char *strip_smtp(const char *a)
{
    return starts_with_ci(a, "SMTP:") ? a + 5 : a;
}

char *msg_header_join(const message_t *m, const char *name)
{
    sbuf b;
    sb_init(&b);
    for (int i = 0; i < m->nhdr; i++) {
        if (strcasecmp(m->hdr[i].key, name)) continue;
        if (b.len) sb_puts(&b, ", ");
        sb_puts(&b, strip_smtp(m->hdr[i].val));
    }
    return sb_steal(&b);
}

const char *msg_subject(const message_t *m)
{
    const char *s = msg_header(m, "Subject");
    return s && *s ? s : "(no subject)";
}

const char *msg_sender(const message_t *m)
{
    const char *s = msg_header(m, "From");
    return s ? strip_smtp(s) : "";
}

const char *msg_mid(const message_t *m)
{
    const char *s = msg_header(m, "Mid");
    if (s) return s;
    const char *slash = strrchr(m->path, '/');
    return slash ? slash + 1 : m->path;
}

void msg_date_short(const message_t *m, char *buf, size_t n)
{
    if (!m->date) {
        scopy(buf, n, "--/-- --:--");
        return;
    }
    struct tm tm;
    gmtime_r(&m->date, &tm);
    strftime(buf, n, "%m/%d %H:%M", &tm);
}

char *msg_render(const message_t *m)
{
    sbuf b;
    sb_init(&b);
    char *to = msg_header_join(m, "To");
    char *cc = msg_header_join(m, "Cc");
    const char *date = msg_header(m, "Date");
    sb_printf(&b, "From: %s\nTo: %s\n", msg_sender(m), to);
    if (*cc) sb_printf(&b, "Cc: %s\n", cc);
    sb_printf(&b, "Date: %s\nSubj: %s\n--------------------\n", date ? date : "", msg_subject(m));
    sb_puts(&b, m->body);
    while (b.len && (b.s[b.len - 1] == '\n' || b.s[b.len - 1] == ' ')) b.s[--b.len] = 0;
    if (m->natt) {
        sb_puts(&b, "\n\nAttachments:");
        for (int i = 0; i < m->natt; i++)
            sb_printf(&b, "\n  %s (%zu B)", m->att[i].name, m->att[i].size);
    }
    free(to);
    free(cc);
    return sb_steal(&b);
}

char *msg_quote(const message_t *m)
{
    sbuf b;
    sb_init(&b);
    const char *date = msg_header(m, "Date");
    sb_printf(&b, "\n\nOn %s, %s wrote:", date ? date : "", msg_sender(m));
    char *body = xstrdup(m->body);
    char *p = body;
    while (*p) {
        char *nl = strchr(p, '\n');
        if (nl) *nl = 0;
        sb_printf(&b, "\n> %s", p);
        if (!nl) break;
        p = nl + 1;
    }
    sb_putc(&b, '\n');
    free(body);
    return sb_steal(&b);
}

void mbox_dir(const char *call, const char *folder, char *out, size_t n)
{
    char up[32];
    scopy(up, sizeof up, *call ? call : "NOCALL");
    str_upper(up);
    snprintf(out, n, "%s/%s/%s", path_pat_mbox(), up, folder);
}

int mbox_count(const char *call, const char *folder)
{
    char dir[ZL_PATH];
    mbox_dir(call, folder, dir, sizeof dir);
    DIR *d = opendir(dir);
    if (!d) return 0;
    int n = 0;
    struct dirent *e;
    while ((e = readdir(d)))
        if (ends_with(e->d_name, ".b2f")) n++;
    closedir(d);
    return n;
}

static int by_date_desc(const void *a, const void *b)
{
    const message_t *x = a, *y = b;
    if (x->date != y->date) return x->date < y->date ? 1 : -1;
    return strcmp(msg_mid(y), msg_mid(x));
}

int mbox_list(const char *call, const char *folder, msglist_t *out)
{
    char dir[ZL_PATH], path[ZL_PATH];
    out->v = NULL;
    out->n = 0;
    mbox_dir(call, folder, dir, sizeof dir);
    DIR *d = opendir(dir);
    if (!d) return 0;
    int cap = 0;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (!ends_with(e->d_name, ".b2f")) continue;
        if (out->n == cap) {
            cap = cap ? cap * 2 : 16;
            out->v = xrealloc(out->v, (size_t)cap * sizeof(message_t));
        }
        path_join(path, sizeof path, dir, e->d_name);
        memset(&out->v[out->n], 0, sizeof(message_t));
        if (msg_read(path, &out->v[out->n]) == 0) out->n++;
    }
    closedir(d);
    if (out->n) qsort(out->v, (size_t)out->n, sizeof(message_t), by_date_desc);
    return out->n;
}

void msglist_free(msglist_t *l)
{
    for (int i = 0; i < l->n; i++) msg_free(&l->v[i]);
    free(l->v);
    l->v = NULL;
    l->n = 0;
}

int mbox_move(message_t *m, const char *call, const char *folder)
{
    char dir[ZL_PATH], dest[ZL_PATH];
    mbox_dir(call, folder, dir, sizeof dir);
    if (mkdirs(dir, 0755) < 0) return -1;
    const char *base = strrchr(m->path, '/');
    path_join(dest, sizeof dest, dir, base ? base + 1 : m->path);
    if (rename(m->path, dest) < 0) return -1;
    scopy(m->path, sizeof m->path, dest);
    return 0;
}

int mbox_delete(message_t *m) { return unlink(m->path); }

int msg_save_attachments(const message_t *m, const char *dir)
{
    char path[ZL_PATH];
    int saved = 0;
    if (mkdirs(dir, 0755) < 0) return -1;
    for (int i = 0; i < m->natt; i++) {
        const char *name = strrchr(m->att[i].name, '/');
        name = name ? name + 1 : m->att[i].name;
        if (!*name || !strcmp(name, ".") || !strcmp(name, "..")) name = "attachment";
        path_join(path, sizeof path, dir, name);
        if (write_file(path, (const char *)m->att[i].data, m->att[i].len, 0644) == 0) saved++;
    }
    return saved;
}
