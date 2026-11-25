"""Generate original geometric preview assets. No downloads or third-party art.

Generator and generated output: MIT, see LICENSE. These abstract placeholders
preserve asset interfaces and saved avatar indexes; they are not Pokemon art.
"""
from pathlib import Path
import argparse
import struct
import re

ROOT = Path(__file__).resolve().parents[1]
HEADER = '// Generated original geometric preview assets; MIT.\n#pragma once\n#include <stdint.h>\n'

def array(name, values, kind='uint8_t'):
    return f'static const {kind} {name}[{len(values)}] = {{' + ','.join(map(str, values)) + '};\n'

def generate():
    avatar = HEADER + '#define AVATAR_PX 16\n#define AVATAR_COUNT 8\nstruct AvatarArt { const uint8_t *idx; const uint16_t *pal; const char *name; };\n'
    entries=[]
    for i in range(8):
        # Colored diamond with a varying center; unrelated to character sprites.
        pixels=[(1 if abs(x-7)+abs(y-7)<3+i%3 else 0) if abs(x-7)+abs(y-7)<7 else 255 for y in range(16) for x in range(16)]
        avatar+=array(f'PREVIEW_AVATAR_{i}',pixels)+array(f'AP{i}',[0x2104,0x400+i*0x1803],'uint16_t')
        entries.append(f'{{PREVIEW_AVATAR_{i},AP{i},"GEM {i+1}"}}')
    avatar+='static const AvatarArt AVATARS[8] = {'+','.join(entries)+'};\n'
    backgrounds=HEADER+'#define BACK_BIOMES 6\nstruct BackScene { const uint16_t *pal; const uint8_t *idx; uint16_t w,h,palCount; };\n'
    backgrounds+=array('LAND',[0 if y<45 else 1 if y<75+(x//24)%2*6 else 2 for y in range(112) for x in range(240)])
    entries=[]
    for i,colors in enumerate([(0x9e7f,0x4c88,0x2385),(0xc69f,0x8c51,0x528a),(0xad55,0x632c,0x2104),(0xcfff,0xffff,0xbdf7),(0x8e7f,0xf6d4,0x349f),(0xb69f,0xa514,0x6b4d)]):
        pair=[]
        for night in range(2):
            pal=[((v>>1)&0x7bef) if night else v for v in colors]
            backgrounds+=array(f'BP{i}_{night}',pal,'uint16_t')
            pair.append(f'{{BP{i}_{night},LAND,240,112,3}}')
        entries.append('{'+','.join(pair)+'}')
    backgrounds+='static const BackScene BACKS[6][2] = {'+','.join(entries)+'};\n'
    badges=HEADER+'#define BADGE_PX 32\n#define BADGE_REGIONS 6\nstruct BadgeArt { const uint16_t *pal; const uint8_t *idx; };\n'
    badges+=array('MEDAL_PAL',[0x3186,0xfde0],'uint16_t')
    for i in range(8):
        badges+=array(f'M{i}',[1 if 8<=x<=23 and 6<=y<=25 and ((x+y)%(i+3)!=0) else 255 for y in range(32) for x in range(32)])
    row='{'+','.join(f'{{MEDAL_PAL,M{i}}}' for i in range(8))+'}'
    badges+='static const BadgeArt BADGES_ART[6][8] = {'+','.join([row]*6)+'};\n'
    music=HEADER+'struct MusicNote { uint16_t freq; uint8_t duty; uint8_t vol; int8_t envDir; uint8_t envPeriod; uint16_t ms; };\nstruct MusicTrack { const MusicNote *ch1; uint16_t n1; const MusicNote *ch2; uint16_t n2; const char *name; };\n#define MUSIC_TRACKS 4\n'
    entries=[]
    for i in range(4):
        music+=f'static const MusicNote PREVIEW_TONE_{i}[] = {{{{ {1200+i*70},2,6,-1,2,180 }},{{0,2,0,0,0,220}}}};\n'
        entries.append(f'{{PREVIEW_TONE_{i},2,PREVIEW_TONE_{i},2,"preview-tone-{i+1}"}}')
    music+='static const MusicTrack MUSIC_TBL[4] = {'+','.join(entries)+'};\n'
    species=(ROOT/'species.h').read_text(encoding='utf-8')
    names=['CHARMANDER','CHARMELEON','CHARIZARD','BULBASAUR','IVYSAUR','VENUSAUR','SQUIRTLE','WARTORTLE','BLASTOISE']
    for i,name in enumerate(names):
        rows=[''.join('G' if abs(x-15)+abs(y-15)<5+i%4 else 'g' if abs(x-15)+abs(y-15)<12 else '.' for x in range(32)) for y in range(32)]
        replacement=f'static const char* const SPR_{name}[32] = {{ // original preview geometry\n'+',\n'.join('  "'+row+'"' for row in rows)+'\n};'
        species,n=re.subn(r'static const char\* const SPR_'+name+r'\[32\] = \{.*?\};',lambda _:replacement,species,flags=re.S)
        assert n==1, name
    return {'avatars.h':avatar,'backs.h':backgrounds,'badges.h':badges,'music.h':music,'species.h':species}

def fixtures(destination):
    destination.mkdir(parents=True,exist_ok=True)
    # Synthetic TPK2 identity fixtures, not real saves or species artwork.
    for dex in range(1,808):
        pal=struct.pack('<HH',dex,0xffff)
        data=b'TPK2'+struct.pack('<BH',6,2)+pal
        for action in range(6):
            data+=bytes([action,8,8,2])+struct.pack('<HH',150,150)+bytes((x+y+action)%2 for _ in range(2) for y in range(8) for x in range(8))
        (destination/f'p{dex:03}.bin').write_bytes(data)

if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--check',action='store_true')
    parser.add_argument('--fixtures',type=Path)
    args=parser.parse_args()
    for name,data in generate().items():
        if args.check:
            assert (ROOT/name).read_text(encoding='utf-8')==data, name+' differs from generator'
        else:
            (ROOT/name).write_text(data,encoding='utf-8',newline='\n')
    if args.fixtures: fixtures(args.fixtures)
    print('Original preview assets verified' if args.check else 'Original preview assets generated')

