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
  command("ARTEND","ARTEND OK\n");
  assert(!artSession && !sdBackupActive && sdDirty && sdArtDirty);
  assert(file("/collection/sentinel")=="kept");
  assert(!exists(root/"mons"/"p809.bin.tp-old") && !exists(root/"mons"/"p809.bin.tp-new"));
  remove_all(root);
  puts("PASS firmware art staging, recovery, checksum, stale replacement, storage failures and save-path isolation");
}
