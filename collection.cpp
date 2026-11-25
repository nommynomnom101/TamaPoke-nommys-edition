#include "authority_config.h"
#include "collection.h"
#include "ownership.h"
#include "collection_migration.h"
#include "pokemon_record_wire.h"
#include "sdmon.h"
#include <FS.h>
#include <SD_MMC.h>
#include <dirent.h>
#include <esp_system.h>
#include <errno.h>
#include <string.h>
#include <sys/stat.h>

SdCollection collection;

static const char *COLLECTION_DIR = TAMAPOKE_COLLECTION_ROOT;
static const char *WRITE_PROBE = TAMAPOKE_COLLECTION_ROOT "/.write-test";

#if defined(ARDUINO)
static constexpr size_t MOUNTED_PATH_BYTES = 80;
#else
// The simulated mountpoint is a host directory, often under a long temp path.
static constexpr size_t MOUNTED_PATH_BYTES = 1024;
#endif

// Index order also describes the files inspected together during recovery.
enum RecordPath { LIVE, FRESH, BACKUP, DELETED, PATH_COUNT };
static constexpr const char *SUFFIXES[] = { ".pkm", ".new", ".bak", ".del" };

static void recordPath(char *out, size_t n, uint64_t id, const char *suffix) {
  snprintf(out, n, TAMAPOKE_COLLECTION_ROOT "/%08lx%08lx%s",
           (unsigned long)(id >> 32), (unsigned long)(uint32_t)id, suffix);
}

static bool parseRecordName(const char *name, bool artifact, uint64_t &id) {
  if (strlen(name) != 20 || name[16] != '.') return false;
  char suffix[5] = ".";
  for (size_t i = 1; i < 4; i++) suffix[i] = (char)tolower((unsigned char)name[16 + i]);
  size_t first = artifact ? FRESH : LIVE;
  size_t end = artifact ? PATH_COUNT : FRESH;
  while (first < end && strcmp(suffix, SUFFIXES[first])) first++;
  if (first == end) return false;
  id = 0;
  for (size_t i = 0; i < 16; i++) {
    int c = tolower((unsigned char)name[i]);
    if (c >= '0' && c <= '9') id = (id << 4) | (c - '0');
    else if (c >= 'a' && c <= 'f') id = (id << 4) | (c - 'a' + 10);
    else return false;
  }
  return true; // a zero-ID name is inspected and reported as corrupt
}

static CollectionStatus collectionError(const char *operation, CollectionStatus status) {
  if (status != COLLECTION_OK && status != COLLECTION_NOT_FOUND)
    Serial.printf("COLLECTION ERROR: %s %s\n", operation, collectionStatusName(status));
  return status;
}

static CollectionStatus mountedPath(const char *path, char *full, size_t size) {
  const char *mount = SD_MMC.mountpoint();
  if (!mount) return COLLECTION_NOT_MOUNTED;
  int length = snprintf(full, size, "%s%s", mount, path);
  return length >= 0 && (size_t)length < size ? COLLECTION_OK : COLLECTION_IO_ERROR;
}

// Arduino File and exists() conflate an I/O error with an absent file.
static CollectionStatus pathPresence(const char *path, struct stat *out = nullptr) {
  char full[MOUNTED_PATH_BYTES];
  CollectionStatus status = mountedPath(path, full, sizeof(full));
  if (status != COLLECTION_OK) return status;
  struct stat info;
  if (stat(full, &info) == 0) {
    if (out) *out = info;
    return COLLECTION_OK;
  }
  return errno == ENOENT ? COLLECTION_NOT_FOUND : COLLECTION_IO_ERROR;
}

static DIR *openStorageDirectory(const char *path) {
  char full[MOUNTED_PATH_BYTES];
  if (mountedPath(path, full, sizeof(full)) != COLLECTION_OK) return nullptr;
  return opendir(full);
}

static DIR *openCollectionDirectory() { return openStorageDirectory(COLLECTION_DIR); }

// Restart directory enumeration after each removal: FAT offsets can change.
// The caller supplies only the fixed game root, never an asset/user path.
static bool eraseGameDirectory(const char *path, unsigned depth) {
  if (depth > 8) return false;
  for (;;) {
    DIR *dir = openStorageDirectory(path);
    if (!dir) return false;
    char child[160] = {};
    errno = 0;
    while (auto *entry = readdir(dir)) {
      if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) continue;
      const int n = snprintf(child, sizeof(child), "%s/%s", path, entry->d_name);
      if (n < 0 || n >= (int)sizeof(child)) { closedir(dir); return false; }
      break;
    }
    const int error = errno;
    if (closedir(dir) || error) return false;
    if (!child[0]) return true;
    struct stat info;
    if (pathPresence(child, &info) != COLLECTION_OK) return false;
    if (S_ISDIR(info.st_mode)) {
      if (!eraseGameDirectory(child, depth + 1) || !SD_MMC.rmdir(child)) return false;
    } else if (!S_ISREG(info.st_mode) || !SD_MMC.remove(child)) return false;
  }
}

bool SdCollection::eraseGameData() {
  if (!sdReady || sdBackupActive || !SD_MMC.mountpoint() || SD_MMC.cardType() == CARD_NONE) return false;
  struct stat info;
  const auto presence = pathPresence(COLLECTION_DIR, &info);
  if (presence == COLLECTION_NOT_FOUND) {
    if (!SD_MMC.mkdir(COLLECTION_DIR)) return false;
  } else if (presence != COLLECTION_OK || !S_ISDIR(info.st_mode)) return false;
  // Verify writes even for an empty game directory; read-only is not success.
  const char *probe = TAMAPOKE_COLLECTION_ROOT "/.reset-probe";
  const uint8_t value = 0x59;
  File file = SD_MMC.open(probe, FILE_WRITE);
  if (!file) return false;
  bool ok = file.write(&value, 1) == 1;
  file.flush(); file.close();
  File verify = SD_MMC.open(probe, FILE_READ);
  uint8_t read = 0;
  ok = ok && verify && verify.read(&read, 1) == 1 && read == value;
  verify.close();
  if (!ok || !SD_MMC.remove(probe) || !eraseGameDirectory(COLLECTION_DIR, 0)) return false;
  *this = SdCollection{};
  return true;
}

static dirent *nextEntry(DIR *dir) {
  errno = 0;
  return readdir(dir);
}

