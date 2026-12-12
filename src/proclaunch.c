#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif

#include "proclaunch.h"
#include <errno.h>

#ifdef _WIN32

#include <stdlib.h>
#include <windows.h>

#define CMD_MAX 32766

static int put(char **p, char *end, char c)
{
    if (*p == end) {
        errno = E2BIG;
        return -1;
    }
    *(*p)++ = c;
    return 0;
}

static int quoted(char **p, char *end, const char *s)
{
    if (put(p, end, '"') != 0) return -1;
    while (*s) {
        size_t n = 0;
        while (*s == '\\') { ++n; ++s; }
        if (*s == '"') {
            while (n--) if (put(p,end,'\\') || put(p,end,'\\')) return -1;
            if (put(p,end,'\\') || put(p,end,'"')) return -1;
            ++s;
        } else if (!*s) {
            while (n--) if (put(p,end,'\\') || put(p,end,'\\')) return -1;
        } else {
            while (n--) if (put(p,end,'\\')) return -1;
            if (put(p,end,*s++)) return -1;
        }
    }
    return put(p, end, '"');
}

static char *command_line(const char *const argv[])
{
    char *cmd = (char *)malloc(CMD_MAX + 1), *p, *end;
    if (!cmd) { errno = ENOMEM; return NULL; }
    p = cmd;
    end = cmd + CMD_MAX;
    for (; *argv; ++argv) {
        if (p != cmd && put(&p, end, ' ')) goto fail;
        if (quoted(&p, end, *argv)) goto fail;
    }
    *p = '\0';
    return cmd;
fail:
    free(cmd);
    return NULL;
}

static int collect(pl_process *p, int *code, DWORD timeout)
{
    HANDLE h = (HANDLE)p->handle;
    DWORD state, value;
    state = WaitForSingleObject(h, timeout);
    if (state == WAIT_TIMEOUT) return 0;
    if (state != WAIT_OBJECT_0 || !GetExitCodeProcess(h, &value)) {
        errno = EIO;
        return -1;
    }
    CloseHandle(h);
    p->handle = 0;
    p->pid = 0;
    *code = (int)value;
    return 1;
}

int pl_start(const char *const argv[], pl_process *p)
{
    STARTUPINFOA si = {0};
    PROCESS_INFORMATION pi;
    char *cmd;
    DWORD error;
    if (!p || !argv || !argv[0] || !argv[0][0]) { errno = EINVAL; return -1; }
    p->handle = 0; p->pid = 0;
    cmd = command_line(argv);
    if (!cmd) return -1;
    si.cb = sizeof(si);
    if (!CreateProcessA(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
        error = GetLastError();
        free(cmd);
        errno = error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND
                    ? ENOENT : EIO;
        return -1;
    }
    free(cmd);
    CloseHandle(pi.hThread);
    p->handle = (intptr_t)pi.hProcess;
    p->pid = (long)pi.dwProcessId;
    return 0;
}

int pl_wait(pl_process *p, int *code)
{
    int r;
    if (!p || !code || !p->handle) { errno = EINVAL; return -1; }
    r = collect(p, code, INFINITE);
    return r == 1 ? 0 : -1;
}

int pl_poll(pl_process *p, int *code)
{
    if (!p || !code || !p->handle) { errno = EINVAL; return -1; }
    return collect(p, code, 0);
}

#else

#include <spawn.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

int pl_start(const char *const argv[], pl_process *p)
{
    pid_t pid;
    int error;
    if (!p || !argv || !argv[0] || !argv[0][0]) { errno = EINVAL; return -1; }
    p->handle = 0; p->pid = 0;
    error = posix_spawnp(&pid, argv[0], NULL, NULL, (char *const *)argv, environ);
    if (error) { errno = error; return -1; }
    p->pid = (long)pid;
    return 0;
}

static int collect(pl_process *p, int *code, int options)
{
    int status;
    pid_t r;
    if (!p || !code || p->pid <= 0) { errno = EINVAL; return -1; }
    do r = waitpid((pid_t)p->pid, &status, options); while (r < 0 && errno == EINTR);
    if (!r) return 0;
    if (r < 0) return -1;
    p->pid = 0;
    *code = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
    return 1;
}

int pl_wait(pl_process *p, int *code)
{
    return collect(p, code, 0) == 1 ? 0 : -1;
}

int pl_poll(pl_process *p, int *code)
{
    return collect(p, code, WNOHANG);
}

#endif