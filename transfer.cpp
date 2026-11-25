#include "authority_config.h"
#include "transfer.h"
#include "party.h"
#include "ownership.h"
#include <Preferences.h>
#include <esp_system.h>
#include <nvs.h>
#include <string.h>

TransferCoordinator transfers;

static const uint16_t TX_VERSION=1;
static const size_t TX_BYTES=16+COLLECTION_RECORD_BYTES*2;
static Preferences txPrefs;

struct TxRecord {
  TransferOperation op=TRANSFER_DEPOSIT;
  uint8_t state=1;
  uint8_t slot=0;
  bool displaced=false;
  CollectionRecord source;
  CollectionRecord oldParty;
};

static void put16(uint8_t*p,uint16_t v){p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);}
static void put32(uint8_t*p,uint32_t v){for(uint8_t i=0;i<4;i++)p[i]=(uint8_t)(v>>(8*i));}
static uint16_t get16(const uint8_t*p){return(uint16_t)p[0]|((uint16_t)p[1]<<8);}
static uint32_t get32(const uint8_t*p){uint32_t v=0;for(uint8_t i=0;i<4;i++)v|=(uint32_t)p[i]<<(8*i);return v;}
static uint32_t crc32(const uint8_t*p,size_t n){uint32_t c=0xFFFFFFFFu;while(n--){c^=*p++;for(uint8_t b=0;b<8;b++)c=(c>>1)^(0xEDB88320u&(uint32_t)-(int32_t)(c&1));}return~c;}

static bool sameRecord(const CollectionRecord&a,const CollectionRecord&b){
  uint8_t x[COLLECTION_RECORD_BYTES],y[COLLECTION_RECORD_BYTES];
  return collectionEncode(a,x)==COLLECTION_OK&&collectionEncode(b,y)==COLLECTION_OK&&!memcmp(x,y,sizeof(x));
}
static bool sameMon(const PartyMon&a,const PartyMon&b){return !memcmp(&a,&b,sizeof(a));}
static PartyIdentity identityOf(const CollectionRecord&r){PartyIdentity i;i.id=r.id;i.origin=(uint8_t)r.origin;i.fingerprint=partyMonFingerprint(r.mon);return i;}

static bool encodeTx(const TxRecord&t,uint8_t out[TX_BYTES]){
  memset(out,0,TX_BYTES);memcpy(out,"TPT1",4);put16(out+4,TX_VERSION);put16(out+6,TX_BYTES);
  out[12]=(uint8_t)t.op;out[13]=t.state;out[14]=t.slot;out[15]=t.displaced?1:0;
  if(collectionEncode(t.source,out+16)!=COLLECTION_OK)return false;
  if(t.displaced&&collectionEncode(t.oldParty,out+16+COLLECTION_RECORD_BYTES)!=COLLECTION_OK)return false;
  put32(out+8,crc32(out,TX_BYTES));return true;
}
static bool decodeTx(const uint8_t*in,size_t n,TxRecord&t){
  if(n!=TX_BYTES||memcmp(in,"TPT1",4)||get16(in+4)!=TX_VERSION||get16(in+6)!=TX_BYTES)return false;
  uint8_t checked[TX_BYTES];memcpy(checked,in,n);uint32_t stored=get32(checked+8);memset(checked+8,0,4);
  if(stored!=crc32(checked,n))return false;
  t.op=(TransferOperation)in[12];t.state=in[13];t.slot=in[14];t.displaced=in[15]!=0;
  if((t.op<TRANSFER_DEPOSIT||t.op>TRANSFER_EXCHANGE)||t.state!=1||t.slot>=PARTY_SLOTS||in[15]>1)return false;
  if(collectionDecode(in+16,COLLECTION_RECORD_BYTES,t.source)!=COLLECTION_OK)return false;
  if(t.displaced&&collectionDecode(in+16+COLLECTION_RECORD_BYTES,COLLECTION_RECORD_BYTES,t.oldParty)!=COLLECTION_OK)return false;
  if((t.op==TRANSFER_EXCHANGE)!=t.displaced)return false;
  if(t.displaced&&t.source.id==t.oldParty.id)return false;
  return true;
}
static bool writeTx(const TxRecord&t){
  uint8_t bytes[TX_BYTES],check[TX_BYTES];if(!encodeTx(t,bytes))return false;
  size_t n=txPrefs.putBytes("xfer",bytes,sizeof(bytes));
  return n==sizeof(bytes)&&txPrefs.getBytes("xfer",check,sizeof(check))==sizeof(check)&&!memcmp(bytes,check,sizeof(bytes));
}
enum JournalRead { JOURNAL_ABSENT, JOURNAL_VALID, JOURNAL_INVALID, JOURNAL_UNREADABLE };

