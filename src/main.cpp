#include <iostream>
#include <string>
#include <thread>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <cstdarg>

// Библиотека из ЛР2 (запуск процессов)
#include "proclaunch.h"

// Наши модули
#include "platform.h"
#include "shared.h"

// --- Глобальные переменные ---
static std::atomic<bool> stop{false};
static FILE *g_log = nullptr;
static std::string g_self_path;

// Функция записи в лог. 
// ВАЖНО: Вызывать только под shared_lock(), чтобы строки не перемешивались!
void log_line(const char *fmt, ...) {
    va_list ap; 
    va_start(ap, fmt);
    vfprintf(g_log, fmt, ap);
    va_end(ap);
    fputc('\n', g_log);
    fflush(g_log);
}

// --- Логика копий ---
void run_copy1() {
    shared_open("/lab3_sem");
    char buf[64]; 
    now_string(buf, sizeof buf);
    
    shared_lock();
    log_line("copy 1 pid=%lld start: %s", (long long)my_pid(), buf);
    shared_data()->counter += 10;
    shared_unlock();
    
    // Копия 1 выходит сразу
    
    now_string(buf, sizeof buf);
    shared_lock();
    log_line("copy 1 pid=%lld exit: %s", (long long)my_pid(), buf);
    shared_unlock();
    
    shared_close();
    exit(0);
}

void run_copy2() {
    shared_open("/lab3_sem");
    char buf[64]; 
    now_string(buf, sizeof buf);
    
    shared_lock();
    log_line("copy 2 pid=%lld start: %s", (long long)my_pid(), buf);
    shared_data()->counter *= 2;
    shared_unlock();
    
    // Копия 2 спит 2 секунды БЕЗ ЗАМКА, чтобы не блокировать остальных
    sleep_ms(2000);
    
    shared_lock();
    shared_data()->counter /= 2;
    now_string(buf, sizeof buf);
    log_line("copy 2 pid=%lld exit: %s", (long long)my_pid(), buf);
    shared_unlock();
    
    shared_close();
    exit(0);
}

// --- Поток таймера ---
void timer_thread() {
    int64_t next_tick = mono_ms() + 300;
    int64_t next_log = mono_ms() + 1000;
    int64_t next_copy = mono_ms() + 3000;
    
    // Переменные для отслеживания запущенных копий
    static pl_process child[2];
    static int running[2] = {0, 0};
    
    while (!stop) {
        int64_t now = mono_ms();
        int64_t left = next_tick - now;
        
        if (left > 0) { 
            sleep_ms(left); 
            continue; 
        }
        next_tick += 300; // От расписания, а не от now
        
        // --- 1. Каждые 300 мс: увеличиваем счетчик и выбираем ведущего ---
        shared_lock();
        SharedData *d = shared_data();
        d->counter += 1;
        
        if (d->leader_pid == my_pid()) {
            d->leader_beat = now;
        } else if (d->leader_pid == 0 || now - d->leader_beat > 1000) {
            d->leader_pid = my_pid();
            d->leader_beat = now;
            char buf[64]; now_string(buf, sizeof buf);
            log_line("pid=%lld became the leader at %s", (long long)my_pid(), buf);
        }
        bool leader = (d->leader_pid == my_pid());
        shared_unlock();
        
        // Если мы не ведущий, дальше делать нечего
        if (!leader) continue;
        
        // --- 2. Ведущий раз в 1 секунду пишет в лог ---
        if (now >= next_log) {
            next_log += 1000;
            shared_lock();
            char buf[64]; now_string(buf, sizeof buf);
            log_line("%s pid=%lld counter=%lld", buf, (long long)my_pid(), (long long)shared_data()->counter);
            shared_unlock();
        }
        
        // --- 3. Ведущий раз в 3 секунды запускает копии ---
        if (now >= next_copy) {
            next_copy += 3000;
            for (int i = 0; i < 2; i++) {
                int code;
                // Проверяем, не работает ли еще старая копия (pl_poll)
                if (running[i] && pl_poll(&child[i], &code) == 0) {
                    shared_lock();
                    log_line("copy %d (pid %ld) is still running, not started", i + 1, (long)child[i].pid);
                    shared_unlock();
                    continue;
                }
                
                // Если старая завершилась, сбрасываем флаг
                if (running[i]) {
                    running[i] = 0;
                }
                
                // Запускаем новую
                const char *args[] = { g_self_path.c_str(), i == 0 ? "--copy1" : "--copy2", nullptr };
                if (pl_start(args, &child[i]) == 0) {
                    running[i] = 1;
                } else {
                    shared_lock();
                    log_line("failed to start copy %d", i + 1);
                    shared_unlock();
                }
            }
        }
        
        // Периодически собираем зомби-процессы (завершившиеся копии)
        for (int i = 0; i < 2; i++) {
            if (running[i]) {
                int code;
                if (pl_poll(&child[i], &code) != 0) {
                    running[i] = 0; // Копия завершилась, можно запускать новую
                }
            }
        }
    }
}

