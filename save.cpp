#include "authority_config.h"
#include "save.h"
#include "save_authority.h"
#include "ownership.h"
#include <Arduino.h>
#include <Preferences.h>
#include <nvs.h>
#include <string.h>

// Every key the firmware persists. Adding one here is the whole job of adding
// it to the backup; save_test fails if a key exists in NVS and not in this list.
const SaveField SAVE_FIELDS[] = {
  // the creature
  { "init", SK_BOOL },  { "full", SK_U8 },    { "joy", SK_U8 },
  { "ene", SK_U8 },     { "hyg", SK_U8 },     { "poop", SK_U8 },
  { "wgt", SK_U8 },     { "age", SK_U32 },    { "bexp", SK_U32 },
  { "liveid", SK_BYTES }, { "liveorg", SK_U8 },
  { POKEMON_CHECKPOINT_KEY_A, SK_BYTES }, { POKEMON_CHECKPOINT_KEY_B, SK_BYTES },
  { PLAYER_CHECKPOINT_KEY_A, SK_BYTES }, { PLAYER_CHECKPOINT_KEY_B, SK_BYTES },
  { SAVE_AUTHORITY_KEY_A, SK_BYTES }, { SAVE_AUTHORITY_KEY_B, SK_BYTES },
  { OWNERSHIP_JOURNAL_KEY, SK_BYTES }, { OWNERSHIP_ROSTER_KEY, SK_BYTES },
  { "dexn", SK_I16 },
  // Historical scalar layout consumed by the legacy reader.
  { "spec", SK_I8 }, { "eggT", SK_I8 }, { "gatk", SK_U8 }, { "gdef", SK_U8 }, { "gspe", SK_U8 },
  { "eggT2", SK_I16 },  { "crack", SK_U8 },   { "mist", SK_U8 },
  { "sleep", SK_BOOL }, { "lend", SK_U8 },    { "seen", SK_U32 },
  { "bond", SK_U8 },    { "nick", SK_STR },   { "froz", SK_BOOL },
  // individual values and training
  { "ivat", SK_U8 },    { "ivdf", SK_U8 },    { "ivsp", SK_U8 },
  { "ivhp", SK_U8 },    { "tatk", SK_U8 },    { "tdef", SK_U8 },
  { "tspe", SK_U8 },
  // moves
  { "mvs", SK_BYTES },  { "mvlv", SK_U8 },
  // flags
  { "bk", SK_BOOL },    { "shy", SK_BOOL },   { "eshy", SK_BOOL },
  { "stpk", SK_BOOL },  { "evop", SK_U8 },    { "slpa", SK_U8 },    { "rtpn", SK_BOOL },
  // the player: outlives every creature, which is exactly why it must be here
  { "tnam", SK_STR },   { "avtr", SK_U8 },    { "badg", SK_U16 },
  { "reg", SK_U8 },     { "eggR", SK_BYTES },
  { "badgX", SK_BYTES },{ "badhX", SK_BYTES },
  { "badh", SK_U16 },   { "dexreg", SK_BYTES }, { "dexsh", SK_BYTES },
  { "strk", SK_U16 },   { "bstrk", SK_U16 },  { "cday", SK_U32 },
  { "medal", SK_U16 },  { "tmedal", SK_U16 }, { "mstone", SK_U16 },
  { "ghi", SK_U16 },    { "shi", SK_U16 },    { "qhi", SK_U16 },
  // the banked creatures
  { "party", SK_BYTES }, { "box", SK_BYTES },
  { "pmeta", SK_BYTES }, { "xfer", SK_BYTES }, { "fare", SK_BYTES },
  { "wdue", SK_U32 },
  // settings, so a restored device plays the way it did
  { "lang", SK_U8 },    { "snd", SK_BOOL },   { "vol", SK_U8 },
};
const uint16_t SAVE_FIELD_COUNT = sizeof(SAVE_FIELDS) / sizeof(SAVE_FIELDS[0]);

