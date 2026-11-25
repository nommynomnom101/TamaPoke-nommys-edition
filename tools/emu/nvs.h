#pragma once
// ESP-IDF NVS subset over the emulator's store.
#include "Preferences.h"

using nvs_handle_t = uint32_t;
using esp_err_t = int;
enum { ESP_OK, ESP_ERR_NVS_NOT_FOUND, ESP_ERR_NVS_TYPE_MISMATCH,
       ESP_ERR_NVS_INVALID_LENGTH, ESP_ERR_NVS_INVALID_STATE,
       ESP_ERR_NVS_NOT_ENOUGH_SPACE };
enum { NVS_READONLY, NVS_READWRITE };
enum nvs_type_t { NVS_TYPE_BLOB };

inline std::vector<std::string> &nvsNamespaces() {
  static std::vector<std::string> names{TAMAPOKE_SAVE_NAMESPACE}; return names;
}
inline NvsStore &nvsHandleStore(nvs_handle_t h) { return nvsFor(nvsNamespaces().at((h - 1) / 2)); }
inline esp_err_t nvs_open(const char *name, int mode, nvs_handle_t *h) {
  if (mode == NVS_READWRITE) ++nvsFaults().writeOpens;
  if (nvsFaults().failBegin) return ESP_ERR_NVS_INVALID_STATE;
  if (mode == NVS_READONLY && nvsFaults().missingNamespace) return ESP_ERR_NVS_NOT_FOUND;
  if (mode == NVS_READWRITE) nvsFaults().missingNamespace = false;
  auto &names = nvsNamespaces();
  size_t index = 0;
  while (index < names.size() && names[index] != name) ++index;
  if (index == names.size()) names.push_back(name);
  *h = static_cast<nvs_handle_t>(index * 2 + mode + 1);
  return ESP_OK;
}
inline void nvs_close(nvs_handle_t) {}
inline esp_err_t nvs_erase_all(nvs_handle_t h) {
  if (h % 2 != 0 || nvsFaults().failWrites.count("erase_all")) return ESP_ERR_NVS_INVALID_STATE;
  nvsHandleStore(h).clear(); observePersistence("eraseAll", "game"); return ESP_OK;
}
inline esp_err_t nvs_erase_key(nvs_handle_t h, const char *key) {
  if (h % 2 != 0 || nvsFaults().failWrites.count(key)) return ESP_ERR_NVS_INVALID_STATE;
  if (!nvsHandleStore(h).erase(key)) return ESP_ERR_NVS_NOT_FOUND;
  observePersistence("eraseKey", key); return ESP_OK;
}

inline esp_err_t nvs_find_key(nvs_handle_t h, const char *key, nvs_type_t *type) {
  if (nvsFaults().failReads.count(key)) return ESP_ERR_NVS_INVALID_STATE;
  if (!nvsHandleStore(h).count(key)) return ESP_ERR_NVS_NOT_FOUND;
  if (type) *type = NVS_TYPE_BLOB;
  return ESP_OK;
}

inline esp_err_t emuNvsRead(nvs_handle_t h, const char *key, void *out, size_t *len, bool scalar) {
  if (nvsFaults().failReads.count(key)) return ESP_ERR_NVS_INVALID_STATE;
  auto it = nvsHandleStore(h).find(key);
  if (it == nvsHandleStore(h).end()) return ESP_ERR_NVS_NOT_FOUND;
  size_t n = it->second.size();
  if (scalar && n != *len) return ESP_ERR_NVS_TYPE_MISMATCH;
  if (!out) { *len = n; return ESP_OK; }
  if (n > *len) return ESP_ERR_NVS_INVALID_LENGTH;
  if (n) memcpy(out, it->second.data(), n);
  *len = n;
  return ESP_OK;
}
template <typename T> inline esp_err_t emuNvsGetScalar(nvs_handle_t h, const char *key, T *out) {
  size_t n = sizeof(T);
  return emuNvsRead(h, key, out, &n, true);
}
inline esp_err_t nvs_get_u8(nvs_handle_t h, const char *k, uint8_t *v) { return emuNvsGetScalar(h, k, v); }
inline esp_err_t nvs_get_i8(nvs_handle_t h, const char *k, int8_t *v) { return emuNvsGetScalar(h, k, v); }
inline esp_err_t nvs_get_u16(nvs_handle_t h, const char *k, uint16_t *v) { return emuNvsGetScalar(h, k, v); }
inline esp_err_t nvs_get_i16(nvs_handle_t h, const char *k, int16_t *v) { return emuNvsGetScalar(h, k, v); }
inline esp_err_t nvs_get_u32(nvs_handle_t h, const char *k, uint32_t *v) { return emuNvsGetScalar(h, k, v); }
inline esp_err_t nvs_get_blob(nvs_handle_t h, const char *k, void *v, size_t *n) {
  if (nvsFaults().wrongBlobType.count(k)) return ESP_ERR_NVS_NOT_FOUND;
  return emuNvsRead(h, k, v, n, false);
}
inline esp_err_t nvs_get_str(nvs_handle_t h, const char *k, char *v, size_t *n) { return emuNvsRead(h, k, v, n, false); }

inline esp_err_t nvs_set_blob(nvs_handle_t h, const char *key, const void *value, size_t length) {
  auto &faults = nvsFaults();
  faults.lastBlobKey = key;
  ++faults.blobWriteAttempts;
  if (h % 2 != 0) return ESP_ERR_NVS_INVALID_STATE;
  if (faults.failWrites.count(key)) return ESP_ERR_NVS_NOT_ENOUGH_SPACE;
  const auto *bytes = static_cast<const uint8_t *>(value);
  auto shortWrite = faults.shortBlobWrites.find(key);
  if (shortWrite != faults.shortBlobWrites.end() && shortWrite->second < length) {
    nvsHandleStore(h)[key] = std::vector<uint8_t>(bytes, bytes + shortWrite->second);
    return ESP_ERR_NVS_INVALID_STATE;
  }
  auto replacement = faults.blobWriteReplacements.find(key);
  if (replacement != faults.blobWriteReplacements.end())
    nvsHandleStore(h)[key] = replacement->second;
  else
    nvsHandleStore(h)[key] = std::vector<uint8_t>(bytes, bytes + length);
  if (faults.loseReadback.count(key)) faults.failReads.insert(key);
  observePersistence("setBlob", key);
  return ESP_OK;
}

inline esp_err_t nvs_commit(nvs_handle_t h) {
  if (h % 2 != 0 || nvsFaults().failCommit ||
      nvsFaults().failBlobCommits.count(nvsFaults().lastBlobKey))
    return ESP_ERR_NVS_INVALID_STATE;
  observePersistence("commit", nvsFaults().lastBlobKey.c_str());
  return ESP_OK;
}
