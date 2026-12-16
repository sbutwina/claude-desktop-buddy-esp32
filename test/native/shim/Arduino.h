// Host shim for Arduino.h — the subset the buddy firmware touches.
// Time is a fake clock owned by the harness (see sim.h): millis() only moves
// when delay() is called, so runs are deterministic and instant.
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <deque>
#include <string>
#include <algorithm>
#include "Print.h"

using std::min;
using std::max;
#define PROGMEM
#define pgm_read_byte(a)    (*(const uint8_t*)(a))
#define pgm_read_word(a)    (*(const uint16_t*)(a))
#define pgm_read_dword(a)   (*(const uint32_t*)(a))
#define pgm_read_pointer(a) (*(void* const*)(a))
#define IRAM_ATTR

#define LOW 0
#define HIGH 1
#define INPUT 0
#define INPUT_PULLUP 2
#define OUTPUT 1
#define FALLING 2
inline void pinMode(int, int) {}
inline int  digitalRead(int) { return HIGH; }   // keys are driven via sim::setKey, not pins
inline void digitalWrite(int, int) {}

uint32_t millis();           // defined in fake_hw.cpp
void     delay(uint32_t ms); // advances the fake clock
inline uint32_t esp_random() { return (uint32_t)rand(); }   // unseeded: deterministic
inline uint32_t micros() { return millis() * 1000; }

class Stream : public Print {
 public:
  virtual int available() = 0;
  virtual int read() = 0;
};

class SerialShim : public Stream {
 public:
  std::deque<char> in;
  std::string out;
  bool echo = false;
  void begin(unsigned long) {}
  void flush() {}
  size_t write(uint8_t c) override { out.push_back((char)c); if (echo) putchar(c); return 1; }
  using Print::write;
  int available() override { return (int)in.size(); }
  int read() override { if (in.empty()) return -1; char c = in.front(); in.pop_front(); return (uint8_t)c; }
};
inline SerialShim Serial;

struct EspShim {
  bool restarted = false;
  uint32_t getFreeHeap() { return 200 * 1024; }
  uint32_t getMinFreeHeap() { return 150 * 1024; }
  uint32_t getFreePsram() { return 7000 * 1024; }
  void restart() { restarted = true; }
};
inline EspShim ESP;
