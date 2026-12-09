#define _GNU_SOURCE
#include "util.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static void oom(void)
{
    fputs("zerolink: out of memory\n", stderr);
    abort();
}

void *xmalloc(size_t n)
{
    void *p = malloc(n ? n : 1);
    if (!p) oom();
    return p;
}

void *xcalloc(size_t n, size_t sz)
{
    void *p = calloc(n ? n : 1, sz ? sz : 1);
    if (!p) oom();
    return p;
}

void *xrealloc(void *p, size_t n)
{
    p = realloc(p, n ? n : 1);
    if (!p) oom();
    return p;
}

char *xstrdup(const char *s)
{
    return xstrndup(s ? s : "", strlen(s ? s : ""));
}

char *xstrndup(const char *s, size_t n)
{
    char *p = xmalloc(n + 1);
    memcpy(p, s, n);
    p[n] = 0;
    return p;
}

char *xasprintf(const char *fmt, ...)
{
    va_list ap;
    char *out;
    va_start(ap, fmt);
    if (vasprintf(&out, fmt, ap) < 0) oom();
    va_end(ap);
    return out;
}

/* ---- sbuf ---------------------------------------------------------- */

void sb_init(sbuf *b)
{
    b->cap = 64;
    b->len = 0;
    b->s = xmalloc(b->cap);
    b->s[0] = 0;
}

void sb_free(sbuf *b)
{
    free(b->s);
    b->s = NULL;
    b->len = b->cap = 0;
}

void sb_clear(sbuf *b)
{
    b->len = 0;
    if (b->s) b->s[0] = 0;
}

static void sb_grow(sbuf *b, size_t extra)
{
    if (!b->s) sb_init(b);
    if (b->len + extra + 1 <= b->cap) return;
    while (b->len + extra + 1 > b->cap) b->cap *= 2;
    b->s = xrealloc(b->s, b->cap);
}

void sb_putn(sbuf *b, const char *s, size_t n)
{
    sb_grow(b, n);
    memcpy(b->s + b->len, s, n);
    b->len += n;
    b->s[b->len] = 0;
}

void sb_puts(sbuf *b, const char *s) { sb_putn(b, s, strlen(s)); }
void sb_putc(sbuf *b, char c) { sb_putn(b, &c, 1); }

void sb_printf(sbuf *b, const char *fmt, ...)
{
    va_list ap, ap2;
    va_start(ap, fmt);
    va_copy(ap2, ap);
    int n = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    if (n > 0) {
        sb_grow(b, (size_t)n);
        vsnprintf(b->s + b->len, (size_t)n + 1, fmt, ap2);
        b->len += (size_t)n;
    }
    va_end(ap2);
}

char *sb_steal(sbuf *b)
{
    if (!b->s) sb_init(b);
    char *s = b->s;
    b->s = NULL;
    b->len = b->cap = 0;
    return s;
}

/* ---- strv ---------------------------------------------------------- */

void sv_init(strv *a)
{
    a->n = 0;
    a->cap = 8;
    a->v = xcalloc((size_t)a->cap + 1, sizeof(char *));
}

void sv_free(strv *a)
{
    if (!a->v) return;
    for (int i = 0; i < a->n; i++) free(a->v[i]);
    free(a->v);
    a->v = NULL;
    a->n = a->cap = 0;
}

void sv_clear(strv *a)
{
    if (!a->v) {
        sv_init(a);
        return;
    }
    for (int i = 0; i < a->n; i++) free(a->v[i]);
    a->n = 0;
    a->v[0] = NULL;
}

void sv_take(strv *a, char *s)
{
    if (!a->v) sv_init(a);
    if (a->n + 1 >= a->cap) {
        a->cap *= 2;
        a->v = xrealloc(a->v, ((size_t)a->cap + 1) * sizeof(char *));
    }
    a->v[a->n++] = s;
    a->v[a->n] = NULL;
}

