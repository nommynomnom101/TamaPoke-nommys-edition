#include "authority_config.h"
#include "party.h"
#include <stdlib.h>
#include <string.h>
#include <esp_system.h>
#include <nvs.h>
#include <initializer_list>
#include "dex.h"
#if TAMAPOKE_AUTHORITY_RECOVERY
#include "collection_migration.h"
#endif

Party party;

static const size_t PARTY_META_BYTES = 12 + PARTY_SLOTS * 20;
static const uint16_t PARTY_META_VERSION = 1;

static void put16(uint8_t *p, uint16_t v) { p[0]=(uint8_t)v; p[1]=(uint8_t)(v>>8); }
static void put32(uint8_t *p, uint32_t v) {
  for(uint8_t i=0;i<4;i++) p[i]=(uint8_t)(v>>(8*i));
}
static void put64(uint8_t *p, uint64_t v) {
  for(uint8_t i=0;i<8;i++) p[i]=(uint8_t)(v>>(8*i));
}
static uint16_t get16(const uint8_t *p) { return (uint16_t)p[0]|((uint16_t)p[1]<<8); }
static uint32_t get32(const uint8_t *p) {
  uint32_t v=0; for(uint8_t i=0;i<4;i++) v|=(uint32_t)p[i]<<(8*i); return v;
}
static uint64_t get64(const uint8_t *p) {
  uint64_t v=0; for(uint8_t i=0;i<8;i++) v|=(uint64_t)p[i]<<(8*i); return v;
}
static uint32_t crc32(const uint8_t *p,size_t n) {
  uint32_t c=0xFFFFFFFFu;
  while(n--){c^=*p++;for(uint8_t b=0;b<8;b++)c=(c>>1)^(0xEDB88320u&(uint32_t)-(int32_t)(c&1));}
  return ~c;
}
static void hashByte(uint64_t &h,uint8_t v){h^=v;h*=1099511628211ULL;}
static void hash16(uint64_t &h,uint16_t v){hashByte(h,(uint8_t)v);hashByte(h,(uint8_t)(v>>8));}

uint64_t partyMonFingerprint(const PartyMon &m) {
  uint64_t h=1469598103934665603ULL;
  const char tag[]="TamaPoke-party-mon-v1";
  for(size_t i=0;i<sizeof(tag)-1;i++) hashByte(h,(uint8_t)tag[i]);
  hash16(h,(uint16_t)m.dex); hash16(h,m.level); hash16(h,m.medals);
  hashByte(h,m.ivAtk);hashByte(h,m.ivDef);hashByte(h,m.ivSpe);hashByte(h,m.ivHp);
  hashByte(h,m.trAtk);hashByte(h,m.trDef);hashByte(h,m.trSpe);hashByte(h,m.shiny);
  for(size_t i=0;i<sizeof(m.nick);i++)hashByte(h,(uint8_t)m.nick[i]);
  for(uint8_t i=0;i<MOVE_SLOTS;i++)hashByte(h,m.moves[i]);
  return h?h:1;
}

static void encodeMetadata(const PartyIdentity ids[PARTY_SLOTS],uint8_t out[PARTY_META_BYTES]) {
  memset(out,0,PARTY_META_BYTES); memcpy(out,"TPI1",4);
  put16(out+4,PARTY_META_VERSION); put16(out+6,PARTY_META_BYTES);
  for(uint8_t i=0;i<PARTY_SLOTS;i++){
    uint8_t *p=out+12+i*20; put64(p,ids[i].id); p[8]=ids[i].origin; put64(p+12,ids[i].fingerprint);
  }
  put32(out+8,crc32(out,PARTY_META_BYTES));
}