static JournalRead readTx(TxRecord &t) {
  nvs_handle_t reader;
  esp_err_t openStatus = nvs_open(TAMAPOKE_SAVE_NAMESPACE, NVS_READONLY, &reader);
  if (openStatus == ESP_ERR_NVS_NOT_FOUND) return JOURNAL_ABSENT;
  if (openStatus != ESP_OK) return JOURNAL_UNREADABLE;
  uint8_t bytes[TX_BYTES];
  size_t length = sizeof(bytes);
  esp_err_t status = nvs_get_blob(reader, "xfer", bytes, &length);
  if (status == ESP_ERR_NVS_NOT_FOUND) {
    esp_err_t exists = nvs_find_key(reader, "xfer", nullptr);
    nvs_close(reader);
    if (exists == ESP_ERR_NVS_NOT_FOUND) return JOURNAL_ABSENT;
    return exists == ESP_OK ? JOURNAL_INVALID : JOURNAL_UNREADABLE;
  }
  nvs_close(reader);
  if (status == ESP_ERR_NVS_INVALID_LENGTH || status == ESP_ERR_NVS_TYPE_MISMATCH)
    return JOURNAL_INVALID;
  if (status != ESP_OK) return JOURNAL_UNREADABLE;
  return decodeTx(bytes, length, t) ? JOURNAL_VALID : JOURNAL_INVALID;
}
static bool clearTx(Preferences &prefs) {
  if (!prefs.remove("xfer")) return false;
  TxRecord t;
  return readTx(t) == JOURNAL_ABSENT;
}
static TransferStatus mapCollection(CollectionStatus s){
  if(s==COLLECTION_NOT_MOUNTED||s==COLLECTION_READ_ONLY||s==COLLECTION_FULL)return TRANSFER_SD_NOT_READY;
  if(s==COLLECTION_NOT_FOUND||s==COLLECTION_EXISTS||s==COLLECTION_CORRUPT||s==COLLECTION_UNSUPPORTED_VERSION||s==COLLECTION_UNHEALTHY)return TRANSFER_RECORD_CONFLICT;
  return TRANSFER_IO_ERROR;
}
static CollectionStatus checkCollection(const CollectionRecord &wanted) {
  CollectionRecord got;
  CollectionStatus status = collection.read(wanted.id, got);
  if (status == COLLECTION_OK && !sameRecord(got, wanted)) return COLLECTION_EXISTS;
  return status;
}

static TransferStatus pendingError(TransferStatus status, const char *reason) {
  Serial.printf("TRANSFER pending: %s. After resolving the error, reopen Storage or restart to retry.\n",
                reason);
  return status;
}

static TransferStatus pendingSdError(CollectionStatus status, const char *operation) {
  Serial.printf("TRANSFER SD %s: %s\n", operation, collectionStatusName(status));
  return pendingError(mapCollection(status), "could not verify the SD collection");
}

TransferStatus TransferCoordinator::begin(){
  if (versionedOwnershipPresent()) return TRANSFER_RECOVERY_REQUIRED;
  if(!opened){opened=txPrefs.begin(TAMAPOKE_SAVE_NAMESPACE,false);if(!opened){hasPending=true;return pendingError(TRANSFER_NVS_ERROR,"could not open NVS");}}
  return recover();
}

