// Cho phép các module logic thuần (pump_protocol, clock_time, fw_logic) biên dịch cả trên AVR lẫn trên máy tính
// (unit test bằng g++ trong firmware/test). Trên AVR: chuỗi định dạng nằm trong flash (PSTR/snprintf_P).
#pragma once
#ifdef ARDUINO
  #include <Arduino.h>
#else
  #include <stdint.h>
  #include <stddef.h>
  #include <stdio.h>
  #include <stdlib.h>
  #include <string.h>
  #define PROGMEM
  #define PSTR(s) (s)
  #define snprintf_P snprintf
  #define strcpy_P strcpy
  #define pgm_read_byte(p) (*(const uint8_t*)(p))
#endif
