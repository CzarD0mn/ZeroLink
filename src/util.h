/* Small helpers: growable strings, string vectors, files, child processes. */
#ifndef ZL_UTIL_H
#define ZL_UTIL_H

#include <stddef.h>
#include <sys/types.h>

#define ZL_PATH 4096

void *xmalloc(size_t n);
void *xcalloc(size_t n, size_t sz);
void *xrealloc(void *p, size_t n);
char *xstrdup(const char *s);
char *xstrndup(const char *s, size_t n);
char *xasprintf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

/* Growable, always NUL-terminated byte string. */
typedef struct {
    char *s;
    size_t len, cap;
} sbuf;

void sb_init(sbuf *b);
void sb_free(sbuf *b);
void sb_clear(sbuf *b);
void sb_putn(sbuf *b, const char *s, size_t n);
void sb_puts(sbuf *b, const char *s);
void sb_putc(sbuf *b, char c);
void sb_printf(sbuf *b, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
char *sb_steal(sbuf *b); /* returns the buffer (never NULL) and resets b */

/* Vector of owned strings, NULL-terminated so it can be an argv. */
typedef struct {
    char **v;
    int n, cap;
} strv;

void sv_init(strv *a);
void sv_free(strv *a);
void sv_clear(strv *a);
void sv_push(strv *a, const char *s);
void sv_pushf(strv *a, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
void sv_take(strv *a, char *s); /* push without copying */
void sv_pop_front(strv *a, int count);
char *sv_join(const strv *a, const char *sep);
char *sv_shell_join(const strv *a); /* for display: quotes args with spaces */
int shell_split(const char *s, strv *out); /* simple shlex: quotes and backslashes */
int split_addresses(const char *s, strv *out); /* "a, b;c" -> a b c */

/* Strings */
void scopy(char *dst, size_t n, const char *src);
char *str_trim(char *s); /* in place, returns s advanced past leading space */
void str_upper(char *s);
int starts_with(const char *s, const char *prefix);
int starts_with_ci(const char *s, const char *prefix);
int ends_with(const char *s, const char *suffix);
int str_to_int(const char *s, long *out);

/* Files */
char *read_file(const char *path, size_t *len); /* NUL-terminated, NULL on error */
int write_file(const char *path, const char *data, size_t len, int mode);
int write_file_atomic(const char *path, const char *data, size_t len, int mode);
int mkdirs(const char *path, int mode);
int mkdirs_for(const char *file, int mode); /* parent directory of file */
int is_file(const char *path);
int is_dir(const char *path);
int is_exec(const char *path);
char *which(const char *name); /* malloc'd path or NULL */
void path_join(char *out, size_t n, const char *a, const char *b);

/* Run argv, capture stdout+stderr (up to a limit), stdin from `input`
 * (or /dev/null). Returns exit status, 124 on timeout, 127 if not found. */
int run_capture(char *const argv[], const char *input, char **out, int timeout_ms);

/* Monotonic milliseconds. */
long long now_ms(void);

/* Is a TCP port on 127.0.0.1 accepting connections? */
int port_open(int port, int timeout_ms);
/* Is a TCP port in the LISTEN state (from /proc/net/tcp and tcp6)? Checks
 * without connecting: a modem's single host port (ardopcf's, Mercury's)
 * takes any new connection as its host and drops Pat's. */
int port_listening(int port);
int net_tcp_listening(const char *proc_net_tcp, int port); /* parser, tested */

#endif
