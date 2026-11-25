#include "boot_authority.h"

#if TAMAPOKE_AUTHORITY_BOOT && defined(ARDUINO_ARCH_ESP32)
#include <esp_partition.h>
#if TAMAPOKE_AUTHORITY_GAMEPLAY
#include <Arduino.h>
#include <nvs_flash.h>
#include <esp_ota_ops.h>
#endif

namespace {
bool nvsWritesArmed = false;

bool isNvs(const esp_partition_t *partition) {
  return partition && partition->type == ESP_PARTITION_TYPE_DATA &&
         (partition->subtype == ESP_PARTITION_SUBTYPE_DATA_NVS ||
          partition->subtype == ESP_PARTITION_SUBTYPE_DATA_NVS_KEYS);
}
}

// Arduino calls nvs_flash_init() before setup(), with a partition-erase
// fallback for some errors. Protect SDK NVS repairs and the fallback alike.
extern "C" {
esp_err_t __real_esp_partition_write(const esp_partition_t *, size_t, const void *, size_t);
esp_err_t __real_esp_partition_write_raw(const esp_partition_t *, size_t, const void *, size_t);
esp_err_t __real_esp_partition_erase_range(const esp_partition_t *, size_t, size_t);

esp_err_t __wrap_esp_partition_write(const esp_partition_t *partition, size_t offset,
                                     const void *bytes, size_t length) {
  if (isNvs(partition) && !nvsWritesArmed) return ESP_ERR_INVALID_STATE;
  return __real_esp_partition_write(partition, offset, bytes, length);
}

esp_err_t __wrap_esp_partition_write_raw(const esp_partition_t *partition, size_t offset,
                                         const void *bytes, size_t length) {
  if (isNvs(partition) && !nvsWritesArmed) return ESP_ERR_INVALID_STATE;
  return __real_esp_partition_write_raw(partition, offset, bytes, length);
}

esp_err_t __wrap_esp_partition_erase_range(const esp_partition_t *partition, size_t offset, size_t length) {
  // Allow NVS page reclamation after activation. Always reject Arduino's
  // automatic whole-partition erase fallback.
  if (isNvs(partition) && (!nvsWritesArmed || length >= partition->size)) return ESP_ERR_INVALID_STATE;
  return __real_esp_partition_erase_range(partition, offset, length);
}
}

void requireBootNvsWriteGuard() {
  // Force a reachable reference to each __real symbol. An enabled Arduino
  // image must fail to link if a required --wrap option was omitted.
  asm volatile("" :: "r"(&__real_esp_partition_write), "r"(&__real_esp_partition_write_raw),
                    "r"(&__real_esp_partition_erase_range));
}

#if TAMAPOKE_AUTHORITY_GAMEPLAY
// Storage replay nests authority, ownership and SD validation on loopTask.
size_t getArduinoLoopTaskStackSize() { return 24 * 1024; }

bool armHybridNvs() {
  nvsWritesArmed = true;
  const esp_err_t status = nvs_flash_init();
  if (status == ESP_OK) return true;
  nvsWritesArmed = false;
  Serial.printf("HYBRID NVS init failed: %s\n", esp_err_to_name(status));
  return false;
}

void reportHybridMemory() {
  const auto *running = esp_ota_get_running_partition();
  const auto *selected = esp_ota_get_boot_partition();
  if (running && selected)
    Serial.printf("BOOT SLOT: running=%s offset=0x%lx selected=%s offset=0x%lx\n",
      running->label, (unsigned long)running->address, selected->label, (unsigned long)selected->address);
  nvs_stats_t stats;
  if (nvs_get_stats(nullptr, &stats) == ESP_OK) {
    Serial.printf("NVS entries total=%u used=%u available=%u free-including-reserved=%u namespaces=%u\n",
                  static_cast<unsigned>(stats.total_entries), static_cast<unsigned>(stats.used_entries),
                  static_cast<unsigned>(stats.available_entries), static_cast<unsigned>(stats.free_entries),
                  static_cast<unsigned>(stats.namespace_count));
  }
  Serial.printf("loop stack low-water=%u bytes, heap free=%u bytes\n",
                static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)), ESP.getFreeHeap());
}
#endif
#endif