bool TransferCoordinator::blocked() {
  if (hasPending) pendingError(TRANSFER_RECOVERY_REQUIRED, "finish the existing transaction first");
  return !opened || hasPending || versionedOwnershipPresent();
}

TransferStatus TransferCoordinator::start(TransferOperation op,uint8_t slot,const CollectionRecord&source,const CollectionRecord*displaced){
  // A failed readback may leave a journal even if the write reported failure.
  TxRecord existing;
  if (readTx(existing) != JOURNAL_ABSENT) {
    hasPending = true;
    return pendingError(TRANSFER_RECOVERY_REQUIRED, "an existing journal could not be ruled out");
  }
  TxRecord t;t.op=op;t.slot=slot;t.source=source;t.displaced=displaced!=nullptr;if(displaced)t.oldParty=*displaced;
  if (!writeTx(t)) {
    hasPending = readTx(existing) != JOURNAL_ABSENT;
    Serial.println("TRANSFER ERROR: journal write unverified. Open Storage to retry.");
    return TRANSFER_NVS_ERROR;
  }
  hasPending=true;return recover();
}

TransferStatus TransferCoordinator::deposit(uint8_t slot){
  if(blocked())return TRANSFER_RECOVERY_REQUIRED;
  if(slot>=PARTY_SLOTS||party.slots[slot].empty())return TRANSFER_INVALID_ARGUMENT;
  if(!party.partyLoadConfirmed()||!party.identityLoadConfirmed())return TRANSFER_PARTY_NOT_READY;
  if(collection.status()!=COLLECTION_OK)return TRANSFER_SD_NOT_READY;
  PartyIdentity id;if(!party.identityAt(slot,id))return TRANSFER_PARTY_NOT_READY;
  CollectionRecord r;r.id=id.id;r.origin=(CollectionOrigin)id.origin;r.mon=party.slots[slot];
  return start(TRANSFER_DEPOSIT,slot,r,nullptr);
}

TransferStatus TransferCoordinator::withdraw(uint64_t id,uint8_t slot){
  if(blocked())return TRANSFER_RECOVERY_REQUIRED;
  if(slot>=PARTY_SLOTS||!party.slots[slot].empty()||!id)return TRANSFER_INVALID_ARGUMENT;
  if(!party.partyLoadConfirmed()||!party.identityLoadConfirmed())return TRANSFER_PARTY_NOT_READY;
  if(party.slotForIdentity(id)>=0)return TRANSFER_RECORD_CONFLICT;
  CollectionRecord source;CollectionStatus s=collection.read(id,source);if(s!=COLLECTION_OK)return mapCollection(s);
  return start(TRANSFER_WITHDRAW,slot,source,nullptr);
}

TransferStatus TransferCoordinator::exchange(uint64_t id,uint8_t slot){
  if(blocked())return TRANSFER_RECOVERY_REQUIRED;
  if(slot>=PARTY_SLOTS||party.slots[slot].empty()||!id)return TRANSFER_INVALID_ARGUMENT;
  if(!party.partyLoadConfirmed()||!party.identityLoadConfirmed())return TRANSFER_PARTY_NOT_READY;
  if(party.slotForIdentity(id)>=0)return TRANSFER_RECORD_CONFLICT;
  CollectionRecord source;CollectionStatus s=collection.read(id,source);if(s!=COLLECTION_OK)return mapCollection(s);
  PartyIdentity oldId;if(!party.identityAt(slot,oldId))return TRANSFER_RECORD_CONFLICT;
  CollectionRecord old;old.id=oldId.id;old.origin=(CollectionOrigin)oldId.origin;old.mon=party.slots[slot];
  return start(TRANSFER_EXCHANGE,slot,source,&old);
}

