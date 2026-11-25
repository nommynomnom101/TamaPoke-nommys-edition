#pragma once
#include "authority_config.h"
#include "audio.h"
#include "i18n.h"
#include <nvs.h>
#include <string.h>

// Device preferences are independent of checkpoint generations and game reset.
#if TAMAPOKE_PERSONAL_TEST
inline constexpr char DEVICE_NAMESPACE[] = "tp_prefs_test";
#else
inline constexpr char DEVICE_NAMESPACE[] = "tp_device";
#endif

inline bool deviceSettingsSave() {
  const uint8_t data[] = {'D', 'P', 1, (uint8_t)gLang, (uint8_t)audioEnabled(), audioVolume(),
    (uint8_t)(0xa5 ^ (uint8_t)gLang ^ (uint8_t)audioEnabled() ^ audioVolume())};
  nvs_handle_t h;
  if (nvs_open(DEVICE_NAMESPACE, NVS_READWRITE, &h) != ESP_OK) return false;
  bool ok = nvs_set_blob(h, "prefs", data, sizeof(data)) == ESP_OK && nvs_commit(h) == ESP_OK;
  uint8_t verify[sizeof(data)]; size_t size = sizeof(verify);
  ok = ok && nvs_get_blob(h, "prefs", verify, &size) == ESP_OK && size == sizeof(data) &&
       !memcmp(data, verify, size);
  nvs_close(h);
  return ok;
}

inline bool deviceSettingsLoad() {
  nvs_handle_t h;
  if (nvs_open(DEVICE_NAMESPACE, NVS_READONLY, &h) != ESP_OK) return false;
  uint8_t data[7]; size_t size = sizeof(data);
  bool ok = nvs_get_blob(h, "prefs", data, &size) == ESP_OK && size == sizeof(data) &&
    data[0] == 'D' && data[1] == 'P' && data[2] == 1 && data[3] < LANG_COUNT &&
    data[4] <= 1 && data[5] <= 10 && data[6] == (0xa5 ^ data[3] ^ data[4] ^ data[5]);
  nvs_close(h);
  if (ok) { gLang = (Lang)data[3]; audioRestoreSettings(data[4], data[5]); }
  return ok;
}
