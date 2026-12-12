#include "platform.h"

#include <chrono>
#include <cstdio>
#include <thread>

#ifdef _WIN32
#include <windows.h>
#else
#include <limits.h>
#include <time.h>
#include <unistd.h>
#endif

int64_t mono_ms()
{
#ifdef _WIN32
    return static_cast<int64_t>(GetTickCount64());
#else
    timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<int64_t>(ts.tv_sec) * 1000 + ts.tv_nsec / 1000000;
#endif
}

void sleep_ms(int64_t milliseconds)
{
    std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds));
}

int64_t process_id()
{
#ifdef _WIN32
    return GetCurrentProcessId();
#else
    return getpid();
#endif
}

std::string time_string()
{
    char result[64];
#ifdef _WIN32
    SYSTEMTIME t;
    GetLocalTime(&t);
    std::snprintf(result, sizeof(result),
        "%04u-%02u-%02u %02u:%02u:%02u.%03u",
        unsigned(t.wYear), unsigned(t.wMonth), unsigned(t.wDay),
        unsigned(t.wHour), unsigned(t.wMinute), unsigned(t.wSecond),
        unsigned(t.wMilliseconds));
#else
    timespec ts{};
    clock_gettime(CLOCK_REALTIME, &ts);
    tm local{};
    localtime_r(&ts.tv_sec, &local);
    char date[32];
    strftime(date, sizeof(date), "%Y-%m-%d %H:%M:%S", &local);
    std::snprintf(result, sizeof(result), "%s.%03d", date,
        static_cast<int>(ts.tv_nsec / 1000000));
#endif
    return result;
}

std::string self_path()
{
#ifdef _WIN32
    char path[32768];
    DWORD length = GetModuleFileNameA(nullptr, path, sizeof(path));
    if (length == 0 || length >= sizeof(path))
        return {};
#else
    char path[PATH_MAX];
    ssize_t length = readlink("/proc/self/exe", path, sizeof(path));
    if (length < 0 || static_cast<size_t>(length) >= sizeof(path))
        return {};
#endif
    return std::string(path, static_cast<size_t>(length));
}