static bool decodeMetadata(const uint8_t *in,size_t n,PartyIdentity ids[PARTY_SLOTS],
                           Party::RosterDiagnostic *diagnostic = nullptr) {
  auto invalid = [&](const char *reason, int slot = -1) {
    if (diagnostic) { diagnostic->reason = reason; diagnostic->slot = slot; }
    return false;
  };
  if(n!=PARTY_META_BYTES) return invalid("metadata-length");
  if(memcmp(in,"TPI1",4)) return invalid("metadata-magic");
  if(get16(in+4)!=PARTY_META_VERSION) return invalid("metadata-version");
  if(get16(in+6)!=PARTY_META_BYTES) return invalid("metadata-declared-length");
  uint8_t checked[PARTY_META_BYTES];memcpy(checked,in,n);uint32_t stored=get32(checked+8);
  memset(checked+8,0,4);if(stored!=crc32(checked,n))return invalid("metadata-crc");
  for(uint8_t i=0;i<PARTY_SLOTS;i++){
    const uint8_t *p=in+12+i*20;ids[i].id=get64(p);ids[i].origin=p[8];ids[i].fingerprint=get64(p+12);
    if((ids[i].id==0)!=(ids[i].origin==0)||(ids[i].id==0)!=(ids[i].fingerprint==0)||ids[i].origin>2)
      return invalid("metadata-identity-fields", i);
    for (uint8_t j = 0; j < i; j++)
      if (ids[i].id && ids[i].id == ids[j].id) return invalid("metadata-duplicate-id", i);
  }
  return true;
}

static bool identityMatchesMon(const PartyIdentity &id, const PartyMon &mon) {
  return mon.empty() ? id.id == 0 : id.id && id.fingerprint == partyMonFingerprint(mon);
}

static bool sameIdentity(const PartyIdentity &a, const PartyIdentity &b) {
  return a.id == b.id && a.origin == b.origin && a.fingerprint == b.fingerprint;
}

static bool samePartyMon(const PartyMon &a, const PartyMon &b) {
  return a.dex == b.dex && a.level == b.level && a.medals == b.medals &&
         a.ivAtk == b.ivAtk && a.ivDef == b.ivDef && a.ivSpe == b.ivSpe &&
         a.ivHp == b.ivHp && a.trAtk == b.trAtk && a.trDef == b.trDef &&
         a.trSpe == b.trSpe && a.shiny == b.shiny &&
         memcmp(a.nick, b.nick, sizeof(a.nick)) == 0 &&
         memcmp(a.moves, b.moves, sizeof(a.moves)) == 0;
}

// Party blobs predate moves and can also have more slots in another build.
// Read the complete stored blob before interpreting any slot.
static bool readPartyBlob(nvs_handle_t reader, PartyMon (&out)[PARTY_SLOTS], size_t &stored) {
  stored = 0;
  esp_err_t status = nvs_get_blob(reader, "party", nullptr, &stored);
  if (status == ESP_ERR_NVS_NOT_FOUND)
    return nvs_find_key(reader, "party", nullptr) == ESP_ERR_NVS_NOT_FOUND;
  if (status != ESP_OK || !stored) return false;
  size_t length = stored;
  if (stored == sizeof(out))
    return nvs_get_blob(reader, "party", out, &length) == ESP_OK && length == stored;
  if (stored > sizeof(out) && stored % sizeof(PartyMon) == 0) {
    uint8_t *bytes = (uint8_t *)malloc(stored);
    if (!bytes) return false;
    bool ok = nvs_get_blob(reader, "party", bytes, &length) == ESP_OK && length == stored;
    if (ok) memcpy(out, bytes, sizeof(out));
    free(bytes);
    return ok;
  }
  if (stored < sizeof(out) && stored % PARTY_SLOTS == 0) {
    uint8_t bytes[sizeof(out)];
    if (nvs_get_blob(reader, "party", bytes, &length) != ESP_OK || length != stored)
      return false;
    size_t stride = stored / PARTY_SLOTS;
    for (uint8_t i = 0; i < PARTY_SLOTS; i++)
      memcpy(&out[i], bytes + i * stride, stride);
    return true;
  }
  return false;
}