static CollectionStatus closeDirectory(DIR *dir, CollectionStatus result) {
  if (closedir(dir) != 0 && result == COLLECTION_OK) return COLLECTION_IO_ERROR;
  return result;
}

struct RecordFile {
  uint16_t version = 0;
  bool wrongId = false;
  uint8_t bytes[POKEMON_SNAPSHOT_BYTES];
};

static CollectionStatus readRecordFile(const char *path, uint64_t id, RecordFile &record,
                                       PokemonSnapshot *out = nullptr) {
  using namespace PokemonRecordWire;
  struct stat info;
  CollectionStatus presence = pathPresence(path, &info);
  if (presence != COLLECTION_OK) return presence;
  if (!S_ISREG(info.st_mode) || info.st_size < VERSION_PREFIX_BYTES) return COLLECTION_CORRUPT;

  File file = SD_MMC.open(path, FILE_READ);
  if (!file) return COLLECTION_IO_ERROR;
  size_t headerBytes = min<size_t>(info.st_size, HEADER_BYTES);
  size_t expected = 0;
  if (file.read(record.bytes, headerBytes) != headerBytes) return COLLECTION_IO_ERROR;
  SnapshotStatus header = snapshotHeader(record.bytes, headerBytes, record.version, expected);
  if (header == SnapshotStatus::UnsupportedVersion) return COLLECTION_UNSUPPORTED_VERSION;
  if (header != SnapshotStatus::Ok || (size_t)info.st_size != expected) return COLLECTION_CORRUPT;
  size_t tail = expected - headerBytes;
  if (file.read(record.bytes + headerBytes, tail) != tail) return COLLECTION_IO_ERROR;
  file.close();

  PokemonSnapshot snapshot;
  if (snapshotDecode(record.bytes, expected, snapshot) != SnapshotStatus::Ok)
    return COLLECTION_CORRUPT;
  record.wrongId = snapshot.id != id;
  if (record.wrongId) return COLLECTION_CORRUPT;
  if (out) *out = snapshot;
  return COLLECTION_OK;
}

static CollectionStatus validateLegacyPath(const char *path, uint64_t id) {
  RecordFile record;
  CollectionStatus status = readRecordFile(path, id, record);
  if (status == COLLECTION_OK && record.version != COLLECTION_RECORD_VERSION)
    return COLLECTION_UNSUPPORTED_VERSION;
  return status;
}

static CollectionStatus artifactStatus(uint64_t id) {
  CollectionStatus result = COLLECTION_NOT_FOUND;
  for (size_t i = FRESH; i < PATH_COUNT; i++) {
    char path[48];
    recordPath(path, sizeof(path), id, SUFFIXES[i]);
    RecordFile file;
    CollectionStatus status = readRecordFile(path, id, file);
    if (status == COLLECTION_OK) result = COLLECTION_UNHEALTHY;
    else if (status != COLLECTION_NOT_FOUND) return status;
  }
  return result;
}

static CollectionStatus readLive(uint64_t id, RecordFile &file, PokemonSnapshot *out = nullptr) {
  char path[48];
  recordPath(path, sizeof(path), id, SUFFIXES[LIVE]);
  CollectionStatus status = readRecordFile(path, id, file, out);
  if (status != COLLECTION_NOT_FOUND) return status;
  struct stat info;
  if (pathPresence(COLLECTION_DIR, &info) != COLLECTION_OK || !S_ISDIR(info.st_mode))
    return COLLECTION_IO_ERROR;
  return artifactStatus(id);
}

CollectionStatus SdCollection::requireRead() const {
  return sdReady && SD_MMC.cardType() != CARD_NONE && state != COLLECTION_NOT_MOUNTED
           ? COLLECTION_OK : COLLECTION_NOT_MOUNTED;
}

CollectionStatus SdCollection::availability() const { return requireRead(); }

CollectionStatus SdCollection::requireWrite() const {
  if (sdBackupActive || versionedOwnershipPresent()) return COLLECTION_READ_ONLY;
  if (!sdReady || SD_MMC.cardType() == CARD_NONE || state == COLLECTION_NOT_MOUNTED)
    return COLLECTION_NOT_MOUNTED;
  if (state != COLLECTION_OK) return state;
  return writeProbePassed ? COLLECTION_OK : COLLECTION_READ_ONLY;
}

CollectionStatus SdCollection::writeFailureStatus() const {
  uint64_t total = SD_MMC.totalBytes();
  uint64_t used = SD_MMC.usedBytes();
  if (total && used <= total && total - used < COLLECTION_RECORD_BYTES + 512)
    return COLLECTION_FULL;
  return COLLECTION_IO_ERROR;
}

CollectionStatus SdCollection::writeCandidate(const char *path,
                                               const CollectionRecord &record) {
  uint8_t bytes[COLLECTION_RECORD_BYTES];
  CollectionStatus s = collectionEncode(record, bytes);
  if (s != COLLECTION_OK) return s;
  s = writeCandidateBytes(path, bytes, sizeof(bytes));
  return s == COLLECTION_OK ? validateLegacyPath(path, record.id) : s;
}

CollectionStatus SdCollection::writeCandidateBytes(const char *path, const uint8_t *bytes, size_t size) {
  const auto s = pathPresence(path);
  if (s != COLLECTION_NOT_FOUND) return s == COLLECTION_OK ? COLLECTION_UNHEALTHY : s;
  File f = SD_MMC.open(path, FILE_WRITE);
  if (!f) return writeFailureStatus();
  size_t wrote = f.write(bytes, size);
  f.flush();
  f.close();
  if (wrote != size) {
    SD_MMC.remove(path);
    return writeFailureStatus();
  }
  return COLLECTION_OK;
}

