#pragma once
// Included by the sketch. Rendering never opens storage or mutates ownership.
namespace Orchard {
enum class Page : uint8_t { Closed, Field, Plot, Seeds, Crew, Basket, Fruit, Sale, Move };
static Page page = Page::Closed;
static uint8_t selected, fromPlot;
static bool fromBox;
static uint64_t moving;
static uint32_t offset;
static PokemonSnapshot choices[4];
static uint16_t count;
static bool more;
static const char *notice;
static uint32_t noticeUntil;
static constexpr uint16_t Ink=0x2147, Cream=0xff97, Pine=0x12a9, Gold=0xfe4a;
static constexpr uint16_t fruit[] = {0xf188,0x337f,0xa6e4};
static constexpr uint16_t shadow[] = {0x98c6,0x21b6,0x4c43};

struct Worker {
  uint64_t id = 0;
  int dex = 0;
  bool shiny = false;
  uint16_t *pixels = nullptr;
  void clear() { free(pixels); *this = {}; }

  // The optional PMD atlas can be large. Retain only a small idle portrait
  // when the embedded and thumbnail sources are both absent.
  void load(const PokemonSnapshot &mon) {
    id = mon.id; dex = mon.dex; shiny = mon.shiny;
    if (flashIdxForDex(dex) >= 0 || thumbs.get(dex)) return;
    PmdMon sprite;
    if (!sprite.load(dex, shiny)) return;
    const auto &a = sprite.acts[PMD_IDLE];
    pixels = (uint16_t *)ps_malloc(32 * 32 * sizeof(uint16_t));
    if (pixels) {
      const int side = max(a.w, a.h);
      for (int y=0; y<32; ++y) for (int x=0; x<32; ++x) {
        const int u=x*side/32-(side-a.w)/2, v=y*side/32-(side-a.h)/2;
        const int pixel = u<0 || v<0 || u>=a.w || v>=a.h ? 255 : a.data[v*a.w+u];
        pixels[y*32+x] = pixel == 255 ? 1 : sprite.pal[pixel];
      }
    }
    sprite.unload();
  }
};
static Worker crew[FARM_PLOTS];
static void message(const char *s) { notice=s; noticeUntil=timerDeadline(millis(),2600); }
static void close() {
  for (auto &w : crew) w.clear();
  page=Page::Closed; notice=nullptr;
}
static void refresh(int i) {
  const auto id=gameplayPersistence.farmView().plots[i].worker;
  crew[i].clear();
  if (!id) return;
  PokemonSnapshot m;
  const auto result=gameplayPersistence.farmWorker(id,m);
  if (result==FarmResult::Ok) crew[i].load(m);
  else message(result==FarmResult::Storage ? "Check SD card" : "Helper away");
}
static void open() {
  close();
  fromBox=boxOpen && collectionOpen;
  partyOpen=boxOpen=collectionOpen=false;
  page=Page::Field;
  for (int i=0;i<FARM_PLOTS;++i) refresh(i);
}
static void back() {
  notice=nullptr;
  switch (page) {
    case Page::Field:
      close(); partyOpen=true;
      if (fromBox) { boxOpen=collectionOpen=true; collectionPageDirty=true; }
      break;
    case Page::Seeds: case Page::Crew: page=Page::Plot; break;
    case Page::Fruit: page=Page::Basket; break;
    case Page::Sale: page=Page::Fruit; break;
    case Page::Move: page=Page::Crew; break;
    default: page=Page::Field;
  }
}
static void list(uint32_t start) {
  offset=start; page=Page::Crew;
  auto result=OwnershipTransactions::listCollection(offset,4,choices,count,more);
  if (!result.committed()) { count=0; more=false; message("Check SD card"); }
}
static bool apply(FarmAction action,uint64_t value=0) {
  const auto r=gameplayPersistence.farmAction(action,selected,value);
  if (r==FarmResult::Ok) {
    if (action==FarmAction::Assign || action==FarmAction::Harvest) refresh(selected);
    return true;
  }
  message(r==FarmResult::Full ? (action==FarmAction::Feed ? "Already full" :
          action==FarmAction::Sell ? "Wallet full" : "Basket full") :
          r==FarmResult::Missing ? "Helper away" : r==FarmResult::Busy ? "Already working" :
          r==FarmResult::Asleep ? "Cannot feed now" : r==FarmResult::Storage ? "Check storage" : "Unavailable");
  sfxPlay(SFX_DENY);
  return false;
}
static int px(int i) { return CX + (i%3-1)*120; }
static int py(int i) { return 161 + (i/3)*113; }
static void tap(int x,int y) {
  notice=nullptr;
  const auto &farm=gameplayPersistence.farmView();
  if (y>=391 && y<=446 && abs(x-CX)<82) {
    if (page==Page::Field) close();
    else back();
    return;
  }
  if (page==Page::Field) {
    if (y>=337 && y<389 && abs(x-CX)<108) { page=Page::Basket; return; }
    for (int i=0;i<FARM_PLOTS;++i) if (abs(x-px(i))<=56 && abs(y-py(i))<=52) {
      selected=i; page=Page::Plot; return;
    }
    return;
  }
  if (page==Page::Crew) {
    if (y>=329 && y<383 && abs(x-CX)<133) {
      if (x<CX && offset) list(offset-4);
      else if (x>CX && more) list(offset+4);
      return;
    }
    for (int i=0;i<count;++i) {
      if (abs(y-(126+54*i))>=25 || abs(x-CX)>=148) continue;
      const auto id=choices[i].id;
      for (int j=0;j<FARM_PLOTS;++j) if (farm.plots[j].worker==id) {
        if (j==selected) { message("Already here"); return; }
        fromPlot=j; moving=id; page=Page::Move; return;
      }
      if (apply(FarmAction::Assign,id)) { page=Page::Field; message("Helper assigned"); }
      return;
    }
    return;
  }
  if (abs(x-CX)>149) return;
  if (page==Page::Move) {
    if (abs(y-235)<=29 && apply(FarmAction::Move,moving)) {
      refresh(fromPlot); refresh(selected); page=Page::Field; message("Helper moved");
    }
    return;
  }
  for (int i=0;i<3;++i) if (abs(y-(165+i*70))<=29) {
    if (page==Page::Plot) {
      const auto &p=farm.plots[selected];
      if (i==0 && !p.crop) page=Page::Seeds;
      else if (i==0 && p.ready() && apply(FarmAction::Harvest)) {
        page=Page::Field; message("Added to basket");
      } else if (i==1) list(0);
      else if (i==2 && p.worker && apply(FarmAction::Assign)) page=Page::Field;
    } else if (page==Page::Seeds && apply(FarmAction::Plant,i+1)) {
      page=Page::Field; message("Planted!");
    } else if (page==Page::Basket) {
      if (farm.stock[i]) { selected=i; page=Page::Fruit; }
      else message("Harvest a bush first");
    } else if (page==Page::Fruit) {
      if (i==2) page=Page::Sale;
      else if (apply(i ? FarmAction::Sell : FarmAction::Feed,1)) {
        page=Page::Basket; message(i ? "Sold!" : "Berry fed!");
      }
    } else if (page==Page::Sale && i==1 && apply(FarmAction::Sell,farm.stock[selected])) {
      page=Page::Basket; message("Sold!");
    }
    return;
  }
}

static void textAt(const char *s,int x,int y,int size,uint16_t color=Ink) {
  gfx->setTextSize(size); gfx->setTextColor(color);
  gfx->setCursor(x-int(strlen(s))*3*size,y-size*4); gfx->print(s);
}
static void board(int x,int y,int w,int h,uint16_t color) {
  gfx->fillRoundRect(x-w/2,y-h/2,w,h+3,10,Ink);
  gfx->fillRoundRect(x-w/2+3,y-h/2+3,w-6,h-6,7,color);
}
static void star(int x,int y,uint16_t col) {
  gfx->fillRect(x-2,y-6,4,12,col); gfx->fillRect(x-6,y-2,12,4,col);
}
// Hand-drawn stepped foliage, shadows and berry silhouettes on a 2px grid.
static void blob(int x,int y,int r,uint16_t c) {
  for (int j=-r;j<r;j+=2) {
    int inset=abs(j+1)*3/2-r/2;
    if (inset<0) inset=0;
    inset=(inset/2)*2;
    gfx->fillRect(x-r+inset,y+j,2*(r-inset),2,c);
  }
}
static void berry(int x,int y,int k,int r) {
  blob(x,y,r+2,Ink);
  blob(x,y,r,shadow[k]);
  blob(x,y-2,r-2,fruit[k]);
  gfx->fillRect(x-r/2,y-r/2,4,4,UI_WHITE);
  gfx->fillRect(x-2,y-r-3,4,5,Pine);
  if (k==0) gfx->fillRect(x+2,y-r-4,5,3,0x7ee6);
  if (k==2) gfx->fillRect(x-5,y-r-5,4,5,0x5d25);
}
static void leaf(int x,int y,int dir,int n) {
  for (int j=0;j<n;++j) {
    const int d=(j<n/2 ? j : n-1-j)+1;
    gfx->fillRect(x+(dir>0 ? j : -1-j)*2,y-j*2-d,2,d*2+4,Pine);
    if (j) gfx->fillRect(x+(dir>0 ? j : -1-j)*2,y-j*2-d,2,d+1,0x9f0a);
  }
}
static void plant(int x,int y,const FarmPlot &p,bool phase) {
  const int stage=p.stage();
  if (!stage) {
    gfx->fillRect(x-3,y-24,6,23,0xfdaa); gfx->fillRect(x-11,y-16,22,6,0xfdaa);
    return;
  }
  if (stage==1) {
    blob(x,y-4,10,0x7144); blob(x,y-6,8,0xe409);
    gfx->fillRect(x-3,y-11,6,4,0xff13); return;
  }
  gfx->fillRect(x-3,y-21,6,22,Pine);
  leaf(x,y-8,-1,7); leaf(x,y-12,1,8);
  if (stage==2) return;
  blob(x,y-28,18,Pine);
  blob(x,y-30,16,0x4688);
  leaf(x,y-29,1,9); leaf(x,y-25,-1,10);
  if (stage==3) return;
  for (int i=0;i<3;++i) {
    const int u=x+(i-1)*15, v=y-(i==1 ? 38 : 21);
    if (stage==4) { star(u,v,0xffdc); gfx->fillRect(u-2,v-2,4,4,Gold); }
    else berry(u,v,p.crop-1,8);
  }
  if (stage==5) star(x+(phase ? 23 : -23),y-46,0xffb5);
}
static void portrait(int i,int x,int y,bool phase) {
  const Worker &w=crew[i];
  if (!w.dex) return;
  const int fi=flashIdxForDex(w.dex);
  if (fi>=0) drawMap(SPECIES[fi].sprite,SPRITE_H,x-16,y-16,1,false);
  else if (auto th=thumbs.get(w.dex)) drawThumb(th,x-36,y-36,1,false);
  else if (w.pixels) {
    for (int j=0;j<1024;++j) if (w.pixels[j]!=1) gfx->fillRect(x-16+j%32,y-16+j/32,1,1,w.pixels[j]);
  } else {
    char n[8]; snprintf(n,sizeof(n),"%03d",w.dex);
    board(x,y,44,28,Cream); textAt(n,x,y,2);
  }
  if (w.shiny) star(x+14,y-15,Gold);
  // Watering can and two alternating drops.
  gfx->fillRect(x-18,y+6,12,9,0x349b); gfx->fillRect(x-24,y+5,8,4,0x86ff);
  gfx->fillRect(x-26,y+(phase?10:15),3,5,0x86ff);
}
static void scenery() {
  gfx->fillScreen(0x9ea8);
  gfx->fillRect(0,0,466,88,0x867e);
  gfx->fillCircle(116,62,22,0xff4b);
  for (int i=0;i<6;++i) gfx->fillCircle(34+i*81,110,44+i%3*6,0x5d89);
  gfx->fillRect(0,86,466,12,0x4467);
  for (int i=0;i<2;++i) gfx->fillRect(0,84+i*12,466,6,0xdce9);
  for (int x=9;x<466;x+=28) {
    gfx->fillRect(x,79,10,26,0x9b66); gfx->fillRect(x,77,8,24,0xff13);
    gfx->fillRect(x+2,85,3,3,0x9b66);
  }
  for (int i=0;i<94;++i) {
    int x=(i*127)%460,y=106+(i*59)%355;
    gfx->fillRect(x,y,6,3,0x75c7); gfx->fillRect(x+4,y-3,3,4,0x75c7);
    if (i%5==0 && (y<335 || y>382)) { star(x,y,Cream); gfx->fillRect(x-2,y-2,4,4,0xfce4); }
  }
}
static void field(const FarmState &f) {
  board(CX,48,210,46,Cream); textAt("BERRY FARM",CX,49,3);
  const auto tick=millis()/420;
  for (int i=0;i<FARM_PLOTS;++i) {
    const auto &p=f.plots[i];
    const int x=px(i), y=py(i);
    const bool phase=(tick+i)&1;
    gfx->fillRoundRect(x-55,y-48,110,100,12,0x5265);
    gfx->fillRoundRect(x-55,y-50,110,97,12,0x8646);
    gfx->fillRoundRect(x-51,y-46,102,89,9,0x71e5);
    gfx->fillRoundRect(x-48,y-41,96,80,7,0xb327);
    for (int j=-30;j<=14;j+=15) {
      gfx->fillRect(x-44,y+j,88,5,0x9226);
      gfx->fillRect(x-40,y+j+5,80,3,0xcbc9);
    }
    const int plantX=x-(p.worker ? 19 : 0);
    plant(plantX,y+12,p,phase);
    portrait(i,x+24,y-8-(phase ? 2 : 0),phase);
    if (p.worker && !crew[i].dex) {
      board(x+24,y-32,40,18,Ink); textAt("AWAY",x+24,y-31,1,Cream);
    }
    char label[10]="PLANT";
    if (p.crop) {
      if (p.ready()) strcpy(label,"PICK");
      else snprintf(label,sizeof(label),"%um",unsigned((p.remaining+59)/60));
    }
    board(x,y+28,92,27,p.ready() ? Gold : Cream);
    if (p.crop) berry(x-32,y+29,p.crop-1,6);
    textAt(label,x+(p.crop?9:0),y+29,2);
  }
  char label[20]; snprintf(label,sizeof(label),"BASKET  %u",unsigned(f.stock[0]+f.stock[1]+f.stock[2]));
  board(CX,362,210,47,Gold); textAt(label,CX,363,2);
}
static void draw() {
  const auto &f=gameplayPersistence.farmView();
  scenery();
  char line[40];
  if (page==Page::Field) field(f);
  else {
    const char *title=page==Page::Move ? "MOVE?" : page==Page::Plot ? "PLOT" : page==Page::Seeds ? "FREE SEEDS" :
                      page==Page::Crew ? "COLLECTION" : page==Page::Sale ? "SELL ALL?" : page==Page::Fruit ? BERRIES[selected].name : "BASKET";
    board(CX,50,216,46,Cream); textAt(title,CX,51,3);
    if (page==Page::Move) {
      snprintf(line,sizeof(line),"PLOT %d  >  PLOT %d",fromPlot+1,selected+1);
      board(CX,145,278,51,Cream); textAt(line,CX,146,2);
      board(CX,235,298,58,Gold); textAt("MOVE HELPER",CX,236,2);
      if (f.plots[selected].worker) textAt("Replaces this helper",CX,309,2);
    } else if (page==Page::Crew) {
      if (!count) {
        textAt("No helpers here",CX,190,2);
        textAt("Move a Party member",CX,234,2);
        textAt("to the Box first",CX,260,2);
      }
      for (int i=0;i<count;++i) {
        const auto &m=choices[i];
        const int y=126+54*i;
        board(CX,y,300,47,Cream);
        const char *name=m.nick[0] ? m.nick : DEX_TBL[m.dex].name;
        snprintf(line,sizeof(line),"%.11s  #%03u",name,unsigned(m.dex));
        for (int j=0;j<FARM_PLOTS;++j) if (f.plots[j].worker==m.id)
          snprintf(line,sizeof(line),"%.11s  PLOT %d",name,j+1);
        textAt(line,CX,y-6,2);
        snprintf(line,sizeof(line),"%sID %04X",m.shiny ? "SHINY  " : "",unsigned(m.id & 65535));
        textAt(line,CX,y+11,1,Pine);
      }
      if (offset) { board(165,356,122,46,Cream); textAt("< PREV",165,357,2); }
      if (more) { board(301,356,122,46,Cream); textAt("NEXT >",301,357,2); }
    } else {
      if (page==Page::Plot) {
        const auto &p=f.plots[selected];
        snprintf(line,sizeof(line),"#%u  %s",unsigned(selected+1),p.crop?BERRIES[p.crop-1].name:"EMPTY");
      } else if (page==Page::Seeds) strcpy(line,"No watering needed");
      else if (page==Page::Basket) snprintf(line,sizeof(line),"Wallet  $%lu", (unsigned long)gameplayPersistence.playerEconomy().wallet);
      else snprintf(line,sizeof(line),"%u %s in basket",unsigned(f.stock[selected]),BERRIES[selected].name);
      board(CX,105,264,36,Cream); textAt(line,CX,106,2);
      for (int i=0;i<3;++i) {
        const int y=165+i*70;
        int indent=0;
        if (page==Page::Plot) {
          const auto &p=f.plots[selected];
          if (!i) {
            if (!p.crop) strcpy(line,"PLANT SEEDS");
            else if (p.ready()) snprintf(line,sizeof(line),"HARVEST  +%d",crew[selected].dex?3:2);
            else snprintf(line,sizeof(line),"Growing  %u:%02u",unsigned(p.remaining/60),unsigned(p.remaining%60));
          } else if (i==1) strcpy(line,p.worker ? "CHANGE HELPER" : "ADD HELPER  +1");
          else if (p.worker && !crew[selected].dex) strcpy(line,"AWAY - CLEAR");
          else if (p.worker) snprintf(line,sizeof(line),"REMOVE %.11s",DEX_TBL[crew[selected].dex].name);
          else continue;
        } else if (page==Page::Seeds || page==Page::Basket) {
          indent=14;
          if (page==Page::Seeds) snprintf(line,sizeof(line),"%-6s  %3u min",BERRIES[i].name,unsigned(BERRIES[i].seconds/60));
          else snprintf(line,sizeof(line),"%-6s  x%02u   $%u",BERRIES[i].name,unsigned(f.stock[i]),unsigned(BERRIES[i].price));
        } else {
          const unsigned price=BERRIES[selected].price;
          if (page==Page::Sale) {
            if (i!=1) continue;
            snprintf(line,sizeof(line),"CONFIRM  $%u",price*f.stock[selected]);
          } else if (!i) strcpy(line,"FEED ONE");
          else if (i==1) snprintf(line,sizeof(line),"SELL ONE  $%u",price);
          else snprintf(line,sizeof(line),"SELL ALL  $%u",price*f.stock[selected]);
        }
        board(CX,y,300,58,!i && page==Page::Plot ? Gold : Cream);
        if (indent) berry(CX-115,y+2,i,13);
        textAt(line,CX+indent,y+1,2);
      }
      if (page==Page::Plot) textAt(f.plots[selected].worker && !crew[selected].dex ?
          "Away - no bonus" : "2 berries + 1 with help",CX,359,2);
      if (page==Page::Basket) textAt("Tap to feed or sell",CX,359,2);
    }
  }
  board(CX,415,146,44,Pine); textAt(page==Page::Field ? "HOME" : "BACK",CX,416,2,Cream);
  if (notice && timerActive(noticeUntil,millis())) {
    board(CX,86,270,37,Ink); textAt(notice,CX,87,2,Cream);
  }
  gfx->flush();
}
} // namespace Orchard
