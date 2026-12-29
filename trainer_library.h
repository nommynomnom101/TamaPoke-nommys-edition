#pragma once
#include <stdint.h>
#include <string.h>

// Both formats use the same 12-byte label, three RGB565 colors and 64
// packed bytes. TPA2 adds a stable 0..1023 ID before each record.
struct TrainerRecord {
  uint8_t raw[82];
  bool valid() const {
    if (!raw[0] || raw[11]) return false;
    for (unsigned i=0; i<11 && raw[i]; ++i)
      if (raw[i]<32 || raw[i]>126) return false;
    return true;
  }
  const char *label() const { return (const char*)raw; }
  uint8_t pixel(unsigned i) const { return (raw[18+i/4] >> (2*(i%4))) & 3; }
  uint16_t color(unsigned i) const { return raw[12+2*i] | (uint16_t(raw[13+2*i])<<8); }
};

struct TrainerLibrary {
  static constexpr unsigned limit = 1024;
  uint16_t count = 0;
  uint16_t ids[limit];
  uint32_t checksum = 0;
  static uint16_t word(const uint8_t *p) { return p[0] | (uint16_t(p[1])<<8); }
  static uint32_t dword(const uint8_t *p) { return word(p) | (uint32_t(word(p+2))<<16); }
  static bool possible(uint32_t n) {
    return n==668 || (n>=100 && n<=16+84*limit && (n-16)%84==0);
  }
  // A null output validates a staged upload without touching the live index.
  template<class F> static bool scan(F &f, TrainerLibrary *out) {
    if (out) out->count=0;
    uint8_t head[16], seen[128]={}, buf[84];
    if (!f || f.isDirectory() || !possible(f.size()) || !f.seek(0) ||
        f.read(head,16)!=16 || memcmp(head,"TPA2",4)) return false;
    const unsigned n=word(head+4);
    if (!n || n>limit || word(head+6)!=84 || dword(head+8)!=16 || f.size()!=16+84*n) return false;
    uint32_t crc=~0u;
    for (unsigned i=0;i<n;++i) {
      if (f.read(buf,84)!=84) return false;
      unsigned id=word(buf);
      if (id>=limit || (seen[id/8] & (1u<<(id%8)))) return false;
      seen[id/8]|=1u<<(id%8);
      TrainerRecord row;
      memcpy(row.raw,buf+2,82);
      if (!row.valid()) return false;
      if (out) out->ids[i]=id;
      for (uint8_t b:buf) {
        crc^=b;
        for (int j=0;j<8;++j) crc=(crc>>1)^((crc&1)?0xedb88320u:0u);
      }
    }
    if (~crc!=dword(head+12)) return false;
    if (out) { out->count=n; out->checksum=~crc; }
    return true;
  }
  int find(uint16_t id) const {
    for (unsigned i=0;i<count;++i) if (ids[i]==id) return i;
    return -1;
  }
  template<class F> bool fetch(F &f,unsigned index,TrainerRecord *out,unsigned n) const {
    uint8_t h[16],buf[84];
    if (!f || !n || n>8 || index>=count || n>count-index || f.size()!=16+84u*count ||
        !f.seek(0) || f.read(h,16)!=16 || memcmp(h,"TPA2",4) || word(h+4)!=count ||
        word(h+6)!=84 || dword(h+8)!=16 || dword(h+12)!=checksum || !f.seek(16+84*index)) return false;
    for (unsigned j=0;j<n;++j) {
      if (f.read(buf,84)!=84 || word(buf)!=ids[index+j]) return false;
      memcpy(out[j].raw,buf+2,82);
      if (!out[j].valid()) return false;
    }
    return true;
  }
};
extern TrainerLibrary trainerLibrary;
bool readTrainerRows(unsigned index,TrainerRecord *out,unsigned count);
