#ifndef LAB3_PLATFORM_H
#define LAB3_PLATFORM_H

#include <cstdint>
#include <string>

int64_t mono_ms();
void sleep_ms(int64_t milliseconds);
int64_t process_id();
std::string time_string();
std::string self_path();

#endif
