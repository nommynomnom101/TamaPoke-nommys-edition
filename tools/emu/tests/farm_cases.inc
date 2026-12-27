// Included in the real gameplay harness so the SD, NVS, clock and sketch are shared.
static uint64_t farmCatch(Game &game, int dex) {
  PartyMon wild{};
  wild.dex = dex; wild.level = 9;
  uint64_t id = 0; uint16_t exp = 0;
  need(game.storage.captureWild(wild, id, false, exp, IT_POKEBALL));
  need(game.storage.editStorage(OwnershipOperation::Deposit, 0).committed());
  return id;
}

static void farmGameplay() {
  using A = FarmAction;
  using R = FarmResult;
  Fixture fixture;
  legacy();
  Game game;
  need(game.boot());
  auto &s = game.storage;
  need(!s.farmView().started);
  for (int i = 0; i < 6; ++i) need(s.farmAction(A::Plant, i, 1 + i % 3) == R::Ok);
  need(s.farmAction(A::Plant, 6, 1) == R::Invalid && s.farmAction(A::Plant, 0, 2) == R::Invalid);
  const auto id = farmCatch(game, 25);
  PokemonSnapshot before, after;
  need(s.farmWorker(id, before) == R::Ok);
  need(s.farmAction(A::Assign, 0, id) == R::Ok);
  need(s.farmAction(A::Assign, 1, id) == R::Busy);
  need(s.farmAction(A::Assign, 1, LIVE_ID) == R::Missing);
  need(s.farmAction(A::Harvest, 0) == R::Invalid);
  const auto image = nvs();
  for (int stage = 1; stage <= 5; ++stage) {
    need(s.farmView().plots[0].stage() == stage);
    if (stage < 5) nowMs += 225000;
  }
  check(image == nvs() && s.farmView().plots[1].remaining == 1800 &&
        s.farmView().plots[5].remaining == 6300, "Farm six parallel crops, five stages, no render writes");
  game.pet.update(nowMs);
  need(s.farmAction(A::Harvest, 0) == R::Ok);
  need(s.farmAction(A::Harvest, 0) == R::Invalid);
  need(s.farmWorker(id, after) == R::Ok && sameSnapshot(before, after));
  need(s.farmAction(A::Sell, 0, 2) == R::Ok);
  const auto fullness = game.pet.fullness;
  need(s.farmAction(A::Feed, 0) == R::Ok);
  check(game.pet.fullness > fullness && s.playerEconomy().wallet == 12 && !s.farmView().stock[0] &&
        s.farmAction(A::Sell, 0, 1) == R::Invalid, "Farm harvest bonus, feed, sale and replay rejection");
  need(s.editStorage(OwnershipOperation::Withdraw, 0, id).committed());
  need(s.farmWorker(id, after) == R::Missing && s.farmAction(A::Assign, 0, 0) == R::Ok);
  need(s.editStorage(OwnershipOperation::Deposit, 0).committed());
  need(s.farmAction(A::Assign, 2, id) == R::Ok);
  need(s.activate(id, OWNERSHIP_COLLECTION).committed());
  need(s.farmWorker(id, after) == R::Missing);
  const auto clock = rtcEpoch();
  rtcSetEpoch(clock + 90000);
  need(s.setManualClock(rtcEpoch()));
  check(s.farmView().plots[2].remaining == 6300, "Farm active switch and manual correction grant no growth");
  rtcSetEpoch(0);
  Game invalid;
  need(invalid.boot() && invalid.storage.farmView().plots[2].remaining == 6300);
  rtcSetEpoch(clock - 100);
  Game backwards;
  need(backwards.boot() && backwards.storage.farmView().plots[2].remaining == 6300);
  rtcSetEpoch(clock + 90000 + 30 * 86400);
  Game offline;
  need(offline.boot());
  for (int i = 1; i < 6; ++i) need(offline.storage.farmView().plots[i].ready());
  need(offline.storage.farmAction(A::Harvest, 2) == R::Ok);
  Game repeated;
  need(repeated.boot());
  check(repeated.storage.farmView().stock[2] == 2 && repeated.pet.liveCollectionId == id &&
        repeated.storage.farmAction(A::Harvest, 2) == R::Invalid,
        "Farm long absence caps at one crop, invalid/backwards RTC paused, stale worker gives no bonus");
}

static void farmInterruptions() {
  using A = FarmAction;
  using R = FarmResult;
  for (auto action : {A::Plant,A::Assign,A::Harvest,A::Sell,A::Feed}) {
    unsigned boundaries = 0;
    for (cutAt = 1; cutAt <= 14; ++cutAt) {
      Fixture fixture;
      legacy();
      Game game;
      need(game.boot());
      auto &s = game.storage;
      uint64_t value = 1;
      if (action == A::Assign) value = farmCatch(game, 4);
      if (action == A::Harvest || action == A::Sell || action == A::Feed) {
        need(s.farmAction(A::Plant, 0, 1) == R::Ok);
        game.advance(900000);
        need(s.saveNow());
        if (action != A::Harvest) need(s.farmAction(A::Harvest, 0) == R::Ok);
      }
      const auto before = committed();
      operations = 0;
      afterPersistentOperation = cut;
      bool stopped = false;
      try { need(s.farmAction(action, 0, value) == R::Ok); }
      catch (const Outage &) { stopped = true; }
      afterPersistentOperation = nullptr;
      if (!stopped) { need(boundaries == operations); break; }
      ++boundaries;
      Game restored;
      need(restored.boot());
      const auto state = committed();
      const auto &f = state.player.farm;
      const auto &p = f.plots[0];
      need(state.pokemon->id == LIVE_ID);
      if (action == A::Plant) need(!f.started || (p.crop == 1 && p.remaining == 900));
      if (action == A::Assign) need((!p.worker || p.worker == value) && logicalCollectionCount() == 1);
      if (action == A::Harvest) need((p.ready() && !f.stock[0]) || (!p.crop && f.stock[0] == 2));
      if (action == A::Sell) need((f.stock[0] == 2 && !state.player.economy.wallet) ||
                                 (f.stock[0] == 1 && state.player.economy.wallet == 6));
      if (action == A::Feed) need((f.stock[0] == 2 && sameSnapshot(*state.pokemon,*before.pokemon)) ||
          (f.stock[0] == 1 && state.pokemon->care->fullness > before.pokemon->care->fullness));
      const auto stable = nvs();
      Game replay;
      need(replay.boot() && nvs() == stable);
    }
    need(boundaries && boundaries < 14);
    printf("PROFILE Farm action %d: %u durable boundaries, double reboot stable\n", int(action), boundaries);
  }
}
