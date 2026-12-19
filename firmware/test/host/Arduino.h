// FAKE Arduino core cho test tích hợp trên máy tính (HOST_TEST). Chỉ có đúng những gì code firmware gọi.
// Đồng hồ millis() là biến toàn cục do test tua (fake::advance). Không dùng cho build AVR.
#pragma once
#ifndef HOST_TEST
#error "firmware/test/host chi dung cho build test tren may tinh (-DHOST_TEST)"
#endif
#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <ctype.h>
#include <type_traits>

// Giống hệt pgm_compat.h (định nghĩa lại với cùng nội dung là hợp lệ).
#define PROGMEM
#define PSTR(s) (s)
#define snprintf_P snprintf
#define strcpy_P strcpy
#define pgm_read_byte(p) (*(const uint8_t*)(p))
#define vsnprintf_P vsnprintf
#define F(s) (s)
#ifdef _MSC_VER
#define strcasecmp_P _stricmp
#else
#include <strings.h>
#define strcasecmp_P strcasecmp
#endif

#define HIGH 1
#define LOW 0
#define INPUT 0
#define OUTPUT 1

uint32_t millis();
uint32_t micros();
void delay(uint32_t ms);                 // tua đồng hồ (code thật chặn đúng chừng đó)
void delayMicroseconds(uint32_t us);
void pinMode(uint8_t pin, uint8_t mode);
void digitalWrite(uint8_t pin, uint8_t value);

// min của Arduino là macro; ở đây là template 2 kiểu để không đụng std::min và chịu được uint32_t vs unsigned long.
template <class A, class B>
inline typename std::common_type<A, B>::type min(A a, B b) { return a < b ? a : b; }
template <class A, class B>
inline typename std::common_type<A, B>::type max(A a, B b) { return a > b ? a : b; }

// strlcpy: glibc >= 2.38 và macOS/BSD đã có sẵn trong <string.h> -> định nghĩa lại = lỗi biên dịch
// ("redeclared inline", đã tái phát 2 lần). Chỉ tự cung cấp khi libc không có (MSVC, glibc cũ, MinGW).
// __GLIBC_PREREQ là macro hàm: phải #if LỒNG, không gộp "defined(...) && __GLIBC_PREREQ(...)" trên một dòng
// (trình biên dịch không có macro đó sẽ đọc thành "0(2, 38)" -> lỗi cú pháp).
#define HOST_LIBC_HAS_STRLCPY 0
#if defined(__GLIBC__) && defined(__GLIBC_PREREQ)
#  if __GLIBC_PREREQ(2, 38)
#    undef HOST_LIBC_HAS_STRLCPY
#    define HOST_LIBC_HAS_STRLCPY 1
#  endif
#elif defined(__APPLE__) || defined(__FreeBSD__) || defined(__OpenBSD__) || defined(__NetBSD__)
#  undef HOST_LIBC_HAS_STRLCPY
#  define HOST_LIBC_HAS_STRLCPY 1
#endif
#if !HOST_LIBC_HAS_STRLCPY
inline size_t strlcpy(char* dst, const char* src, size_t size) {
  size_t n = strlen(src);
  if (size) {
    size_t c = n < size - 1 ? n : size - 1;
    memcpy(dst, src, c);
    dst[c] = 0;
  }
  return n;
}
#endif

// Serial: Serial = log (ghi vào fake::logLines), Serial1/2/3 = bus RS485 nối vào trụ giả (chọn bằng PUMP_BUS).
class HardwareSerial {
 public:
  explicit HardwareSerial(int port) : port_(port) {}
  void begin(unsigned long baud) { baud_ = baud; }
  int available();
  int read();
  size_t write(uint8_t c);
  size_t write(const uint8_t* buf, size_t n);
  void flush() {}
  void print(char c);
  void print(const char* s);
  void print(unsigned long v);
  void print(unsigned int v) { print((unsigned long)v); }
  void print(int v) { print((long)v); }
  void print(long v);
  void println(const char* s);
  unsigned long baud() const { return baud_; }

 private:
  int port_;
  unsigned long baud_ = 0;
};
extern HardwareSerial Serial;
extern HardwareSerial Serial1;
extern HardwareSerial Serial2;
extern HardwareSerial Serial3;
