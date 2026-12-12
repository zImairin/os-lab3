#include "shared.h"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#ifdef _WIN32
#include <windows.h>
static HANDLE mutex_handle;
static HANDLE mapping_handle;
#else
#include <fcntl.h>
#include <semaphore.h>
#include <sys/mman.h>
#include <unistd.h>
static sem_t *semaphore;
#endif

static SharedData *data;
static constexpr uint32_t MAGIC = 0x4C423300;

void shared_lock()
{
#ifdef _WIN32
    DWORD result = WaitForSingleObject(mutex_handle, INFINITE);
    if (result != WAIT_OBJECT_0 && result != WAIT_ABANDONED)
        std::abort();
#else
    while (sem_wait(semaphore) != 0) {
        if (errno != EINTR) {
            std::perror("sem_wait");
            std::abort();
        }
    }
#endif
}

void shared_unlock()
{
#ifdef _WIN32
    if (!ReleaseMutex(mutex_handle))
        std::abort();
#else
    if (sem_post(semaphore) != 0)
        std::abort();
#endif
}

bool shared_open()
{
#ifdef _WIN32
    mutex_handle = CreateMutexA(nullptr, FALSE, "Local\\lab3_mutex");
    if (!mutex_handle)
        return false;
#else
    semaphore = sem_open("/lab3_sem", O_CREAT, 0600, 1);
    if (semaphore == SEM_FAILED)
        return false;
#endif

    shared_lock();
#ifdef _WIN32
    mapping_handle = CreateFileMappingA(INVALID_HANDLE_VALUE, nullptr,
        PAGE_READWRITE, 0, sizeof(SharedData), "Local\\lab3_shm");
    if (mapping_handle)
        data = static_cast<SharedData *>(MapViewOfFile(
            mapping_handle, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(SharedData)));
#else
    int fd = shm_open("/lab3_shm", O_CREAT | O_RDWR, 0600);
    if (fd >= 0) {
        if (ftruncate(fd, sizeof(SharedData)) == 0) {
            void *mapping = mmap(nullptr, sizeof(SharedData),
                PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
            if (mapping != MAP_FAILED)
                data = static_cast<SharedData *>(mapping);
        }
        close(fd);
    }
#endif
    if (data) {
        if (data->magic != MAGIC) {
            std::memset(data, 0, sizeof(*data));
            data->magic = MAGIC;
        }
        ++data->attached;
    }
    shared_unlock();

    if (!data) {
#ifdef _WIN32
        if (mapping_handle)
            CloseHandle(mapping_handle);
        CloseHandle(mutex_handle);
#else
        sem_close(semaphore);
#endif
    }
    return data != nullptr;
}

void shared_close()
{
    shared_lock();
    --data->attached;
#ifndef _WIN32
    if (data->attached == 0)
        shm_unlink("/lab3_shm");
#endif
    shared_unlock();

#ifdef _WIN32
    UnmapViewOfFile(data);
    CloseHandle(mapping_handle);
    CloseHandle(mutex_handle);
#else
    munmap(data, sizeof(SharedData));
    sem_close(semaphore);
    // Семафор не удаляем: все экземпляры должны пользоваться одним замком.
#endif
    data = nullptr;
}

SharedData *shared_data()
{
    return data;
}
