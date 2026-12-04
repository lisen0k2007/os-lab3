#pragma once
#include <cstdint>
#include <string>

// Возвращает монотонное время в миллисекундах (для таймера)
int64_t mono_ms();

// Пауза на заданное число миллисекунд
void sleep_ms(int64_t ms);

// Возвращает PID текущего процесса
int64_t my_pid();

// Возвращает полный путь к текущему исполняемому файлу
std::string self_path();

// Записывает строку времени с миллисекундами в формате "2025-01-01 12:00:00.123"
void now_string(char *buf, size_t size);