const char *Party::readSavedRoster(SavedRoster &out, RosterDiagnostic *diagnostic) {
  if (diagnostic) *diagnostic = RosterDiagnostic{};
  auto invalid = [&](const char *key, const char *reason, int slot = -1) {
    if (diagnostic) { diagnostic->reason = reason; diagnostic->slot = slot; }
    return key;
  };
  nvs_handle_t reader;
  SavedRoster saved;
  const auto opened = nvs_open(TAMAPOKE_SAVE_NAMESPACE, NVS_READONLY, &reader);
  if (opened == ESP_ERR_NVS_NOT_FOUND) { out = saved; return nullptr; }
  if (opened != ESP_OK) return invalid("tamapoke", "namespace-read");

  PartyMon box[BOX_SLOTS];
  uint8_t meta[PARTY_META_BYTES];
  size_t partyBytes = sizeof(saved.slots), boxBytes = sizeof(box), metaBytes = sizeof(meta);
  const auto partyStatus = nvs_get_blob(reader, "party", saved.slots, &partyBytes);
  // Box was introduced after moves (43d5c21 after afbfe28): its known
  // historical layout is exactly 18 * 30 bytes. Never guess another stride.
  const auto boxStatus = nvs_get_blob(reader, "box", box, &boxBytes);
  const auto metaStatus = nvs_get_blob(reader, "pmeta", meta, &metaBytes);
  const bool partyAbsent = partyStatus == ESP_ERR_NVS_NOT_FOUND &&
    nvs_find_key(reader, "party", nullptr) == ESP_ERR_NVS_NOT_FOUND;
  const bool boxAbsent = boxStatus == ESP_ERR_NVS_NOT_FOUND &&
    nvs_find_key(reader, "box", nullptr) == ESP_ERR_NVS_NOT_FOUND;
  const bool metaAbsent = metaStatus == ESP_ERR_NVS_NOT_FOUND &&
    nvs_find_key(reader, "pmeta", nullptr) == ESP_ERR_NVS_NOT_FOUND;
  nvs_close(reader);

  if (!partyAbsent && (partyStatus != ESP_OK || partyBytes != sizeof(saved.slots)))
    return invalid("party", "party-read-type-or-length");
  if (!boxAbsent && (boxStatus != ESP_OK || boxBytes != sizeof(box)))
    return invalid("box", "box-read-type-or-length");
  if (!metaAbsent && metaStatus != ESP_OK) return invalid("pmeta",
    metaStatus == ESP_ERR_NVS_INVALID_LENGTH ? "metadata-length" : "metadata-read-or-type");
  if (!metaAbsent && !decodeMetadata(meta, metaBytes, saved.identities, diagnostic)) return "pmeta";
  bool populated=false;
  for (const auto &slot : box) populated |= slot.dex != 0;
  if (populated) {
#if TAMAPOKE_AUTHORITY_RECOVERY
    if (const char *key=collectionVerifyLegacyBox(box)) return invalid(key, "box-handoff-unverified");
#else
    return invalid("box", "box-handoff-unverified");
#endif
  }
  for (int i = 0; i < PARTY_SLOTS; ++i) {
    const auto &slot = saved.slots[i];
    if (slot.dex < 0 || slot.dex > DEX_COUNT) return invalid("party", "party-species-range", i);
    if (!identityMatchesMon(saved.identities[i], slot)) {
      if (diagnostic) {
        diagnostic->storedFingerprint = saved.identities[i].fingerprint;
        diagnostic->actualFingerprint = slot.empty() ? 0 : partyMonFingerprint(slot);
      }
      return invalid("pmeta", metaAbsent ? "metadata-absent-for-populated-party" :
        slot.empty() ? "identity-on-empty-slot" : !saved.identities[i].id ?
        "identity-missing-for-populated-slot" : "slot-fingerprint", i);
    }
  }
  out = saved;
  return nullptr;
}