CollectionStatus SdCollection::recoverId(uint64_t id, bool apply) {
  char paths[PATH_COUNT][48];
  RecordFile files[PATH_COUNT];
  CollectionStatus statuses[PATH_COUNT];
  bool complete = false;
  for (size_t i = LIVE; i < PATH_COUNT; i++) {
    recordPath(paths[i], sizeof(paths[i]), id, SUFFIXES[i]);
    statuses[i] = readRecordFile(paths[i], id, files[i]);
    complete |= files[i].version == POKEMON_SNAPSHOT_VERSION;
  }
  auto blocked = [&](CollectionStatus status) {
    Serial.printf("COLLECTION ERROR: recovery blocked at %s (%s); preserve this ID's files "
                  "and reconcile with a backup before retrying.\n",
                  paths[LIVE], collectionStatusName(status));
    for (size_t i = LIVE; i < PATH_COUNT; i++)
      Serial.printf("  %s: %s (TPC1 version %u)\n", SUFFIXES[i],
                    collectionStatusName(statuses[i]), (unsigned)files[i].version);
    return status;
  };

  // Decide from all four paths before changing any of them.
  for (CollectionStatus status : statuses)
    if (status != COLLECTION_OK && status != COLLECTION_NOT_FOUND && status != COLLECTION_CORRUPT)
      return blocked(status);
  for (size_t i = LIVE; i < PATH_COUNT; i++)
    if (statuses[i] == COLLECTION_CORRUPT && (files[i].version == 0 || files[i].wrongId))
      return blocked(COLLECTION_CORRUPT);
  if (!id) return blocked(COLLECTION_CORRUPT);

  auto present = [&](size_t path) { return statuses[path] != COLLECTION_NOT_FOUND; };
  if (!present(FRESH) && !present(BACKUP) && !present(DELETED))
    return blocked(COLLECTION_IO_ERROR);
  size_t prior = present(BACKUP) ? BACKUP : present(DELETED) ? DELETED : PATH_COUNT;
  if (complete) {
    size_t authority = present(LIVE) ? LIVE : prior;
    if (authority == PATH_COUNT || statuses[authority] != COLLECTION_OK ||
        files[authority].version != POKEMON_SNAPSHOT_VERSION)
      return blocked(COLLECTION_UNHEALTHY);
    // A complete artifact may be discarded only when its bytes are already
    // retained by the authority. A lone .new has no committed predecessor.
    for (size_t i = LIVE; i < PATH_COUNT; i++) {
      if (i != authority && present(i) &&
          (statuses[i] != COLLECTION_OK || files[i].version != POKEMON_SNAPSHOT_VERSION ||
           memcmp(files[authority].bytes, files[i].bytes, POKEMON_SNAPSHOT_BYTES) != 0))
        return blocked(COLLECTION_UNHEALTHY);
    }
  } else {
    // Legacy update writes .new, moves live to .bak, then promotes .new.
    // Legacy removal uses .del. Mixed update and removal artifacts have no
    // ordering evidence under the v1 protocol.
    if (present(DELETED) && (present(BACKUP) || present(FRESH)))
      return blocked(COLLECTION_UNHEALTHY);
    if (statuses[LIVE] == COLLECTION_OK && statuses[DELETED] == COLLECTION_OK &&
        memcmp(files[LIVE].bytes, files[DELETED].bytes, COLLECTION_RECORD_BYTES) != 0)
      return blocked(COLLECTION_UNHEALTHY);
    if (statuses[LIVE] != COLLECTION_OK) {
      if (prior != PATH_COUNT && statuses[prior] != COLLECTION_OK)
        return blocked(statuses[prior]);
      if (present(LIVE) && prior == PATH_COUNT) return blocked(statuses[LIVE]);
    }
  }

  if (!apply) {
    // A lone candidate has no committed predecessor. Likewise a live file
    // beside both update artifacts cannot be ordered by the rename protocol.
    if ((!present(LIVE) && prior == PATH_COUNT) ||
        (present(LIVE) && present(FRESH) && present(BACKUP)))
      return blocked(COLLECTION_UNHEALTHY);
    return COLLECTION_OK;
  }
  if (statuses[LIVE] != COLLECTION_OK && prior != PATH_COUNT) {
    if ((present(LIVE) && !SD_MMC.remove(paths[LIVE])) ||
        !SD_MMC.rename(paths[prior], paths[LIVE]))
      return blocked(COLLECTION_IO_ERROR);
    RecordFile restored;
    CollectionStatus status = readRecordFile(paths[LIVE], id, restored);
    if (status != COLLECTION_OK) return blocked(status);
    size_t length = complete ? POKEMON_SNAPSHOT_BYTES : COLLECTION_RECORD_BYTES;
    if (restored.version != files[prior].version ||
        memcmp(restored.bytes, files[prior].bytes, length) != 0)
      return blocked(COLLECTION_UNHEALTHY);
    statuses[prior] = COLLECTION_NOT_FOUND;
  }
  for (size_t i = FRESH; i < PATH_COUNT; i++)
    if (present(i) && !SD_MMC.remove(paths[i])) return blocked(COLLECTION_IO_ERROR);
  return COLLECTION_OK;
}

CollectionStatus SdCollection::recover() {
  // Close the iterator before each repair because FAT directory iteration is
  // not stable while entries are renamed or removed. One fixed-size ID is held.
  for (;;) {
    DIR *dir = openCollectionDirectory();
    if (!dir) return COLLECTION_IO_ERROR;
    uint64_t id = 0;
    dirent *entry;
    while ((entry = nextEntry(dir)) && !parseRecordName(entry->d_name, true, id)) {}
    bool found = entry != nullptr;
    CollectionStatus scan = closeDirectory(dir, errno ? COLLECTION_IO_ERROR : COLLECTION_OK);
    if (scan != COLLECTION_OK) return scan;
    if (!found) break;
    CollectionStatus s = recoverId(id);
    if (s != COLLECTION_OK) return s;
  }

  // Audit every committed record before enabling modifications. One corrupt or
  // newer-version record makes the store read-only until the card is repaired
  // by software that understands it; valid records remain individually readable.
  DIR *dir = openCollectionDirectory();
  if (!dir) return COLLECTION_IO_ERROR;
  while (dirent *entry = nextEntry(dir)) {
    uint64_t id = 0;
    if (!parseRecordName(entry->d_name, false, id)) continue;
    char path[48];
    snprintf(path, sizeof(path), "%s/%s", COLLECTION_DIR, entry->d_name);
    RecordFile record;
    CollectionStatus s = readRecordFile(path, id, record);
    if (s == COLLECTION_NOT_FOUND) s = COLLECTION_IO_ERROR; // vanished after readdir
    if (s != COLLECTION_OK) return closeDirectory(dir, collectionError(path, s));
  }
  return closeDirectory(dir, errno ? COLLECTION_IO_ERROR : COLLECTION_OK);
}

