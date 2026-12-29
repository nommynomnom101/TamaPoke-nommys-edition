// Exercise the actual firmware commands on a disposable directory and serial stream.
#include <cassert>
#include <chrono>
#include <vector>
#include <fstream>
#include <filesystem>
#include <iterator>
#include <cstring>
#include "Arduino.h"
#include "SD_MMC.h"

static bool sdReady = true, artSession, sdBackupActive, sdArtDirty, sdDirty;
static uint32_t sdBackupLastMs;
constexpr int DEX_COUNT = 809;
uint32_t millis() { return 100; }

struct ArtSerial {
  std::string log, input;
  void setTimeout(unsigned long) {}
  void println(const char *s) { log += std::string(s) + "\n"; }
  template<class... A> void printf(const char *fmt, A... args) {
    char msg[128]; std::snprintf(msg,sizeof(msg),fmt,args...); log += msg;
  }
  size_t readBytes(uint8_t *target, size_t count) {
    size_t n=std::min(count,input.size());
    memcpy(target,input.data(),n); input.erase(0,n); return n;
  }
  size_t write(const uint8_t *src,size_t n) {
    log.append(reinterpret_cast<const char *>(src),n); return n;
  }
} artSerial;

#define Serial artSerial
#include "sprite_upload.h"
#undef Serial