void Party::reportSavedRoster() {
  SavedRoster roster;
  RosterDiagnostic diagnostic;
  const char *key = readSavedRoster(roster, &diagnostic);
  Serial.printf("PARTY CHECK: key=%s reason=%s slot=%d (zero-based)\n",
                key ? key : "-", diagnostic.reason, diagnostic.slot);
  if (diagnostic.storedFingerprint || diagnostic.actualFingerprint)
    Serial.printf("PARTY CHECK: stored-fingerprint=%016llx actual-fingerprint=%016llx\n",
      (unsigned long long)diagnostic.storedFingerprint, (unsigned long long)diagnostic.actualFingerprint);
  nvs_handle_t reader;
  const auto opened = nvs_open(TAMAPOKE_SAVE_NAMESPACE, NVS_READONLY, &reader);
  Serial.printf("PARTY CHECK: namespace-read-status=%d expected-party=%u expected-pmeta=%u expected-box=%u\n",
    (int)opened, (unsigned)sizeof(roster.slots), (unsigned)PARTY_META_BYTES,
    (unsigned)(BOX_SLOTS * sizeof(PartyMon)));
  if (opened != ESP_OK) return;
  uint8_t headerRecord[2048];
  for (const char *name : {"party", "pmeta", "box", "xfer", "fare", "own_roster", "own_tx",
                          "svcp_a", "svcp_b", "plcp_a", "plcp_b", "pkcp_a", "pkcp_b"}) {
    size_t length = 0;
    const auto status = nvs_get_blob(reader, name, nullptr, &length);
    Serial.printf("PARTY CHECK: key=%s read-status=%d find-status=%d length=%u\n", name,
      (int)status, (int)nvs_find_key(reader, name, nullptr), (unsigned)length);
    if (!strcmp(name, "party") || !strcmp(name, "pmeta") || !strcmp(name, "box")) continue;
    if (status == ESP_OK && length >= 8 && length <= sizeof(headerRecord)) {
      size_t read = length;
      if (nvs_get_blob(reader, name, headerRecord, &read) == ESP_OK && read == length)
        Serial.printf("PARTY CHECK: key=%s magic-hex=%02x%02x%02x%02x version=%u header-word6=%u (unvalidated)\n",
          name, headerRecord[0], headerRecord[1], headerRecord[2], headerRecord[3],
          (unsigned)get16(headerRecord + 4), (unsigned)get16(headerRecord + 6));
    }
  }
  uint8_t meta[PARTY_META_BYTES];
  size_t length = sizeof(meta);
  if (nvs_get_blob(reader, "pmeta", meta, &length) == ESP_OK && length >= 12) {
    const uint32_t stored = get32(meta + 8);
    memset(meta + 8, 0, 4);
    Serial.printf("PARTY CHECK: TPI1-magic=%u version=%u declared-length=%u crc-stored=%08lx crc-calculated=%08lx\n",
      (unsigned)(memcmp(meta, "TPI1", 4) == 0), (unsigned)get16(meta + 4),
      (unsigned)get16(meta + 6), (unsigned long)stored, (unsigned long)crc32(meta, length));
  }
  nvs_close(reader);
}

Party::SavedOwner Party::readSavedOwner(uint64_t id, PartyMon &mon, PartyIdentity &identity) {
  SavedRoster saved;
  if (readSavedRoster(saved)) return SavedOwner::Unknown;
  int found = -1;
  for (int i = 0; i < PARTY_SLOTS; ++i) {
    if (!saved.slots[i].empty() && (!id || saved.identities[i].id == id)) found = i;
  }
  if (found < 0) return SavedOwner::Absent;
  mon = saved.slots[found];
  identity = saved.identities[found];
  return SavedOwner::Present;
}

bool Party::loadVerifiedRoster() {
  SavedRoster saved;
  if (readSavedRoster(saved)) return false;
  memcpy(slots, saved.slots, sizeof(slots));
  memcpy(identities, saved.identities, sizeof(identities));
  for (auto &slot : box) slot = PartyMon{};
  partyLoaded = boxLoaded = metadataLoaded = metadataConsistent = true;
  return true;
}

#if TAMAPOKE_AUTHORITY_RECOVERY
bool Party::replayBoxIsEmpty() {
  nvs_handle_t reader;
  if (nvs_open(TAMAPOKE_SAVE_NAMESPACE, NVS_READONLY, &reader) != ESP_OK) return false;
  PartyMon box[BOX_SLOTS];
  size_t length = sizeof(box);
  const auto status = nvs_get_blob(reader, "box", box, &length);
  const bool absent = status == ESP_ERR_NVS_NOT_FOUND &&
    nvs_find_key(reader, "box", nullptr) == ESP_ERR_NVS_NOT_FOUND;
  nvs_close(reader);
  if (absent) return true;
  if (status != ESP_OK || length != sizeof(box)) return false;
  for (const auto &slot : box) if (!slot.empty()) return false;
  return true;
}
#endif