TransferStatus TransferCoordinator::stageRaised(const PartyMon &mon){
  return stageFarewell(mon,0,COLLECTION_RAISED);
}

TransferStatus TransferCoordinator::stageFarewell(const PartyMon &mon,uint64_t id,
                                                   CollectionOrigin origin){
  if (versionedOwnershipPresent()) return TRANSFER_RECOVERY_REQUIRED;
  if(!opened||mon.empty())return TRANSFER_PARTY_NOT_READY;
  if(origin!=COLLECTION_RAISED&&origin!=COLLECTION_CAUGHT)return TRANSFER_INVALID_ARGUMENT;
  CollectionRecord existing;
  if(pendingFarewell(existing))
    return sameMon(existing.mon,mon)&&(!id||existing.id==id)&&existing.origin==origin?TRANSFER_OK:TRANSFER_BUSY;
  CollectionRecord r;r.origin=origin;r.id=id;
  for(uint8_t tries=0;tries<16&&!r.id;tries++)r.id=((uint64_t)esp_random()<<32)|esp_random();
  r.mon=mon;uint8_t bytes[COLLECTION_RECORD_BYTES],check[COLLECTION_RECORD_BYTES];
  if(!r.id||collectionEncode(r,bytes)!=COLLECTION_OK)return TRANSFER_INVALID_ARGUMENT;
  size_t n=txPrefs.putBytes("fare",bytes,sizeof(bytes));
  if(n!=sizeof(bytes)||txPrefs.getBytes("fare",check,sizeof(check))!=sizeof(check)||memcmp(bytes,check,sizeof(bytes)))
    return TRANSFER_NVS_ERROR;
  return TRANSFER_OK;
}

bool TransferCoordinator::pendingFarewell(CollectionRecord &out){
  if(!opened||!txPrefs.isKey("fare")||txPrefs.getBytesLength("fare")!=COLLECTION_RECORD_BYTES)return false;
  uint8_t bytes[COLLECTION_RECORD_BYTES];
  return txPrefs.getBytes("fare",bytes,sizeof(bytes))==sizeof(bytes)&&
         collectionDecode(bytes,sizeof(bytes),out)==COLLECTION_OK;
}

bool TransferCoordinator::pendingRaised(CollectionRecord &out){
  return pendingFarewell(out);
}

bool TransferCoordinator::clearRaised(){
  if (versionedOwnershipPresent()) return false;
  return !opened?false:(!txPrefs.isKey("fare")||(txPrefs.remove("fare")&&!txPrefs.isKey("fare")));
}

TransferStatus TransferCoordinator::recover(){
  if (versionedOwnershipPresent()) return TRANSFER_RECOVERY_REQUIRED;
  if (!opened) return begin();
  return recoverStorage(party, false);
}

#if TAMAPOKE_AUTHORITY_RECOVERY
TransferStatus TransferCoordinator::replayPending(uint64_t protectedId) {
  if (versionedOwnershipPresent()) return TRANSFER_RECOVERY_REQUIRED;
  Party target;
  if (!Party::replayBoxIsEmpty()) return TRANSFER_RECORD_CONFLICT;
  target.storageReady = target.prefs.begin(TAMAPOKE_SAVE_NAMESPACE, false);
  if (!target.storageReady) return TRANSFER_NVS_ERROR;
  return TransferCoordinator{}.recoverStorage(target, true, protectedId);
}
#endif

