#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pat.h"
#include "zl.h"

/* ---- folder -------------------------------------------------------- */

typedef struct {
    screen_t s;
    char folder[16];
    msglist_t msgs;
    listpos_t p;
    pager_t preview;
} folder_t;

static void folder_reload(folder_t *f)
{
    msglist_free(&f->msgs);
    mbox_list(zl_call(), f->folder, &f->msgs);
    list_fix(&f->p, f->msgs.n, 1000);
}

static void folder_row(folder_t *f, int i, char *label, size_t n, char *date, size_t dn)
{
    message_t *m = &f->msgs.v[i];
    int outgoing = !strcmp(f->folder, "out") || !strcmp(f->folder, "sent");
    char *who = outgoing ? msg_header_join(m, "To") : xstrdup(msg_sender(m));
    snprintf(label, n, "%-10.10s %s", who, msg_subject(m));
    free(who);
    char d[24];
    msg_date_short(m, d, sizeof d);
    scopy(date, dn, d);
    if (!ui_large()) date[5] = 0; /* compact: MM/DD only */
}

static void folder_draw(screen_t *s, WINDOW *w, int h, int wd)
{
    folder_t *f = (folder_t *)s;
    if (!f->msgs.n) {
        put(w, 1, 1, "No messages.", A(C_DIM, 0), wd - 2);
        if (!strcmp(f->folder, "in")) put(w, 2, 1, "Use Connect to fetch mail.", A(C_DIM, 0), wd - 2);
        return;
    }
    int lh = h, lw = wd, px = 0, py = 0, pw = 0, ph = 0;
    if (ui_large()) {
        if (wd >= 100) { /* side by side */
            lw = wd * 45 / 100;
            px = lw + 1;
            pw = wd - px;
            ph = h;
            vline_at(w, 0, lw, h);
        } else { /* stacked */
            lh = h / 3 > 4 ? h / 3 : 4;
            py = lh + 1;
            ph = h - py;
            pw = wd;
            hline_at(w, lh, 0, wd);
        }
    }
    list_fix(&f->p, f->msgs.n, lh);
    char label[256], date[24];
    for (int r = 0; r < lh && f->p.top + r < f->msgs.n; r++) {
        int i = f->p.top + r;
        folder_row(f, i, label, sizeof label, date, sizeof date);
        draw_row(w, r, 0, lw, label, date, A(C_DIM, 0), i == f->p.sel);
    }
    if (ph > 0) {
        char *text = msg_render(&f->msgs.v[f->p.sel]);
        f->preview.offset = 0;
        pager_draw(&f->preview, w, py, px + (px ? 1 : 0), ph, pw - (px ? 1 : 0), text);
        free(text);
    }
}

static void folder_right(screen_t *s, char *buf, size_t n)
{
    folder_t *f = (folder_t *)s;
    snprintf(buf, n, "%d msg", f->msgs.n);
}

static int folder_key(screen_t *s, int k)
{
    folder_t *f = (folder_t *)s;
    int h, w;
    ui_main_size(&h, &w);
    if (!f->msgs.n) return 0;
    if (list_nav(&f->p, f->msgs.n, k, h)) return 1;
    message_t *m = &f->msgs.v[f->p.sel];
    if (key_enter(k)) {
        ui_push(message_new(m->path, f->folder));
    } else if (k == 'd') {
        char q[200];
        snprintf(q, sizeof q, "Delete '%s'?", msg_subject(m));
        if (ui_confirm(q, NULL)) {
            mbox_delete(m);
            ui_notify("Deleted");
            folder_reload(f);
            zl_refresh();
        }
    } else if (k == 'a') {
        if (strcmp(f->folder, "archive") != 0) {
            mbox_move(m, zl_call(), "archive");
            ui_notify("Archived");
            folder_reload(f);
            zl_refresh();
        }
    } else if (k == 'r') {
        folder_reload(f);
    } else {
        return 0;
    }
    return 1;
}

static void folder_show(screen_t *s) { folder_reload((folder_t *)s); }

static void folder_destroy(screen_t *s)
{
    folder_t *f = (folder_t *)s;
    msglist_free(&f->msgs);
    pager_free(&f->preview);
    free(f);
}

screen_t *folder_new(const char *folder)
{
    folder_t *f = xcalloc(1, sizeof *f);
    screen_init(&f->s, folder_title(folder), "Enter:read d:del a:archive esc:back");
    scopy(f->folder, sizeof f->folder, folder);
    pager_init(&f->preview, 0);
    f->s.draw = folder_draw;
    f->s.key = folder_key;
    f->s.show = folder_show;
    f->s.right = folder_right;
    f->s.destroy = folder_destroy;
    return &f->s;
}

