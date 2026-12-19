#pragma once
#include <Arduino.h>

// Log ra Serial (USB, 115200). Chuỗi định dạng nằm trong flash (PSTR) để tiết kiệm RAM.
void logf_P(const char* fmt, ...);
#define LOGF(fmt, ...) logf_P(PSTR(fmt), ##__VA_ARGS__)
