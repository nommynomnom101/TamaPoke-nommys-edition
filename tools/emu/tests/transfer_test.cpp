#include "Arduino.h"
#include "Preferences.h"
#include "party.h"
#include "collection.h"
#include "pokemon_snapshot.h"
#include "transfer.h"
#include "save.h"
#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <vector>
#include <cstring>

uint32_t g_seed=91; FakeSerial Serial; FakeESP ESP; FakeWire Wire;
volatile int g_touchX=0,g_touchY=0; volatile bool g_touchDown=false;
uint32_t millis(){return 0;} void sfxPlay(uint8_t){}
void FakeESP::restart(){exit(0);} int FakeSerial::available(){return 0;}
String FakeSerial::readStringUntil(char){return String("");}

SdCollection collection;
static std::vector<CollectionRecord> records;
enum SdFault {
  SD_HEALTHY, SD_FAIL_ENSURE, SD_FAIL_REMOVE, SD_UNVERIFIED_ENSURE,
  SD_UNVERIFIED_REMOVE, SD_FAIL_POST_REMOVE_READ, SD_FAIL_FINAL_PARTY_READ,
  SD_REMOVE_LEFT_SOURCE
};
static SdFault sdFault = SD_HEALTHY;
static uint64_t unreadableRecord = 0;
CollectionStatus SdCollection::begin(){state=COLLECTION_OK;writeProbePassed=true;return state;}
CollectionStatus SdCollection::availability()const{return state;}
CollectionStatus SdCollection::read(uint64_t id,CollectionRecord&out){
  if (id == unreadableRecord) return COLLECTION_IO_ERROR;
  for(auto&r:records)if(r.id==id){out=r;return COLLECTION_OK;}
  return COLLECTION_NOT_FOUND;
}
CollectionStatus SdCollection::ensure(uint64_t id,CollectionOrigin o,const PartyMon&m,bool&created){
  if (sdFault == SD_FAIL_ENSURE) return COLLECTION_IO_ERROR;
  created=false;CollectionRecord w;w.id=id;w.origin=o;w.mon=m;uint8_t a[COLLECTION_RECORD_BYTES],b[COLLECTION_RECORD_BYTES];
  if(collectionEncode(w,a)!=COLLECTION_OK)return COLLECTION_INVALID_ARGUMENT;
  for(auto&r:records)if(r.id==id){if(collectionEncode(r,b)!=COLLECTION_OK||memcmp(a,b,sizeof(a)))return COLLECTION_EXISTS;return COLLECTION_OK;}
  records.push_back(w);created=true;
  return sdFault == SD_UNVERIFIED_ENSURE ? COLLECTION_IO_ERROR : COLLECTION_OK;
}
CollectionStatus SdCollection::remove(uint64_t id) {
  if (sdFault == SD_FAIL_REMOVE) return COLLECTION_IO_ERROR;
  for (auto it = records.begin(); it != records.end(); ++it) {
    if (it->id != id) continue;
    if (sdFault == SD_REMOVE_LEFT_SOURCE) return COLLECTION_OK;
    records.erase(it);
    if (sdFault == SD_FAIL_POST_REMOVE_READ) unreadableRecord = id;
    if (sdFault == SD_FAIL_FINAL_PARTY_READ) nvsFaults().failReads.insert("pmeta");
    return sdFault == SD_UNVERIFIED_REMOVE ? COLLECTION_IO_ERROR : COLLECTION_OK;
  }
  return COLLECTION_NOT_FOUND;
}

static int bad=0;static void ck(bool ok,const char*s){printf("%s  %s\n",ok?"PASS":"FAIL",s);if(!ok)bad++;}
static PartyMon mon(int dex){PartyMon m;m.dex=dex;m.level=25;m.ivAtk=m.ivDef=m.ivSpe=m.ivHp=10;return m;}

static bool matches(const CollectionRecord &a, const CollectionRecord &b) {
  uint8_t aBytes[COLLECTION_RECORD_BYTES], bBytes[COLLECTION_RECORD_BYTES];
  return collectionEncode(a, aBytes) == COLLECTION_OK &&
         collectionEncode(b, bBytes) == COLLECTION_OK &&
         memcmp(aBytes, bBytes, sizeof(aBytes)) == 0;
}