/* ---- message ------------------------------------------------------- */

typedef struct {
    screen_t s;
    message_t m;
    char folder[16];
    pager_t p;
    char *text;
} msgview_t;

static void mv_draw(screen_t *s, WINDOW *w, int h, int wd)
{
    msgview_t *v = (msgview_t *)s;
    pager_draw(&v->p, w, 0, 0, h, wd, v->text);
}

static int mv_key(screen_t *s, int k)
{
    msgview_t *v = (msgview_t *)s;
    message_t *m = &v->m;
    int h, w;
    ui_main_size(&h, &w);
    if (pager_key(&v->p, k, h)) return 1;
    if (k == 'r') {
        const char *subj = msg_subject(m);
        char *re = starts_with_ci(subj, "re:") ? xstrdup(subj) : xasprintf("Re: %s", subj);
        char *body = msg_quote(m);
        ui_push(compose_new(msg_sender(m), re, body));
        free(re);
        free(body);
    } else if (k == 'f') {
        char *subj = xasprintf("Fwd: %s", msg_subject(m));
        char *body = xasprintf("\n\n---- Forwarded message ----\n%s\n", v->text);
        ui_push(compose_new("", subj, body));
        free(subj);
        free(body);
    } else if (k == 'a' && strcmp(v->folder, "archive") != 0) {
        mbox_move(m, zl_call(), "archive");
        zl_refresh();
        ui_notify("Archived");
        ui_pop();
    } else if (k == 'd') {
        if (ui_confirm("Delete this message?", NULL)) {
            mbox_delete(m);
            zl_refresh();
            ui_notify("Deleted");
            ui_pop();
        }
    } else if (k == 's') {
        if (!m->natt) {
            ui_notify("No attachments");
        } else {
            const char *home = getenv("HOME");
            char dir[ZL_PATH];
            snprintf(dir, sizeof dir, "%s/zerolink-attachments/%s", home ? home : "/tmp", msg_mid(m));
            int n = msg_save_attachments(m, dir);
            char t[ZL_PATH + 64];
            snprintf(t, sizeof t, "Saved %d file(s) to %s", n, dir);
            ui_message(t, NULL);
        }
    } else {
        return 0;
    }
    return 1;
}

static void mv_destroy(screen_t *s)
{
    msgview_t *v = (msgview_t *)s;
    msg_free(&v->m);
    pager_free(&v->p);
    free(v->text);
    free(v);
}

screen_t *message_new(const char *path, const char *folder)
{
    msgview_t *v = xcalloc(1, sizeof *v);
    if (msg_read(path, &v->m) < 0) v->m.body = xstrdup("(could not read message)");
    char title[64];
    scopy(title, sizeof title, msg_subject(&v->m));
    screen_init(&v->s, title, "r:reply f:fwd a:arch d:del s:save");
    scopy(v->folder, sizeof v->folder, folder);
    pager_init(&v->p, 0);
    v->text = msg_render(&v->m);
    v->s.draw = mv_draw;
    v->s.key = mv_key;
    v->s.destroy = mv_destroy;
    return &v->s;
}

/* ---- compose ------------------------------------------------------- */

typedef struct {
    screen_t s;
    char *to, *cc, *subject, *body;
    int p2p;
    listpos_t p;
} compose_t;

static void set_owned(char **slot, char *v)
{
    if (!v) return;
    free(*slot);
    *slot = xstrdup(str_trim(v));
    free(v);
}

static void c_to(screen_t *s, char *b, size_t n) { scopy(b, n, *((compose_t *)s)->to ? ((compose_t *)s)->to : "<required>"); }
static void c_cc(screen_t *s, char *b, size_t n) { scopy(b, n, ((compose_t *)s)->cc); }
static void c_subj(screen_t *s, char *b, size_t n) { scopy(b, n, ((compose_t *)s)->subject); }
static void c_p2p(screen_t *s, char *b, size_t n) { scopy(b, n, ((compose_t *)s)->p2p ? "yes" : "no"); }

static void c_body(screen_t *s, char *b, size_t n)
{
    compose_t *c = (compose_t *)s;
    const char *p = c->body;
    while (*p == '\n' || *p == ' ') p++;
    if (!*p) {
        scopy(b, n, "<empty>");
        return;
    }
    char first[128];
    snprintf(first, sizeof first, "%.*s", (int)strcspn(p, "\n"), p);
    snprintf(b, n, "%zuch %s", strlen(c->body), first);
}

