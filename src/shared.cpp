#include "shared.h"
#include <cstring>
#include <cstdio>

#define MAGIC 0x4C414233u  // "LAB3"

#ifdef _WIN32
#include <windows.h>
static HANDLE g_mutex = nullptr;
static HANDLE g_mapping = nullptr;
static SharedData *g_data = nullptr;

bool shared_open(const char * /*name*/) {
    g_mutex = CreateMutexA(nullptr, FALSE, "Local\\lab3_mutex");
    if (!g_mutex) return false;
    WaitForSingleObject(g_mutex, INFINITE);

    g_mapping = CreateFileMappingA(INVALID_HANDLE_VALUE, nullptr,
                                   PAGE_READWRITE, 0, sizeof(SharedData),
                                   "Local\\lab3_shm");
    if (!g_mapping) { ReleaseMutex(g_mutex); return false; }
    g_data = (SharedData *)MapViewOfFile(g_mapping, FILE_MAP_ALL_ACCESS,
                                         0, 0, sizeof(SharedData));
    if (!g_data) { ReleaseMutex(g_mutex); return false; }

    if (g_data->magic != MAGIC) {
        memset(g_data, 0, sizeof *g_data);
        g_data->magic = MAGIC;
    }
    g_data->attached++;
    ReleaseMutex(g_mutex);
    return true;
}

void shared_lock()   { WaitForSingleObject(g_mutex, INFINITE); }
void shared_unlock() { ReleaseMutex(g_mutex); }
SharedData *shared_data() { return g_data; }

void shared_close() {
    WaitForSingleObject(g_mutex, INFINITE);
    if (--g_data->attached <= 0) {
        if (g_data->leader_pid == (int64_t)GetCurrentProcessId())
            g_data->leader_pid = 0;
    }
    ReleaseMutex(g_mutex);
    if (g_data) UnmapViewOfFile(g_data);
    if (g_mapping) CloseHandle(g_mapping);
    if (g_mutex) CloseHandle(g_mutex);
}

#else // POSIX (Linux, macOS)

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <semaphore.h>
#include <unistd.h>

static sem_t *g_sem = nullptr;
static SharedData *g_data = nullptr;

bool shared_open(const char *name) {
    g_sem = sem_open(name, O_CREAT, 0600, 1);
    if (g_sem == SEM_FAILED) return false;
    sem_wait(g_sem);

    int fd = shm_open("/lab3_shm", O_CREAT | O_RDWR, 0600);
    if (fd < 0) { sem_post(g_sem); return false; }
    ftruncate(fd, sizeof(SharedData));
    g_data = (SharedData *)mmap(nullptr, sizeof(SharedData),
                                PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (g_data == MAP_FAILED) { sem_post(g_sem); return false; }

    if (g_data->magic != MAGIC) {
        memset(g_data, 0, sizeof *g_data);
        g_data->magic = MAGIC;
    }
    g_data->attached++;
    sem_post(g_sem);
    return true;
}

void shared_lock()   { sem_wait(g_sem); }
void shared_unlock() { sem_post(g_sem); }
SharedData *shared_data() { return g_data; }

void shared_close() {
    sem_wait(g_sem);
    if (--g_data->attached <= 0) {
        shm_unlink("/lab3_shm");
        if (g_data->leader_pid == getpid()) g_data->leader_pid = 0;
    }
    sem_post(g_sem);
    munmap(g_data, sizeof(SharedData));
    sem_close(g_sem);
}

#endif