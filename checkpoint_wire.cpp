#include "authority_config.h"
#include "checkpoint_wire.h"
#include "pokemon_record_wire.h"
#include <initializer_list>
#include <nvs.h>

namespace CheckpointWire {
using namespace PokemonRecordWire;
using Status = CheckpointStatus;
namespace {
constexpr char NAMESPACE[] = TAMAPOKE_SAVE_NAMESPACE;
constexpr uint32_t HALF_RANGE = 0x80000000u;

CheckpointSlotInfo readSlot(nvs_handle_t reader, const Format &format, int slot, uint8_t *bytes) {
  const char *key = format.keys[slot];
  size_t length = format.readLimit;
  esp_err_t err = nvs_get_blob(reader, key, bytes, &length);
  if (err == ESP_ERR_NVS_NOT_FOUND) {
    err = nvs_find_key(reader, key, nullptr);
    if (err == ESP_ERR_NVS_NOT_FOUND) return {Status::Missing};
    if (err == ESP_OK) return {Status::Corrupt};
  }
  if (err == ESP_ERR_NVS_INVALID_LENGTH) return {Status::Oversize, 0, err};
  if (err == ESP_ERR_NVS_TYPE_MISMATCH) return {Status::Corrupt, 0, err};
  if (err != ESP_OK) return {Status::NvsReadError, 0, err};
  if (length < HEADER || length > format.readLimit) return {Status::InvalidSize};
  if (memcmp(bytes, format.magic, 4) != 0) return {Status::Corrupt};
  if (get16(bytes + 6) != HEADER || get32(bytes + 8) != length) return {Status::InvalidSize};
  const uint32_t checksum = get32(bytes + 12);
  if (checksum != recordCrc(bytes, length)) return {Status::Corrupt};
  const uint16_t version = get16(bytes + 4);
  if (!version) return {Status::Corrupt};
  if (version > format.writeVersion) return {Status::UnsupportedVersion};
  const auto status = format.validate(version, bytes + HEADER, length - HEADER);
  if (status != Status::Ok) return {status};
  return {Status::Ok, get32(bytes + 16), 0, checksum};
}
}

void seal(const Format &format, uint8_t *bytes, size_t length, uint32_t generation) {
  memcpy(bytes, format.magic, 4);
  put16(bytes + 4, format.writeVersion);
  put16(bytes + 6, HEADER);
  put32(bytes + 8, length);
  put32(bytes + 16, generation);
  put32(bytes + 12, recordCrc(bytes, length));
}

CheckpointSlotInfo read(const Format &format, int slot, uint8_t *bytes) {
  nvs_handle_t reader;
  const esp_err_t err = nvs_open(NAMESPACE, NVS_READONLY, &reader);
  if (err == ESP_ERR_NVS_NOT_FOUND) return {Status::Missing};
  if (err != ESP_OK) return {Status::NvsReadError, 0, err};
  auto info = readSlot(reader, format, slot, bytes);
  nvs_close(reader);
  return info;
}

CheckpointResult scan(const Format &format, int unverifiedSlot, uint8_t *selectedBytes) {
  CheckpointResult result;
  uint8_t bytes[2][MAX_BYTES];
  nvs_handle_t reader;
  const esp_err_t err = nvs_open(NAMESPACE, NVS_READONLY, &reader);
  for (int slot = 0; slot < 2; ++slot) {
    if (slot == unverifiedSlot) result.slots[slot].status = Status::Unverified;
    else if (err == ESP_OK) result.slots[slot] = readSlot(reader, format, slot, bytes[slot]);
    else if (err == ESP_ERR_NVS_NOT_FOUND) result.slots[slot].status = Status::Missing;
    else result.slots[slot] = {Status::NvsReadError, 0, err};
  }
  if (err == ESP_OK) nvs_close(reader);
  else if (err != ESP_ERR_NVS_NOT_FOUND) result.nvsError = err;

  const auto &a = result.slots[0];
  const auto &b = result.slots[1];
  for (auto blocker : {Status::NvsReadError, Status::UnsupportedVersion, Status::Oversize}) {
    if (a.status == blocker || b.status == blocker) {
      result.status = blocker;
      return result;
    }
  }

  int selected = -1;
  if (a.status == Status::Ok && b.status == Status::Ok) {
    const uint32_t distance = a.generation - b.generation;
    if (distance == 0 || distance == HALF_RANGE) {
      result.status = Status::AmbiguousGeneration;
      return result;
    }
    selected = distance < HALF_RANGE ? 0 : 1;
  } else if (a.status == Status::Ok) {
    selected = 0;
  } else if (b.status == Status::Ok) {
    selected = 1;
  }

  if (selected >= 0) {
    result.status = Status::Ok;
    result.slot = selected;
    result.generation = result.slots[selected].generation;
    if (selectedBytes) memcpy(selectedBytes, bytes[selected], get32(bytes[selected] + 8));
  } else {
    result.status = Status::Missing;
    for (auto failure : {Status::Unverified, Status::Corrupt, Status::InvalidSize}) {
      if (a.status == failure || b.status == failure) {
        result.status = failure;
        break;
      }
    }
  }
  return result;
}

CheckpointResult Writer::put(const Format &format, int slot, const uint8_t *bytes, size_t length) {
  CheckpointResult result;
  if (suspended()) {
    result.status = Status::WriteSuspended;
    result.slot = unverifiedSlot;
    result.slots[unverifiedSlot].status = Status::Unverified;
    result.nvsError = writeError;
    return result;
  }
  result.slot = slot;
  result.slots[slot] = {Status::Unverified};
  result.status = Status::NvsWriteError;
  nvs_handle_t writer;
  esp_err_t err = nvs_open(NAMESPACE, NVS_READWRITE, &writer);
  if (err == ESP_OK) {
    err = nvs_set_blob(writer, format.keys[slot], bytes, length);
    if (err == ESP_OK) {
      result.status = Status::NvsCommitError;
      err = nvs_commit(writer);
    }
    nvs_close(writer);
  }
  if (err == ESP_OK) {
    uint8_t actual[MAX_BYTES];
    auto verified = read(format, slot, actual);
    if (verified.status == Status::Ok &&
        (get32(actual + 8) != length || memcmp(bytes, actual, length) != 0))
      verified = {Status::Unverified};
    result.slots[slot] = verified;
    if (verified.status == Status::Ok) {
      result.status = Status::Ok;
      result.generation = verified.generation;
      return result;
    }
    result.status = Status::VerifyFailed;
    err = verified.nvsError;
  }
  unverifiedSlot = slot;
  writeError = result.nvsError = err;
  return result;
}
}
