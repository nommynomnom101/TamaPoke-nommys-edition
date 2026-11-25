// In-memory NVS, persisted to a file so the pet survives between runs.
#pragma once
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <vector>
#include "persistence_fault.h"
#include "authority_config.h"

typedef std::map<std::string, std::vector<uint8_t>> NvsStore;
inline NvsStore &nvsFor(const std::string &name) { static std::map<std::string, NvsStore> stores; return stores[name]; }
inline NvsStore &nvs() { return nvsFor(TAMAPOKE_SAVE_NAMESPACE); }
void nvsLoad(const char *path);
void nvsSave(const char *path);

// Failure injection for save-path tests. Production code never sees this
// header; it is only the desktop stand-in for Arduino Preferences.
struct NvsFaults {
  bool failBegin = false;
  std::set<std::string> failReads;
  std::set<std::string> failWrites;
  std::set<std::string> loseReadback;
  bool missingNamespace = false;
  bool failCommit = false;
  std::set<std::string> failBlobCommits;
  std::string lastBlobKey;
  size_t blobWriteAttempts = 0;
  size_t writeAttempts = 0;
  size_t writeOpens = 0;
  std::set<std::string> wrongBlobType;
  std::map<std::string, size_t> shortBlobWrites;
  std::map<std::string, std::vector<uint8_t>> blobWriteReplacements;
  void reset() {
    *this = NvsFaults{};
  }
};
inline NvsFaults &nvsFaults() { static NvsFaults f; return f; }

class Preferences {
  bool started = false;
  bool canRead(const char *k) const {
    return started && !nvsFaults().failReads.count(k ? k : "");
  }
  bool canWrite(const char *k) const {
    ++nvsFaults().writeAttempts;
    return started && !nvsFaults().failWrites.count(k ? k : "");
  }
public:
  NvsStore *kv = &nvs();
  bool begin(const char *name, bool readOnly = false) {
    if (!readOnly) ++nvsFaults().writeOpens;
    if (started || nvsFaults().failBegin) return false;
    kv = &nvsFor(name);
    started = true;
    return true;
  }
  void end() { started = false; }
  bool clear() {
    ++nvsFaults().writeAttempts;
    if (!started) return false;
    kv->clear();
    return true;
  }
  bool remove(const char *k) {
    if (!canWrite(k)) return false;
    if (!kv->erase(k)) return false;
    observePersistence("erase", k);
    return true;
  }
  bool isKey(const char *k) { return started && kv->count(k) != 0; }

  template <typename T> size_t putT(const char *k, T v) {
    if (!canWrite(k)) return 0;
    std::vector<uint8_t> b(sizeof(T));
    memcpy(b.data(), &v, sizeof(T));
    (*kv)[k] = b;
    return sizeof(T);
  }
  template <typename T> T getT(const char *k, T d) {
    if (!canRead(k)) return d;
    auto it = kv->find(k);
    if (it == kv->end() || it->second.size() != sizeof(T)) return d;
    T v; memcpy(&v, it->second.data(), sizeof(T)); return v;
  }
  size_t putUChar(const char *k, uint8_t v) { return putT(k, v); }
  uint8_t getUChar(const char *k, uint8_t d = 0) { return getT(k, d); }
  size_t putChar(const char *k, int8_t v) { return putT(k, v); }
  int8_t getChar(const char *k, int8_t d = 0) { return getT(k, d); }
  size_t putBool(const char *k, bool v) { return putT(k, v); }
  bool getBool(const char *k, bool d = false) { return getT(k, d); }
  size_t putUInt(const char *k, uint32_t v) { return putT(k, v); }
  uint32_t getUInt(const char *k, uint32_t d = 0) { return getT(k, d); }
  size_t putShort(const char *k, int16_t v) { return putT(k, v); }
  int16_t getShort(const char *k, int16_t d = 0) { return getT(k, d); }
  size_t putUShort(const char *k, uint16_t v) { return putT(k, v); }
  uint16_t getUShort(const char *k, uint16_t d = 0) { return getT(k, d); }
  size_t putBytes(const char *k, const void *p, size_t n) {
    if (!canWrite(k)) return 0;
    const uint8_t *b = (const uint8_t *)p;
    (*kv)[k] = std::vector<uint8_t>(b, b + n);
    if (nvsFaults().loseReadback.count(k)) nvsFaults().failReads.insert(k);
    observePersistence("putBytes", k);
    return n;
  }
  // Size of a stored blob, 0 if absent. The firmware uses it to tell an
  // old, shorter record layout from the current one (see Party::begin).
  size_t getBytesLength(const char *k) {
    if (!started) return 0;
    auto it = kv->find(k);
    return it == kv->end() ? 0 : it->second.size();
  }
  // MATCHES THE HARDWARE, which is not the obvious behaviour. Arduino's
  // Preferences::getBytes reads the stored length first and, if it is LARGER
  // than the caller's buffer, logs and returns 0 WITHOUT COPYING ANYTHING:
  //
  //     if (len > maxLen) { log_e("not enough space in buffer"); return 0; }
  //
  // This stub used to truncate instead -- copying the first n bytes -- which is
  // the friendlier behaviour and made a whole class of save loss invisible here.
  // Flashing a build with a SMALLER DEX_COUNT over a newer save leaves dexReg,
  // the badge arrays and eggByRegion at their zero initialiser on a real board,
  // while every test on this stub happily read a sane prefix and passed.
  size_t getBytes(const char *k, void *p, size_t n) {
    if (!canRead(k)) return 0;
    auto it = kv->find(k);
    if (it == kv->end()) return 0;
    if (it->second.size() > n) return 0;      // hardware copies nothing here
    memcpy(p, it->second.data(), it->second.size());
    return it->second.size();
  }
  size_t putString(const char *k, const char *v) {
    if (!canWrite(k)) return 0;
    (*kv)[k] = std::vector<uint8_t>(v, v + strlen(v) + 1);
    return strlen(v);
  }
  size_t getString(const char *k, char *out, size_t n) {
    if (!canRead(k)) { if (n) out[0] = 0; return 0; }
    auto it = kv->find(k);
    if (it == kv->end()) { if (n) out[0] = 0; return 0; }
    size_t c = it->second.size() < n ? it->second.size() : n - 1;
    memcpy(out, it->second.data(), c);
    out[c ? c - 1 : 0] = 0;
    return c;
  }
  size_t getStringLength(const char *k) {
    if (!canRead(k)) return 0;
    auto it = kv->find(k);
    return it == kv->end() ? 0 : it->second.size();
  }
};