static void e_to(screen_t *s) { compose_t *c = (compose_t *)s; set_owned(&c->to, ui_prompt("To (call or email)", c->to, 0)); }
static void e_cc(screen_t *s) { compose_t *c = (compose_t *)s; set_owned(&c->cc, ui_prompt("Cc", c->cc, 0)); }
static void e_subj(screen_t *s) { compose_t *c = (compose_t *)s; set_owned(&c->subject, ui_prompt("Subject", c->subject, 0)); }
static void e_p2p(screen_t *s) { ((compose_t *)s)->p2p ^= 1; }

static void e_body(screen_t *s)
{
    compose_t *c = (compose_t *)s;
    char *t = ui_edit("Message body", c->body);
    if (t) {
        free(c->body);
        c->body = t;
    }
}

static void post(screen_t *s)
{
    compose_t *c = (compose_t *)s;
    strv to, cc;
    sv_init(&to);
    sv_init(&cc);
    split_addresses(c->to, &to);
    split_addresses(c->cc, &cc);
    if (!to.n) {
        ui_message("Add at least one recipient.", NULL);
    } else {
        const char *p = c->body;
        while (*p == ' ' || *p == '\n') p++;
        if (*p || ui_confirm("Body is empty. Post anyway?", NULL)) {
            zl_save(); /* Pat posts as the current callsign */
            char msg[256];
            if (pat_compose(&to, c->subject, c->body, &cc, c->p2p, msg, sizeof msg) == 0) {
                zl_refresh();
                ui_notify("Posted to outbox. Connect to send.");
                sv_free(&to);
                sv_free(&cc);
                ui_pop();
                return;
            }
            ui_message(msg, "Compose failed");
        }
    }
    sv_free(&to);
    sv_free(&cc);
}

static const field_t COMPOSE_FIELDS[] = {
    {"To", c_to, e_to, NULL},
    {"Cc", c_cc, e_cc, NULL},
    {"Subj", c_subj, e_subj, NULL},
    {"Body", c_body, e_body, NULL},
    {"P2P only", c_p2p, e_p2p, NULL},
    {">> Post to outbox", NULL, post, NULL},
};
#define NCOMPOSE ((int)(sizeof COMPOSE_FIELDS / sizeof COMPOSE_FIELDS[0]))

static void compose_draw(screen_t *s, WINDOW *w, int h, int wd)
{
    compose_t *c = (compose_t *)s;
    if (!ui_large()) {
        form_draw(s, COMPOSE_FIELDS, NCOMPOSE, &c->p, w, 0, 0, h, wd);
        return;
    }
    /* Large layout: the form on top, the body text below. */
    form_draw(s, COMPOSE_FIELDS, NCOMPOSE, &c->p, w, 0, 0, NCOMPOSE, wd);
    hline_at(w, NCOMPOSE, 0, wd);
    strv lines;
    sv_init(&lines);
    wrap_text(c->body, wd - 1, &lines);
    for (int i = 0; i < lines.n && NCOMPOSE + 1 + i < h; i++) put(w, NCOMPOSE + 1 + i, 0, lines.v[i], A_NORMAL, wd);
    sv_free(&lines);
}

static int compose_key(screen_t *s, int k)
{
    compose_t *c = (compose_t *)s;
    if (k == 'p') {
        post(s);
        return 1;
    }
    if (form_key(s, COMPOSE_FIELDS, NCOMPOSE, &c->p, k)) return 1;
    if (key_back(k) && k != K_FN(KEY_LEFT) && (*c->body || *c->subject)) {
        if (ui_confirm("Discard this message?", NULL)) ui_pop();
        return 1;
    }
    return 0;
}

static void compose_destroy(screen_t *s)
{
    compose_t *c = (compose_t *)s;
    free(c->to);
    free(c->cc);
    free(c->subject);
    free(c->body);
    free(c);
}

screen_t *compose_new(const char *to, const char *subject, const char *body)
{
    compose_t *c = xcalloc(1, sizeof *c);
    screen_init(&c->s, "Compose", "Enter:edit  p:post  esc:back");
    c->to = xstrdup(to);
    c->cc = xstrdup("");
    c->subject = xstrdup(subject);
    c->body = xstrdup(body);
    c->s.draw = compose_draw;
    c->s.key = compose_key;
    c->s.destroy = compose_destroy;
    return &c->s;
}