OwnershipKeyState ownershipKeyState(const char *key) {
  nvs_handle_t reader;
  const auto opened = nvs_open(TAMAPOKE_SAVE_NAMESPACE, NVS_READONLY, &reader);
  if (opened == ESP_ERR_NVS_NOT_FOUND) return OwnershipKeyState::Absent;
  if (opened != ESP_OK) return OwnershipKeyState::Unreadable;
  const auto status = nvs_find_key(reader, key, nullptr);
  nvs_close(reader);
  if (status == ESP_ERR_NVS_NOT_FOUND) return OwnershipKeyState::Absent;
  return status == ESP_OK ? OwnershipKeyState::Present : OwnershipKeyState::Unreadable;
}

static uint16_t crc16(const uint8_t *p, size_t n) {
  uint16_t c = 0xFFFF;
  for (size_t i = 0; i < n; i++) {
    c ^= (uint16_t)p[i] << 8;
    for (int b = 0; b < 8; b++) c = (c & 0x8000) ? (uint16_t)((c << 1) ^ 0x1021)
                                                : (uint16_t)(c << 1);
  }
  return c;
}

static uint8_t widthOf(uint8_t kind) {
  switch (kind) {
    case SK_U8: case SK_I8: case SK_BOOL: return 1;
    case SK_U16: case SK_I16: return 2;
    case SK_U32: return 4;
    default: return 0;               // variable
  }
}

class SaveReader {
public:
  nvs_handle_t handle;
  const bool opened = nvs_open(TAMAPOKE_SAVE_NAMESPACE, NVS_READONLY, &handle) == ESP_OK;
  ~SaveReader() { if (opened) nvs_close(handle); }
};

// Preferences collapses NVS read errors into defaults (and isKey() can
// report them as missing). Only a definitive NOT_FOUND may omit a field.
static int readField(nvs_handle_t h, const SaveField &f, uint8_t *val) {
  size_t n = widthOf(f.kind);
  esp_err_t err;
  switch (f.kind) {
    case SK_U8: case SK_BOOL: err = nvs_get_u8(h, f.key, val); break;
    case SK_I8:  { int8_t v = 0; err = nvs_get_i8(h, f.key, &v); memcpy(val, &v, 1); break; }
    case SK_U16: { uint16_t v = 0; err = nvs_get_u16(h, f.key, &v); memcpy(val, &v, 2); break; }
    case SK_I16: { int16_t v = 0; err = nvs_get_i16(h, f.key, &v); memcpy(val, &v, 2); break; }
    case SK_U32: { uint32_t v = 0; err = nvs_get_u32(h, f.key, &v); memcpy(val, &v, 4); break; }
    case SK_BYTES:
      n = SAVE_MAX_FIELD;
      err = nvs_get_blob(h, f.key, val, &n);
      if (err == ESP_OK && !n) return -2;
      break;
    case SK_STR:
      n = 256;
      err = nvs_get_str(h, f.key, (char *)val, &n);
      if (err == ESP_OK && (!n || memchr(val, 0, n) != val + n - 1)) return -2;
      if (err == ESP_OK) --n;  // NVS includes the NUL; TKPS does not.
      break;
    default: return -2;
  }
  if (err == ESP_ERR_NVS_NOT_FOUND)
    return nvs_find_key(h, f.key, nullptr) == ESP_ERR_NVS_NOT_FOUND ? -1 : -2;
  if (err != ESP_OK || (f.kind == SK_BOOL && val[0] > 1)) return -2;
  return (int)n;
}

