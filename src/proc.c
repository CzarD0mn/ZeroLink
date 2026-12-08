#define _GNU_SOURCE
#include "proc.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

int proc_spawn(proc_t *p, char *const argv[], const char *log_path)
{
    memset(p, 0, sizeof *p);
    p->in_fd = p->out_fd = -1;
    p->max_lines = 2000;
    sv_init(&p->lines);
    sb_init(&p->partial);
    int in[2], out[2];
    if (pipe2(in, O_CLOEXEC) < 0) return -1;
    if (pipe2(out, O_CLOEXEC) < 0) {
        close(in[0]);
        close(in[1]);
        return -1;
    }
    pid_t pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        setpgid(0, 0);
        signal(SIGPIPE, SIG_DFL);
        signal(SIGINT, SIG_DFL);
        dup2(in[0], 0);
        dup2(out[1], 1);
        dup2(out[1], 2);
        execvp(argv[0], argv);
        const char *msg = "exec failed: ";
        if (write(2, msg, strlen(msg)) < 0 || write(2, argv[0], strlen(argv[0])) < 0) {}
        _exit(127);
    }
    setpgid(pid, pid);
    close(in[0]);
    close(out[1]);
    p->pid = pid;
    p->in_fd = in[1];
    p->out_fd = out[0];
    fcntl(p->out_fd, F_SETFL, O_NONBLOCK);
    if (log_path) p->log = fopen(log_path, "a");
    return 0;
}

void proc_feed(proc_t *p, const char *data, size_t n)
{
    if (p->log) {
        fwrite(data, 1, n, p->log);
        fflush(p->log);
    }
    for (size_t i = 0; i < n; i++) {
        char ch = data[i];
        if (ch == '\r') {
            if (i + 1 < n && data[i + 1] == '\n') continue;
            ch = '\n';
        }
        if (ch == '\n') {
            sv_take(&p->lines, sb_steal(&p->partial));
            sb_init(&p->partial);
        } else {
            sb_putc(&p->partial, ch);
        }
    }
    if (p->lines.n > p->max_lines) sv_pop_front(&p->lines, p->lines.n - p->max_lines);
}

int proc_read(proc_t *p)
{
    int got = 0;
    char buf[4096];
    while (p->out_fd >= 0) {
        ssize_t r = read(p->out_fd, buf, sizeof buf);
        if (r > 0) {
            proc_feed(p, buf, (size_t)r);
            got = 1;
            continue;
        }
        if (r < 0 && (errno == EAGAIN || errno == EINTR)) break;
        close(p->out_fd); /* EOF or error */
        p->out_fd = -1;
        if (p->partial.len) {
            sv_take(&p->lines, sb_steal(&p->partial));
            sb_init(&p->partial);
        }
        got = 1;
    }
    return got;
}

int proc_running(proc_t *p)
{
    if (p->exited || p->pid <= 0) return 0;
    int st;
    pid_t r = waitpid(p->pid, &st, WNOHANG);
    if (r == p->pid) {
        p->exited = 1;
        p->status = WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st);
        proc_read(p);
        return 0;
    }
    return 1;
}

void proc_send(proc_t *p, const char *text)
{
    if (p->in_fd < 0 || !proc_running(p)) return;
    size_t n = strlen(text);
    if (write(p->in_fd, text, n) < 0) {}
    proc_feed(p, text, n); /* echo so the transcript reads naturally */
    if (!n || text[n - 1] != '\n') proc_feed(p, "\n", 1);
}

void proc_interrupt(proc_t *p)
{
    if (proc_running(p)) kill(-p->pid, SIGINT);
}

void proc_kill(proc_t *p)
{
    if (proc_running(p)) {
        kill(-p->pid, SIGKILL);
        waitpid(p->pid, NULL, 0);
        p->exited = 1;
        p->status = 137;
    }
}

void proc_free(proc_t *p)
{
    proc_kill(p);
    if (p->in_fd >= 0) close(p->in_fd);
    if (p->out_fd >= 0) close(p->out_fd);
    if (p->log) fclose(p->log);
    sv_free(&p->lines);
    sb_free(&p->partial);
    memset(p, 0, sizeof *p);
    p->in_fd = p->out_fd = -1;
}
