// Empty filesystem: enough for the code to compile and see "no characters".
#pragma once
#include <stddef.h>
#include <stdint.h>

class File {
 public:
  operator bool() const { return false; }
  bool isDirectory() { return false; }
  File openNextFile() { return File(); }
  const char* name() { return ""; }
  size_t size() { return 0; }
  void close() {}
  size_t write(const uint8_t*, size_t) { return 0; }
  int read() { return -1; }
  int available() { return 0; }
};
struct FS {
  bool begin(bool = false, const char* = nullptr, uint8_t = 0, const char* = nullptr) { return true; }
  File open(const char*, const char* = "r") { return File(); }
  bool mkdir(const char*) { return true; }
  bool remove(const char*) { return true; }
  bool rmdir(const char*) { return true; }
  bool format() { return true; }
  size_t totalBytes() { return 1800000; }
  size_t usedBytes() { return 0; }
};
inline FS LittleFS;
