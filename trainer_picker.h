#pragma once
// Loaded only when visiting the profile. The save checkpoint's eight-slot
// index remains intact for legacy packs, downgrade and missing-card fallback.
namespace TrainerPicker {
bool open=false, loaded=false, haveChoice=false, failed=false;
uint16_t start=0, visible=0, chosen=0;
static TrainerRecord current, rows[8];

static uint16_t preference(uint16_t fallback) {
#if TAMAPOKE_AUTHORITY_GAMEPLAY
  nvs_handle_t h;
  if (nvs_open(DEVICE_NAMESPACE,NVS_READONLY,&h)==ESP_OK) {
    uint16_t value=0;
    size_t bytes=sizeof(value);
    bool ok=nvs_get_blob(h,"trainer_id",&value,&bytes)==ESP_OK && bytes==sizeof(value);
    nvs_close(h);
    if (ok && value<TrainerLibrary::limit) return value;
  }
#endif
  return fallback;
}

static bool remember(uint16_t id) {
#if TAMAPOKE_AUTHORITY_GAMEPLAY
  nvs_handle_t h;
  if (nvs_open(DEVICE_NAMESPACE,NVS_READWRITE,&h)!=ESP_OK) return false;
  bool ok=nvs_set_blob(h,"trainer_id",&id,sizeof(id))==ESP_OK && nvs_commit(h)==ESP_OK;
  nvs_close(h);
  return ok && preference(0xffff)==id;
#else
  return true;
#endif
}

static void load(uint8_t legacy) {
  if (loaded || !trainerLibrary.count) return;
  chosen=preference(legacy);
  const int i=trainerLibrary.find(chosen);
  haveChoice=i>=0 && readTrainerRows(i,&current,1);
  loaded=true;
}

static void page(int index) {
  int pages=(trainerLibrary.count+7)/8;
  if (!pages) { open=false; return; }
  index=(index%pages+pages)%pages;
  start=index*8;
  visible=trainerLibrary.count-start;
  if (visible>8) visible=8;
  failed=!readTrainerRows(start,rows,visible);
  if (failed) visible=0;
}

static void begin(uint8_t legacy) {
  load(legacy);
  open=true;
  int i=trainerLibrary.find(chosen);
  page(i<0 ? 0 : i/8);
}

static void tap(int x,int y) {
  if (y>=365) { open=false; return; }
  if (y>=302 && y<357 && x>=81 && x<385) {
    const int delta[]={-10,-1,1,10};
    page(start/8+delta[(x-81)/76]); return;
  }
  for (unsigned i=0;i<visible;++i) {
    int left=61+86*(i%4),top=98+98*(i/4);
    if (x<left || x>=left+82 || y<top || y>=top+92) continue;
    uint16_t id=trainerLibrary.ids[start+i];
    if (!remember(id)) { failed=true; return; }
    current=rows[i]; chosen=id; haveChoice=true; open=false; return;
  }
}

static void paint(const TrainerRecord &row,int x,int y,int scale) {
  for (unsigned i=0;i<256;++i) {
    uint8_t c=row.pixel(i);
    if (c!=3) gfx->fillRect(x+(i%16)*scale,y+(i/16)*scale,scale,scale,row.color(c));
  }
}

static void text(const char *s,int x,int y,int size) {
  gfx->setTextColor(0x1950); gfx->setTextSize(size);
  gfx->setCursor(x-(int)strlen(s)*size*3,y); gfx->print(s);
}

static void render() {
  text("PORTRAITS",233,37,3);
  char summary[40];
  snprintf(summary,sizeof(summary),"PAGE %u / %u",1+start/8,(trainerLibrary.count+7)/8);
  text(summary,233,70,2);
  for (unsigned i=0;i<visible;++i) {
    int left=61+86*(i%4),top=98+98*(i/4);
    gfx->fillRoundRect(left,top,82,92,6,haveChoice && trainerLibrary.ids[start+i]==chosen ? 0xFDCA : 0x3576);
    gfx->fillRoundRect(left+4,top+4,74,84,4,0xFFFE);
    paint(rows[i],left+17,top+10,3);
    text(rows[i].label(),left+41,top+68,1);
  }
  const char *labels[]={"-10","<",">","+10"};
  for (int i=0;i<4;++i) {
    gfx->fillRoundRect(81+i*76,302,72,55,7,0xB7DF);
    text(labels[i],117+i*76,322,2);
  }
  text(failed?"READ/SAVE ERROR":"BACK",233,382,2);
}
}