static void command(const char *line,const char *expected) {
  artSerial.log.clear();
  assert(artCommand(line));
  if (artSerial.log != expected) {
    std::fprintf(stderr,"%s returned %s instead of %s\n",line,artSerial.log.c_str(),expected);
    std::abort();
  }
}
static std::string file(const char *path) {
  std::ifstream in(SimSd::root + path,std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in),{});
}
int main() {
  using namespace std::filesystem;
  auto nonce=std::chrono::steady_clock::now().time_since_epoch().count();
  path root=temp_directory_path()/("tamapoke-art-test-"+std::to_string(nonce));
  assert(create_directory(root));
  SimSd::root=root.string();
  create_directory(root/"collection");
  std::ofstream(root/"collection"/"sentinel")<<"kept";
  command("ARTHELLO","TAMAPOKE ART2 READY\n");
  command("ARTINFO p001.bin","ERR NO_SESSION\n");
  sdBackupActive=true;
  command("ARTBEGIN","ERR BACKUP_LOCKED\n");
  sdBackupActive=false;
  command("ARTBEGIN","ARTBEGIN OK\n");
  command("ARTINFO ../collection/sentinel","ERR PATH\n");
  command("ARTPUT mons/../collection/sentinel 9 CBF43926 NEW","ERR ARGUMENT\n");
  command("ARTPUT collection/p001.bin 9 CBF43926 NEW","ERR PATH\n");
  command("ARTPUT mons/p810.bin 9 CBF43926 NEW","ERR ARGUMENT\n");
  command("SDFINISH","ERR ART_SESSION\n");
  assert(!exists(root/"mons"));
  const char *first="ARTPUT mons/p809.bin 9 CBF43926 NEW";
  artSerial.input="123456789";
  command(first,"OK\n#\nDONE\n");
  command("ARTINFO p809.bin","ARTFILE 9 CBF43926\n");
  assert(file("/mons/p809.bin")=="123456789");
  command(first,"ERR CHANGED\n");
  const char *replace="ARTPUT mons/p809.bin 9 CBF43926 CBF43926";
  artSerial.input="123";
  command(replace,"OK\nERR INCOMPLETE_OR_CRC\n");
  artSerial.input="123456780";
  command(replace,"OK\n#\nERR INCOMPLETE_OR_CRC\n");
  SimSd::usedBytes=65536;
  command(replace,"ERR NO_SPACE\n"); SimSd::usedBytes=0;
  SimSd::failOpen="/mons/p809.bin.tp-new";
  command(replace,"ERR WRITE_OPEN\n"); SimSd::failOpen=nullptr;
  SimSd::failRename="/mons/p809.bin.tp-new";
  artSerial.input="123456789";
  command(replace,"OK\n#\nERR COMMIT\n"); SimSd::failRename=nullptr;
  assert(file("/mons/p809.bin")=="123456789");
  rename(root/"mons"/"p809.bin",root/"mons"/"p809.bin.tp-old");
  command("ARTINFO p809.bin","ARTFILE 9 CBF43926\n");
  artSerial.input="123456789";
  command(replace,"OK\n#\nDONE\n");
  assert(file("/mons/p809.bin")=="123456789");
  command("ARTPUT mons/portraits.bin 9 CBF43926 NEW","ERR SIZE\n");
  command("ARTPUT mons/../portraits.bin 668 CBF43926 NEW","ERR ARGUMENT\n");
  command("ARTINFO portraits.bin.tp-new","ERR PATH\n");
  sdReady=false; command("ARTINFO portraits.bin","ERR NO_SD\n"); sdReady=true;
  auto crc=[](const std::string &s) {
    char c[9]; snprintf(c,sizeof(c),"%08X",~crc32Step(~0u,(const uint8_t*)s.data(),s.size()));
    return std::string(c);
  };
  auto send=[&](const std::string &data,std::string previous,const char *result,int cut=0) {
    artSerial.input=data.substr(0,data.size()-cut);
    command(("ARTPUT mons/portraits.bin "+std::to_string(data.size())+" "+crc(data)+" "+previous).c_str(),result);
  };
  std::string legacy(668,0);
  memcpy(legacy.data(),"TPA1\x08\x10\x10\x03\x9f\x46\x1b\x5f",12);
  for(int i=12;i<668;i+=82) legacy[i]='A';
  send(legacy,"NEW","OK\n#\nDONE\n");
  auto old=crc(legacy);
  std::string ext(184,0);
  memcpy(ext.data(),"TPA2",4); ext[4]=2; ext[6]=84; ext[8]=16;
  ext[18]='X'; ext[102]='Y'; ext[100]=1;
  auto seal=[&]() {
    uint32_t c=~crc32Step(~0u,(const uint8_t*)ext.data()+16,ext.size()-16);
    memcpy(ext.data()+12,&c,4);
  };
  const char *bad="OK\n#\nERR INCOMPLETE_OR_CRC\n";
  seal(); auto good=ext;
  for(int pos:{0,4,6,8,12,18,100,101}) {
    ext=good; ext[pos]^=(pos==101?4:pos==18?'X':1);
    if(pos>=16) seal();
    send(ext,old,bad);
    assert(file("/mons/portraits.bin")==legacy);
  }
  send(good,"NEW","ERR CHANGED\n");
  send(good,old,"OK\nERR INCOMPLETE_OR_CRC\n",1);
  SimSd::usedBytes=65536; send(good,old,"ERR NO_SPACE\n"); SimSd::usedBytes=0;
  SimSd::shortWrite="/mons/portraits.bin.tp-new";
  send(good,old,"OK\nERR INCOMPLETE_OR_CRC\n"); SimSd::shortWrite=nullptr;
  SimSd::failRename="/mons/portraits.bin.tp-new";
  send(good,old,"OK\n#\nERR COMMIT\n"); SimSd::failRename=nullptr;
  assert(file("/mons/portraits.bin")==legacy);
  rename(root/"mons"/"portraits.bin",root/"mons"/"portraits.bin.tp-old");
  assert(openArt("/mons/portraits.bin"));
  send(good,old,"OK\n#\nDONE\n");
  assert(file("/mons/portraits.bin")==good);
  assert(!exists(root/"mons"/"portraits.bin.tp-old") && !exists(root/"mons"/"portraits.bin.tp-new"));
  assert(file("/mons/p809.bin")=="123456789");
  // Simulate loss of power between the second rename and deleting the old copy.
  { std::ofstream backup(root/"mons"/"portraits.bin.tp-old",std::ios::binary); backup<<legacy; }
  auto saved=crc(good);
  SimSd::shortRead="/mons/portraits.bin";
  send(legacy,saved,"ERR RECOVERY\n");
  assert(file("/mons/portraits.bin.tp-old")==legacy);
  SimSd::shortRead=nullptr;
  send(legacy,saved,"OK\n#\nDONE\n");
  assert(file("/mons/portraits.bin")==legacy);
  assert(!exists(root/"mons"/"portraits.bin.tp-old"));
  command("ARTPUT mons/portraits.bin 86116 CBF43926 NEW","ERR SIZE\n");
  command("ARTPUT mons/portraits.bin 16 CBF43926 NEW","ERR SIZE\n");
  command("ARTPUT mons/portraits.bin.tp-new 668 CBF43926 NEW","ERR ARGUMENT\n");
  command("ARTPUT mons//portraits.bin 668 CBF43926 NEW","ERR ARGUMENT\n");
  command("ARTPUT mons/Portraits.bin 668 CBF43926 NEW","ERR ARGUMENT\n");
  command("ARTEND","ARTEND OK\n");
  assert(!artSession && !sdBackupActive && sdDirty && sdArtDirty);
  assert(file("/collection/sentinel")=="kept");
  assert(!exists(root/"mons"/"p809.bin.tp-old") && !exists(root/"mons"/"p809.bin.tp-new"));
  remove_all(root);
  puts("PASS firmware art staging, recovery, checksum, stale replacement, storage failures and save-path isolation");
}