// --- Обработка Ctrl+C ---
#ifdef _WIN32
#include <windows.h>
BOOL WINAPI console_handler(DWORD signal) {
    if (signal == CTRL_C_EVENT) {
        stop = true;
        // Закрываем стандартный ввод, чтобы fgets вернул NULL
        CloseHandle(GetStdHandle(STD_INPUT_HANDLE));
        // Ждем немного, чтобы основной поток успел все сохранить
        Sleep(2000); 
        return TRUE;
    }
    return FALSE;
}
#else
#include <signal.h>
#include <pthread.h>
static void on_sigint(int) {
    stop = true;
}
#endif

int main(int argc, char **argv) {
    // 1. Проверяем, не запущены ли мы как копия
    if (argc > 1 && strcmp(argv[1], "--copy1") == 0) { run_copy1(); return 0; }
    if (argc > 1 && strcmp(argv[1], "--copy2") == 0) { run_copy2(); return 0; }
    
    // 2. Инициализация
    g_self_path = self_path();
    g_log = fopen("lab3.log", "a");
    if (!g_log) { printf("Cannot open log file\n"); return 1; }
    
    if (!shared_open("/lab3_sem")) {
        printf("Cannot open shared memory\n");
        return 1;
    }
    
    char buf[64]; now_string(buf, sizeof buf);
    shared_lock();
    log_line("=== main process pid=%lld started at %s ===", (long long)my_pid(), buf);
    shared_unlock();
    
    // 3. Настройка Ctrl+C
#ifdef _WIN32
    SetConsoleCtrlHandler(console_handler, TRUE);
    std::thread timer(timer_thread); // Поток таймера
#else
    // На Linux блокируем SIGINT на время создания потока, чтобы сигнал пришел в главный поток
    sigset_t set, old;
    sigemptyset(&set);
    sigaddset(&set, SIGINT);
    pthread_sigmask(SIG_BLOCK, &set, &old);
    std::thread timer(timer_thread);
    pthread_sigmask(SIG_SETMASK, &old, nullptr);
    
    struct sigaction sa = {};
    sa.sa_handler = on_sigint;
    sigaction(SIGINT, &sa, nullptr);
#endif

    // 4. Главный цикл: чтение ввода пользователя
    printf("Commands: number (set counter), q (quit)\n");
    char line[128];
    while (!stop && fgets(line, sizeof line, stdin)) {
        // Убираем перенос строки
        line[strcspn(line, "\r\n")] = '\0';
        if (strlen(line) == 0) continue;
        
        if (strcmp(line, "q") == 0 || strcmp(line, "Q") == 0) {
            break;
        }
        
        char *endptr;
        long long val = strtoll(line, &endptr, 10);
        if (*endptr == '\0') { // Успешно распарсили число
            shared_lock();
            shared_data()->counter = val;
            char tbuf[64]; now_string(tbuf, sizeof tbuf);
            log_line("counter manually set to %lld at %s", val, tbuf);
            shared_unlock();
        } else {
            printf("Unknown command: %s\n", line);
        }
    }
    
    // 5. Завершение работы
    stop = true;
    timer.join(); // Ждем, пока поток таймера завершится
    
    // Если мы были ведущим, освобождаем место
    shared_lock();
    if (shared_data()->leader_pid == my_pid()) {
        shared_data()->leader_pid = 0;
    }
    now_string(buf, sizeof buf);
    log_line("=== main process pid=%lld exit at %s ===", (long long)my_pid(), buf);
    shared_unlock();
    
    // Закрываем ресурсы
    shared_close();
    fclose(g_log);
    
    printf("Exited.\n");
    return 0;
}