static bool writeField(Preferences &p, nvs_handle_t reader, const SaveField &f,
                       const uint8_t *val, uint16_t n) {
  size_t wrote = 0;
  switch (f.kind) {
    case SK_U8:   if (n == 1) wrote=p.putUChar(f.key,val[0]); break;
    case SK_I8:   if (n == 1) wrote=p.putChar(f.key,(int8_t)val[0]); break;
    case SK_BOOL: if (n == 1) wrote=p.putBool(f.key,val[0]!=0); break;
    case SK_U16:  if (n == 2) { uint16_t v; memcpy(&v,val,2); wrote=p.putUShort(f.key,v); } break;
    case SK_I16:  if (n == 2) { int16_t v; memcpy(&v,val,2); wrote=p.putShort(f.key,v); } break;
    case SK_U32:  if (n == 4) { uint32_t v; memcpy(&v,val,4); wrote=p.putUInt(f.key,v); } break;
    case SK_BYTES: if (n) wrote=p.putBytes(f.key,val,n); break;
    case SK_STR: {
      char tmp[256] = {0};
      if (n >= sizeof(tmp)) return false;
      memcpy(tmp, val, n);
      tmp[n] = 0;
      wrote=p.putString(f.key,tmp);
      break;
    }
  }
  if (wrote != n) {
    // Preferences returns zero for a successfully written empty string.
    if (!(f.kind == SK_STR && n == 0 && p.isKey(f.key))) return false;
  }
  uint8_t *check=(uint8_t *)malloc(SAVE_MAX_FIELD);
  if(!check)return false;
  int got=readField(reader,f,check);
  bool ok=got==n&&(!n||memcmp(check,val,n)==0);
  free(check);return ok;
}

size_t saveExportSize(const char **failedKey) {
  if (failedKey) *failedKey = nullptr;
  SaveReader p;
  if (!p.opened) return 0;
  uint8_t *val = (uint8_t *)malloc(SAVE_MAX_FIELD);
  if (!val) return 0;
  size_t total = SAVE_HDR + 2;
  for (uint16_t i=0;i<SAVE_FIELD_COUNT;i++) {
    int n=readField(p.handle,SAVE_FIELDS[i],val);
    if (n == -1) continue;
    if (n < 0) { if (failedKey) *failedKey = SAVE_FIELDS[i].key; free(val); return 0; }
    total += 1 + strlen(SAVE_FIELDS[i].key) + 1 + 2 + (size_t)n;
  }
  free(val);return total;
}

size_t saveExport(uint8_t *out, size_t cap, const char **failedKey) {
  if (failedKey) *failedKey = nullptr;
  if (cap < SAVE_HDR + 2) return 0;
  SaveReader p;
  if (!p.opened) return 0;
  size_t at = SAVE_HDR;
  uint16_t count = 0;
  uint8_t *val=(uint8_t *)malloc(SAVE_MAX_FIELD);
  if(!val)return 0;
  for (uint16_t i = 0; i < SAVE_FIELD_COUNT; i++) {
    const SaveField &f = SAVE_FIELDS[i];
    int n = readField(p.handle, f, val);
    if (n == -1) continue;           // absent: nothing to back up
    if (n < 0) { if (failedKey) *failedKey = f.key; free(val); return 0; }
    size_t klen = strlen(f.key);
    if (at + 1 + klen + 1 + 2 + (size_t)n + 2 > cap) { free(val);return 0; }
    out[at++] = (uint8_t)klen;
    memcpy(out + at, f.key, klen); at += klen;
    out[at++] = f.kind;
    out[at++] = (uint8_t)(n & 0xFF);
    out[at++] = (uint8_t)(n >> 8);
    memcpy(out + at, val, (size_t)n); at += (size_t)n;
    count++;
  }
  free(val);
  out[0] = SAVE_MAGIC0; out[1] = SAVE_MAGIC1;
  out[2] = SAVE_MAGIC2; out[3] = SAVE_MAGIC3;
  out[4] = SAVE_VERSION;
  out[5] = (uint8_t)(count & 0xFF);
  out[6] = (uint8_t)(count >> 8);
  out[7] = 0;
  uint16_t c = crc16(out, at);
  out[at++] = (uint8_t)(c & 0xFF);
  out[at++] = (uint8_t)(c >> 8);
  return at;
}

// Looks up a key and wire type in the registered schema.
static const SaveField *fieldFor(const char *key, uint8_t kind) {
  for (uint16_t i = 0; i < SAVE_FIELD_COUNT; i++)
    if (SAVE_FIELDS[i].kind == kind && !strcmp(SAVE_FIELDS[i].key, key))
      return &SAVE_FIELDS[i];
  return nullptr;
}