TransferStatus TransferCoordinator::recoverStorage(Party &target, bool isolated, uint64_t protectedId) {
  TxRecord t;
  JournalRead journal = readTx(t);
  hasPending = journal != JOURNAL_ABSENT;
  if (!hasPending) return TRANSFER_NO_PENDING;
  if (journal == JOURNAL_INVALID)
    return pendingError(TRANSFER_RECORD_CONFLICT, "xfer journal is invalid");
  if (journal == JOURNAL_UNREADABLE)
    return pendingError(TRANSFER_NVS_ERROR, "could not read the xfer journal");

  bool deposit = t.op == TRANSFER_DEPOSIT;
  PartyMon empty;
  PartyIdentity none;
  const PartyMon &before = deposit ? t.source.mon : t.oldParty.mon;
  const PartyMon &after = deposit ? empty : t.source.mon;
  PartyIdentity beforeId = deposit ? identityOf(t.source) :
                           t.displaced ? identityOf(t.oldParty) : none;
  PartyIdentity afterId = deposit ? none : identityOf(t.source);
  Party::TransferSlotState slot = target.readTransferSlot(t.slot, before, beforeId, after, afterId);
  if (slot == Party::SLOT_UNREADABLE)
    return pendingError(TRANSFER_PARTY_NOT_READY, "party or pmeta is missing, invalid, or unreadable");
  if (slot == Party::SLOT_CONFLICT)
    return pendingError(TRANSFER_RECORD_CONFLICT, "party or pmeta conflicts with the journal");
  const CollectionRecord *outgoing = deposit ? &t.source : t.displaced ? &t.oldParty : nullptr;
#if TAMAPOKE_AUTHORITY_RECOVERY
  if (isolated) {
    auto status = collection.inspectReplayStorage(outgoing ? outgoing->id : 0, deposit ? 0 : t.source.id);
    if (status != COLLECTION_OK) return pendingSdError(status, "inspect recovery records");
    if (protectedId) {
      PokemonSnapshot stored;
      status = collection.readSnapshot(protectedId, stored);
      if (status != COLLECTION_NOT_FOUND)
        return pendingSdError(status == COLLECTION_OK ? COLLECTION_EXISTS : status, "active owner");
    }
    for (uint8_t i = 0; i < PARTY_SLOTS; ++i) {
      if (i == t.slot || target.slots[i].empty()) continue;
      const auto &identity = target.identities[i];
      if (identity.id == protectedId)
        return pendingError(TRANSFER_RECORD_CONFLICT, "active identity is already in Party");
      uint8_t wire[COLLECTION_RECORD_BYTES];
      if (collectionEncode({identity.id, static_cast<CollectionOrigin>(identity.origin), target.slots[i]},
                           wire) != COLLECTION_OK)
        return pendingError(TRANSFER_RECORD_CONFLICT, "unrelated Party profile is invalid");
      PokemonSnapshot stored;
      status = collection.readSnapshot(identity.id, stored);
      if (status != COLLECTION_NOT_FOUND)
        return pendingSdError(status == COLLECTION_OK ? COLLECTION_EXISTS : status, "unrelated Party owner");
    }
    status = collection.replayTransferFiles(outgoing, deposit ? nullptr : &t.source,
      slot == Party::SLOT_BEFORE, slot != Party::SLOT_BEFORE);
    if (status != COLLECTION_OK) return pendingSdError(status, "recover transaction files");
  }
#endif
  if (collection.status() != COLLECTION_OK)
    return pendingSdError(collection.status(), "status");

  bool sourceOnSd = false;
  if (!deposit) {
    CollectionStatus status = checkCollection(t.source);
    sourceOnSd = status == COLLECTION_OK;
    // Older recovery could delete the SD source with only the party payload
    // committed. Require that exact payload and a journal-authorized identity.
    if (!sourceOnSd && (status != COLLECTION_NOT_FOUND || slot == Party::SLOT_BEFORE))
      return pendingSdError(status, "incoming record");
  }

  if (outgoing) {
    if (slot == Party::SLOT_BEFORE) {
      bool created = false;
      CollectionStatus status = collection.ensure(outgoing->id, outgoing->origin,
                                                   outgoing->mon, created);
      if (status != COLLECTION_OK) return pendingSdError(status, "write outgoing record");
    }
    // Once party data has changed, the outgoing copy must already be present.
    CollectionStatus status = checkCollection(*outgoing);
    if (status != COLLECTION_OK) return pendingSdError(status, "verify outgoing record");
  }

  if (slot != Party::SLOT_AFTER) {
    if (!target.writeTransferSlot(t.slot, after, afterId) ||
        target.readTransferSlot(t.slot, before, beforeId, after, afterId) != Party::SLOT_AFTER)
      return pendingError(TRANSFER_NVS_ERROR, "could not commit and verify party and pmeta");
  }

  if (sourceOnSd) {
    CollectionStatus status = collection.remove(t.source.id);
    if (status != COLLECTION_OK) return pendingSdError(status, "remove incoming record");
  }
  if (!deposit) {
    CollectionStatus status = checkCollection(t.source);
    if (status == COLLECTION_OK) status = COLLECTION_EXISTS;
    if (status != COLLECTION_NOT_FOUND) return pendingSdError(status, "verify incoming removal");
  }
  if (outgoing) {
    CollectionStatus status = checkCollection(*outgoing);
    if (status != COLLECTION_OK) return pendingSdError(status, "final outgoing record");
  }
  if (target.readTransferSlot(t.slot, before, beforeId, after, afterId) != Party::SLOT_AFTER)
    return pendingError(TRANSFER_NVS_ERROR, "final party and pmeta verification failed");
#if TAMAPOKE_AUTHORITY_RECOVERY
  if (isolated) {
    Preferences journal;
    if (!journal.begin(TAMAPOKE_SAVE_NAMESPACE, false) || !clearTx(journal))
      return pendingError(TRANSFER_NVS_ERROR, "could not clear xfer");
  } else
#endif
  if (!clearTx(txPrefs)) return pendingError(TRANSFER_NVS_ERROR, "could not clear xfer");
  hasPending = false;
  return TRANSFER_OK;
}