static bool storedOnSd(const CollectionRecord &wanted) {
  CollectionRecord read;
  return collection.read(wanted.id, read) == COLLECTION_OK && matches(read, wanted);
}

static bool slotHas(uint8_t slot, const CollectionRecord &wanted) {
  PartyIdentity id;
  if (!party.identityAt(slot, id) || id.fingerprint != partyMonFingerprint(wanted.mon))
    return false;
  return matches({id.id, (CollectionOrigin)id.origin, party.slots[slot]}, wanted);
}

static CollectionRecord record(uint64_t id, CollectionOrigin origin, int dex) {
  CollectionRecord r{id, origin, mon(dex)};
  r.mon.medals = 19;
  r.mon.trAtk = 71;
  r.mon.trSpe = 15;
  r.mon.moves[0] = 1;
  r.mon.moves[2] = 9;
  memcpy(r.mon.nick, "TRANSFER", sizeof("TRANSFER"));
  return r;
}

struct Fixture {
  static constexpr uint8_t target = 1;
  TransferOperation operation;
  CollectionRecord first = record(100, COLLECTION_CAUGHT, 25);
  CollectionRecord last = record(300, COLLECTION_RAISED, 150);
  CollectionRecord outbound = record(400, COLLECTION_RAISED, 7);
  CollectionRecord inbound = record(500, COLLECTION_CAUGHT, 133);
  uint32_t seed;

  explicit Fixture(TransferOperation op, bool identical = false) : operation(op) {
    nvs().clear();
    nvsFaults().reset();
    records.clear();
    sdFault = SD_HEALTHY;
    unreadableRecord = 0;
    collection.begin();
    party.begin();
    ck(transfers.begin() == TRANSFER_NO_PENDING, "isolated fixture starts with no journal");
    if (identical) inbound.mon = outbound.mon;
    seedSlot(0, first);
    seedSlot(2, last);
    if (op != TRANSFER_WITHDRAW) seedSlot(target, outbound);
    if (op != TRANSFER_DEPOSIT) {
      bool made;
      ck(collection.ensure(inbound.id, inbound.origin, inbound.mon, made) == COLLECTION_OK,
         "fixture seeded the incoming SD record");
    }
    seed = g_seed;
  }

  static void seedSlot(uint8_t slot, const CollectionRecord &r) {
    PartyIdentity id{r.id, partyMonFingerprint(r.mon), r.origin};
    ck(party.commitTransferSlot(slot, r.mon, id), "fixture seeded a durable party identity");
  }

  TransferStatus start() const {
    if (operation == TRANSFER_DEPOSIT) return transfers.deposit(target);
    if (operation == TRANSFER_WITHDRAW) return transfers.withdraw(inbound.id, target);
    return transfers.exchange(inbound.id, target);
  }

  void finish() const {
    sdFault = SD_HEALTHY;
    unreadableRecord = 0;
    nvsFaults().reset();
    party.begin();
    ck(transfers.begin() == TRANSFER_OK && !transfers.pending() && nvs().count("xfer") == 0,
       "simulated reboot verifies both stores and clears the journal");
    ck(slotHas(0, first) && slotHas(2, last) && party.slots[3].empty() &&
       party.slots[4].empty() && party.slots[5].empty(), "non-target slots and identities survived");
    if (operation == TRANSFER_DEPOSIT) {
      ck(party.slots[target].empty() && party.identityLoadConfirmed() && storedOnSd(outbound),
         "deposit leaves an empty party slot and one exact SD owner");
    } else {
      ck(slotHas(target, inbound) && !storedOnSd(inbound),
         "incoming stats, origin, fingerprint and ID are owned by party");
      if (operation == TRANSFER_EXCHANGE)
        ck(party.slotForIdentity(outbound.id) == -1 && storedOnSd(outbound),
           "exchange leaves exact outgoing stats, ID and origin on SD");
    }
    ck(records.size() == (operation == TRANSFER_WITHDRAW ? 0u : 1u),
       "collection has exactly the expected final owners");
    NvsStore committed = nvs();
    party.begin();
    ck(transfers.begin() == TRANSFER_NO_PENDING && transfers.recover() == TRANSFER_NO_PENDING &&
       nvs() == committed && g_seed == seed, "further recovery makes no writes and allocates no IDs");
  }
};

