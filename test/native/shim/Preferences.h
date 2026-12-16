// In-memory NVS stand-in. The store is process-global so the harness can seed it.
#pragma once
#include <map>
#include <string>
#include <string.h>
#include <stdint.h>

struct PrefStore {
  static inline int writes = 0;   // every write-mode begin() = one flash commit: lets tests assert 'no flash write'
  static std::map<std::string, std::map<std::string, std::string>>& data() {
    static std::map<std::string, std::map<std::string, std::string>> d;
    return d;
  }
};

class Preferences {
  std::string ns_;
  template <class T> T get(const char* k, T def) {
    auto& m = PrefStore::data()[ns_];
    auto it = m.find(k);
    if (it == m.end() || it->second.size() != sizeof(T)) return def;
    T v; memcpy(&v, it->second.data(), sizeof(T)); return v;
  }
  template <class T> size_t put(const char* k, T v) {
    PrefStore::data()[ns_][k] = std::string((const char*)&v, sizeof(T));
    return sizeof(T);
  }
 public:
  bool begin(const char* ns, bool ro = false) { ns_ = ns; if (!ro) PrefStore::writes++; return true; }
  void end() {}
  bool clear() { PrefStore::data()[ns_].clear(); return true; }
  bool getBool(const char* k, bool d = false) { return get<bool>(k, d); }
  uint8_t getUChar(const char* k, uint8_t d = 0) { return get<uint8_t>(k, d); }
  uint16_t getUShort(const char* k, uint16_t d = 0) { return get<uint16_t>(k, d); }
  uint32_t getUInt(const char* k, uint32_t d = 0) { return get<uint32_t>(k, d); }
  size_t putBool(const char* k, bool v) { return put(k, v); }
  size_t putUChar(const char* k, uint8_t v) { return put(k, v); }
  size_t putUShort(const char* k, uint16_t v) { return put(k, v); }
  size_t putUInt(const char* k, uint32_t v) { return put(k, v); }
  size_t putBytes(const char* k, const void* p, size_t n) {
    PrefStore::data()[ns_][k] = std::string((const char*)p, n); return n;
  }
  size_t getBytes(const char* k, void* p, size_t n) {
    auto& m = PrefStore::data()[ns_];
    auto it = m.find(k);
    if (it == m.end()) return 0;
    size_t c = it->second.size() < n ? it->second.size() : n;
    memcpy(p, it->second.data(), c); return c;
  }
  size_t putString(const char* k, const char* v) {
    PrefStore::data()[ns_][k] = v; return strlen(v);
  }
  size_t getString(const char* k, char* out, size_t max) {
    auto& m = PrefStore::data()[ns_];
    auto it = m.find(k);
    if (it == m.end()) { if (max) out[0] = 0; return 0; }
    size_t c = it->second.size() < max - 1 ? it->second.size() : max - 1;
    memcpy(out, it->second.data(), c); out[c] = 0; return c;
  }
};
