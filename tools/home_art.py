"""Original Home illustrations. One byte per pair of day/night pixel colors."""
from pathlib import Path
from random import Random
from PIL import Image, ImageDraw
ROOT=Path(__file__).resolve().parents[1]
names="Electric Fighting Poison Ground Flying Psychic Bug Ghost Dragon Dark Steel Fairy".split()
# sky, air, distance, shadow, midground, floor, highlight, accent
themes=[
"58bdea a4ebff 7496b1 263557 4e728f 85ad76 d4e5df ffb52f",
"77ccff fff0c4 988db0 492d4a 983f39 d99769 ffe5a8 e65538",
"9688c0 bbc699 735387 352548 673477 9c69ad d1ed66 90d031",
"36bce1 fdeac0 ec9853 93432f c66332 fabf62 ffe399 478456",
"438fe4 89ddff 87afe4 344577 53789c 8dd490 ffffe1 f45b45",
"9577da ffbfaf 956ba6 402663 785098 d0a6bf ffe7a9 6af4e6",
"65ac69 bbed8e 4d9653 173c42 357641 83b844 d8ed5f ff723c",
"716fa1 edb9af 786584 312845 585371 82778c e3c9b4 80eee6",
"4f98ba ffc985 627e98 243456 266675 74b5a0 fde4a1 e14b39",
"586597 f69c6c 534375 201b3a 39395b 65507b c18074 ffb342",
"457493 9faab7 53677a 25243e 47536d 7b8898 d5d5bf ff9538",
"7ac6f1 ffdae2 be8dc7 543662 9474aa 92d5a1 fff7bb fa70aa"]
def draw(t,night):
    rng=Random(72+t)
    im=Image.new("RGB",(240,112))
    d=ImageDraw.Draw(im)
    colors=themes[t].split()
    if night:
        colors="10163c 293575 343662 0e112b 262751 44477b 92b5da".split()+['fff150','ff7946','b4ff42','ffd76b','ff5941','66ffff','ffbb50','55ffff','ff733c','ffaf45','ff8822','ff86de'][t:t+1]
        colors[5]=("365e76 753e55 683b86 9d5975 41739b 675391 34604f 504674 216274 322552 495673 566291".split())[t]
    C=['#'+x for x in colors]+['#fff9d5','#fff4a0' if night else '#ffa334']
    def b(x,y,w,h,c):d.rectangle((x,y,x+w-1,y+h-1),C[c])
    def p(c,*xy):d.polygon(xy,C[c])
    def l(c,*xy,w=1):d.line(xy,C[c],width=w)
    def o(x,y,r,s,c):d.ellipse((x-r,y-s,x+r,y+s),C[c])
    def spark(x,y,c=8):
        b(x-2,y,5,1,c);b(x,y-2,1,5,c)
    def cloud(x,y,r):
        for dx,dy,k in [(-2,0,2),(0,-1,3),(3,0,2)]:
            o(x+dx*r,y+dy*r,k*r,k*r//2,6 if not night else 2)
        b(x-4*r,y,9*r,2,8 if not night else 6)
    def leaf(x,y,h,c):
        p(c,x,y,x-h//2,y-h//2,x-h,y-h,x-2,y-h*2//3)
        l(6,x,y,x-h*2//3,y-h*2//3)
    def arch(x,y,w,h):
        for side in (-1,1):
            a=x+side*w
            b(a-5,y,11,h,3);b(a-4,y,7,h,5);b(a-4,y,2,h,6)
            for j in (0,h-6):
                b(a-7,y+j,15,6,3);b(a-6,y+j,13,3,6)
        b(x-w-8,y-6,w*2+17,9,3);b(x-w-7,y-5,w*2+15,4,6)
    def gem(x,y,r):
        p(3,x,y-r-2,x+r+2,y,x,y+r+2,x-r-2,y)
        p(7,x,y-r,x+r,y,x,y+r,x-r,y)
        l(8,x-r+2,y,x,y-r+2,x,y)
    b(0,0,240,112,0);b(0,22,240,44,1)
    for i in range(16):
        x=rng.randrange(235);y=rng.randrange(2,36)
        if night:spark(x,y,6) if i%5==0 else b(x,y,1,1,8)
        else:b(x,y,13,1,1)
    x=165 if t%2 else 70
    o(x,17,10,10,8 if night else 6)
    if night and t not in (7,9):o(x-4,13,9,9,0)
    for x in range(-20,280,35):
        y=rng.randrange(25,49)
        p(2,x-38,69,x,y,x+42,69)
        p(4,x,y,x+42,69,x+13,62)
    b(0,66,240,46,4);b(0,71,240,41,5)
    for i in range(80):
        x=rng.randrange(240);y=rng.randrange(73,112)
        b(x,y,rng.randrange(2,9),1,4 if i%4 else 6)
    if t==0: # cooling towers, transformers, hanging cables
        for x in (35,184):
            p(3,x-17,65,x-9,35,x-14,13,x+14,13,x+10,35,x+18,65)
            p(5,x-14,64,x-7,35,x-11,15,x+10,15,x+4,35,x+9,64)
            b(x-15,13,31,4,6);b(x-9,27,17,5,7)
        for x in (10,60,160,207):
            b(x,48,34,24,3);b(x+2,50,30,15,4)
            for k in range(4):b(x+4+7*k,52,4,7,9)
            b(x,46,34,3,6)
        for x in (71,167):
            l(3,x-11,76,x,8,x+11,76,w=3)
            for y in (19,32,44):
                b(x-14,y,29,3,3);l(3,x-5,y,x+6,y+14,x-5,y+25)
                d.arc((71,y-13,167,y+11),0,180,C[3])
            spark(x,8,7)
        for x in (34,205):
            b(x-9,64,19,22,3);p(7,x,65,x-7,76,x,76,x-2,84,x+7,72,x,72)
    elif t==1: # tiled dojo in autumn
        for x in (48,192):
            b(x-31,32,62,42,3);b(x-29,35,58,31,6)
            for i in range(-25,30,8):b(x+i,35,2,31,4)
            b(x-10,36,20,36,3);b(x-8,38,16,31,4)
            for y in (15,31):
                w=y+9
                p(3,x-w,y-6,x-w+8,y-3,x-9,y-14,x+9,y-14,x+w-8,y-3,x+w,y-6,x+w-4,y+2,x-w+4,y+2)
                b(x-w+6,y,w*2-12,2,7)
                for i in range(-w+9,w-8,5):b(x+i,y-3,3,1,5)
            for a in (-22,22):
                o(x+a,44,5,8,7);b(x+a-4,37,9,2,3);b(x+a-4,50,9,2,3)
            for y in range(70,80,3):b(x-y+50,y,2*(y-50),2,6)
        for x in (20,220):
            b(x,33,5,57,3);b(x-8,53,21,4,3);b(x-2,40,9,10,7)
    elif t==2:
        for x,y in [(37,77),(191,73),(86,96),(230,105)]:
            o(x,y,47,10,3);o(x,y,45,8,7);o(x,y,37,5,4)
            for i in range(6):
                a=x+rng.randrange(-34,35);h=rng.randrange(2,7)
                o(a,y-h*3,h,h,7);b(a-1,y-h*4+2,2,1,8)
        for x in (17,60,178,224):
            l(3,x,74,x+8,42,x-3,18,x,0,w=7)
            l(3,x+5,47,x+23,24,x+21,12,w=4)
            for dx in (-10,8,21):
                o(x+dx,8,18,11,4);b(x+dx,10,2,23,4)
            p(3,x-14,79,x+6,55,x+20,76,x,71)
    elif t==3:
        for x,y,w in [(40,16,36),(190,27,24),(216,10,18)]:
            p(3,x-w,64,x-w//2,y,x+w//2,y,x+w,64)
            for k in range(8):
                a=w//2+k*2;b(x-a,y+k*6,a+w//4,6,[6,4,5,4][k%4])
        for x,y in [(14,66),(164,61),(75,76)]:
            p(5,x-90,y+12,x,y-14,x+90,y+12)
            p(4,x,y-14,x+90,y+12,x+30,y+9)
            l(6,x-90,y+11,x,y-14,x+40,y-3,w=2)
        for x,y in [(36,85),(202,74),(177,96)]:
            l(7,x,y,x,y-25,w=7);l(7,x-10,y-21,x-10,y-11,x+8,y-11,x+8,y-17,w=5)
            b(x-2,y-23,2,22,6)
    elif t==4:
        for x in (20,80,175,220):cloud(x,44,6)
        for x in (18,204):
            p(3,x-22,90,x,7,x+17,22,x+27,90)
            p(4,x,8,x+14,23,x+22,86,x-3,71)
            b(x-3,12,18,5,5)
        for x in (39,182):
            b(x,17,3,54,3)
            p(7,x+2,17,x+36,23,x+28,30,x+3,27)
            l(8,x+4,20,x+30,24,w=2)
        for x,y in [(14,80),(212,84),(93,31),(150,49)]:cloud(x,y,4)
        for x in (65,84,154):l(3,x,12,x+4,15,x+9,11)
    elif t==5:
        for x,y in [(44,22),(191,29)]:
            arch(x,y,22,54)
            for r in (10,16,19):d.ellipse((x-r,42-r,x+r,42+r),outline=C[7])
            gem(x,42,7)
            for k in range(4):b(x-21+k*13,y-4,4,3,7)
        for x,y in [(77,23),(163,14),(17,84),(210,92)]:
            o(x,y+14,10,2,4);gem(x,y,6)
    elif t==6:
        for x in (12,33,72,174,211,230):
            l(3,x,80,x+10,-5,w=4)
            for y in range(15,68,14):
                leaf(x+4,y,15,5);p(6,x+5,y,x+7,y-10,x+20,y-14)
        for x,y,r in [(34,75,26),(64,84,13),(201,71,23),(173,90,11)]:
            b(x-4,y-r,9,r,6);o(x,y-r,r,r//2,3);o(x,y-r-3,r-1,r//2,7)
            for dx in (-9,0,9):o(x+dx,y-r-6,3,3,8)
        for x in range(4,239,16):leaf(x,111,18,4)
    elif t==7:
        for x in range(0,240,8):
            b(x,44,2,23,3);p(3,x-2,45,x+1,38,x+3,45)
        b(0,51,240,2,3)
        for x,y in [(22,73),(63,70),(169,68),(213,79),(46,96),(190,97)]:
            o(x,y,17,3,4);b(x-9,y-26,19,25,3);o(x,y-26,9,9,3)
            b(x-7,y-25,13,21,5);o(x-1,y-25,6,7,5)
            b(x-12,y-4,25,4,6);b(x-4,y-21,8,2,3);b(x-4,y-16,6,1,4)
            if night:o(x,y-39,4,5,7);spark(x,y-40)
        for x in (10,70,181):b(x,63,51,2,6)
    elif t==8:
        for x,s in [(43,1),(196,-1)]:
            arch(x,42,13,40)
            def dragon(c,*a):p(c,*[x+v*s if i%2==0 else v for i,v in enumerate(a)])
            dragon(3,-23,3,1,14,7,6,11,19,34,26,27,39,10,35,16,47,-22,47,-12,32,-26,23,-12,21)
            dragon(4,-14,12,5,21,29,27,26,34,6,30,-7,41,-3,27,-16,24,-6,22)
            dragon(6,-16,4,2,17,-3,20)
            b(x+6*s-2,23,5,3,7);b(x+19*s,31,2,6,8)
            gem(x,62,8)
        for x in (74,165):b(x,12,2,56,3);b(x-5,14,12,33,7);gem(x,26,4)
    elif t==9:
        for x in (12,47,75,164,199,229):
            s=1 if x<100 else -1
            l(3,x,79,x-6*s,48,x+8*s,24,x+28*s,0,w=14)
            l(4,x-4,71,x-8*s,45,x+12*s,17,w=3)
            p(3,x-18,87,x,54,x+22,77,x,74)
            for dx in (-14,12,24):o(x+dx,5,26,15,3)
            o(x,67,19,10,3)
            for dx in (-5,3):b(x+dx,64,4,2,7)
        for x in range(14,232,12):p(3,x,112,x-6,94,x+6,105,x+13,98,x+11,112)
    elif t==10:
        for x in range(0,240,20):
            b(x,0,19,72,4);b(x,2,2,66,6);b(x+4,5,12,12,3)
            for j in range(3):b(x+5,7+j*3,10,1,5)
        for y in (21,33):b(0,y,240,8,3);b(0,y+1,240,3,6)
        for x in (44,195):
            b(x-29,40,59,40,3);b(x-25,43,51,32,5)
            b(x-19,48,39,23,3);b(x-16,52,33,17,7)
            for j in range(-14,15,6):b(x+j,51,2,19,3)
            for k in range(3):
                a=x-18+k*18;b(a,24,12,18,3);b(a+2,25,8,14,5)
            for i in range(10):b(x-25+i*5,76,3,4,7)
        for x in (19,218):
            l(3,x,74,x,91,w=6);b(x-14,79,29,7,3);o(x,82,11,11,3);o(x,82,7,7,6);o(x,82,4,4,4)
    else:
        for x in (25,58,184,222):
            b(x-3,15,7,57,4)
            for dx,dy in [(-11,10),(10,7),(0,-5)]:
                o(x+dx,dy+17,19,16,4);o(x+dx,dy+14,18,15,7);o(x+dx,dy+9,14,9,1)
        for i in range(35):
            x=rng.choice((rng.randrange(8,82),rng.randrange(163,232)));y=rng.randrange(73,115)
            b(x,y-9,2,10,4)
            for a,h in [(-4,0),(4,0),(0,-4),(0,4)]:o(x+a,y-10+h,3,3,7 if i%2 else 6)
            o(x,y-10,2,2,9)
    # Edge dressing leaves the center open for the animated partner.
    if t in (1,5,8):
        for y in range(85,112,8):
            for x in range((y%3)*9,240,28):
                b(x,y,25,2,4);b(x,y-1,20,1,6);b(x,y,2,5,4)
    if t==0:
        for x in (15,177):
            b(x,93,48,6,3)
            for k in range(5):
                a=x+k*9
                p(7,a,98,a+4,93,a+8,93,a+4,98)
        if night:
            l(8,128,0,119,9,125,9,116,19,w=2)
    if t==3:
        for x,y in [(18,96),(60,99),(181,83),(210,109)]:
            for dx in (-6,0,6):
                p(4,x,y,x+dx,y-9,x+dx+3,y-5)
            b(x-8,y,17,2,6)
    if t in (2,6,7,9,11):
        for x in list(range(7,76,8))+list(range(172,237,8)):
            y=rng.randrange(99,113)
            for dx in (-5,0,5):
                p(3 if t in (7,9) else 4,x,y,x+dx,y-rng.randrange(5,13),x+3,y)
            b(x-1,y-4,2,2,6)
    if t==10:
        for x in range(0,240,24):
            b(x,99,22,10,4);b(x,99,22,2,6)
            for k in (2,17):b(x+k,103,3,3,3)
    if night:
        for i in range(12):
            x=rng.choice((rng.randrange(14,78),rng.randrange(166,224)))
            spark(x,rng.randrange(32,98),7 if i%2 else 8)
    return im

def rgb565(rgb):
    r,g,b=rgb
    return (r>>3)<<11 | (g>>2)<<5 | b>>3

with (ROOT/'home_art.h').open('w',newline='\n') as out:
    print('// Generated by tools/home_art.py\n#pragma once\n#include "backs.h"',file=out)
    table=[]
    for i,name in enumerate(names):
        images=[draw(i,n) for n in (False,True)]
        pairs={}
        pixels=[]
        for pair in zip(*(im.getdata() for im in images)):
            pixels.append(pairs.setdefault(pair,len(pairs)))
        assert len(pairs)<=256
        print('static const uint8_t home'+name+'[] = {',file=out)
        for y in range(112):print(','.join(map(str,pixels[y*240:y*240+240]))+',',file=out)
        print('};',file=out)
        row=[]
        for n in range(2):
            label='home'+name+str(n)
            print('static const uint16_t '+label+'[] = {'+','.join(str(rgb565(k[n])) for k in pairs)+'};',file=out)
            row.append('{'+label+',home'+name+',240,112,'+str(len(pairs))+'}')
        table.append('{'+','.join(row)+'}')
    print('static const BackScene HOME_EXTRA[][2] = {\n'+',\n'.join(table)+'};',file=out)