void sv_push(strv *a, const char *s) { sv_take(a, xstrdup(s)); }

void sv_pushf(strv *a, const char *fmt, ...)
{
    va_list ap;
    char *s;
    va_start(ap, fmt);
    if (vasprintf(&s, fmt, ap) < 0) oom();
    va_end(ap);
    sv_take(a, s);
}

void sv_pop_front(strv *a, int count)
{
    if (count <= 0 || !a->v) return;
    if (count > a->n) count = a->n;
    for (int i = 0; i < count; i++) free(a->v[i]);
    memmove(a->v, a->v + count, (size_t)(a->n - count + 1) * sizeof(char *));
    a->n -= count;
}

char *sv_join(const strv *a, const char *sep)
{
    sbuf b;
    sb_init(&b);
    for (int i = 0; i < a->n; i++) {
        if (i) sb_puts(&b, sep);
        sb_puts(&b, a->v[i]);
    }
    return sb_steal(&b);
}

char *sv_shell_join(const strv *a)
{
    sbuf b;
    sb_init(&b);
    for (int i = 0; i < a->n; i++) {
        const char *s = a->v[i];
        if (i) sb_putc(&b, ' ');
        if (*s && !strpbrk(s, " \t\"'\\$`;&|<>*?()[]{}")) {
            sb_puts(&b, s);
            continue;
        }
        sb_putc(&b, '\'');
        for (; *s; s++) {
            if (*s == '\'') sb_puts(&b, "'\\''");
            else sb_putc(&b, *s);
        }
        sb_putc(&b, '\'');
    }
    return sb_steal(&b);
}

int shell_split(const char *s, strv *out)
{
    sbuf cur;
    int in_tok = 0;
    char quote = 0;
    sb_init(&cur);
    for (; s && *s; s++) {
        char c = *s;
        if (quote) {
            if (c == quote) quote = 0;
            else if (c == '\\' && quote == '"' && s[1]) sb_putc(&cur, *++s);
            else sb_putc(&cur, c);
        } else if (c == '\'' || c == '"') {
            quote = c;
            in_tok = 1;
        } else if (c == '\\' && s[1]) {
            sb_putc(&cur, *++s);
            in_tok = 1;
        } else if (isspace((unsigned char)c)) {
            if (in_tok) {
                sv_push(out, cur.s);
                sb_clear(&cur);
                in_tok = 0;
            }
        } else {
            sb_putc(&cur, c);
            in_tok = 1;
        }
    }
    if (in_tok) sv_push(out, cur.s);
    sb_free(&cur);
    return quote ? -1 : 0;
}

int split_addresses(const char *s, strv *out)
{
    const char *p = s;
    int count = 0;
    while (p && *p) {
        while (*p && (isspace((unsigned char)*p) || *p == ',' || *p == ';')) p++;
        const char *start = p;
        while (*p && !isspace((unsigned char)*p) && *p != ',' && *p != ';') p++;
        if (p > start) {
            sv_take(out, xstrndup(start, (size_t)(p - start)));
            count++;
        }
    }
    return count;
}

/* ---- strings ------------------------------------------------------- */

void scopy(char *dst, size_t n, const char *src)
{
    if (!n) return;
    size_t l = src ? strlen(src) : 0;
    if (l >= n) l = n - 1;
    if (l) memcpy(dst, src, l);
    dst[l] = 0;
}

char *str_trim(char *s)
{
    while (isspace((unsigned char)*s)) s++;
    size_t l = strlen(s);
    while (l && isspace((unsigned char)s[l - 1])) s[--l] = 0;
    return s;
}

void str_upper(char *s)
{
    for (; *s; s++) *s = (char)toupper((unsigned char)*s);
}

int starts_with(const char *s, const char *p) { return strncmp(s, p, strlen(p)) == 0; }
int starts_with_ci(const char *s, const char *p) { return strncasecmp(s, p, strlen(p)) == 0; }

