#pragma once
#include <cstdint>
#include <string>

int64_t     mono_ms();
void        time_str(char *buf, int size);
void        sleep_ms(int64_t ms);
int64_t     my_pid();
std::string self_path();