#if !TAMAPOKE_AUTHORITY_RECOVERY
static
#endif
TransferJournalEvidence inspectFarewellJournal() {
  nvs_handle_t reader;
  auto err = nvs_open(TAMAPOKE_SAVE_NAMESPACE, NVS_READONLY, &reader);
  if (err == ESP_ERR_NVS_NOT_FOUND) return {};
  if (err != ESP_OK) return {TransferJournalState::FarewellInvalid};
  uint8_t bytes[COLLECTION_RECORD_BYTES];
  size_t length = sizeof(bytes);
  err = nvs_get_blob(reader, "fare", bytes, &length);
  const bool absent = err == ESP_ERR_NVS_NOT_FOUND &&
                      nvs_find_key(reader, "fare", nullptr) == ESP_ERR_NVS_NOT_FOUND;
  nvs_close(reader);
  if (absent) return {};
  CollectionRecord record;
  if (err != ESP_OK || collectionDecode(bytes, length, record) != COLLECTION_OK)
    return {TransferJournalState::FarewellInvalid};
  return {TransferJournalState::Farewell, record};
}

TransferJournalEvidence inspectTransferJournals() {
  TxRecord tx;
  switch (readTx(tx)) {
    case JOURNAL_VALID: return {TransferJournalState::Transfer, tx.source
#if TAMAPOKE_AUTHORITY_RECOVERY
      , tx.displaced ? tx.oldParty.id : 0
#endif
    };
    case JOURNAL_INVALID:
    case JOURNAL_UNREADABLE: return {TransferJournalState::TransferInvalid};
    case JOURNAL_ABSENT: return inspectFarewellJournal();
  }
  return {TransferJournalState::TransferInvalid};
}

#if TAMAPOKE_AUTHORITY_RECOVERY
bool clearVerifiedFarewell(const CollectionRecord &expected) {
  const auto present = inspectFarewellJournal();
  if (present.state == TransferJournalState::Absent) return true;
  if (present.state != TransferJournalState::Farewell || !sameRecord(present.record, expected)) return false;
  Preferences journal;
  return journal.begin(TAMAPOKE_SAVE_NAMESPACE, false) && journal.remove("fare") &&
         inspectFarewellJournal().state == TransferJournalState::Absent;
}
#endif