static void checkPending(const Fixture &f, TransferStatus expected) {
  ck(transfers.pending() && nvs().count("xfer") == 1, "durable journal stays pending");
  NvsStore interrupted = nvs();
  ck(transfers.deposit(0) == TRANSFER_RECOVERY_REQUIRED,
     "a different transfer cannot overwrite the existing journal");
  ck(transfers.recover() == expected && nvs() == interrupted && g_seed == f.seed,
     "retry with the fault still active preserves NVS and IDs");
}

static void nvsFaultMatrix() {
  for (auto op : {TRANSFER_DEPOSIT, TRANSFER_WITHDRAW, TRANSFER_EXCHANGE}) {
    for (const char *key : {"party", "pmeta"}) {
      printf("NVS write fault: operation %u, key %s\n", op, key);
      Fixture f(op);
      NvsStore before = nvs();
      nvsFaults().failWrites.insert(key);
      ck(f.start() == TRANSFER_NVS_ERROR, "failed NVS write gives a retryable error");
      ck(nvs().at("pmeta") == before.at("pmeta"), "failed step retains prior identity metadata");
      ck((nvs().at("party") == before.at("party")) == (strcmp(key, "party") == 0),
         "party data commits only if its own write succeeds");
      if (op != TRANSFER_DEPOSIT)
        ck(storedOnSd(f.inbound), "incoming source survives both NVS write failures");
      if (op != TRANSFER_WITHDRAW)
        ck(storedOnSd(f.outbound), "outgoing copy is durable before any party write");
      checkPending(f, TRANSFER_NVS_ERROR);
      if (strcmp(key, "pmeta") == 0) {
        nvsFaults().reset();
        nvsFaults().failWrites.insert("party");
        nvsFaults().failWrites.insert("xfer");
        ck(transfers.recover() == TRANSFER_NVS_ERROR && party.identityLoadConfirmed(),
           "same-session retry repairs only pmeta, then reports failed journal clear");
        ck(nvs().at("party") != before.at("party"), "retry kept the durable party write");
      }
      f.finish();
    }
  }
}

static void sdFaultMatrix() {
  for (auto op : {TRANSFER_DEPOSIT, TRANSFER_EXCHANGE}) {
    for (auto fault : {SD_FAIL_ENSURE, SD_UNVERIFIED_ENSURE}) {
      printf("SD ensure fault: operation %u, fault %u\n", op, fault);
      Fixture f(op);
      NvsStore before = nvs();
      sdFault = fault;
      ck(f.start() == TRANSFER_IO_ERROR && nvs().at("party") == before.at("party") &&
         nvs().at("pmeta") == before.at("pmeta"), "unverified SD destination leaves party intact");
      f.finish();
    }
  }
  for (auto op : {TRANSFER_WITHDRAW, TRANSFER_EXCHANGE}) {
    for (auto fault : {SD_FAIL_REMOVE, SD_UNVERIFIED_REMOVE, SD_FAIL_POST_REMOVE_READ,
                       SD_FAIL_FINAL_PARTY_READ, SD_REMOVE_LEFT_SOURCE}) {
      printf("SD removal fault: operation %u, fault %u\n", op, fault);
      Fixture f(op);
      sdFault = fault;
      ck(f.start() != TRANSFER_OK && transfers.pending() && nvs().count("xfer") == 1,
         "a failed or unverified removal or final check keeps the journal");
      if (fault != SD_FAIL_FINAL_PARTY_READ)
        ck(slotHas(f.target, f.inbound), "party identity was verified before attempted SD removal");
      if (fault == SD_FAIL_REMOVE || fault == SD_REMOVE_LEFT_SOURCE)
        ck(storedOnSd(f.inbound), "unsuccessful removal leaves the incoming SD record");
      f.finish();
    }
  }
}