// Same NVS namespace as the pet on purpose: WIPE (Pet::factoryReset) calls
// clear() on it, and a factory reset that left the party behind would be a lie.
void Party::begin() {
  // Start from empty: getBytes() leaves the destination untouched when the key
  // is missing, so without this a reload after a wipe would keep showing the
  // old party out of RAM.
  for (auto &s : slots) s = PartyMon();
  for (auto &s : box) s = PartyMon();
  for (auto &id : identities) id = PartyIdentity();
  partyLoaded = boxLoaded = metadataLoaded = metadataConsistent = false;
  partyBlockedLogged = boxBlockedLogged = metadataBlockedLogged = false;
  if (!storageReady) {
    storageReady = prefs.begin(TAMAPOKE_SAVE_NAMESPACE, false);
    if (!storageReady) {
      Serial.println("NVS ERROR Party::begin: open tamapoke failed");
      return;
    }
  }
  nvs_handle_t reader;
  bool readerOpen = nvs_open(TAMAPOKE_SAVE_NAMESPACE, NVS_READONLY, &reader) == ESP_OK;
  size_t stored = 0;
  partyLoaded = readerOpen && readPartyBlob(reader, slots, stored);
  bool journalAbsent = readerOpen &&
    nvs_find_key(reader, "xfer", nullptr) == ESP_ERR_NVS_NOT_FOUND;
  if (partyLoaded && stored && stored < sizeof(slots) && journalAbsent)
    savePartyBlob(); // rewrite the legacy stride once
  if (!partyLoaded)
    Serial.printf("NVS ERROR Party::begin: party read failed (len=%u)\n",
                  (unsigned)stored);
  // a blob written by an older/newer build could hold nonsense; drop anything
  // that is not a real Pokedex number rather than indexing DEX_TBL with it
  for (auto &s : slots) {
    if (s.dex < 1 || s.dex > DEX_COUNT) s.dex = 0;
    s.nick[sizeof(s.nick) - 1] = 0;
  }
  // Identity is additive and explicitly encoded; PartyMon's binary layout is
  // untouched. Old saves legitimately lack this key and are assigned Raised
  // identities once. A present but inconsistent blob blocks transfers rather
  // than guessing whether a slot was replaced during an interrupted write.
  if (partyLoaded) {
    uint8_t bytes[PARTY_META_BYTES];
    size_t metaStored = sizeof(bytes);
    esp_err_t status = nvs_get_blob(reader, "pmeta", bytes, &metaStored);
    if (status == ESP_ERR_NVS_NOT_FOUND && journalAbsent &&
        nvs_find_key(reader, "pmeta", nullptr) == ESP_ERR_NVS_NOT_FOUND) {
      metadataLoaded=metadataConsistent=true;
      for(uint8_t i=0;i<PARTY_SLOTS;i++) if(!slots[i].empty()) assignNewIdentity(i,1);
      if(!saveMetadataBlob()) metadataLoaded=metadataConsistent=false;
    } else if (status == ESP_OK && decodeMetadata(bytes, metaStored, identities)) {
      metadataLoaded = metadataConsistent = true;
      for (uint8_t i = 0; i < PARTY_SLOTS; i++)
        metadataConsistent &= identityMatchesMon(identities[i], slots[i]);
    }
    if(!metadataLoaded) Serial.println("NVS ERROR Party::begin: identity metadata unavailable or invalid");
    else if(!metadataConsistent) Serial.println("NVS ERROR Party::begin: identity metadata does not match party");
  }
  if (readerOpen) nvs_close(reader);
  // The box is a separate key and simply absent on an older save, which leaves
  // it zeroed -- exactly what an empty box is.
  size_t boxStored = prefs.getBytesLength("box");
  if (!boxStored && !prefs.isKey("box")) {
    boxLoaded = true;                         // legitimately not created yet
  } else if (boxStored == sizeof(box)) {
    boxLoaded = prefs.getBytes("box", box, sizeof(box)) == sizeof(box);
  } else if (boxStored > sizeof(box) && boxStored % sizeof(PartyMon) == 0) {
    // Same as the party above: a later build with more box slots. Keep the
    // first BOX_SLOTS rather than dropping the whole box on the floor, which is
    // what happened before -- getBytes refuses an oversized blob outright.
    uint8_t *tmp = (uint8_t *)malloc(boxStored);
    if (tmp) {
      if (prefs.getBytes("box", tmp, boxStored) == boxStored) {
        memcpy(box, tmp, sizeof(box));
        boxLoaded = true;
      }
      free(tmp);
    }
  }
  if (!boxLoaded)
    Serial.printf("NVS ERROR Party::begin: box read failed (len=%u)\n",
                  (unsigned)boxStored);
  for (auto &s : box) {
    if (s.dex < 1 || s.dex > DEX_COUNT) s.dex = 0;
    s.nick[sizeof(s.nick) - 1] = 0;
  }
}

