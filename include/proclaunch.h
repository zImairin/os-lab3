#ifndef PROCLAUNCH_H
#define PROCLAUNCH_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    intptr_t handle;
    long pid;
} pl_process;

/* argv must be NULL-terminated. Returns 0 on success and -1 on failure. */
int pl_start(const char *const argv[], pl_process *proc);

/* Waits for completion and stores the exit code in exit_code. */
int pl_wait(pl_process *proc, int *exit_code);

/* Returns 1 if complete, 0 if still running, and -1 on failure. */
int pl_poll(pl_process *proc, int *exit_code);

#ifdef __cplusplus
}
#endif

#endif
