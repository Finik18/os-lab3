#include "shared.h"

#include <cstdio>
#include <cstring>

static const uint32_t MAGIC = 0x4C414233u;

#ifdef _WIN32

#include <windows.h>

static HANDLE      g_mutex   = NULL;
static HANDLE      g_mapping = NULL;
static SharedData *g_data    = NULL;

bool shared_open(const char *name)
{
    (void)name;
    g_mutex = CreateMutexA(NULL, FALSE, "Local\\lab3_mutex");
    if (!g_mutex) return false;

    WaitForSingleObject(g_mutex, INFINITE);

    g_mapping = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE,
                                   0, sizeof(SharedData), "Local\\lab3_shm");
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

void shared_close()
{
    if (!g_data) return;

    WaitForSingleObject(g_mutex, INFINITE);
    g_data->attached--;
    ReleaseMutex(g_mutex);

    UnmapViewOfFile(g_data);
    g_data = NULL;
    if (g_mapping) { CloseHandle(g_mapping); g_mapping = NULL; }
    if (g_mutex)   { CloseHandle(g_mutex);   g_mutex   = NULL; }
}

void shared_lock()
{
    if (g_mutex) WaitForSingleObject(g_mutex, INFINITE);
}

void shared_unlock()
{
    if (g_mutex) ReleaseMutex(g_mutex);
}

SharedData *shared_data() { return g_data; }

#else

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <semaphore.h>

static sem_t      *g_sem  = NULL;
static SharedData *g_data = NULL;

bool shared_open(const char *name)
{
    (void)name;
    g_sem = sem_open("/lab3_sem", O_CREAT, 0600, 1);
    if (g_sem == SEM_FAILED) { g_sem = NULL; return false; }

    sem_wait(g_sem);

    int fd = shm_open("/lab3_shm", O_CREAT | O_RDWR, 0600);
    if (fd < 0) { sem_post(g_sem); return false; }

    ftruncate(fd, sizeof(SharedData));

    g_data = (SharedData *)mmap(NULL, sizeof(SharedData),
                                PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (g_data == MAP_FAILED) { g_data = NULL; sem_post(g_sem); return false; }

    if (g_data->magic != MAGIC) {
        memset(g_data, 0, sizeof *g_data);
        g_data->magic = MAGIC;
    }
    g_data->attached++;

    sem_post(g_sem);
    return true;
}

void shared_close()
{
    if (!g_data) return;

    sem_wait(g_sem);
    g_data->attached--;
    bool remove = (g_data->attached <= 0);
    sem_post(g_sem);

    if (remove) shm_unlink("/lab3_shm");

    munmap(g_data, sizeof(SharedData));
    g_data = NULL;
    if (g_sem) { sem_close(g_sem); g_sem = NULL; }
}

void shared_lock()
{
    if (g_sem) sem_wait(g_sem);
}

void shared_unlock()
{
    if (g_sem) sem_post(g_sem);
}

SharedData *shared_data() { return g_data; }

#endif