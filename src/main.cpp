#include "platform.h"
#include "proclaunch.h"
#include "shared.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cinttypes>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
static std::atomic<bool> finished{false};
#else
#include <pthread.h>
#include <signal.h>
#endif

static std::atomic<bool> stop{false};
static_assert(std::atomic<bool>::is_always_lock_free);
static FILE *log_file;
static int64_t pid;
static std::string executable;
static pl_process children[2]{};
static bool running[2]{};

// Вызывается только под межпроцессным замком.
static void log_line(const char *format, ...)
{
    std::fprintf(log_file, "%s pid=%" PRId64 " ", time_string().c_str(), pid);
    va_list args;
    va_start(args, format);
    std::vfprintf(log_file, format, args);
    va_end(args);
    std::fputc('\n', log_file);
    std::fflush(log_file);
}

static void collect_children(bool wait)
{
    for (int i = 0; i < 2; ++i) {
        if (!running[i])
            continue;
        int code;
        int result = wait ? pl_wait(&children[i], &code)
                          : pl_poll(&children[i], &code);
        if (wait || result != 0)
            running[i] = false;
    }
}

static void start_copies()
{
    for (int i = 0; i < 2; ++i) {
        if (running[i]) {
            log_line("copy %d (pid %ld) is still running, not started",
                i + 1, children[i].pid);
            continue;
        }
        const char *args[] = {
            executable.c_str(), i == 0 ? "--copy1" : "--copy2", nullptr
        };
        running[i] = pl_start(args, &children[i]) == 0;
        if (!running[i])
            log_line("cannot start copy %d: %s", i + 1, std::strerror(errno));
    }
}

static void timer_thread()
{
    int64_t start = mono_ms();
    int64_t next_tick = start + 300;
    int64_t next_log = start + 1000;
    int64_t next_launch = start + 3000;

    while (!stop) {
        int64_t next = std::min({next_tick, next_log, next_launch});
        sleep_ms(std::max<int64_t>(0, next - mono_ms()));
        if (stop)
            break;
        collect_children(false);

        shared_lock();
        SharedData *d = shared_data();
        int64_t now = mono_ms();
        if (now >= next_tick) {
            ++d->counter;
            next_tick += 300;
            if (d->leader_pid == 0 || now - d->leader_beat > 1000) {
                d->leader_pid = pid;
                log_line("became the leader");
            }
            if (d->leader_pid == pid)
                d->leader_beat = now;
        }
        if (now >= next_log) {
            if (d->leader_pid == pid)
                log_line("counter=%" PRId64, d->counter);
            do { next_log += 1000; } while (next_log <= now);
        }
        if (now >= next_launch) {
            if (d->leader_pid == pid)
                start_copies();
            do { next_launch += 3000; } while (next_launch <= now);
        }
        shared_unlock();
    }
}

#ifdef _WIN32
static BOOL WINAPI on_console(DWORD event)
{
    if (event != CTRL_C_EVENT && event != CTRL_BREAK_EVENT &&
        event != CTRL_CLOSE_EVENT)
        return FALSE;
    stop = true;
    CloseHandle(GetStdHandle(STD_INPUT_HANDLE));
    for (int i = 0; i < 50 && !finished; ++i)
        Sleep(100);
    return TRUE;
}
#else
static void on_sigint(int)
{
    stop = true;
}
#endif

static void read_input()
{
    char line[256];
    while (!stop && std::fgets(line, sizeof(line), stdin)) {
        // Длинную строку пропускаем целиком.
        if (!std::strchr(line, '\n') && !std::feof(stdin)) {
            int ch;
            while (!stop && (ch = std::getchar()) != '\n' && ch != EOF) {}
            continue;
        }
        char command, extra;
        if (std::sscanf(line, " %c %c", &command, &extra) == 1 && command == 'q')
            break;
        char *end;
        errno = 0;
        int64_t value = std::strtoll(line, &end, 10);
        if (end != line && errno != ERANGE && std::sscanf(end, " %c", &extra) != 1) {
            shared_lock();
            shared_data()->counter = value;
            shared_unlock();
        } else {
            std::puts("Enter an integer or q to quit.");
        }
    }
}

static bool run_main()
{
#ifdef _WIN32
    if (!SetConsoleCtrlHandler(on_console, TRUE))
        return false;
#else
    struct sigaction action{};
    action.sa_handler = on_sigint;
    sigemptyset(&action.sa_mask);
    if (sigaction(SIGINT, &action, nullptr) != 0)
        return false;
    sigset_t blocked, previous;
    sigemptyset(&blocked);
    sigaddset(&blocked, SIGINT);
    if (pthread_sigmask(SIG_BLOCK, &blocked, &previous) != 0)
        return false;
#endif

    std::thread timer(timer_thread);
#ifndef _WIN32
    // SIGINT получает основной поток; поток таймера наследует блокировку.
    pthread_sigmask(SIG_SETMASK, &previous, nullptr);
#endif
    std::puts("Enter an integer to set the counter, q to quit.");
    read_input();
    stop = true;
    timer.join();

    shared_lock();
    if (shared_data()->leader_pid == pid)
        shared_data()->leader_pid = 0;
    shared_unlock();
    collect_children(true);
    return true;
}

int main(int argc, char **argv)
{
    int copy = 0;
    if (argc == 2 && std::strcmp(argv[1], "--copy1") == 0)
        copy = 1;
    else if (argc == 2 && std::strcmp(argv[1], "--copy2") == 0)
        copy = 2;
    else if (argc != 1) {
        std::fprintf(stderr, "Usage: lab3 [--copy1|--copy2]\n");
        return 1;
    }
#ifdef _WIN32
    if (copy)
        SetConsoleCtrlHandler(nullptr, TRUE);
#endif
    executable = self_path();
    if (executable.empty()) {
        std::fprintf(stderr, "Cannot determine executable path.\n");
        return 1;
    }
    log_file = std::fopen("lab3.log", "a");
    if (!log_file) {
        std::perror("lab3.log");
        return 1;
    }
    if (!shared_open()) {
        std::fprintf(stderr, "Cannot open shared memory.\n");
        std::fclose(log_file);
        return 1;
    }
    pid = process_id();
    shared_lock();
    if (copy) {
        log_line("start (copy %d)", copy);
        if (copy == 1)
            shared_data()->counter += 10;
        else
            shared_data()->counter *= 2;
    } else {
        log_line("start");
    }
    shared_unlock();

    bool ok = true;
    if (copy == 2) {
        sleep_ms(2000);
        shared_lock();
        shared_data()->counter /= 2;
        shared_unlock();
    } else if (!copy) {
        ok = run_main();
        if (!ok)
            std::fprintf(stderr, "Cannot install Ctrl+C handler.\n");
    }
    shared_lock();
    if (copy)
        log_line("exit (copy %d)", copy);
    else
        log_line("exit");
    shared_unlock();
    shared_close();
    std::fclose(log_file);
#ifdef _WIN32
    finished = true;
#endif
    return ok ? 0 : 1;
}