int ends_with(const char *s, const char *suf)
{
    size_t a = strlen(s), b = strlen(suf);
    return a >= b && strcmp(s + a - b, suf) == 0;
}

int str_to_int(const char *s, long *out)
{
    char *end;
    if (!s) return -1;
    while (isspace((unsigned char)*s)) s++;
    if (!*s) return -1;
    errno = 0;
    long v = strtol(s, &end, 10);
    while (isspace((unsigned char)*end)) end++;
    if (errno || *end) return -1;
    *out = v;
    return 0;
}

/* ---- files --------------------------------------------------------- */

char *read_file(const char *path, size_t *len)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return NULL;
    sbuf b;
    sb_init(&b);
    char tmp[8192];
    ssize_t r;
    while ((r = read(fd, tmp, sizeof tmp)) > 0) sb_putn(&b, tmp, (size_t)r);
    close(fd);
    if (r < 0) {
        sb_free(&b);
        return NULL;
    }
    if (len) *len = b.len;
    return sb_steal(&b);
}

static int write_all(int fd, const char *data, size_t len)
{
    while (len) {
        ssize_t w = write(fd, data, len);
        if (w < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        data += w;
        len -= (size_t)w;
    }
    return 0;
}

int write_file(const char *path, const char *data, size_t len, int mode)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, mode);
    if (fd < 0) return -1;
    int rc = write_all(fd, data, len);
    if (close(fd) < 0) rc = -1;
    return rc;
}

int write_file_atomic(const char *path, const char *data, size_t len, int mode)
{
    char tmp[ZL_PATH];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    if (mkdirs_for(path, 0755) < 0) return -1;
    if (write_file(tmp, data, len, mode) < 0) return -1;
    chmod(tmp, (mode_t)mode);
    if (rename(tmp, path) < 0) {
        unlink(tmp);
        return -1;
    }
    return 0;
}

int mkdirs(const char *path, int mode)
{
    char buf[ZL_PATH];
    scopy(buf, sizeof buf, path);
    for (char *p = buf + 1; *p; p++) {
        if (*p != '/') continue;
        *p = 0;
        if (mkdir(buf, (mode_t)mode) < 0 && errno != EEXIST) return -1;
        *p = '/';
    }
    if (mkdir(buf, (mode_t)mode) < 0 && errno != EEXIST) return -1;
    return 0;
}

int mkdirs_for(const char *file, int mode)
{
    char buf[ZL_PATH];
    scopy(buf, sizeof buf, file);
    char *slash = strrchr(buf, '/');
    if (!slash || slash == buf) return 0;
    *slash = 0;
    return mkdirs(buf, mode);
}

int is_file(const char *p)
{
    struct stat st;
    return stat(p, &st) == 0 && S_ISREG(st.st_mode);
}

int is_dir(const char *p)
{
    struct stat st;
    return stat(p, &st) == 0 && S_ISDIR(st.st_mode);
}

int is_exec(const char *p) { return is_file(p) && access(p, X_OK) == 0; }

void path_join(char *out, size_t n, const char *a, const char *b)
{
    snprintf(out, n, "%s/%s", a, b);
}

char *which(const char *name)
{
    char buf[ZL_PATH];
    if (strchr(name, '/')) return is_exec(name) ? xstrdup(name) : NULL;
    const char *path = getenv("PATH");
    char *copy = xstrdup(path ? path : "");
    char *save = NULL;
    for (char *dir = strtok_r(copy, ":", &save); dir; dir = strtok_r(NULL, ":", &save)) {
        path_join(buf, sizeof buf, *dir ? dir : ".", name);
        if (is_exec(buf)) {
            free(copy);
            return xstrdup(buf);
        }
    }
    free(copy);
    /* Source builds land here; it may be missing from a minimal PATH. */
    static const char *extra[] = {"/usr/local/bin", "/usr/bin", NULL};
    for (int i = 0; extra[i]; i++) {
        path_join(buf, sizeof buf, extra[i], name);
        if (is_exec(buf)) return xstrdup(buf);
    }
    return NULL;
}