CollectionStatus SdCollection::begin() {
  if (versionedOwnershipPresent()) return COLLECTION_READ_ONLY;
  writeProbePassed = false;
  directoryMissing = false;
  if (!sdReady || SD_MMC.cardType() == CARD_NONE) return state = COLLECTION_NOT_MOUNTED;
  struct stat info;
  CollectionStatus directory = pathPresence(COLLECTION_DIR, &info);
  if (directory == COLLECTION_NOT_FOUND)
    directory = SD_MMC.mkdir(COLLECTION_DIR) ? COLLECTION_OK : COLLECTION_READ_ONLY;
  else if (directory == COLLECTION_OK && !S_ISDIR(info.st_mode))
    directory = COLLECTION_CORRUPT;
  if (directory != COLLECTION_OK) return state = collectionError(COLLECTION_DIR, directory);

  // A successful create/write/read/remove probe distinguishes a writable card
  // without touching /mons or any collection record.
  CollectionStatus probeStatus = pathPresence(WRITE_PROBE);
  if (probeStatus == COLLECTION_OK) {
    if (!SD_MMC.remove(WRITE_PROBE)) return state = collectionError(WRITE_PROBE, COLLECTION_READ_ONLY);
  } else if (probeStatus != COLLECTION_NOT_FOUND) {
    return state = collectionError(WRITE_PROBE, probeStatus);
  }
  File probe = SD_MMC.open(WRITE_PROBE, FILE_WRITE);
  const uint8_t mark[4] = { 'T', 'P', 'W', '1' };
  size_t wrote = probe ? probe.write(mark, sizeof(mark)) : 0;
  if (probe) { probe.flush(); probe.close(); }
  File check = SD_MMC.open(WRITE_PROBE, FILE_READ);
  uint8_t got[4] = {};
  size_t read = check ? check.read(got, sizeof(got)) : 0;
  if (check) check.close();
  writeProbePassed = wrote == sizeof(mark) && read == sizeof(got) &&
                     memcmp(mark, got, sizeof(mark)) == 0 &&
                     SD_MMC.remove(WRITE_PROBE);
  if (!writeProbePassed) {
    state = writeFailureStatus() == COLLECTION_FULL ? COLLECTION_FULL
                                                    : COLLECTION_READ_ONLY;
    Serial.printf("COLLECTION ERROR: SD is %s\n", collectionStatusName(state));
    return state;
  }

  state = COLLECTION_OK;
  CollectionStatus recovered = recover();
  if (recovered != COLLECTION_OK) {
    state = recovered;
    Serial.printf("COLLECTION ERROR: recovery %s\n", collectionStatusName(recovered));
  }
  return state;
}

CollectionStatus SdCollection::inspectBootStorage() {
  return inspectStorage(0, 0, false, false);
}

CollectionStatus SdCollection::inspectStorage(uint64_t outgoing, uint64_t incoming,
                                              bool handover, bool allowLoose
#if TAMAPOKE_AUTHORITY_RECOVERY
                                              , Inventory *inventory
#endif
                                              ) {
  writeProbePassed = false;
  directoryMissing = false;
  if (!sdReady || SD_MMC.cardType() == CARD_NONE) return state = COLLECTION_NOT_MOUNTED;
  struct stat info;
  state = pathPresence(COLLECTION_DIR, &info);
  if (state == COLLECTION_NOT_FOUND) {
    // Verify the mounted filesystem can actually enumerate its root before
    // interpreting a missing collection directory as empty.
    DIR *root = openStorageDirectory("/");
    if (!root) return state = COLLECTION_IO_ERROR;
    while (nextEntry(root)) {}
    state = closeDirectory(root, errno ? COLLECTION_IO_ERROR : COLLECTION_OK);
    directoryMissing = state == COLLECTION_OK;
    return state;
  }
  if (state != COLLECTION_OK) return state;
  if (!S_ISDIR(info.st_mode)) return state = COLLECTION_CORRUPT;

  DIR *dir = openCollectionDirectory();
  if (!dir) return state = COLLECTION_IO_ERROR;
  while (dirent *entry = nextEntry(dir)) {
    const char *name = entry->d_name;
    const size_t length = strlen(name);
    if (length < 4) continue;
    char suffix[5] = {};
    for (size_t i = 0; i < 4; ++i) suffix[i] = (char)tolower((unsigned char)name[length - 4 + i]);
    size_t kind = LIVE;
    while (kind < PATH_COUNT && strcmp(suffix, SUFFIXES[kind])) ++kind;
    if (kind == PATH_COUNT) continue;

    uint64_t id;
    if (!parseRecordName(name, kind != LIVE, id) || !id)
      return state = closeDirectory(dir, collectionError(name, COLLECTION_CORRUPT));
    char path[48];
    recordPath(path, sizeof(path), id, SUFFIXES[kind]);
    if (strcmp(name, path + sizeof(TAMAPOKE_COLLECTION_ROOT "/") - 1))
      return state = closeDirectory(dir, collectionError(name, COLLECTION_CORRUPT));
#if TAMAPOKE_AUTHORITY_RECOVERY
    if (inventory && (id == outgoing || id == incoming)) continue;
#endif
    RecordFile record;
    CollectionStatus checked = readRecordFile(path, id, record);
    if (checked == COLLECTION_NOT_FOUND) checked = COLLECTION_IO_ERROR;
    if (checked == COLLECTION_OK && kind != LIVE && !allowLoose) {
      const bool fresh = kind == FRESH && id == outgoing &&
        record.version == (handover ? POKEMON_SNAPSHOT_VERSION : COLLECTION_RECORD_VERSION);
      const bool deleted = kind == DELETED && id == incoming && record.version == COLLECTION_RECORD_VERSION;
      if (!fresh && !deleted) checked = COLLECTION_UNHEALTHY;
    }
    if (checked != COLLECTION_OK)
      return state = closeDirectory(dir, collectionError(path, checked));
#if TAMAPOKE_AUTHORITY_RECOVERY
    if (inventory && kind == LIVE)
      inventory->include(record.bytes, record.version == COLLECTION_RECORD_VERSION
        ? COLLECTION_RECORD_BYTES : POKEMON_SNAPSHOT_BYTES);
#endif
  }
  state = closeDirectory(dir, errno ? COLLECTION_IO_ERROR : COLLECTION_OK);
  if (state != COLLECTION_OK) return state;

  const char *migration = TAMAPOKE_COLLECTION_ROOT "/migration";
  const auto presence = pathPresence(migration, &info);
  if (presence == COLLECTION_NOT_FOUND) return state;
  if (presence != COLLECTION_OK) return state = presence;
  if (!S_ISDIR(info.st_mode)) return state = COLLECTION_CORRUPT;
  dir = openStorageDirectory(migration);
  if (!dir) return state = COLLECTION_IO_ERROR;
  while (dirent *entry = nextEntry(dir)) {
    const auto checked = collectionInspectMigrationEntry(entry->d_name);
    if (checked != COLLECTION_OK)
      return state = closeDirectory(dir, collectionError(entry->d_name, checked));
  }
  return state = closeDirectory(dir, errno ? COLLECTION_IO_ERROR : COLLECTION_OK);
}