bool Party::savePartyBlob(size_t preserveLength) {
  if (!storageReady || !partyLoaded) {
    if (!partyBlockedLogged) {
      Serial.println("NVS ERROR Party::save: blocked after failed initialization/load");
      partyBlockedLogged = true;
    }
    return false;
  }
  if (preserveLength > sizeof(slots)) {
    // Preserve the suffix from a build with more slots.
    uint8_t *bytes = (uint8_t *)malloc(preserveLength);
    uint8_t *check = (uint8_t *)malloc(preserveLength);
    bool ok = bytes && check &&
              prefs.getBytes("party", bytes, preserveLength) == preserveLength;
    if (ok) {
      memcpy(bytes, slots, sizeof(slots));
      ok = prefs.putBytes("party", bytes, preserveLength) == preserveLength &&
           prefs.getBytes("party", check, preserveLength) == preserveLength &&
           memcmp(bytes, check, preserveLength) == 0;
    }
    free(check);
    free(bytes);
    if (!ok) Serial.println("NVS ERROR Party::save: extended party write unverified");
    return ok;
  }
  size_t wrote = prefs.putBytes("party", slots, sizeof(slots));
  PartyMon check[PARTY_SLOTS];
  bool ok=wrote==sizeof(slots)&&prefs.getBytes("party",check,sizeof(check))==sizeof(check)&&
          memcmp(check,slots,sizeof(slots))==0;
  if (!ok)
    Serial.printf("NVS ERROR Party::save: party wrote %u/%u\n",
                  (unsigned)wrote, (unsigned)sizeof(slots));
  return ok;
}

bool Party::saveMetadataBlob() {
  if(!storageReady||!metadataLoaded){
    if(!metadataBlockedLogged){Serial.println("NVS ERROR Party::save: identity metadata unavailable");metadataBlockedLogged=true;}
    return false;
  }
  uint8_t bytes[PARTY_META_BYTES],check[PARTY_META_BYTES];encodeMetadata(identities,bytes);
  size_t wrote=prefs.putBytes("pmeta",bytes,sizeof(bytes));
  bool ok=wrote==sizeof(bytes)&&prefs.getBytes("pmeta",check,sizeof(check))==sizeof(check)&&!memcmp(bytes,check,sizeof(bytes));
  if(!ok)Serial.printf("NVS ERROR Party::save: pmeta wrote %u/%u\n",(unsigned)wrote,(unsigned)sizeof(bytes));
  return ok;
}

void Party::save() {
  if(metadataLoaded&&metadataConsistent){
    for(uint8_t i=0;i<PARTY_SLOTS;i++){
      if(slots[i].empty()) identities[i]=PartyIdentity();
      else if(identities[i].id) identities[i].fingerprint=partyMonFingerprint(slots[i]);
      else assignNewIdentity(i,1);
    }
  }
  bool partyOk=savePartyBlob();
  if(partyOk&&metadataLoaded&&metadataConsistent) saveMetadataBlob();
}

void Party::boxSave() {
  if (!storageReady || !boxLoaded) {
    if (!boxBlockedLogged) {
      Serial.println("NVS ERROR Party::boxSave: blocked after failed initialization/load");
      boxBlockedLogged = true;
    }
    return;
  }
  size_t wrote = prefs.putBytes("box", box, sizeof(box));
  if (wrote != sizeof(box))
    Serial.printf("NVS ERROR Party::boxSave: box wrote %u/%u\n",
                  (unsigned)wrote, (unsigned)sizeof(box));
}

uint8_t Party::boxCount() const {
  uint8_t n = 0;
  for (auto &s : box)
    if (!s.empty()) n++;
  return n;
}

int Party::boxFirstFree() const {
  for (int i = 0; i < BOX_SLOTS; i++)
    if (box[i].empty()) return i;
  return -1;
}

bool Party::boxAdd(const PartyMon &m) {
  int i = boxFirstFree();
  if (i < 0) return false;
  box[i] = m;
  boxSave();
  return true;
}

void Party::boxReleaseAt(uint8_t i) {
  if (i >= BOX_SLOTS) return;
  box[i] = PartyMon();
  boxSave();
}

void Party::swapPartyBox(uint8_t partyIdx, uint8_t boxIdx) {
  if (partyIdx >= PARTY_SLOTS || boxIdx >= BOX_SLOTS) return;
  PartyMon t = slots[partyIdx];
  slots[partyIdx] = box[boxIdx];
  box[boxIdx] = t;
  identities[partyIdx]=PartyIdentity();
  if(metadataLoaded&&!slots[partyIdx].empty()) assignNewIdentity(partyIdx,1);
  save();
  boxSave();
}

uint8_t Party::count() const {
  uint8_t n = 0;
  for (auto &s : slots)
    if (!s.empty()) n++;
  return n;
}