static void journalFaults() {
  static_assert(sizeof(PartyMon) == 30 && offsetof(PartyMon, moves) == 26,
                "raw NVS party stride and legacy prefix");
  for (auto op : {TRANSFER_DEPOSIT, TRANSFER_WITHDRAW, TRANSFER_EXCHANGE}) {
    Fixture f(op);
    nvsFaults().loseReadback.insert("xfer");
    ck(f.start() == TRANSFER_NVS_ERROR, "journal write can commit before its readback fails");
    checkPending(f, TRANSFER_NVS_ERROR);
    const auto &journal = nvs().at("xfer");
    const CollectionRecord &source = op == TRANSFER_DEPOSIT ? f.outbound : f.inbound;
    PokemonSnapshot sourceSnapshot, displacedSnapshot;
    ck(journal.size() == 132 && memcmp(journal.data(), "TPT1", 4) == 0 &&
       journal[4] == 1 && journal[6] == 132 &&
       snapshotDecode(journal.data() + 16, 58, sourceSnapshot) == SnapshotStatus::Ok &&
       sourceSnapshot.id == source.id && (uint8_t)sourceSnapshot.origin == source.origin &&
       sourceSnapshot.legacyLevel == source.mon.level && !sourceSnapshot.care &&
       (op != TRANSFER_EXCHANGE ||
        (snapshotDecode(journal.data() + 74, 58, displacedSnapshot) == SnapshotStatus::Ok &&
         displacedSnapshot.id == f.outbound.id && !displacedSnapshot.care)),
       "TPT1 v1 still embeds two 58-byte slots and its payloads read as legacy snapshots");
    ck(nvs().at("party").size() == 180 && nvs().at("pmeta").size() == 132,
       "raw party and TPI1 metadata retain their independent sizes");
    nvsFaults().reset();
    nvsFaults().failWrites.insert("xfer");
    ck(transfers.recover() == TRANSFER_NVS_ERROR, "completed storage still reports failed clear");
    checkPending(f, TRANSFER_NVS_ERROR);
    std::vector<uint8_t> exported(saveExportSize());
    bool containsState = !exported.empty() &&
                         saveExport(exported.data(), exported.size()) == exported.size();
    for (const char *key : {"party", "pmeta", "xfer"}) {
      const auto &blob = nvs().at(key);
      containsState &= std::search(exported.begin(), exported.end(), blob.begin(), blob.end()) !=
                       exported.end();
    }
    ck(containsState, "TKPS exports the exact party, pmeta and pending xfer blobs");
    f.finish();
  }
  Fixture f(TRANSFER_WITHDRAW);
  nvsFaults().failWrites.insert("xfer");
  ck(f.start() == TRANSFER_NVS_ERROR && !transfers.pending() && !nvs().count("xfer") &&
     storedOnSd(f.inbound) && party.slots[f.target].empty(),
     "failed initial journal write leaves both stores unchanged");
  nvsFaults().reset();
  nvsFaults().loseReadback.insert("pmeta");
  ck(f.start() == TRANSFER_NVS_ERROR && storedOnSd(f.inbound),
     "SD source survives an ambiguous pmeta readback");
  f.finish();
}

static void failClosed() {
  Fixture f(TRANSFER_WITHDRAW);
  nvsFaults().failWrites.insert("pmeta");
  ck(f.start() == TRANSFER_NVS_ERROR, "prepared party payload with stale pmeta");
  nvsFaults().reset();
  NvsStore valid = nvs();
  nvs().erase("pmeta");
  party.begin();
  ck(transfers.begin() == TRANSFER_PARTY_NOT_READY && !nvs().count("pmeta") &&
     storedOnSd(f.inbound) && g_seed == f.seed, "missing pmeta with xfer never regenerates IDs");
  nvs() = valid;
  nvs()["pmeta"].back() ^= 1;
  ck(transfers.recover() == TRANSFER_PARTY_NOT_READY && storedOnSd(f.inbound),
     "corrupt pmeta keeps the SD source");
  nvs() = valid;
  nvsFaults().failReads.insert("pmeta");
  ck(transfers.recover() == TRANSFER_PARTY_NOT_READY && storedOnSd(f.inbound),
     "unreadable pmeta keeps the SD source");
  nvsFaults().reset();
  nvs()["party"][offsetof(PartyMon, level)] ^= 1;
  ck(transfers.recover() == TRANSFER_RECORD_CONFLICT && storedOnSd(f.inbound),
     "structurally valid metadata with unrelated slot mismatch fails closed");
  nvs() = valid;
  CollectionRecord differentOwner = f.inbound;
  differentOwner.id += 1;
  Fixture::seedSlot(f.target, differentOwner);
  NvsStore wrongOwner = nvs();
  ck(transfers.recover() == TRANSFER_RECORD_CONFLICT && nvs() == wrongOwner &&
     storedOnSd(f.inbound), "matching stats with an unrelated valid party ID fail closed");
  nvs() = valid;
  nvs()["xfer"].back() ^= 1;
  ck(transfers.recover() == TRANSFER_RECORD_CONFLICT && storedOnSd(f.inbound),
     "a corrupt journal never authorizes repair");
  nvs() = valid;
  records.front().origin = COLLECTION_RAISED;
  ck(transfers.recover() == TRANSFER_RECORD_CONFLICT && nvs() == valid,
     "an SD source with the same ID and wrong origin blocks recovery");
  records.front() = f.inbound;
  unreadableRecord = f.inbound.id;
  ck(transfers.recover() == TRANSFER_IO_ERROR && nvs() == valid,
     "source read failure is not treated as absence");
  f.finish();
}