#if TAMAPOKE_AUTHORITY_RECOVERY
void SdCollection::Inventory::include(const uint8_t *bytes, size_t length, bool add) {
  uint64_t hash = 14695981039346656037ULL;
  for (size_t i = 0; i < length; ++i) hash = (hash ^ bytes[i]) * 1099511628211ULL;
  if (add) { ++count; sum += hash; }
  else { --count; sum -= hash; }
  parity ^= hash;
}

CollectionStatus SdCollection::snapshotInventory(Inventory &out, uint64_t first, uint64_t second) {
  out = {};
  return inspectStorage(first, second, false, false, &out);
}

CollectionStatus SdCollection::inspectReplayStorage(uint64_t outgoing, uint64_t incoming, bool handover) {
  return inspectStorage(outgoing, incoming, handover, false);
}

namespace {
struct ReplayFile {
  uint64_t id;
  uint16_t version;
  const uint8_t *bytes;
  size_t length;

  void path(RecordPath kind, char (&name)[48]) const {
    recordPath(name, sizeof(name), id, SUFFIXES[kind]);
  }

  CollectionStatus inspect(RecordPath kind, bool &present) const {
    char name[48];
    path(kind, name);
    RecordFile file;
    const auto status = readRecordFile(name, id, file);
    present = status == COLLECTION_OK;
    if (status == COLLECTION_NOT_FOUND) return COLLECTION_OK;
    if (status != COLLECTION_OK) return status;
    if (file.version != version) return COLLECTION_UNSUPPORTED_VERSION;
    return memcmp(file.bytes, bytes, length) == 0 ? COLLECTION_OK : COLLECTION_EXISTS;
  }

  CollectionStatus promote(RecordPath kind, bool live) const {
    char from[48], to[48];
    path(kind, from);
    path(LIVE, to);
    if (!live && !SD_MMC.rename(from, to)) return COLLECTION_IO_ERROR;
    bool verified;
    const auto status = inspect(LIVE, verified);
    if (status != COLLECTION_OK) return status;
    if (!verified || (live && !SD_MMC.remove(from))) return COLLECTION_IO_ERROR;
    return COLLECTION_OK;
  }
};

constexpr uint8_t TORN_FRESH = 1 << PATH_COUNT;

// A journal-owned .new may be a short exact prefix after a power cut.
// Preserve any full invalid frame, future version, or mismatched prefix.
CollectionStatus snapshotFiles(const ReplayFile &file, uint8_t &files) {
  files = 0;
  for (size_t i = LIVE; i < PATH_COUNT; ++i) {
    const auto kind = static_cast<RecordPath>(i);
    bool present;
    auto status = file.inspect(kind, present);
    if (kind == FRESH && status == COLLECTION_CORRUPT) {
      char path[48];
      file.path(kind, path);
      struct stat info;
      status = pathPresence(path, &info);
      if (status != COLLECTION_OK) return status;
      if (!S_ISREG(info.st_mode) || info.st_size < 0 || (size_t)info.st_size >= file.length)
        return COLLECTION_CORRUPT;
      uint8_t prefix[POKEMON_SNAPSHOT_BYTES];
      File candidate = SD_MMC.open(path, FILE_READ);
      const size_t length = info.st_size;
      if (!candidate || (length && candidate.read(prefix, length) != length)) return COLLECTION_IO_ERROR;
      if (memcmp(prefix, file.bytes, length)) return COLLECTION_CORRUPT;
      files |= TORN_FRESH;
      continue;
    }
    if (status != COLLECTION_OK) return status;
    if (present) files |= 1 << i;
  }
  return COLLECTION_OK;
}
}

CollectionStatus SdCollection::inspectSnapshotFiles(const PokemonSnapshot &snapshot, uint8_t &files) {
  uint8_t bytes[POKEMON_SNAPSHOT_BYTES];
  if (snapshotEncode(snapshot, bytes, sizeof(bytes)) != SnapshotStatus::Ok) return COLLECTION_INVALID_ARGUMENT;
  if (directoryMissing) { files = 0; return COLLECTION_OK; }
  return snapshotFiles({snapshot.id, POKEMON_SNAPSHOT_VERSION, bytes, sizeof(bytes)}, files);
}

CollectionStatus SdCollection::ensureSnapshot(const PokemonSnapshot &snapshot) {
  if (sdBackupActive) return COLLECTION_READ_ONLY;
  uint8_t bytes[POKEMON_SNAPSHOT_BYTES], files;
  if (snapshotEncode(snapshot, bytes, sizeof(bytes)) != SnapshotStatus::Ok) return COLLECTION_INVALID_ARGUMENT;
  const ReplayFile file{snapshot.id, POKEMON_SNAPSHOT_VERSION, bytes, sizeof(bytes)};
  auto status = inspectSnapshotFiles(snapshot, files);
  if (status != COLLECTION_OK) return status;
  if (directoryMissing) {
    if (!SD_MMC.mkdir(COLLECTION_DIR)) return writeFailureStatus();
    directoryMissing = false;
  }
  char fresh[48];
  file.path(FRESH, fresh);
  if (files & TORN_FRESH) {
    if (!SD_MMC.remove(fresh)) return COLLECTION_IO_ERROR;
    files &= ~TORN_FRESH;
  }
  if (!files) {
    status = writeCandidateBytes(fresh, bytes, sizeof(bytes));
    if (status != COLLECTION_OK) return status;
    bool verified;
    status = file.inspect(FRESH, verified);
    if (status != COLLECTION_OK || !verified) return status == COLLECTION_OK ? COLLECTION_IO_ERROR : status;
    files = 1 << FRESH;
  }
  bool live = files & (1 << LIVE);
  for (size_t i = FRESH; i < PATH_COUNT; ++i) {
    if (!(files & (1 << i))) continue;
    status = file.promote(static_cast<RecordPath>(i), live);
    if (status != COLLECTION_OK) return status;
    live = true;
  }
  return COLLECTION_OK;
}

