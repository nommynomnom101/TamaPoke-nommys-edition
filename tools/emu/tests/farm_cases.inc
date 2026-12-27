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
  const auto working=nvs();
  need(s.farmAction(A::Assign, 1, id) == R::Busy);
  need(s.farmAction(A::Assign, 0, id) == R::Busy && nvs()==working);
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
  for (auto action : {A::Plant,A::Assign,A::Harvest,A::Sell,A::Feed,A::Move}) {
    unsigned boundaries = 0;
    for (cutAt = 1; cutAt <= 14; ++cutAt) {
      Fixture fixture;
      legacy();
      Game game;
      need(game.boot());
      auto &s = game.storage;
      uint64_t value = 1;
      if (action == A::Assign || action == A::Move) value = farmCatch(game, 4);
      if (action == A::Move) need(s.farmAction(A::Assign,1,value)==R::Ok);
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
      if (action == A::Move) need(((p.worker==value && !f.plots[1].worker) ||
             (!p.worker && f.plots[1].worker==value)) && logicalCollectionCount()==1);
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

static void farmDamageAndLimits() {
  using A=FarmAction;
  using R=FarmResult;
  Fixture fixture;
  legacy();
  Game start;
  need(start.boot());
  need(start.storage.farmAction(A::Plant,0,1)==R::Ok);
  SaveAuthorityResult refs;
  const auto data=committed(&refs);
  const char *member=refs.player.slot ? PLAYER_CHECKPOINT_KEY_B : PLAYER_CHECKPOINT_KEY_A;
  const char *target=refs.player.slot ? PLAYER_CHECKPOINT_KEY_A : PLAYER_CHECKPOINT_KEY_B;
  const char *intent=refs.authority.slot ? SAVE_AUTHORITY_KEY_A : SAVE_AUTHORITY_KEY_B;
  const auto baseline=nvs();
  need(baseline.at(member).size()==PLAYER_CHECKPOINT_V3_BYTES);
  need(baseline.at(intent).size()==SAVE_AUTHORITY_INTENT_V3_BYTES);
  std::vector<uint8_t> tkps(saveExportSize());
  need(saveExport(tkps.data(),tkps.size())==tkps.size());
  nvs().clear();
  need(saveImport(tkps.data(),tkps.size()));
  need(committed().player.farm.plots[0].remaining==900);
  for (int fault=0;fault<3;++fault) {
    nvs()=baseline;
    if (!fault) nvs().erase(member);
    else nvs()[member].back()^=0x55;
    if (fault==2) nvs()[intent].back()^=0x55;
    const auto broken=nvs();
    Game recovered;
    if (fault==2) need(!recovered.boot() && nvs()==broken);
    else need(recovered.boot() && nvs().at(member)==baseline.at(member));
  }
  for (unsigned off : {0,1,13,14}) {
    auto frame=baseline.at(member);
    auto *bytes=frame.data()+CheckpointWire::HEADER;
    bytes[PLAYER_PAYLOAD_V2_BYTES+off]=255;
    PlayerState state;
    need(!CheckpointWire::decodePlayer(bytes,state,PLAYER_PAYLOAD_V3_BYTES));
  }
  PlayerState duplicate=data.player;
  duplicate.farm.plots[0].worker=duplicate.farm.plots[1].worker=123;
  uint8_t payload[PLAYER_PAYLOAD_V3_BYTES];
  need(!CheckpointWire::encodePlayer(duplicate,payload,sizeof(payload)));
  check(true,"Farm TKPS roundtrip, exact single-member repair, dual damage blocks, invalid schema/stock/ID/time/crop rejected");

  nvs()=baseline;
  Game pending;
  need(pending.boot());
  sdReady=false;
  need(pending.storage.farmAction(A::Plant,1,2)==R::Storage && nvs()==baseline);
  sdReady=true;
  sdBackupActive=true;
  need(pending.storage.farmAction(A::Plant,1,2)==R::Storage && nvs()==baseline);
  sdBackupActive=false;
  nvsFaults().failWrites.insert(target);
  need(pending.storage.farmAction(A::Plant,1,2)==R::Storage && !pending.storage.canMutate());
  nvsFaults().reset();
  Game recovered;
  need(recovered.boot() && recovered.storage.farmView().plots[1].crop==2);
  need(recovered.storage.prepareClockChange());
  rtcSetEpoch(ANCHOR+80000);
  Game interrupted;
  need(interrupted.boot() && interrupted.storage.farmView().plots[0].remaining==900);
  check(true,"Farm blocks absent SD/backup lock, replays failed player write and fences interrupted clock changes");

  SaveAuthority writer;
  auto full=committed();
  full.player.farm.stock[0]=BAG_STACK_MAX;
  full.player.farm.plots[0].remaining=0;
  full.player.economy.wallet=WALLET_CAP;
  need(writer.stageChange({inspectSavedOwnership},full).status==Status::Prepared);
  need(writer.resume({inspectSavedOwnership}).status==Status::Committed);
  Game capped;
  need(capped.boot());
  const auto image=nvs();
  need(capped.storage.farmAction(A::Harvest,0)==R::Full &&
       capped.storage.farmAction(A::Sell,0,1)==R::Full && nvs()==image);
  const auto state=committed(&refs);
  nvsFaults().shortBlobWrites[refs.player.slot ? PLAYER_CHECKPOINT_KEY_A : PLAYER_CHECKPOINT_KEY_B]=17;
  need(capped.storage.farmAction(A::Feed,0)==R::Storage);
  nvsFaults().reset();
  Game fixed;
  need(fixed.boot());
  check(fixed.storage.farmView().stock[0]==98 && fixed.pet.fullness>state.pokemon->care->fullness &&
        fixed.storage.farmView().plots[0].ready() && fixed.storage.playerEconomy().wallet==WALLET_CAP,
        "Farm full stacks/wallet preserve crop, torn berry debit restores exact player and care together");
}

static void farmTouch() {
  Fixture fixture;
  legacy();
  bindSketchToFixture();
  extern bool screenOff, wasPressed, touchWakePending;
  extern uint32_t lastInteract, confirmUntil;
  extern uint8_t dimStage;
  screenOff=wasPressed=touchWakePending=false;
  dimStage=0; lastInteract=nowMs;
  partyOpen=boxOpen=collectionOpen=menuOpen=battleOpen=wildOffer=false;
  auto touch=[](int x,int y,bool down) {
    nowMs+=40; g_touchX=x; g_touchY=y; g_touchDown=down; gTouchIrq=true;
    handleTouch();
  };
  auto tap=[&](int x,int y) { touch(x,y,true); touch(x,y,false); render(); };
  auto &s=gameplayPersistence;
  PartyMon m{}; m.dex=7; m.level=8;
  uint64_t id=0; uint16_t exp=0;
  need(s.captureWild(m,id,false,exp) && s.editStorage(OwnershipOperation::Deposit,0).committed());
  onSwipe(-1); onSwipe(-1);
  need(!strcmp(SCREEN_NAME[uiCurrentScreen()],"farm"));
  const auto confirm=confirmUntil;
  touch(233,170,true); nowMs+=3500; touch(233,170,true); touch(233,170,false);
  need(confirm==confirmUntil);
  for (int i=0;i<6;++i) {
    tap(113+120*(i%3),161+113*(i/3)); tap(233,165); tap(233,165+70*(i%3));
    need(s.farmView().plots[i].crop==1+i%3);
  }
  tap(113,161); tap(233,235); tap(233,126);
  need(s.farmView().plots[0].worker==id);
  tap(233,161); tap(233,235); tap(233,126);
  need(s.farmView().plots[0].worker==id && !s.farmView().plots[1].worker);
  tap(233,235);
  need(!s.farmView().plots[0].worker && s.farmView().plots[1].worker==id);
  tap(233,161); tap(233,305);
  need(!s.farmView().plots[1].worker);
  tap(113,161); tap(233,235); tap(233,126);
  nowMs+=900000; pet.update(nowMs); lastInteract=nowMs;
  tap(113,161); tap(233,165);
  need(s.farmView().stock[0]==3);
  tap(233,362); tap(233,165); tap(233,305);
  need(s.playerEconomy().wallet==0);
  tap(233,235);
  need(s.playerEconomy().wallet==18 && !s.farmView().stock[0]);
  tap(233,415); tap(233,415);
  need(!strcmp(SCREEN_NAME[uiCurrentScreen()],"main"));
  onSwipe(-1); onSwipe(-1); onSwipe(1); need(partyOpen); onSwipe(1);
  check(!strcmp(SCREEN_NAME[uiCurrentScreen()],"main") && logicalCollectionCount()==1,
        "Farm real touch field, six plots, hold safety, add/remove helper, harvest, confirm sale, Home and swipe");
}

static void farmStorageAndBalance() {
  using A=FarmAction;
  using R=FarmResult;
  Fixture fixture; legacy();
  Game game; need(game.boot());
  auto &s=game.storage;
  const auto id=farmCatch(game,7);
  const auto replacement=farmCatch(game,4);
  const auto writes=SimSd::writeAttempts;
  SimSd::usedBytes=65536;
  need(s.farmAction(A::Assign,0,id)==R::Ok && s.farmAction(A::Assign,0,replacement)==R::Ok);
  need(s.farmView().plots[0].worker==replacement && logicalCollectionCount()==2);
  need(s.farmAction(A::Assign,1,id)==R::Ok);
  need(s.farmAction(A::Move,0,id)==R::Ok && !s.farmView().plots[1].worker);
  need(s.farmAction(A::Assign,0,0)==R::Ok);
  for (int i=0;i<6;++i) need(s.farmAction(A::Plant,i,1)==R::Ok);
  game.advance(900000);
  for (int i=0;i<6;++i) need(s.farmAction(A::Harvest,i)==R::Ok);
  need(s.farmAction(A::Sell,0,12)==R::Ok && s.playerEconomy().wallet==72);
  need(!s.buyItem(IT_POKEBALL));
  s.recordSteps(128);
  need(s.buyItem(IT_POKEBALL));
  need(!s.playerEconomy().wallet && s.playerEconomy().steps==128 && s.playerEconomy().bag[IT_POKEBALL]==4);
  need(s.farmAction(A::Plant,0,2)==R::Ok && s.farmAction(A::Assign,0,id)==R::Ok);
  check(writes==SimSd::writeAttempts && logicalCollectionCount()==2,
        "Farm full readable SD performs no SD writes, replacement preserves ownership, 12 Cheri + 128 steps buy one ball and replant");
  SimSd::usedBytes=0;
  char path[64];
  snprintf(path,sizeof(path),TAMAPOKE_COLLECTION_ROOT "/%08lx%08lx.pkm",(unsigned long)(id>>32),(unsigned long)uint32_t(id));
  const auto image=nvs();
  SimSd::failOpen=path;
  PokemonSnapshot worker;
  const auto blocked=s.farmWorker(id,worker);
  SimSd::failOpen=nullptr;
  need(blocked==R::Storage && nvs()==image);
  Game again; need(again.boot());
  need(again.storage.editStorage(OwnershipOperation::RemoveCollection,OWNERSHIP_COLLECTION,id).committed());
  need(again.storage.farmWorker(id,worker)==R::Missing);
  again.advance(2700000);
  need(again.storage.farmAction(A::Harvest,0)==R::Ok);
  check(again.storage.farmView().stock[1]==2 && !again.storage.farmView().plots[0].worker &&
        logicalCollectionCount()==1, "Farm I/O fault withholds worker, removed ID earns no bonus and is never recreated");
}

// Produce synthetic paired input for comparing old and new read-only inspectors.
static int exportFarmPair() {
  if (fs::exists("sdcard") || fs::exists("nvs-save.bin")) return 1;
  Fixture fixture; legacy();
  Game game; need(game.boot());
  const auto id=farmCatch(game,4);
  need(game.storage.farmAction(FarmAction::Plant,0,2)==FarmResult::Ok);
  need(game.storage.farmAction(FarmAction::Assign,0,id)==FarmResult::Ok);
  std::vector<uint8_t> bytes(saveExportSize());
  need(saveExport(bytes.data(),bytes.size())==bytes.size());
  std::ofstream out("nvs-save.bin",std::ios::binary);
  out.write((const char*)bytes.data(),bytes.size());
  out.close();
  if (!out) return 1;
  fs::copy(fixture.card,"sdcard",fs::copy_options::recursive);
  return 0;
}

static void farmClocks() {
  Fixture fixture; legacy();
  nowMs=UINT32_MAX-1500;
  rtcSetEpoch(ANCHOR);
  Game game;
  need(game.boot() && game.storage.farmAction(FarmAction::Plant,5,3)==FarmResult::Ok);
  rtcSetEpoch(0);
  game.advance(3000);
  need(game.storage.farmView().plots[5].remaining==7197 && game.storage.saveNow());
  rtcSetEpoch(ANCHOR+86400);
  Game reset;
  need(reset.boot() && reset.storage.farmView().plots[5].remaining==7197);
  const auto prior=nvs();
  rtcSetEpoch(ANCHOR+86400+601);
  operations=0; cutAt=1; afterPersistentOperation=cut;
  try { Game cutBoot; cutBoot.boot(); need(false); } catch (const Outage &) {}
  afterPersistentOperation=nullptr;
  Game replay; need(replay.boot());
  const auto once=nvs();
  Game again; need(again.boot());
  check(prior!=once && nvs()==once && again.storage.farmView().plots[5].remaining==6596,
        "Farm millis wrap and uncertain RTC rebase preserve live growth, interrupted offline progress spends 601 seconds once");
}
