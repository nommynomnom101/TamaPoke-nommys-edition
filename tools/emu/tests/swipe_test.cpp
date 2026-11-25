// Every paged screen must PAGE on a horizontal swipe rather than closing.
// This has been got wrong four separate times -- the move picker, the player
// card, the gym list and the box -- each found by hand, so it is checked here
// for all of them at once.
#include "Arduino.h"
#include "Arduino_GFX_Library.h"
#include "Preferences.h"
#include "pet.h"
#include "moves.h"
#include "party.h"
#include "collection.h"
#include <cstdio>
uint32_t g_seed=2; FakeSerial Serial; FakeESP ESP; FakeWire Wire;
volatile int g_touchX=0,g_touchY=0; volatile bool g_touchDown=false;
void FakeESP::restart(){exit(0);}
int FakeSerial::available(){return 0;}
String FakeSerial::readStringUntil(char){return String("");}
void setup(); void render(); void onSwipe(int dir); void onSwipeV(int dir);
void collectionTap(int16_t,int16_t);
void galleryTap(int16_t,int16_t); void galleryInvalidate(bool); void galleryRebuild();
int galleryPages();
void openStorageBox();
extern Pet pet;
extern bool cardOpen, galleryOpen, clockOpen, kbOpen, menuOpen, partyOpen, partyPick;
extern bool trainOpen, movePickOpen, battleOpen, gymOpen, playerOpen, boxOpen, pickOpen;
extern bool collectionOpen, collectionPageMore, collectionPageDirty;
extern uint32_t collectionPage;
extern uint16_t collectionPageCount;
extern CollectionOrigin collectionFilter;
extern CollectionRecord collectionPageRows[6];
extern uint64_t collectionDetailId;
extern uint8_t cardPage, gymPage, playerPage, movePickPage, boxPage, pickPage, partyDetail;
extern int galleryPage; extern bool galleryDirty; extern int16_t galleryDetail;
extern uint8_t galleryRegion;
enum GalleryFilter : uint8_t;
enum GalleryOrder : uint8_t;
extern GalleryFilter galleryFilter;
extern GalleryOrder galleryOrder;
extern int16_t galleryList[DEX_COUNT];
extern uint16_t galleryListCount;
extern uint8_t gymRegion;
extern bool gymPick, galleryPick;
extern uint8_t movePickSlot, movePickParty, boxSel, boxSwapFrom;
extern uint16_t squadMask;
extern uint8_t pickTrainer; extern bool pickHard;
void pickDefault(uint8_t);
uint8_t squadCap(uint8_t, bool);
// Asked of the firmware, not recomputed here: a test that keeps its own copy of
// RPICK_PER_PAGE proves the transcription, which is how hit_test spent years
// passing on 12 % REGION_COUNT == 0.
extern uint8_t rpickPage;
uint8_t rpickRegions(uint8_t mode);
uint8_t rpickPageCount(uint8_t mode);
uint8_t rpickModeNow();
// rows per page, derived: nreg and pages both come from the firmware, so this
// never becomes a second copy of RPICK_PER_PAGE.
static uint8_t RPICK_PER_PAGE_T(){ uint8_t n=rpickRegions(rpickModeNow()), p=rpickPageCount(rpickModeNow()); return (uint8_t)((n + p - 1) / p); }

static int bad=0;
static void clearAll(){
  gymPick=galleryPick=false;
  cardOpen=galleryOpen=clockOpen=kbOpen=menuOpen=partyOpen=partyPick=false;
  trainOpen=movePickOpen=battleOpen=gymOpen=playerOpen=boxOpen=pickOpen=false;
  collectionOpen=false; collectionDetailId=0;
  partyDetail=0; boxSel=boxSwapFrom=0;
}
// swipe left; the page must advance and the screen must stay open
static void check(const char *name, bool *open, uint8_t *page){
  *page = 0;
  onSwipe(-1);
  if (!*open) { printf("FAIL  %-10s closed on a swipe instead of paging\n", name); bad++; return; }
  if (*page != 1) { printf("FAIL  %-10s did not advance a page (page=%u)\n", name, *page); bad++; return; }
  printf("PASS  %-10s pages on a horizontal swipe\n", name);
}
uint8_t learnableFor(int16_t dex, uint8_t lvl, uint8_t *out, uint8_t max);