CollectionStatus SdCollection::removeSnapshot(const PokemonSnapshot &snapshot) {
  if (sdBackupActive) return COLLECTION_READ_ONLY;
  uint8_t bytes[POKEMON_SNAPSHOT_BYTES], files;
  if (snapshotEncode(snapshot, bytes, sizeof(bytes)) != SnapshotStatus::Ok) return COLLECTION_INVALID_ARGUMENT;
  const ReplayFile file{snapshot.id, POKEMON_SNAPSHOT_VERSION, bytes, sizeof(bytes)};
  auto status = inspectSnapshotFiles(snapshot, files);
  if (status != COLLECTION_OK || !files) return status;
  if (files & (1 << LIVE)) {
    char live[48], deleted[48];
    file.path(LIVE, live);
    file.path(DELETED, deleted);
    const bool hasDeleted = files & (1 << DELETED);
    if (!(hasDeleted ? SD_MMC.remove(live) : SD_MMC.rename(live, deleted))) return COLLECTION_IO_ERROR;
    bool verified;
    status = file.inspect(DELETED, verified);
    if (status != COLLECTION_OK || !verified) return status == COLLECTION_OK ? COLLECTION_IO_ERROR : status;
    files |= 1 << DELETED;
  }
  for (size_t i = FRESH; i < PATH_COUNT; ++i) {
    if (!(files & (1 << i)) && !(i == FRESH && (files & TORN_FRESH))) continue;
    char path[48];
    file.path(static_cast<RecordPath>(i), path);
    if (!SD_MMC.remove(path)) return COLLECTION_IO_ERROR;
  }
  return COLLECTION_OK;
}

CollectionStatus SdCollection::replayTransferFiles(const CollectionRecord *outgoing,
                                                    const CollectionRecord *incoming,
                                                    bool mayCreateOutgoing, bool mayHaveRemovedIncoming) {
  if (sdBackupActive) return COLLECTION_READ_ONLY;
  const auto ready = inspectReplayStorage(outgoing ? outgoing->id : 0, incoming ? incoming->id : 0);
  if (ready != COLLECTION_OK) return ready;
  // A TPT1 operation starts with a mounted Collection. A removed directory
  // cannot establish that the incoming source was successfully removed.
  if (directoryMissing) return COLLECTION_UNHEALTHY;
  uint8_t outBytes[COLLECTION_RECORD_BYTES], inBytes[COLLECTION_RECORD_BYTES];
  const ReplayFile out{outgoing ? outgoing->id : 0, COLLECTION_RECORD_VERSION, outBytes, sizeof(outBytes)};
  const ReplayFile in{incoming ? incoming->id : 0, COLLECTION_RECORD_VERSION, inBytes, sizeof(inBytes)};
  bool outLive = false, outFresh = false, inLive = false, inDeleted = false;
  if (outgoing) {
    if (collectionEncode(*outgoing, outBytes) != COLLECTION_OK) return COLLECTION_CORRUPT;
    auto status = out.inspect(LIVE, outLive);
    if (status == COLLECTION_OK) status = out.inspect(FRESH, outFresh);
    if (status != COLLECTION_OK) return status;
    if (!outLive && !mayCreateOutgoing) return COLLECTION_NOT_FOUND;
  }
  if (incoming) {
    if (collectionEncode(*incoming, inBytes) != COLLECTION_OK) return COLLECTION_CORRUPT;
    auto status = in.inspect(LIVE, inLive);
    if (status == COLLECTION_OK) status = in.inspect(DELETED, inDeleted);
    if (status != COLLECTION_OK) return status;
    if (!mayHaveRemovedIncoming && (!inLive || inDeleted)) return COLLECTION_UNHEALTHY;
  }
  if (outFresh) {
    const auto status = out.promote(FRESH, outLive);
    if (status != COLLECTION_OK) return status;
  }
  if (inDeleted) {
    const auto status = in.promote(DELETED, inLive);
    if (status != COLLECTION_OK) return status;
  }
  writeProbePassed = true;
  return COLLECTION_OK;
}

CollectionStatus SdCollection::replayHandoverFile(const PokemonSnapshot &snapshot) {
  if (sdBackupActive || versionedOwnershipPresent()) return COLLECTION_READ_ONLY;
  uint8_t bytes[POKEMON_SNAPSHOT_BYTES];
  if (snapshotEncode(snapshot, bytes, sizeof(bytes)) != SnapshotStatus::Ok)
    return COLLECTION_CORRUPT;
  auto status = inspectReplayStorage(snapshot.id, 0, true);
  if (status != COLLECTION_OK) return status;
  const ReplayFile file{snapshot.id, POKEMON_SNAPSHOT_VERSION, bytes, sizeof(bytes)};
  bool live, fresh;
  status = file.inspect(LIVE, live);
  if (status == COLLECTION_OK) status = file.inspect(FRESH, fresh);
  if (status != COLLECTION_OK) return status;
  if (directoryMissing && !SD_MMC.mkdir(COLLECTION_DIR)) return COLLECTION_IO_ERROR;
  if (!live && !fresh) {
    char name[48];
    file.path(FRESH, name);
    status = writeCandidateBytes(name, bytes, sizeof(bytes));
    if (status != COLLECTION_OK) return status;
    status = file.inspect(FRESH, fresh);
    if (status != COLLECTION_OK || !fresh)
      return status == COLLECTION_OK ? COLLECTION_IO_ERROR : status;
  }
  if (fresh) {
    status = file.promote(FRESH, live);
    if (status != COLLECTION_OK) return status;
  }
  return inspectBootStorage();
}

