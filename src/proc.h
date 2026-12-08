/* A child process whose output is collected without blocking the UI.
 * Output is read in raw chunks so prompts without a trailing newline,
 * such as Pat's "Answer [c(ontinue), a(bort)]:", are visible. */
#ifndef ZL_PROC_H
#define ZL_PROC_H

#include <stdio.h>
#include <sys/types.h>

#include "util.h"

typedef struct {
    pid_t pid;
    int in_fd, out_fd; /* -1 when closed */
    strv lines;
    sbuf partial;
    int max_lines;
    int exited, status;
    FILE *log;
} proc_t;

int proc_spawn(proc_t *p, char *const argv[], const char *log_path);
int proc_read(proc_t *p);        /* drain available output; 1 if anything new */
void proc_feed(proc_t *p, const char *data, size_t n);
int proc_running(proc_t *p);     /* reaps the child when it exits */
void proc_send(proc_t *p, const char *text);
void proc_interrupt(proc_t *p);  /* SIGINT to the process group */
void proc_kill(proc_t *p);
void proc_free(proc_t *p);

#endif