/* ---- processes ----------------------------------------------------- */

int run_capture(char *const argv[], const char *input, char **out, int timeout_ms)
{
    int outp[2], inp[2] = {-1, -1};
    if (out) *out = NULL;
    if (pipe2(outp, O_CLOEXEC) < 0) return 127;
    if (input && pipe2(inp, O_CLOEXEC) < 0) {
        close(outp[0]);
        close(outp[1]);
        return 127;
    }
    pid_t pid = fork();
    if (pid < 0) return 127;
    if (pid == 0) {
        setpgid(0, 0);
        int devnull = open("/dev/null", O_RDONLY);
        dup2(input ? inp[0] : devnull, 0);
        dup2(outp[1], 1);
        dup2(outp[1], 2);
        execvp(argv[0], argv);
        fprintf(stderr, "%s: not found\n", argv[0]);
        _exit(127);
    }
    close(outp[1]);
    if (input) {
        close(inp[0]);
        signal(SIGPIPE, SIG_IGN);
        write_all(inp[1], input, strlen(input));
        close(inp[1]);
    }
    sbuf b;
    sb_init(&b);
    long long deadline = now_ms() + timeout_ms;
    int timed_out = 0;
    for (;;) {
        long long left = deadline - now_ms();
        if (left <= 0) {
            timed_out = 1;
            break;
        }
        struct pollfd p = {outp[0], POLLIN, 0};
        int r = poll(&p, 1, (int)left);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) {
            timed_out = r == 0;
            break;
        }
        char tmp[4096];
        ssize_t n = read(outp[0], tmp, sizeof tmp);
        if (n <= 0) break;
        if (b.len < 1 << 20) sb_putn(&b, tmp, (size_t)n);
    }
    close(outp[0]);
    int status = 0;
    if (timed_out) {
        kill(-pid, SIGKILL);
        waitpid(pid, &status, 0);
        status = 124;
    } else {
        while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
        status = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
    }
    if (out) *out = sb_steal(&b);
    else sb_free(&b);
    return status;
}

long long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

int net_tcp_listening(const char *text, int port)
{
    /* "  0: 0100007F:2153 00000000:0000 0A ..." local address, remote, state */
    for (const char *l = text; l && *l; l = strchr(l, '\n') ? strchr(l, '\n') + 1 : NULL) {
        char local[80], remote[80];
        unsigned st, p;
        if (sscanf(l, " %*[0-9]: %79s %79s %x", local, remote, &st) != 3) continue;
        const char *colon = strrchr(local, ':');
        if (colon && sscanf(colon + 1, "%x", &p) == 1 && (int)p == port && st == 0x0A) return 1;
    }
    return 0;
}

int port_listening(int port)
{
    static const char *const files[] = {"/proc/net/tcp", "/proc/net/tcp6"};
    for (int i = 0; i < 2; i++) {
        char *t = read_file(files[i], NULL);
        int yes = t && net_tcp_listening(t, port);
        free(t);
        if (yes) return 1;
    }
    return 0;
}

int port_open(int port, int timeout_ms)
{
    int fd = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) return 0;
    struct sockaddr_in a = {0};
    a.sin_family = AF_INET;
    a.sin_port = htons((unsigned short)port);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int ok = 0;
    if (connect(fd, (struct sockaddr *)&a, sizeof a) == 0) {
        ok = 1;
    } else if (errno == EINPROGRESS) {
        struct pollfd p = {fd, POLLOUT, 0};
        if (poll(&p, 1, timeout_ms) == 1) {
            int err = 0;
            socklen_t l = sizeof err;
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &l);
            ok = err == 0;
        }
    }
    close(fd);
    return ok;
}
