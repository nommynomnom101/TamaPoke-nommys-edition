#pragma once
#include <Arduino.h>
#include "collection.h"

enum TransferOperation : uint8_t {
  TRANSFER_DEPOSIT = 1,
  TRANSFER_WITHDRAW = 2,
  TRANSFER_EXCHANGE = 3,
};

enum TransferStatus : uint8_t {
  TRANSFER_OK = 0,
  TRANSFER_NO_PENDING,
  TRANSFER_BUSY,
  TRANSFER_INVALID_ARGUMENT,
  TRANSFER_PARTY_NOT_READY,
  TRANSFER_SD_NOT_READY,
  TRANSFER_NVS_ERROR,
  TRANSFER_RECORD_CONFLICT,
  TRANSFER_RECOVERY_REQUIRED,
  TRANSFER_IO_ERROR,
};

// begin() performs one recovery pass at boot. Storage can retry a pending
// operation after its NVS or SD error is resolved.
class TransferCoordinator {
public:
  TransferStatus begin();
  TransferStatus recover();
  TransferStatus deposit(uint8_t partySlot);
  TransferStatus withdraw(uint64_t collectionId, uint8_t emptyPartySlot);
  TransferStatus exchange(uint64_t collectionId, uint8_t occupiedPartySlot);
  TransferStatus stageFarewell(const PartyMon &mon, uint64_t id,
                               CollectionOrigin origin);
  bool pendingFarewell(CollectionRecord &out);
  TransferStatus stageRaised(const PartyMon &mon);
  bool pendingRaised(CollectionRecord &out);
  bool clearRaised();
  bool pending() const { return hasPending; }

#if TAMAPOKE_AUTHORITY_RECOVERY
  static TransferStatus replayPending(uint64_t protectedId);
#endif

private:
  bool opened = false;
  bool hasPending = false;
  bool blocked();
  TransferStatus recoverStorage(Party &target, bool isolated, uint64_t protectedId = 0);
  TransferStatus start(TransferOperation op, uint8_t slot,
                       const CollectionRecord &source,
                       const CollectionRecord *displaced);
};

extern TransferCoordinator transfers;


enum class TransferJournalState : uint8_t { Absent, Transfer, TransferInvalid, Farewell, FarewellInvalid };
struct TransferJournalEvidence {
  TransferJournalState state = TransferJournalState::Absent;
  CollectionRecord record;
#if TAMAPOKE_AUTHORITY_RECOVERY
  uint64_t displacedId = 0;
#endif
};
TransferJournalEvidence inspectTransferJournals();
#if TAMAPOKE_AUTHORITY_RECOVERY
TransferJournalEvidence inspectFarewellJournal();
bool clearVerifiedFarewell(const CollectionRecord &expected);
#endif