static int fieldIndexFor(const char *key, uint8_t kind) {
  for(uint16_t i=0;i<SAVE_FIELD_COUNT;i++)
    if(SAVE_FIELDS[i].kind==kind&&!strcmp(SAVE_FIELDS[i].key,key)) return i;
  return -1;
}

static bool commitImport(const uint8_t *in,size_t n) {
  Preferences p;
  if(!p.begin(TAMAPOKE_SAVE_NAMESPACE,false)) return false;
  SaveReader reader;
  if(!reader.opened){p.end();return false;}
  if(!p.clear()){p.end();return false;}
  size_t at=SAVE_HDR;
  while(at<n-2){
    uint8_t klen=in[at];char key[16]={0};memcpy(key,in+at+1,klen);
    size_t vat=at+1+klen;uint8_t kind=in[vat];
    uint16_t vlen=(uint16_t)in[vat+1]|((uint16_t)in[vat+2]<<8);
    const SaveField *f=fieldFor(key,kind);
    if(!f||!writeField(p,reader.handle,*f,in+vat+3,vlen)){p.end();return false;}
    at=vat+3+vlen;
  }
  p.end();return true;
}

bool saveImport(const uint8_t *in, size_t n) {
  if (!in || n < SAVE_HDR + 2 || n > SAVE_SERIAL_MAX) return false;
  if (in[0] != SAVE_MAGIC0 || in[1] != SAVE_MAGIC1 ||
      in[2] != SAVE_MAGIC2 || in[3] != SAVE_MAGIC3) return false;
  if (in[4] != SAVE_VERSION) return false;
  if (in[7] != 0) return false;
  uint16_t count = (uint16_t)in[5] | ((uint16_t)in[6] << 8);
  uint16_t want = (uint16_t)in[n - 2] | ((uint16_t)in[n - 1] << 8);
  if (crc16(in, n - 2) != want) return false;

  // PASS ONE: walk the whole thing and prove it parses. Nothing is written
  // yet -- a restore that fell over halfway would leave a save that is neither
  // the old one nor the new one, which is the one outcome worse than no backup.
  size_t at = SAVE_HDR;
  uint16_t seen = 0;
  bool fieldSeen[SAVE_FIELD_COUNT] = {};
  while (at + 4 <= n - 2) {
    uint8_t klen = in[at];
    if (!klen || klen > 15 || at + 1 + klen + 3 > n - 2) return false;
    size_t vat = at + 1 + klen;
    uint8_t kind = in[vat];
    uint16_t vlen = (uint16_t)in[vat + 1] | ((uint16_t)in[vat + 2] << 8);
    if (vlen > SAVE_MAX_FIELD) return false;
    if (vat + 3 + vlen > n - 2) return false;
    uint8_t w = widthOf(kind);
    if (w && vlen != w) return false;          // a scalar of the wrong width
    const uint8_t *value = in + vat + 3;
    if ((kind == SK_BYTES && !vlen) ||
        (kind == SK_BOOL && value[0] > 1) ||
        (kind == SK_STR && (vlen >= 256 || memchr(value, 0, vlen))) ||
        memchr(in + at + 1, 0, klen)) return false;
    char key[16]={0};memcpy(key,in+at+1,klen);
    int fi=fieldIndexFor(key,kind);
    if(fi<0||fieldSeen[fi]) return false;       // never silently omit unknown/duplicate data
    fieldSeen[fi]=true;
    at = vat + 3 + vlen;
    seen++;
  }
  if (at != n - 2 || seen != count) return false;

  // Preserve the current valid save in RAM so a failed NVS commit can be
  // rolled back instead of being reported as success with partial data.
  size_t oldN=saveExportSize();
  if(!oldN) return false;  // never clear a namespace we could not read
  uint8_t *old=(uint8_t *)malloc(oldN);
  if(!old||saveExport(old,oldN)!=oldN){free(old);return false;}
  if(commitImport(in,n)){free(old);return true;}
  bool restored=commitImport(old,oldN);
  free(old);
  if(!restored) Serial.println("NVS ERROR: import failed and rollback was not verified");
  return false;
}