static void ownershipConflicts() {
  {
    Fixture f(TRANSFER_EXCHANGE, true);
    nvsFaults().failWrites.insert("pmeta");
    ck(f.start() == TRANSFER_NVS_ERROR && storedOnSd(f.inbound) && storedOnSd(f.outbound),
       "identical exchange payloads still require the correct identity before SD removal");
    f.finish();
  }
  {
    Fixture f(TRANSFER_WITHDRAW);
    nvsFaults().failWrites.insert("party");
    ck(f.start() == TRANSFER_NVS_ERROR, "journal created while party was still empty");
    nvsFaults().reset();
    collection.remove(f.inbound.id);
    ck(transfers.recover() == TRANSFER_RECORD_CONFLICT && transfers.pending(),
       "missing source with no committed destination leaves the journal pending");
    bool made;
    collection.ensure(f.inbound.id, f.inbound.origin, f.inbound.mon, made);
    f.finish();
  }
  for (auto op : {TRANSFER_WITHDRAW, TRANSFER_EXCHANGE}) {
    Fixture f(op);
    nvsFaults().failWrites.insert("pmeta");
    ck(f.start() == TRANSFER_NVS_ERROR, "party payload committed before pmeta");
    collection.remove(f.inbound.id);
    f.finish(); // On-media state left by the old recovery code.
  }
  for (auto op : {TRANSFER_DEPOSIT, TRANSFER_EXCHANGE}) {
    Fixture f(op);
    nvsFaults().failWrites.insert("pmeta");
    ck(f.start() == TRANSFER_NVS_ERROR, "prepared a committed party payload with outgoing SD copy");
    nvsFaults().reset();
    collection.remove(f.outbound.id);
    NvsStore interrupted = nvs();
    ck(transfers.recover() == TRANSFER_RECORD_CONFLICT && nvs() == interrupted,
       "after the party changes, a missing outgoing copy blocks completion");
    bool made;
    collection.ensure(f.outbound.id, f.outbound.origin, f.outbound.mon, made);
    f.finish();
  }
}

static void legacyPartyShapes() {
  Fixture f(TRANSFER_WITHDRAW);
  PartyMon extra = mon(9);
  const auto *suffix = reinterpret_cast<const uint8_t *>(&extra);
  auto &bytes = nvs().at("party");
  bytes.insert(bytes.end(), suffix, suffix + sizeof(extra));
  nvsFaults().failWrites.insert("pmeta");
  ck(f.start() == TRANSFER_NVS_ERROR, "extended party fixture interrupted after party write");
  f.finish();
  ck(nvs().at("party").size() == sizeof(PartyMon) * (PARTY_SLOTS + 1) &&
     memcmp(nvs().at("party").data() + sizeof(PartyMon) * PARTY_SLOTS,
            suffix, sizeof(extra)) == 0, "extended party preserves the extra slot bytes");

  nvs().clear();
  records.clear();
  party.begin();
  bool made;
  ck(transfers.begin() == TRANSFER_NO_PENDING && !nvs().count("party") &&
     collection.ensure(f.inbound.id, f.inbound.origin, f.inbound.mon, made) == COLLECTION_OK &&
     transfers.withdraw(f.inbound.id, 0) == TRANSFER_OK && slotHas(0, f.inbound),
     "first withdrawal works with a legitimately absent party blob");
}