int Party::firstFree() const {
  for (int i = 0; i < PARTY_SLOTS; i++)
    if (slots[i].empty()) return i;
  return -1;
}

bool Party::add(const PartyMon &m) {
  int i = firstFree();
  if (i < 0) return false;
  PartyMon oldMon=slots[i];PartyIdentity oldIdentity=identities[i];
  slots[i] = m;
  identities[i]=PartyIdentity();
  if(!metadataLoaded||!metadataConsistent||!assignNewIdentity((uint8_t)i,1)){
    slots[i]=oldMon;identities[i]=oldIdentity;return false;
  }
  if(!savePartyBlob()||!saveMetadataBlob()||
     !verifyTransferSlot((uint8_t)i,m,identities[i])){
    slots[i]=oldMon;identities[i]=oldIdentity;
    return false;
  }
  return true;
}

void Party::replaceAt(uint8_t i, const PartyMon &m) {
  if (i >= PARTY_SLOTS) return;
  slots[i] = m;
  identities[i]=PartyIdentity();
  if(metadataLoaded&&!m.empty()) assignNewIdentity(i,1);
  save();
}

bool Party::releaseAt(uint8_t i) {
  if (i >= PARTY_SLOTS) return false;
  PartyMon oldMon=slots[i];PartyIdentity oldIdentity=identities[i];
  slots[i] = PartyMon();
  identities[i]=PartyIdentity();
  if(!savePartyBlob()||!saveMetadataBlob()||
     !verifyTransferSlot(i,slots[i],identities[i])){
    slots[i]=oldMon;identities[i]=oldIdentity;
    return false;
  }
  return true;
}

bool Party::assignNewIdentity(uint8_t i,uint8_t origin) {
  if(i>=PARTY_SLOTS||slots[i].empty()||(origin!=1&&origin!=2))return false;
  uint64_t id=0;
  for(uint8_t tries=0;tries<16&&!id;tries++) id=((uint64_t)esp_random()<<32)|esp_random();
  if(!id)return false;
  identities[i].id=id;identities[i].origin=origin;
  identities[i].fingerprint=partyMonFingerprint(slots[i]);
  return true;
}

bool Party::identityAt(uint8_t i,PartyIdentity &out) const {
  if(i>=PARTY_SLOTS||!metadataLoaded||!metadataConsistent||slots[i].empty())return false;
  out=identities[i];
  return out.id&&out.fingerprint==partyMonFingerprint(slots[i])&&(out.origin==1||out.origin==2);
}

int Party::slotForIdentity(uint64_t id) const {
  if(!id||!metadataLoaded||!metadataConsistent)return -1;
  for(uint8_t i=0;i<PARTY_SLOTS;i++)if(!slots[i].empty()&&identities[i].id==id)return i;
  return -1;
}

bool Party::verifyTransferSlot(uint8_t i,const PartyMon &m,const PartyIdentity &identity) const {
  if(i>=PARTY_SLOTS||!partyLoaded||!metadataLoaded||!metadataConsistent)return false;
  if(memcmp(&slots[i],&m,sizeof(m))!=0)return false;
  if(m.empty())return identities[i].id==0&&identity.id==0;
  return identities[i].id==identity.id&&identities[i].origin==identity.origin&&
         identities[i].fingerprint==identity.fingerprint&&
         identity.fingerprint==partyMonFingerprint(m);
}

bool Party::commitTransferSlot(uint8_t i,const PartyMon &m,const PartyIdentity &identity) {
  if(i>=PARTY_SLOTS||!partyLoaded||!metadataLoaded)return false;
  if(m.empty()){
    if(identity.id||identity.origin||identity.fingerprint)return false;
  }else if(!identity.id||(identity.origin!=1&&identity.origin!=2)||
           identity.fingerprint!=partyMonFingerprint(m))return false;
  PartyMon oldMon=slots[i];PartyIdentity oldIdentity=identities[i];
  bool oldConsistent=metadataConsistent;
  slots[i]=m;identities[i]=identity;
  if(!savePartyBlob()){
    slots[i]=oldMon;identities[i]=oldIdentity;metadataConsistent=oldConsistent;
    return false;
  }
  if(!saveMetadataBlob()){
    // The staged farewell retains its copy if either key failed to write.
    slots[i]=oldMon;identities[i]=oldIdentity;metadataConsistent=oldConsistent;
    return false;
  }
  metadataConsistent=true;
  return verifyTransferSlot(i,m,identity);
}