CollectionStatus SdCollection::replayLooseArtifacts(uint64_t protectedId) {
  if (sdBackupActive) return COLLECTION_READ_ONLY;
  const auto ready = inspectStorage(0, 0, false, true);
  if (ready != COLLECTION_OK || directoryMissing) return ready;

  Party::SavedRoster roster;
  if (Party::readSavedRoster(roster)) return state = COLLECTION_UNHEALTHY;
  for (const auto &id : roster.identities) {
    if (!id.id) continue;
    if (id.id == protectedId) return state = COLLECTION_EXISTS;
    PokemonSnapshot snapshot;
    const auto status = readSnapshot(id.id, snapshot);
    if (status != COLLECTION_NOT_FOUND) return state = status == COLLECTION_OK ? COLLECTION_EXISTS : status;
  }
  if (protectedId) {
    PokemonSnapshot snapshot;
    const auto status = readSnapshot(protectedId, snapshot);
    if (status != COLLECTION_NOT_FOUND) return state = status == COLLECTION_OK ? COLLECTION_EXISTS : status;
  }

  DIR *dir = openCollectionDirectory();
  if (!dir) return COLLECTION_IO_ERROR;
  while (dirent *entry = nextEntry(dir)) {
    uint64_t id;
    if (!parseRecordName(entry->d_name, true, id)) continue;
    // Only .pkm-with-artifact can reach this pass for a protected identity,
    // and those were checked above. Missing live files expose their artifacts
    // as an unhealthy read rather than verified absence.
    const auto status = recoverId(id, false);
    if (status != COLLECTION_OK) return state = closeDirectory(dir, status);
  }
  const auto scanned = closeDirectory(dir, errno ? COLLECTION_IO_ERROR : COLLECTION_OK);
  if (scanned != COLLECTION_OK) return state = scanned;
  const auto recovered = recover();
  if (recovered != COLLECTION_OK) return state = recovered;
  return inspectBootStorage();
}
#endif

CollectionStatus SdCollection::read(uint64_t id, CollectionRecord &out) {
  CollectionStatus ready = requireRead();
  if (ready != COLLECTION_OK) return ready;
  if (!id) return COLLECTION_INVALID_ARGUMENT;
  RecordFile file;
  CollectionStatus s = readLive(id, file);
  if (s == COLLECTION_OK) {
    if (file.version != COLLECTION_RECORD_VERSION)
      return collectionError("legacy read of a complete snapshot", COLLECTION_UNSUPPORTED_VERSION);
    CollectionStatus artifacts = artifactStatus(id);
    s = artifacts == COLLECTION_NOT_FOUND ? collectionDecode(file.bytes, COLLECTION_RECORD_BYTES, out)
                                           : artifacts;
  }
  if (s == COLLECTION_CORRUPT || s == COLLECTION_UNSUPPORTED_VERSION || s == COLLECTION_UNHEALTHY)
    state = s;
  return collectionError("read", s);
}

CollectionStatus SdCollection::readSnapshot(uint64_t id, PokemonSnapshot &out) {
  CollectionStatus ready = requireRead();
  if (ready != COLLECTION_OK) return ready;
  if (!id) return COLLECTION_INVALID_ARGUMENT;
  if (directoryMissing) return COLLECTION_NOT_FOUND;
  RecordFile file;
  CollectionStatus s = readLive(id, file, &out);
  if (s == COLLECTION_CORRUPT || s == COLLECTION_UNSUPPORTED_VERSION || s == COLLECTION_UNHEALTHY)
    state = s;
  return collectionError("read snapshot", s);
}

CollectionStatus SdCollection::add(CollectionOrigin origin, const PartyMon &mon,
                                   uint64_t &newId) {
  newId = 0;
  CollectionStatus ready = requireWrite();
  if (ready != COLLECTION_OK) return ready;
  CollectionRecord r; r.origin = origin; r.mon = mon;
  char live[48], fresh[48];
  for (uint8_t attempt = 0; attempt < 64; attempt++) {
    r.id = ((uint64_t)esp_random() << 32) | esp_random();
    if (!r.id) continue;
    bool collision = false;
    for (const char *suffix : SUFFIXES) {
      char path[48];
      recordPath(path, sizeof(path), r.id, suffix);
      CollectionStatus presence = pathPresence(path);
      if (presence == COLLECTION_OK) collision = true;
      else if (presence != COLLECTION_NOT_FOUND) return collectionError("add", presence);
    }
    if (collision) continue;
    recordPath(live, sizeof(live), r.id, ".pkm");
    recordPath(fresh, sizeof(fresh), r.id, ".new");
    CollectionStatus s = writeCandidate(fresh, r);
    if (s != COLLECTION_OK) return collectionError("add", s);
    if (!SD_MMC.rename(fresh, live)) {
      SD_MMC.remove(fresh);
      return collectionError("add", COLLECTION_IO_ERROR);
    }
    if (validateLegacyPath(live, r.id) != COLLECTION_OK) {
      // Rename may already have committed a good record. Never destroy that
      // ambiguous final copy, and return its ID so a caller can reconcile it
      // instead of unknowingly allocating a second identity.
      newId = r.id;
      return collectionError("add", COLLECTION_IO_ERROR);
    }
    newId = r.id;
    return COLLECTION_OK;
  }
  return collectionError("add", COLLECTION_EXISTS);
}

CollectionStatus SdCollection::ensure(uint64_t id, CollectionOrigin origin,
                                      const PartyMon &mon, bool &created) {
  created = false;
  CollectionStatus ready = requireWrite();
  if (ready != COLLECTION_OK) return ready;
  if (!id) return COLLECTION_INVALID_ARGUMENT;
  CollectionRecord wanted; wanted.id = id; wanted.origin = origin; wanted.mon = mon;
  uint8_t wantedBytes[COLLECTION_RECORD_BYTES];
  CollectionStatus s = collectionEncode(wanted, wantedBytes);
  if (s != COLLECTION_OK) return collectionError("ensure", s);

  CollectionRecord existing;
  s = read(id, existing);
  if (s == COLLECTION_OK) {
    uint8_t existingBytes[COLLECTION_RECORD_BYTES];
    if (collectionEncode(existing, existingBytes) != COLLECTION_OK ||
        memcmp(wantedBytes, existingBytes, sizeof(wantedBytes)) != 0)
      return collectionError("ensure", COLLECTION_EXISTS);
    return COLLECTION_OK;
  }
  if (s != COLLECTION_NOT_FOUND) return collectionError("ensure", s);
  char live[48], fresh[48];
  recordPath(live, sizeof(live), id, ".pkm");
  recordPath(fresh, sizeof(fresh), id, ".new");
  s = writeCandidate(fresh, wanted);
  if (s != COLLECTION_OK) return collectionError("ensure", s);
  if (!SD_MMC.rename(fresh, live)) {
    SD_MMC.remove(fresh);
    return collectionError("ensure", COLLECTION_IO_ERROR);
  }
  // A validation error after rename is an ambiguous commit, not proof that the
  // final record is bad. Preserve it under the caller's stable ID so the exact
  // same ensure() can safely establish the result on a later retry.
  if (validateLegacyPath(live, id) != COLLECTION_OK)
    return collectionError("ensure", COLLECTION_IO_ERROR);
  created = true;
  return COLLECTION_OK;
}

