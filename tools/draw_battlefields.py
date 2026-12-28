"""Tide 2. Draw six battle stages in two lights, without external art."""
from pathlib import Path
from random import Random
from PIL import Image, ImageDraw

# Sky, lower sky, distant, middle, floor, glint, floor shadow, followed by
# platform outline, underside, lip, top, highlight, shade, contact and accent.
PALETTES = [
    ("92daf0 b5ebef 86cbb0 62bb88 c5eb95 e2f5b3 a3d777 356b43 549342 78bb3e 9edb52 d2f574 70b64c 448341 fff091",
     "242e5c 37497b 326086 22576a 528d85 69a892 3c747a 143a50 20544f 268567 52af75 95d880 35946d 22615e fcf492"),
    ("71cdf0 a4ebee 69b9ca 409bb9 51cfd3 c3faf1 2cb4c1 9a6652 c08b52 edaf63 ffda87 fff3b9 ecb86a b77c54 f28975",
     "262953 3d5682 285280 193e6a 286f99 78c6d7 205787 383156 644972 916785 c89196 f2c3aa ac788a 754e71 ffd486"),
    ("71bb98 99d4a1 489f79 27755f 79ba76 9ccd73 5da16e 483e34 805032 b47643 d79a59 f4c77b bd7c49 8d573d bce867",
     "1b3459 295270 1c4560 123650 2c7169 4e987b 225960 1d243b 44314b 63475e 97656c d59676 794f66 563852 76e4ca"),
    ("e89878 ffc28d d58668 a95751 c8876e e8a47b a66660 392c40 50394b 8c4e4e 776071 c18a78 61495e 493447 ffad4e",
     "352440 633451 7a3e52 522e48 744553 995a57 623543 181932 33213c 64354c 50435e a46768 41334e 261f3e ff8849"),
    ("85c9f2 b9e1ef 90b3c4 708e9e d7b788 f4d299 bd9976 5b4544 805946 b98056 d29b61 ffdb91 ba7954 875640 98ca58",
     "293461 48568b 465384 353962 766683 958099 5e5275 26203e 453554 684d6c 956b77 d49b82 76536e 553953 84b580"),
    ("80c7ec b9e4f4 80b6da 609bc8 c7e6f7 f0fcff 99d2ed 346896 509bc6 78cee2 f6ffff ffffff c1e9f6 76b4d3 55bce4",
     "1b315c 325585 456da1 2a4979 6999c2 b6e3f4 547ab0 152e58 315487 4e8ab5 b1d9f2 e6fcff 89bbdf 5784b9 6df1f5"),
]

def rect(x,y,w,h,c):
    d.rectangle((x,y,x+w-1,y+h-1),c)

def oval(x,y,w,h,c):
    d.ellipse((x-w,y-h,x+w,y+h),c)

def shape(c,*coords):
    d.polygon(coords,c)

def ridge(x,y,w,shade):
    shape(shade,x-w,56,x-8,y+5,x-4,y+5,x,y,x+5,y+4,x+10,y+5,x+w,56)