Party::TransferSlotState Party::readTransferSlot(uint8_t i, const PartyMon &before,
                                                const PartyIdentity &beforeId,
                                                const PartyMon &after,
                                                const PartyIdentity &afterId) {
  nvs_handle_t reader;
  metadataConsistent = false;
  if (!storageReady || nvs_open(TAMAPOKE_SAVE_NAMESPACE, NVS_READONLY, &reader) != ESP_OK)
    return SLOT_UNREADABLE;
  PartyMon persisted[PARTY_SLOTS];
  uint8_t bytes[PARTY_META_BYTES];
  size_t length = sizeof(bytes);
  partyLoaded = readPartyBlob(reader, persisted, transferPartyBytes);
  metadataLoaded = nvs_get_blob(reader, "pmeta", bytes, &length) == ESP_OK &&
                   decodeMetadata(bytes, length, identities);
  nvs_close(reader);
  if (!partyLoaded || !metadataLoaded) return SLOT_UNREADABLE;

  // Recovery must leave unrelated data and identities intact.
  for (uint8_t j = 0; j < PARTY_SLOTS; j++) {
    if (persisted[j].dex < 0 || persisted[j].dex > DEX_COUNT ||
        (!persisted[j].empty() && persisted[j].nick[sizeof(persisted[j].nick) - 1]))
      return SLOT_CONFLICT;
    if (j == i) continue;
    const PartyIdentity &id = identities[j];
    if (!identityMatchesMon(id, persisted[j]) ||
        (id.id && (id.id == beforeId.id || id.id == afterId.id)))
      return SLOT_CONFLICT;
  }
  memcpy(slots, persisted, sizeof(slots));

  if (!transferPartyBytes && !before.empty()) return SLOT_CONFLICT;
  const PartyMon &current = slots[i];
  const PartyIdentity &id = identities[i];
  bool afterData = samePartyMon(current, after);
  if (afterData && sameIdentity(id, afterId)) {
    metadataConsistent = true;
    return SLOT_AFTER;
  }
  if (sameIdentity(id, beforeId)) {
    // In an exchange, equal payloads still have two different owners.
    if (before.empty() ? current.empty() : samePartyMon(current, before)) {
      metadataConsistent = true;
      return SLOT_BEFORE;
    }
    if (afterData) return SLOT_METADATA_STALE;
  }
  return SLOT_CONFLICT;
}

bool Party::writeTransferSlot(uint8_t i, const PartyMon &after, const PartyIdentity &afterId) {
  metadataConsistent = false;
  if (!samePartyMon(slots[i], after)) {
    slots[i] = after;
    if (!savePartyBlob(transferPartyBytes)) return false;
  }
  identities[i] = afterId;
  return saveMetadataBlob();
}

// Mirrors calcStat() in pet.cpp: base + level + IV contribution + training.
// Kept in step with it by hand; there is no shared home for it that both the
// live pet and a frozen party member could use without dragging Pet in here.
static uint16_t calcStat(uint8_t base, uint8_t iv, uint16_t lvl, uint8_t tr) {
  return (uint16_t)base + lvl + (uint32_t)iv * lvl / 100 + tr;
}

uint16_t Party::atkOf(const PartyMon &m) const {
  return m.empty() ? 0 : calcStat(DEX_TBL[m.dex].bAtk, m.ivAtk, m.level, m.trAtk);
}
uint16_t Party::defOf(const PartyMon &m) const {
  return m.empty() ? 0 : calcStat(DEX_TBL[m.dex].bDef, m.ivDef, m.level, m.trDef);
}
uint16_t Party::speOf(const PartyMon &m) const {
  return m.empty() ? 0 : calcStat(DEX_TBL[m.dex].bSpe, m.ivSpe, m.level, m.trSpe);
}
uint16_t Party::vitOf(const PartyMon &m) const {
  return m.empty() ? 0 : calcStat(DEX_TBL[m.dex].bHp, m.ivHp, m.level, 10);
}
// Special reuses the physical IV and training, same rule as Pet::spaStat().
uint16_t Party::spaOf(const PartyMon &m) const {
  return m.empty() ? 0 : calcStat(DEX_TBL[m.dex].bSpA, m.ivAtk, m.level, m.trAtk);
}
uint16_t Party::spdOf(const PartyMon &m) const {
  return m.empty() ? 0 : calcStat(DEX_TBL[m.dex].bSpD, m.ivDef, m.level, m.trDef);
}