CollectionStatus SdCollection::update(uint64_t id, CollectionOrigin origin,
                                      const PartyMon &mon) {
  CollectionStatus ready = requireWrite();
  if (ready != COLLECTION_OK) return ready;
  CollectionRecord old;
  CollectionStatus s = read(id, old);
  if (s != COLLECTION_OK) return collectionError("update", s);
  CollectionRecord r; r.id = id; r.origin = origin; r.mon = mon;
  char live[48], fresh[48], backup[48];
  recordPath(live, sizeof(live), id, ".pkm");
  recordPath(fresh, sizeof(fresh), id, ".new");
  recordPath(backup, sizeof(backup), id, ".bak");
  s = writeCandidate(fresh, r);
  if (s != COLLECTION_OK) return collectionError("update", s);
  if (!SD_MMC.rename(live, backup)) {
    SD_MMC.remove(fresh);
    return collectionError("update", COLLECTION_IO_ERROR);
  }
  if (!SD_MMC.rename(fresh, live) || validateLegacyPath(live, id) != COLLECTION_OK) {
    CollectionStatus recovered = recoverId(id);
    if (recovered != COLLECTION_OK) state = recovered;
    return collectionError("update", COLLECTION_IO_ERROR);
  }
  if (!SD_MMC.remove(backup)) {
    // Both final and backup are validated; recovery will keep final next boot.
    Serial.println("COLLECTION ERROR: update backup cleanup failed");
  }
  return COLLECTION_OK;
}

CollectionStatus SdCollection::remove(uint64_t id) {
  CollectionStatus ready = requireWrite();
  if (ready != COLLECTION_OK) return ready;
  CollectionRecord old;
  CollectionStatus s = read(id, old);
  if (s != COLLECTION_OK) return collectionError("remove", s);
  char live[48], deleted[48];
  recordPath(live, sizeof(live), id, ".pkm");
  recordPath(deleted, sizeof(deleted), id, ".del");
  if (!SD_MMC.rename(live, deleted))
    return collectionError("remove", COLLECTION_IO_ERROR);
  if (validateLegacyPath(deleted, id) != COLLECTION_OK) {
    CollectionStatus recovered = recoverId(id);
    if (recovered != COLLECTION_OK) state = recovered;
    return collectionError("remove", COLLECTION_IO_ERROR);
  }
  if (!SD_MMC.remove(deleted)) {
    // Restore visibility immediately. Boot recovery does the same if power was
    // lost between rename and deletion.
    if (!SD_MMC.rename(deleted, live)) state = COLLECTION_UNHEALTHY;
    return collectionError("remove", COLLECTION_IO_ERROR);
  }
  return COLLECTION_OK;
}

CollectionStatus SdCollection::list(uint32_t offset, uint16_t limit,
                                    CollectionRecord *out, uint16_t &count,
                                    bool &more, CollectionOrigin origin) {
  return listRecords(offset, limit, out, nullptr, count, more, (uint8_t)origin);
}

CollectionStatus SdCollection::listSnapshots(uint32_t offset, uint16_t limit,
                                             PokemonSnapshot *out, uint16_t &count,
                                             bool &more, SnapshotOrigin origin) {
  return listRecords(offset, limit, nullptr, out, count, more, (uint8_t)origin);
}

CollectionStatus SdCollection::listRecords(uint32_t offset, uint16_t limit,
                                           CollectionRecord *legacy, PokemonSnapshot *snapshots,
                                           uint16_t &count, bool &more, uint8_t origin,
                                           const uint64_t *excluded) {
  count = 0; more = false;
  CollectionStatus ready = requireRead();
  if (ready != COLLECTION_OK) return ready;
  if (!limit || (!legacy && !snapshots) || origin > COLLECTION_CAUGHT)
    return COLLECTION_INVALID_ARGUMENT;
  if (directoryMissing) return COLLECTION_OK;
  DIR *dir = openCollectionDirectory();
  if (!dir) return COLLECTION_IO_ERROR;
  while (dirent *entry = nextEntry(dir)) {
    uint64_t fileId = 0;
    if (!parseRecordName(entry->d_name, false, fileId)) continue;
    if (excluded) {
      bool partyMember = false;
      for (size_t i = 0; i < PARTY_SLOTS; ++i) partyMember |= excluded[i] == fileId;
      if (partyMember) continue;
    }
    char path[48];
    snprintf(path, sizeof(path), "%s/%s", COLLECTION_DIR, entry->d_name);
    RecordFile file;
    PokemonSnapshot snapshot;
    CollectionStatus s = readRecordFile(path, fileId, file, &snapshot);
    if (s == COLLECTION_NOT_FOUND) s = COLLECTION_IO_ERROR;
    if (s != COLLECTION_OK) {
      if (s == COLLECTION_CORRUPT || s == COLLECTION_UNSUPPORTED_VERSION) state = s;
      return closeDirectory(dir, collectionError(path, s));
    }
    if (legacy && snapshot.care) continue;
    if (origin && (uint8_t)snapshot.origin != origin) continue;
    if (offset) { offset--; continue; }
    if (count == limit) {
      more = true;
      return closeDirectory(dir, COLLECTION_OK);
    }
    if (snapshots) snapshots[count] = snapshot;
    else collectionDecode(file.bytes, COLLECTION_RECORD_BYTES, legacy[count]);
    count++;
  }
  return closeDirectory(dir, errno ? COLLECTION_IO_ERROR : COLLECTION_OK);
}
