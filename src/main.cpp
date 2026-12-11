#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include "platform.h"
#include "shared.h"
#include "proclaunch.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <csignal>
#include <pthread.h>
#endif

static std::atomic<bool> g_stop{false};
static FILE *g_log = nullptr;
static int64_t g_start_time = 0;

static void log_line(const char *fmt, ...)
{
    if (!g_log) return;

    char timebuf[64];
    time_str(timebuf, sizeof timebuf);

    char msgbuf[256];
    va_list args;
    va_start(args, fmt);
    vsnprintf(msgbuf, sizeof msgbuf, fmt, args);
    va_end(args);

    fprintf(g_log, "[%s] [PID %lld] %s\n", timebuf, (long long)my_pid(), msgbuf);
    fflush(g_log);
}

static void run_copy1()
{
    shared_open("lab3");
    shared_lock();
    log_line("start (copy 1)");
    shared_data()->counter += 10;
    log_line("exit (copy 1)");
    shared_unlock();
    shared_close();
}

static void run_copy2()
{
    shared_open("lab3");
    shared_lock();
    log_line("start (copy 2)");
    shared_data()->counter *= 2;
    shared_unlock();

    sleep_ms(2000);

    shared_lock();
    shared_data()->counter /= 2;
    log_line("exit (copy 2)");
    shared_unlock();
    shared_close();
}

static void timer_thread()
{
    int64_t next_tick = mono_ms() + 300;
    int64_t next_log = mono_ms() + 1000;
    int64_t next_copy = mono_ms() + 3000;

    static pl_process child[2];
    static int running[2] = {0, 0};
    std::string self = self_path();

    while (!g_stop) {
        int64_t now = mono_ms();
        int64_t left = next_tick - now;

        if (left > 0) {
            sleep_ms(left);
            continue;
        }

        next_tick += 300;

        bool is_leader = false;
        int64_t current_counter = 0;

        shared_lock();
        SharedData *d = shared_data();
        d->counter += 1;
        
        if (d->leader_pid == my_pid()) {
            d->leader_beat = now;
        } else if (d->leader_pid == 0 || now - d->leader_beat > 1000) {
            d->leader_pid = my_pid();
            d->leader_beat = now;
            log_line("became the leader");
        }
        is_leader = (d->leader_pid == my_pid());
        current_counter = d->counter;

        if (is_leader && now >= next_log) {
            log_line("counter = %lld", (long long)current_counter);
        }
        shared_unlock();

        if (is_leader && now >= next_log) {
            next_log += 1000;
        }

        if (is_leader && now >= next_copy) {
            next_copy += 3000;

            for (int i = 0; i < 2; i++) {
                int code;
                if (running[i] && pl_poll(&child[i], &code) == 0) {
                    shared_lock();
                    log_line("copy %d (pid %ld) is still running, not started", i + 1, (long)child[i].pid);
                    shared_unlock();
                    continue;
                }
                const char *args[] = { self.c_str(), i == 0 ? "--copy1" : "--copy2", NULL };
                running[i] = (pl_start(args, &child[i]) == 0);
            }
        }

        for (int i = 0; i < 2; i++) {
            int code;
            if (running[i] && pl_poll(&child[i], &code) != 0) {
                running[i] = 0;
            }
        }
    }
}

#ifndef _WIN32
static void on_sigint(int) { g_stop = true; }
#else
static BOOL WINAPI on_ctrl_c(DWORD type)
{
    if (type == CTRL_C_EVENT || type == CTRL_CLOSE_EVENT) {
        g_stop = true;
        CloseHandle(GetStdHandle(STD_INPUT_HANDLE));
        Sleep(2000);
        return TRUE;
    }
    return FALSE;
}
#endif

int main(int argc, char **argv)
{
    if (argc > 1) {
        if (strcmp(argv[1], "--copy1") == 0) {
            run_copy1();
            return 0;
        }
        if (strcmp(argv[1], "--copy2") == 0) {
            run_copy2();
            return 0;
        }
    }

    g_log = fopen("lab3.log", "a");
    if (!g_log) return 1;

    if (!shared_open("lab3")) {
        fprintf(stderr, "failed to open shared memory\n");
        return 1;
    }

    shared_lock();
    log_line("start");
    shared_unlock();

    g_start_time = mono_ms();

#ifndef _WIN32
    sigset_t set, old;
    sigemptyset(&set);
    sigaddset(&set, SIGINT);
    pthread_sigmask(SIG_BLOCK, &set, &old);
    std::thread timer(timer_thread);
    pthread_sigmask(SIG_SETMASK, &old, NULL);

    struct sigaction sa = {};
    sa.sa_handler = on_sigint;
    sigaction(SIGINT, &sa, NULL);
#else
    SetConsoleCtrlHandler(on_ctrl_c, TRUE);
    std::thread timer(timer_thread);
#endif

    char line[128];
    while (!g_stop && fgets(line, sizeof line, stdin)) {
        int len = strlen(line);
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) {
            line[--len] = '\0';
        }
        if (len == 0) continue;

        if (strcmp(line, "q") == 0) {
            g_stop = true;
            break;
        }

        char *end;
        long long val = strtoll(line, &end, 10);
        if (end != line && *end == '\0') {
            shared_lock();
            shared_data()->counter = val;
            log_line("counter set to %lld", val);
            shared_unlock();
        }
    }

    g_stop = true;
    timer.join();

    shared_lock();
    SharedData *d = shared_data();
    if (d->leader_pid == my_pid()) {
        d->leader_pid = 0;
        log_line("exit (leader)");
    } else {
        log_line("exit");
    }
    shared_unlock();

    shared_close();
    fclose(g_log);
    return 0;
}