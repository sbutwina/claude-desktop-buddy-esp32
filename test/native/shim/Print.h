// Host shim for Arduino's Print — just enough for Arduino_GFX and Serial.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <string>

class __FlashStringHelper;
struct String : std::string {
  String() {}
  String(const char* s) : std::string(s) {}
  unsigned int length() const { return (unsigned int)size(); }
};


class Print {
 public:
  virtual ~Print() {}
  virtual size_t write(uint8_t c) = 0;
  virtual size_t write(const uint8_t* b, size_t n) {
    size_t k = 0;
    while (n--) k += write(*b++);
    return k;
  }
  size_t write(const char* b, size_t n) { return write((const uint8_t*)b, n); }
  size_t write(const char* s) { return write((const uint8_t*)s, strlen(s)); }

  size_t print(const char* s) { return write(s); }
  size_t print(const String& s) { return write(s.c_str()); }
  size_t print(const __FlashStringHelper* s) { return write((const char*)s); }
  size_t print(char c) { return write((uint8_t)c); }
  size_t print(unsigned char v) { return printf("%u", v); }
  size_t print(int v) { return printf("%d", v); }
  size_t print(unsigned int v) { return printf("%u", v); }
  size_t print(long v) { return printf("%ld", v); }
  size_t print(unsigned long v) { return printf("%lu", v); }
  size_t print(double v, int digits = 2) { return printf("%.*f", digits, v); }
  size_t println() { return write((const uint8_t*)"\r\n", 2); }
  size_t println(const char* s) { size_t n = print(s); return n + println(); }
  size_t println(int v) { size_t n = print(v); return n + println(); }
  size_t println(unsigned int v) { size_t n = print(v); return n + println(); }
  size_t println(unsigned long v) { size_t n = print(v); return n + println(); }

  size_t printf(const char* fmt, ...) __attribute__((format(printf, 2, 3))) {
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n < 0) return 0;
    if (n >= (int)sizeof(buf)) n = sizeof(buf) - 1;
    return write((const uint8_t*)buf, n);
  }
};