int main(){
  nvs().clear();nvsFaults().reset();collection.begin();party.begin();
  party.add(mon(25));PartyIdentity original;ck(party.identityAt(0,original),"existing party member has checked identity metadata");
  ck(transfers.begin()==TRANSFER_NO_PENDING,"startup has no transfer journal");
  ck(transfers.deposit(0)==TRANSFER_OK&&party.slots[0].empty(),"deposit verifies SD before clearing party");
  CollectionRecord stored;ck(collection.read(original.id,stored)==COLLECTION_OK&&stored.origin==(CollectionOrigin)original.origin,"deposit preserves stable ID and origin");
  ck(transfers.withdraw(original.id,0)==TRANSFER_OK&&!party.slots[0].empty(),"withdraw verifies party before removing SD source");
  PartyIdentity returned;ck(party.identityAt(0,returned)&&returned.id==original.id&&returned.origin==original.origin,"withdraw restores the same logical identity");

  PartyMon incoming=mon(133);uint64_t incomingId=0x123456789ULL;bool made=false;
  ck(collection.ensure(incomingId,COLLECTION_CAUGHT,incoming,made)==COLLECTION_OK,"exchange source prepared");
  uint64_t outgoingId=returned.id;
  ck(transfers.exchange(incomingId,0)==TRANSFER_OK,"exchange completes through validated copies");
  PartyIdentity now;ck(party.identityAt(0,now)&&now.id==incomingId&&now.origin==COLLECTION_CAUGHT,"exchange preserves incoming ID and Caught origin");
  ck(collection.read(outgoingId,stored)==COLLECTION_OK&&collection.read(incomingId,stored)==COLLECTION_NOT_FOUND,"exchange leaves outgoing in Box and removes verified incoming source");

  PartyMon interrupted=mon(7);uint64_t interruptedId=0x987654321ULL;
  ck(collection.ensure(interruptedId,COLLECTION_RAISED,interrupted,made)==COLLECTION_OK,"recovery source prepared");
  party.releaseAt(1);nvsFaults().failWrites.insert("pmeta");
  ck(transfers.withdraw(interruptedId,1)==TRANSFER_NVS_ERROR&&transfers.pending(),"metadata write failure leaves durable pending journal");
  nvsFaults().reset();party.begin();
  ck(transfers.recover()==TRANSFER_OK,"startup recovery finishes an interrupted NVS commit");
  PartyIdentity recovered;ck(party.identityAt(1,recovered)&&recovered.id==interruptedId,"recovery restores identity metadata without guessing");
  PartyMon farewell=mon(150);CollectionRecord staged;
  ck(transfers.stageRaised(farewell)==TRANSFER_OK&&transfers.pendingRaised(staged),
     "farewell is durably staged before the live pet can be replaced");
  ck(staged.origin==COLLECTION_RAISED&&staged.mon.dex==150,
     "staged farewell preserves Raised origin and Pokemon data");
  ck(transfers.clearRaised(),"raised farewell staging clears");
  uint64_t caughtId=0xABCDEF1234567890ULL;
  ck(transfers.stageFarewell(interrupted,caughtId,COLLECTION_CAUGHT)==TRANSFER_OK,
     "a revived Caught Pokemon stages with its existing identity");
  ck(transfers.pendingFarewell(staged)&&staged.id==caughtId&&
     staged.origin==COLLECTION_CAUGHT,"Caught ID and origin survive farewell staging");
  const auto &fare = nvs().at("fare");
  PokemonSnapshot farewellSnapshot;
  ck(fare.size() == 58 &&
     snapshotDecode(fare.data(), fare.size(), farewellSnapshot) == SnapshotStatus::Ok &&
     farewellSnapshot.id == caughtId && farewellSnapshot.origin == SnapshotOrigin::Caught &&
     farewellSnapshot.legacyLevel == interrupted.level && !farewellSnapshot.care,
     "pending farewell retains its bare TPC1 v1 format and identity");
  ck(transfers.clearRaised()&&!transfers.pendingRaised(staged),
     "verified farewell completion clears only its pending marker");
  nvsFaultMatrix();
  sdFaultMatrix();
  journalFaults();
  failClosed();
  ownershipConflicts();
  legacyPartyShapes();
  printf("%s\n",bad?"FAILURES":"all good");return bad?1:0;
}