def distance():
    rect(0,0,233,127,sky)
    rect(0,21,233,35,haze)
    if night:
        for x,y in [(64,16),(83,23),(104,9),(124,20),(155,16),(171,25),(52,29)]:
            rect(x,y,1,1,shine)
        if b not in (2,3):
            oval(105,14,6,6,'#fff1ba')
            oval(108,12,5,5,sky)
    elif b in (0,1,4,5):
        for x,y in [(79,18),(137,12),(183,29)]:
            for u,v,w in [(-11,0,6),(-4,-2,8),(4,-1,5)]:
                oval(x+u,y+v,w,w//2,haze if y<21 else shine)
            rect(x-20,y+1,36,2,haze if y<21 else shine)
    if b in (0,2):
        for x in range(-10,250,21):
            oval(x,53,22,rand.randrange(10,22) if b==0 else rand.randrange(24,43),far)
        if b==2:
            for x in (14,40,74,109,192,218):
                shape(mid,x-5,0,x+5,0,x+2,41,x+12,55,x-9,55,x-3,39)
                oval(x,6,24,14,mid)
                oval(x-14,3,18,17,mid)
            for x in (58,84,120,179):
                rect(x,11,1,15,mid)
                oval(x,26,2,3,mid)
            for x in (52,89,119,177):
                oval(x,9,13,9,mid)
                oval(x-4,16,7,5,mid)
                oval(x-7,14,4,2,far)
        for x in range(-7,245,10):
            oval(x,54,10,rand.randrange(5,12),mid)
    elif b==1:
        for x in (33,99,212):
            oval(x,47,28,8,far)
            oval(x+8,47,15,12,far)
        # Palm silhouettes frame the coast.
        for x,s in [(40,1),(188,-1)]:
            shape(mid,x-3,53,x+6*s,27,x+8*s,27,x+3,53)
            u=x+7*s
            for sign in (1,-1):
                for v in (0,8):
                    shape(mid,u,29,u+sign*8,21+v,u+sign*14,22+v,u+sign*18,28+v,
                          u+sign*10,25+v,u+sign*9,28+v,u+sign*7,26+v)
        rect(0,46,233,10,mid)
        rect(0,48,233,1,shine)
    else:
        for x,y,w in [(25,25,37),(75,18,44),(119,30,47),(172,24,42),(213,16,40)]:
            ridge(x,y,w,far)
            if b==5:
                shape(shine,x-10,y+7,x-4,y+5,x,y,x+10,y+6,x+4,y+6,x+2,y+10,x-2,y+5,x-7,y+9)
        if b==4:
            for x,y,w in [(88,30,20),(179,39,34),(210,28,14)]:
                rect(x,y,w,25,mid)
                rect(x,y,w,2,far)
                rect(x+3,y+5,w-3,2,far)
                rect(x+8,y+10,w-8,1,far)
        if b==3:
            shape(mid,44,54,81,35,92,21,108,21,124,41,150,54)
            rect(92,21,17,2,accent)
            d.line([(103,23),(102,27),(108,30),(109,33)],accent,2)
            for x,y,w in [(99,17,4),(104,13,6),(100,8,7),(110,4,9),(122,1,7)]:
                oval(x,y,w,w//2,mid)
        for x,y in [(15,31),(54,37),(192,38),(230,27)]:
            ridge(x,y,41,mid)
    rect(0,54,233,73,floor)
    rect(0,54,233,3,low)
    rect(0,58,233,1,low)
    if b==1:
        rect(0,53,233,1,shine)
    for i in range(35 if b==1 else 18):
        x,y=rand.randrange(232),rand.randrange(61,124)
        if abs(x-155)<50 and 60<y<87: continue
        rect(x,y,rand.randrange(5,22),1,shine if i%2 else low)
        if b==1:
            rect(x+6,y+2,5,1,shine)
    if b==1:
        for x,y in [(21,80),(80,70),(100,94),(211,86),(187,60)]:
            rect(x-3,y,7,1,shine)
            rect(x,y-2,1,5,shine)
    if b==5:
        for i in range(19):
            rect(rand.randrange(233),rand.randrange(55),2,2,shine)
    if (night and b in (0,2)) or b==3:
        for x,y in [(21,47),(63,33),(91,62),(117,45),(131,26),(206,60),(46,70)]:
            rect(x,y,2,2,accent)

def grass(x,y,s):
    for k in (-1,0,1):
        h=s-(k!=0)*2
        shape(edge,x+k*2-1,y,x+5*k-1,y-h,x+k*2+3,y)
        rect(x+5*k-1,y-h,2,2,lip)

def slab(x,y,s):
    shape(edge,x-s,y,x-s+2,y-s//2,x-s//3,y-s,x+s//2,y-s+1,x+s,y-2,x+s,y)
    shape(shade,x-s+2,y-1,x-s+3,y-s//2,x,y-s+1,x+3,y-1)
    shape(light,x-s+3,y-s//2,x-2,y-s+1,x+s//2,y-s+2,x+2,y-s//2)

def crystal(x,y,h):
    shape(edge,x-4,y-2,x-4,y-h+5,x,y-h,x+4,y-h+5,x+4,y-2,x,y)
    shape(accent,x-3,y-2,x-3,y-h+5,x,y-h+1,x+3,y-h+5,x+3,y-2)
    shape(light,x-3,y-h+5,x,y-h+1,x,y-3)
    rect(x+1,y-h+6,1,h-9,lip)

def island(x,y,w,h,near):
    # The front edge continues under the command panel. The far island is complete.
    oval(x,y+4,w+3,h+1,low)
    if b==1:
        oval(x,y+2,w+3,h+1,shine)
        oval(x,y+2,w+1,h+1,low)
    oval(x,y+2,w,h+1,edge)
    oval(x,y+2,w-1,h,base)
    oval(x,y+1,w-1,h,lip)
    oval(x,y,w-1,h,edge)
    oval(x,y,w-2,h-1,shade)
    oval(x,y-1,w-4,h-2,top)
    oval(x,y-2,w-8,h-3,light)
    oval(x,y,w-7,h-4,top)
    for dx in range(-w+8,w-5,8):
        v=y-int((h-2)*(1-(dx/w)**2)**0.5)
        if b==0:
            grass(x+dx,v+3,rand.randrange(5,10))
        if b==1 and dx%3==0:
            rect(x+dx,v+2,4,1,light)
        if b in (3,4):
            rect(x+dx,v+1,6,2,shade)
            rect(x+dx+1,v+1,4,1,light)
    for s in (-1,1):
        u=x+s*(w-8)
        if b==0:
            grass(u,y,7)
            grass(u-6*s,y+2,5)
            rect(u-4,y-4,3,2,accent)
        elif b==1:
            for a in (0,6):
                oval(u-s*a,y+a//2,3,2,base)
                oval(u-s*a,y+a//2-1,2,1,accent if not a else light)
            rect(u-8,y+5,5,1,light)
        elif b==2:
            # Crooked roots winding around an open soil patch.
            for j in (0,6):
                pts=[(u+5*s,y-12+j),(u-2*s,y-5+j),(u-12*s,y-4+j),(u-17*s,y+j)]
                d.line(pts,edge,4)
                d.line([(a,c-1) for a,c in pts],lip,2)
                d.line([(a,c-2) for a,c in pts],light,1)
            d.line([(u-8*s,y+1),(u-14*s,y+1),(u-18*s,y+4)],base,2)
            for a in (1,6,12):
                oval(u-s*a,y-9,5,4,mid)
                oval(u-s*a-1,y-11,4,2,far)
                rect(u-s*a-2,y-12,3,1,accent)
        elif b in (3,4):
            slab(u,y,10 if near else 8)
            slab(u-s*9,y+2,5)
            if b==3:
                pts=[(u+s*4,y+3),(u-s*3,y+5),(u-s*8,y+4),(u-s*16,y+7)]
                d.line(pts,edge,3)
                d.line(pts,accent,1)
                rect(u-2,y-7,3,1,accent)
                rect(u-3,y-11,2,2,accent)
                rect(u+2,y-14,1,2,accent)
            else:
                for i in range(3):
                    rect(u-4+s*i,y-5+i,6,1,lip)
                for j in (0,4):
                    shape(accent,u-6*s+j,y-1,u-12*s+j,y-8,u-3*s+j,y-2)
        else:
            crystal(u,y,18 if near else 15)
            crystal(u-7*s,y+2,11)
            oval(u-4*s,y+2,10,2,light)
    for i in range(9):
        dx=rand.randrange(-w+10,w-10)
        if abs(dx)>w//3:
            rect(x+dx,y+rand.randrange(-3,5),rand.randrange(2,5),1,shade)
    if b==5:
        d.line([(x-18,y+5),(x-9,y+3),(x-5,y+5),(x+2,y+4)],shade,1)
    # Bottom contact patch. Centers map to display (310,146) and (108,246).
    oval(x,123 if near else 73,20 if near else 15,3 if near else 2,shadow)

atlas=Image.new("RGB",(466,762))
for b,pair in enumerate(PALETTES):
    for night,colors in enumerate(pair):
        rand=Random(145+b)
        sky,haze,far,mid,floor,shine,low,edge,base,lip,top,light,shade,shadow,accent=[
            "#"+hex6 for hex6 in colors.split()]
        im=Image.new("RGB",(233,127))
        d=ImageDraw.Draw(im)
        distance()
        island(155,73,44,10,False)
        island(54,121,61,17,True)
        atlas.paste(im,(233*night,127*b))
atlas.save(Path(__file__).parent/"art"/"battlefields.png")
