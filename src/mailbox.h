/* Pat's on-disk mailbox: ~/.local/share/pat/mailbox/<CALL>/{in,out,sent,archive}
 * holding Winlink B2F files: CRLF headers, blank line, `Body:` bytes of
 * text, then each `File:` attachment's bytes. */
#ifndef ZL_MAILBOX_H
#define ZL_MAILBOX_H

#include <stddef.h>
#include <time.h>

#include "util.h"

typedef struct {
    char *key, *val;
} header_t;

typedef struct {
    char *name;
    size_t size; /* declared in the File: header */
    size_t len;  /* bytes actually present in the file */
    unsigned char *data;
} attachment_t;

typedef struct {
    char path[ZL_PATH];
    header_t *hdr;
    int nhdr;
    char *body; /* UTF-8, LF line endings */
    attachment_t *att;
    int natt;
    time_t date; /* 0 if unparseable */
} message_t;

typedef struct {
    message_t *v;
    int n;
} msglist_t;

extern const char *const FOLDERS[4];
const char *folder_title(const char *folder);

int b2f_parse(const unsigned char *raw, size_t len, message_t *m);
int msg_read(const char *path, message_t *m);
void msg_free(message_t *m);
const char *msg_header(const message_t *m, const char *name);
/* Join all values of a header (SMTP: stripped) with ", ". malloc'd. */
char *msg_header_join(const message_t *m, const char *name);
const char *msg_subject(const message_t *m);
const char *msg_sender(const message_t *m);
const char *msg_mid(const message_t *m);
void msg_date_short(const message_t *m, char *buf, size_t n);
const char *strip_smtp(const char *addr);
char *msg_render(const message_t *m); /* headers + body for display */
char *msg_quote(const message_t *m);  /* body for a reply */

void mbox_dir(const char *call, const char *folder, char *out, size_t n);
int mbox_count(const char *call, const char *folder);
int mbox_list(const char *call, const char *folder, msglist_t *out);
void msglist_free(msglist_t *l);
int mbox_move(message_t *m, const char *call, const char *folder);
int mbox_delete(message_t *m);
/* Save attachments to dir; returns how many were written. */
int msg_save_attachments(const message_t *m, const char *dir);

/* Convert text to valid UTF-8 (Latin-1 fallback). malloc'd. */
char *to_utf8(const char *data, size_t len);

#endif