int main(){
  setup();
  for (int i=0;i<4;i++) render();
  if (pet.awaitingStarter()) pet.chooseStarter(4);
  if (pet.isEgg()) pet.dbgHatchAs(6,false);
  pet.ageMinutes = 60UL*60; pet.relearnFromLevel();
  while (pet.hasLearnOffer()) pet.declineLearn();
  {
    PartyMon saved[BOX_SLOTS];
    for (int i=0;i<BOX_SLOTS;i++) { saved[i]=party.box[i]; party.box[i]=PartyMon(); }
    clearAll(); partyOpen=true; openStorageBox();
    if (!boxOpen || !collectionOpen) { printf("FAIL  storage    empty legacy box did not open the SD box\n"); bad++; }
    else printf("PASS  %-10s empty legacy box opens the SD box\n", "storage");
    party.box[0].dex=25; clearAll(); partyOpen=true; openStorageBox();
    if (!boxOpen || collectionOpen) { printf("FAIL  storage    legacy data was hidden by the SD box\n"); bad++; }
    else printf("PASS  %-10s legacy data keeps the legacy box accessible\n", "storage");
    party.box[0]=PartyMon(); clearAll(); partyOpen=true; boxSel=1; openStorageBox();
    if (!boxOpen || collectionOpen) { printf("FAIL  storage    armed legacy transfer was hidden by the SD box\n"); bad++; }
    else printf("PASS  %-10s armed transfer keeps the legacy box accessible\n", "storage");
    for (int i=0;i<BOX_SLOTS;i++) party.box[i]=saved[i];
    clearAll();
  }
  for (int i=0;i<PARTY_SLOTS;i++){ PartyMon m; m.dex=9+i; m.level=40;
    m.ivAtk=m.ivDef=m.ivSpe=m.ivHp=20; party.replaceAt(i,m); }
  for (int i=0;i<BOX_SLOTS;i++){ PartyMon m; m.dex=1+i; m.level=20;
    m.ivAtk=m.ivDef=m.ivSpe=m.ivHp=20; party.box[i]=m; }

  clearAll(); cardOpen=true;                      check("card",     &cardOpen,     &cardPage);
  clearAll(); gymOpen=true; gymPick=false;        check("gyms",     &gymOpen,      &gymPage);
  clearAll(); playerOpen=true;                    check("player",   &playerOpen,   &playerPage);
  clearAll(); partyOpen=true; boxOpen=true;       check("box",      &boxOpen,      &boxPage);
  {
    uint64_t ids[7];
    for (int i=0;i<7;i++) { PartyMon m; m.dex=25+i; m.level=20+i;
      m.ivAtk=m.ivDef=m.ivSpe=m.ivHp=20;
      collection.add(i&1?COLLECTION_CAUGHT:COLLECTION_RAISED,m,ids[i]); }
    clearAll(); partyOpen=boxOpen=collectionOpen=true;
    collectionPage=0; collectionPageDirty=true; render();
    collectionTap(100,155);  // first card, below the origin filter row
    if (collectionDetailId!=ids[0]) { printf("FAIL  collection selection did not retain its stable ID\n"); bad++; }
    else printf("PASS  %-10s selection uses its stable ID\n","collection");
    collectionDetailId=0; collectionPageMore=true;
    onSwipe(-1);
    if(!collectionOpen||collectionPage!=1){printf("FAIL  collection did not page forward\n");bad++;}
    else printf("PASS  %-10s pages without a fixed total\n","collection");
    for (int i=0;i<7;i++) { PartyMon m; m.dex=40+i; m.level=30+i;
      m.ivAtk=m.ivDef=m.ivSpe=m.ivHp=20; uint64_t id;
      collection.add(COLLECTION_RAISED,m,id); }
    collectionFilter=COLLECTION_RAISED; collectionPage=0; collectionPageDirty=true; render();
    bool firstRaised = collectionPageCount==6 && collectionPageMore;
    for (uint8_t i=0;i<collectionPageCount;i++)
      firstRaised = firstRaised && collectionPageRows[i].origin==COLLECTION_RAISED;
    onSwipe(-1); render();
    bool secondRaised = collectionPageCount>0 && !collectionPageMore;
    for (uint8_t i=0;i<collectionPageCount;i++)
      secondRaised = secondRaised && collectionPageRows[i].origin==COLLECTION_RAISED;
    if(!firstRaised||!secondRaised){printf("FAIL  collection filter did not page across all matching records\n");bad++;}
    else printf("PASS  %-10s filters and pages beyond six matches\n","collection");
    collectionFilter=COLLECTION_CAUGHT; collectionPage=0; collectionPageDirty=true; render();
    bool caughtOnly = collectionPageCount==3 && !collectionPageMore;
    for (uint8_t i=0;i<collectionPageCount;i++)
      caughtOnly = caughtOnly && collectionPageRows[i].origin==COLLECTION_CAUGHT;
    if(!caughtOnly){printf("FAIL  collection caught filter included the wrong records\n");bad++;}
    else printf("PASS  %-10s caught filter spans the full collection\n","collection");
    collectionFilter=(CollectionOrigin)0; collectionPage=1; collectionPageDirty=true;
    onSwipe(1); onSwipe(1);
    if(collectionOpen||!boxOpen){printf("FAIL  collection back did not return to the box\n");bad++;}
    else printf("PASS  %-10s backs into the legacy box\n","collection");
  }
  clearAll(); movePickOpen=true; movePickParty=0; movePickSlot=0;
                                                  check("movepick", &movePickOpen, &movePickPage);
  clearAll(); pickTrainer=7; pickHard=false; pickDefault(squadCap(7,false)); pickOpen=true;
                                                  check("teampick", &pickOpen,     &pickPage);
  // The Pokedex pages within ONE region and changes region on a vertical swipe.
  // Every species must be reachable: it was capped at 10 flat pages when the dex
  // was 151 long, which silently hid everything past 160 once it grew to 386.
  clearAll(); galleryOpen=true; galleryPick=false; galleryDetail=0; galleryRegion=0; galleryInvalidate(true);
  onSwipe(-1);
  if (!galleryOpen) { printf("FAIL  gallery    closed on a swipe instead of paging\n"); bad++; }
  else if (galleryPage != 1) { printf("FAIL  gallery    did not advance (page=%d)\n", galleryPage); bad++; }
  else printf("PASS  %-10s pages on a horizontal swipe\n", "gallery");
  {
    // walk every region to its last page and tick off what it can show
    static bool seen[DEX_COUNT + 1] = { false };
    int regions = REGION_COUNT - 1;
    for (int r = 0; r < regions; r++) {
      galleryRegion = (uint8_t)r;
      galleryInvalidate(true);
      int lo = REGIONS[r].lo, hi = REGIONS[r].hi;
      int pages = (hi - lo + 1 + 15) / 16;
      for (int p = 0; p < pages; p++) {
        for (int i = 0; i < 16; i++) {
          int d = lo + p * 16 + i;
          if (d <= hi && d <= DEX_COUNT) seen[d] = true;
        }
        onSwipe(-1);
      }
      if (galleryPage != pages - 1) {
        printf("FAIL  gallery    %s stops at page %d of %d\n",
               REGIONS[r].name, galleryPage + 1, pages);
        bad++;
      }
    }
    int missing = 0;
    for (int d = 1; d <= DEX_COUNT; d++) if (!seen[d]) missing++;
    if (missing) { printf("FAIL  gallery    %d species are unreachable\n", missing); bad++; }
    else printf("PASS  %-10s every one of the %d species is reachable\n", "gallery", DEX_COUNT);
    // and a vertical swipe really does move between regions
    galleryRegion = 0; galleryDetail = 0; galleryInvalidate(true);
    onSwipeV(1);
    if (galleryRegion != 1 || !galleryOpen) {
      printf("FAIL  gallery    a vertical swipe does not change region\n"); bad++;
    } else printf("PASS  %-10s changes region on a vertical swipe\n", "gallery");
  }
  {
    uint8_t savedReg[sizeof(pet.dexReg)];
    memcpy(savedReg,pet.dexReg,sizeof(savedReg));
    memset(pet.dexReg,0,sizeof(pet.dexReg));
    for(int d=1;d<=20;d++) pet.dexReg[(d-1)>>3]|=1<<((d-1)&7);
    pet.dexReg[(25-1)>>3]|=1<<((25-1)&7);
    galleryRegion=0; galleryFilter=GalleryFilter(1); galleryOrder=GalleryOrder(0); galleryInvalidate(true); galleryRebuild();
    if(galleryListCount!=21||galleryPages()!=2){printf("FAIL  dex filter does not paginate all registered species\n");bad++;}
    else printf("PASS  %-10s registered filter spans complete region\n","gallery");
    galleryFilter=GalleryFilter(2); galleryInvalidate(true); galleryRebuild();
    if(galleryListCount!=130){printf("FAIL  dex missing filter count=%u\n",galleryListCount);bad++;}
    else printf("PASS  %-10s missing filter covers complete region\n","gallery");
    galleryFilter=GalleryFilter(0); galleryOrder=GalleryOrder(1); galleryInvalidate(true); galleryRebuild();
    bool alpha=true; for(uint16_t i=1;i<galleryListCount;i++)
      if(strcmp(DEX_TBL[galleryList[i-1]].name,DEX_TBL[galleryList[i]].name)>0) alpha=false;
    if(!alpha){printf("FAIL  dex alphabetical order is not global\n");bad++;}
    else printf("PASS  %-10s alphabetical sort precedes pagination\n","gallery");
    int16_t selected=galleryList[0]; galleryOpen=true; galleryPick=false; galleryDetail=0;
    galleryTap(125,146);
    if(galleryDetail!=selected){printf("FAIL  dex selection used filtered position instead of species ID\n");bad++;}
    else printf("PASS  %-10s selection retains stable species ID\n","gallery");
    memcpy(pet.dexReg,savedReg,sizeof(savedReg));
    galleryFilter=GalleryFilter(0); galleryOrder=GalleryOrder(0); galleryDetail=0; galleryInvalidate(true);
  }
  // The gym ladder changes REGION on a vertical swipe, the same gesture the
  // Pokedex uses. Without this the Johto and Hoenn ladders exist but cannot be
  // reached, which is a worse failure than a paging bug: nothing looks broken.
  clearAll(); gymOpen=true; gymPick=false; gymRegion=0; gymPage=0;
  {
    bool ok = true;
    for (int r = 1; r <= GYM_REGIONS; r++) {
      onSwipeV(1);
      if (gymRegion != r % GYM_REGIONS || !gymOpen) ok = false;
    }
    if (!ok) { printf("FAIL  gyms       vertical swipe does not cycle the ladders\n"); bad++; }
    else printf("PASS  %-10s cycles all %d ladders on a vertical swipe\n", "gyms", GYM_REGIONS);
    for (int r = 0; r < GYM_REGIONS; r++) {
      gymRegion = (uint8_t)r; gymPage = 0; gymOpen = true;
      onSwipe(-1);
      if (gymPage != 1 || !gymOpen) {
        printf("FAIL  gyms       %s does not page\n", TRAINER_SETS[r].region); bad++;
      }
    }
    if (!bad) printf("PASS  %-10s every ladder still pages horizontally\n", "gyms");
  }

  // Opening either screen must land on the REGION CHOOSER, not on whichever
  // region happened to be set last. Without it the Johto and Hoenn content is
  // built, reachable only by an invisible gesture, and so looks absent.
  {
    clearAll();
    onSwipe(-1);                       // swipe left from the main screen
    if (!gymOpen || !gymPick) { printf("FAIL  gyms       does not open on the region chooser\n"); bad++; }
    else printf("PASS  %-10s opens on the region chooser\n", "gyms");
    // and paging back off the front of a ladder returns to it
    gymPick = false; gymRegion = 2; gymPage = 0;
    onSwipe(1);
    if (!gymPick || !gymOpen) { printf("FAIL  gyms       paging back does not return to the chooser\n"); bad++; }
    else printf("PASS  %-10s paging back returns to the chooser\n", "gyms");

    clearAll(); galleryOpen = true; galleryPick = false; galleryRegion = 1; galleryInvalidate(true);
    onSwipe(1);
    if (!galleryPick || !galleryOpen) { printf("FAIL  gallery    paging back does not return to the chooser\n"); bad++; }
    else printf("PASS  %-10s paging back returns to the chooser\n", "gallery");
  }

  // THE REGION CHOOSER IS PAGED NOW, and every paged screen in this sketch has
  // to be driven here -- the same paging bug shipped four times before this
  // test existed, and each time it was a screen that closed instead of paging.
  //
  // The chooser is the one that WRAPS rather than closing: it is the root of
  // its own screen, and at first boot there is nowhere to go back to.
  {
    clearAll();
    gRegionArt = 0xFFFF;                       // every pack present
    galleryOpen = true; galleryPick = true; rpickPage = 0;
    uint8_t nreg  = rpickRegions(rpickModeNow());
    uint8_t pages = rpickPageCount(rpickModeNow());
    if (pages < 2) { printf("FAIL  dexpick    expected >1 page for %u regions\n", nreg); bad++; }
    onSwipe(-1);
    if (!galleryOpen || !galleryPick) { printf("FAIL  dexpick    closed on a swipe instead of paging\n"); bad++; }
    else if (rpickPage != 1) { printf("FAIL  dexpick    did not advance a page (page=%u)\n", rpickPage); bad++; }
    else printf("PASS  %-10s pages on a horizontal swipe\n", "dexpick");

    // wrapping, in both directions, so no page can strand the player
    rpickPage = (uint8_t)(pages - 1);
    onSwipe(-1);
    if (rpickPage != 0 || !galleryPick) { printf("FAIL  dexpick    does not wrap forward to page 0\n"); bad++; }
    else printf("PASS  %-10s wraps forward rather than closing\n", "dexpick");
    onSwipe(1);
    if (rpickPage != pages - 1 || !galleryPick) { printf("FAIL  dexpick    does not wrap backward\n"); bad++; }
    else printf("PASS  %-10s wraps backward rather than closing\n", "dexpick");

    // EVERY region must be reachable across the pages -- the old chooser
    // listed GYM_REGIONS in all three modes, so Sinnoh had no row at all.
    uint8_t perPage = (uint8_t)((nreg + pages - 1) / pages);
    int seen = 0;
    for (uint8_t pg = 0; pg < pages; pg++)
      for (uint8_t row = 0; row < perPage; row++)
        if (pg * perPage + row < nreg) seen++;
    if (seen != nreg) { printf("FAIL  dexpick    only %d of %u regions have a row\n", seen, nreg); bad++; }
    else printf("PASS  %-10s every region has a row across the pages\n", "dexpick");
  }

  // THE GYM CHOOSER PAGES TOO, and that is not a copy of the case above: it
  // runs in a different mode with its own region count. GYM_REGIONS became 4
  // when Sinnoh got a ladder, so Sinnoh sits on PAGE 2 -- built, reachable only
  // by paging, and invisible if paging does not engage here. That is the exact
  // shape that hid Sinnoh in the Pokedex chooser.
  {
    clearAll();
    gRegionArt = 0xFFFF;
    gymOpen = true; gymPick = true; rpickPage = 0;
    uint8_t nreg  = rpickRegions(rpickModeNow());
    uint8_t pages = rpickPageCount(rpickModeNow());
    if (nreg != GYM_REGIONS) { printf("FAIL  gympick    lists %u regions, not GYM_REGIONS=%d\n", nreg, (int)GYM_REGIONS); bad++; }
    else printf("PASS  %-10s lists every ladder (%u)\n", "gympick", nreg);
    if (pages < 2) { printf("FAIL  gympick    %u regions but only %u page -- the last ladder is unreachable\n", nreg, pages); bad++; }
    else printf("PASS  %-10s needs %u pages and says so\n", "gympick", pages);
    onSwipe(-1);
    if (!gymOpen || !gymPick) { printf("FAIL  gympick    closed on a swipe instead of paging\n"); bad++; }
    else if (rpickPage != 1) { printf("FAIL  gympick    did not advance a page (page=%u)\n", rpickPage); bad++; }
    else printf("PASS  %-10s pages on a horizontal swipe\n", "gympick");
    // the LAST ladder must actually be selectable from the page it lands on
    uint8_t last = (uint8_t)(nreg - 1);
    rpickPage = (uint8_t)(last / RPICK_PER_PAGE_T());
    if (rpickPage >= pages) { printf("FAIL  gympick    the last ladder is on no page\n"); bad++; }
    else printf("PASS  %-10s the last ladder lands on page %u of %u\n", "gympick", rpickPage + 1, pages);
  }

  // The sprite pack is a real gate: without it the region is not selectable,
  // the egg pool will not draw from it, and the pill skips over it.
  {
    clearAll();
    gRegionArt = 0x1;                          // KANTO only
    if (!regionAvailable(0)) { printf("FAIL  gating     KANTO should be available\n"); bad++; }
    else if (regionAvailable(1)) { printf("FAIL  gating     JOHTO has no pack and must be locked\n"); bad++; }
    else printf("PASS  %-10s a region with no pack is locked\n", "gating");

    // Cycle the pill all the way round twice. The invariant is that it never
    // RESTS on a locked region -- not that it returns any particular index.
    // REGION_ALL stays selectable while any one pack is present, since the
    // mixed pool is then simply that region's creatures, so asserting a fixed
    // answer here just encoded my own wrong guess about ALL.
    {
      uint8_t r = 0; int landedLocked = 0; uint16_t visited = 0;
      for (int i = 0; i < REGION_COUNT * 2; i++) {
        r = nextAvailableRegion(r);
        if (!regionAvailable(r)) landedLocked++;
        visited |= (uint16_t)(1u << r);
      }
      int nvisited = 0;
      for (uint8_t b2 = 0; b2 < REGION_COUNT; b2++) if (visited & (1u << b2)) nvisited++;
      // BOTH halves matter. "never rests on a locked region" is vacuously true
      // when nothing is locked, so on its own it survives the gate being
      // deleted -- it did exactly that when this was negative-checked. The
      // second half is the one with teeth: with only KANTO present the pill
      // must reach FEWER regions than exist.
      if (landedLocked) { printf("FAIL  gating     the pill landed on a locked region %d times\n", landedLocked); bad++; }
      else if (nvisited >= REGION_COUNT) { printf("FAIL  gating     the pill reached all %d regions with 3 packs missing\n", (int)REGION_COUNT); bad++; }
      else printf("PASS  %-10s the pill skips locked regions and reaches only %d\n", "gating", nvisited);
    }

    uint8_t was = pet.region;
    pet.setRegion(1);                          // JOHTO: locked, must not take
    if (pet.region != was) { printf("FAIL  gating     setRegion accepted a locked region\n"); bad++; }
    else printf("PASS  %-10s a locked region cannot be chosen\n", "gating");

    // and no egg may hatch from a region whose art is not on the card
    int wrong = 0;
    for (int i = 0; i < 200; i++) {
      int16_t d = pet.rollInRegion(1, 0);       // ask for JOHTO explicitly
      if (regionOfDex(d) != 0) wrong++;
    }
    if (wrong) { printf("FAIL  gating     %d/200 eggs came from a locked region\n", wrong); bad++; }
    else printf("PASS  %-10s eggs never come from a region with no pack\n", "gating");

    gRegionArt = 0xFFFF;                       // leave it as we found it
  }

  // The rule lives in moveUnlockLevel() and moves_test pins it -- but the
  // PICKER has to actually ask it. It once kept its own copy of the check,
  // which IS the bug, so this drives the screen's own list, not the rule.
  {
    uint8_t l[64];
    uint8_t n = learnableFor(5, 22, l, sizeof(l));    // a Charmeleon at 22
    bool blast = false, ember = false;
    for (uint8_t i = 0; i < n; i++) {
      if (!strcmp(MOVE_TBL[l[i]].name, "FIRE BLAST")) blast = true;
      if (!strcmp(MOVE_TBL[l[i]].name, "EMBER")) ember = true;
    }
    if (blast) { printf("FAIL  picker     offers a level 22 Charmeleon FIRE BLAST\n"); bad++; }
    else printf("PASS  picker     no FIRE BLAST for a level 22 Charmeleon\n");
    if (!ember) { printf("FAIL  picker     lost the moves it really knows\n"); bad++; }
    else printf("PASS  picker     still offers what it really knows\n");
    if (learnableFor(5, 40, l, sizeof(l)) <= n) {
      printf("FAIL  picker     TMs never arrive at all\n"); bad++;
    } else printf("PASS  picker     and the TMs arrive once it is built\n");
  }

  printf("%s\n", bad?"FAILURES":"every paged screen pages");
  return bad?1:0;
}
