"""Tide landscapes. Original integer pixel drawings, no external inputs."""
from pathlib import Path
from random import Random
from PIL import Image, ImageDraw

ART = Path(__file__).parent/'art'
atlas = Image.new('RGB',(480,672))

def palette(day, moon):
    return ['#'+s for s in (moon if night else day).split()]

def box(x,y,w,h,c):
    pen.rectangle((x,y,x+w-1,y+h-1),c)

def oval(x,y,w,h,c):
    pen.ellipse((x-w,y-h,x+w,y+h),c)

def poly(c,*xy):
    pen.polygon(xy,c)

def sky():
    global skyblue, mist, glint
    skyblue, horizon, mist, glint = palette('60c8f0 97e1ef c9f1e9 fffde1','202855 354980 4e6991 ffeaa1')
    box(0,0,240,112,skyblue)
    box(0,24,240,40,horizon)
    box(0,38,240,24,mist)
    if night:
        for _ in range(27):
            box(r.randrange(240),r.randrange(38),1,1,'#adcdef')
        oval(129,13,7,7,glint)
        oval(132,10,6,6,skyblue)
    banks = {
        0: [(29,16),(86,11),(181,29),(227,15)],
        1: [(38,21),(105,28),(193,12)],
        4: [(46,21),(92,15),(222,15)],
        5: [(30,12),(76,20),(203,24)]}
    for x,y in banks.get(biome, []):
        for dx,dy,w in [(-13,1,6),(-6,-1,7),(2,-4,8),(10,-1,6)]:
            oval(x+dx,y+dy,w,w-2,mist if night else glint)
        oval(x-7,y-5,7,5,mist if night else glint)
        box(x-21,y+1,44,3,horizon if night else mist)
        box(x-26,y+4,52,2,horizon if night else mist)

def foliage(x,y,s):
    # Scalloped crown with overlapping, stepped leaf clusters.
    oval(x,y,s,s-2,leaf[0])
    for a,b in [(-6,2),(6,2),(0,4),(-4,-3),(4,-3),(0,-6)]:
        u,v=x+a*s//11,y+b*s//11
        t=s//2
        oval(u,v,t,t,leaf[0])
        oval(u,v-1,t-1,t-1,leaf[1])
        oval(u-1,v-3,t-2,t-3,leaf[2])
        box(u-3,v-5,3+(x+a)%3,2,leaf[3])
        if (x+b)%3: box(u+3,v+1,2,2,leaf[2])
        box(u+1,v-6,2,1,leaf[3])
        box(u+2,v-2,3,2,leaf[1])

def tree(x,y,s):
    oval(x,y,s-2,3,grass[0])
    box(x-4,y-24,9,24,wood[0])
    box(x-2,y-21,5,20,wood[1])
    box(x-2,y-9,2,7,wood[2])
    foliage(x,y-s-5,s)

def turf(x,y,flower=False):
    for a,h in [(-3,3),(0,5),(3,4)]:
        poly(grass[0],x,y,x+a-1,y-h,x+a+2,y-2,x+2,y)
        box(x+a-1,y-h,2,2,grass[3])
    if flower:
        c = glint if night else r.choice(['#ff7058','#ffb839','#fff4cd'])
        box(x-2,y-6,5,2,c)
        box(x-1,y-7,3,4,c)
        box(x,y-6,1,1,'#ffed70')

def track():
    box(0,59,240,53,grass[2])
    for y in range(59,112):
        d=y-59
        x=121+(d//4 if d<16 else 8-d//3)
        w=5+d*d//61+r.randrange(3)
        box(x-w-3,y,2*w+6,1,grass[1])
        box(x-w,y,2*w,1,sand[1])
        box(x-w+3,y,2*w-6,1,sand[2])
    for _ in range(70):
        x,y=r.randrange(240),r.randrange(63,112)
        if abs(x-116) > 12+(y-59)**2//60:
            box(x,y,r.randrange(2,8),2,grass[1 if y%2 else 3])
        elif abs(x-118)<(y-59)//2:
            box(x,y,3,1,sand[1])

def meadow():
    for x,y,w in [(25,46,52),(85,45,44),(157,39,39),(219,48,51)]:
        oval(x,63,w,65-y,far[0])
        oval(x-7,62,w-8,61-y,far[1])
    for x in range(0,249,9):
        oval(x,59,9,r.randrange(5,11),far[2])
    track()
    for x,y,s in [(12,68,19),(41,62,14),(68,66,17),(93,61,12),(158,63,14),(186,67,18),(219,68,22)]:
        tree(x,y,s)
    # Split rail route fence and a little trail marker.
    for x in (4,181):
        for y in (66,71):
            box(x,y,56,3,wood[0])
            box(x,y,56,1,wood[2])
        for u in range(x,x+57,14):
            box(u,63,4,13,wood[0])
            box(u,63,3,10,wood[1])
            box(u,63,3,2,wood[2])
    box(104,57,4,15,wood[0])
    box(97,55,18,10,wood[0])
    box(98,56,16,7,wood[2])
    box(101,59,9,2,wood[1])
    poly(wood[1],108,57,112,60,108,62)
    for y in (73,78,104,110):
        for x in range(2,240,7):
            if abs(x-117) > (30 if y<80 else 77):
                turf(x,y+r.randrange(3),r.randrange(5)==0)
    for x,y in [(83,90),(90,92),(149,80),(19,87),(212,96)]:
        turf(x,y,True)

def palm(x,y,side):
    oval(x,y,17,3,sand[1])
    for j in range(11):
        u=x+side*(j*j//8)
        box(u-4,y-j*4-5,9,6,wood[0])
        box(u-3,y-j*4-5,6,5,wood[1])
        box(u-3,y-j*4-4,2,3,wood[2])
    v=y-44
    for a,b in [(-1,-10),(1,-12),(-1,1),(1,3),(-1,15),(1,15)]:
        for i in range(24 if b<10 else 15):
            h=v+i*b//20+(i-11)**2//12-10
            w=6-i//5
            box(u+a*i,h,1,w+3-(i%5==3)*3,leaf[0])
            box(u+a*i,h,1,w,leaf[1])
            box(u+a*i,h,1,2,leaf[3 if b<1 else 2])
    for dx in (-4,2):
        oval(u+dx,v+3,3,4,wood[0])
        box(u+dx-1,v+1,2,2,wood[2])

def beach():
    sea=palette('267fc7 33b5da 49d8d1 85ecdb ffffea','213d75 285e96 258aa7 4cadb9 a6e4ea')
    for x in (74,195):
        oval(x,46,28,8,far[0])
        oval(x+9,45,17,12,far[1])
        box(x-31,44,65,3,sand[2])
    box(0,47,240,65,sand[2])
    for x in range(240):
        y=78-abs(x-112)//9+((x//9)%3)+abs(x%34-17)//5
        for i,(a,b) in enumerate([(47,54),(54,62),(62,y),(y,y+4),(y+4,y+6)]):
            box(x,a,1,b-a,sea[i])
        box(x,y+6,1,4,sand[1])
    for _ in range(54):
        x,y=r.randrange(240),r.randrange(48,71)
        box(x,y,r.randrange(3,14),1,sea[3+y%2])
    # Spindrift, a small distant sail and its wake.
    # The foe HP panel ends at source column 119.
    box(131,37,1,16,wood[0])
    poly(glint,130,37,122,50,130,50)
    poly(sand[0],133,41,133,50,138,50)
    poly(wood[0],121,52,139,52,136,55,125,55)
    box(125,55,20,1,sea[4])
    if night: box(132,49,2,2,glint)
    for x,y in [(97,64),(146,57),(174,70),(59,50)]:
        box(x,y,14,2,sea[4])
        box(x+5,y-2,6,2,sea[4])
    for x in range(40):
        box(r.randrange(239),r.randrange(91,112),3,1,sand[1])
    palm(20,87,1)
    palm(217,83,-1)
    for x,y in [(70,72),(84,75),(187,67),(35,108),(213,99)]:
        rock(x,y,9)
    for x,y in [(90,99),(155,93),(23,94)]:
        oval(x,y,4,2,sand[0])
        oval(x,y-1,3,2,'#ffa78d' if not night else '#c68dae')
        box(x-2,y-2,2,1,glint)
    if night:
        for y in range(47,74,3):
            box(123+r.randrange(10),y+9,r.randrange(3,11),1,glint)

def rock(x,y,s):
    poly(stone[0],x-s,y,x-s+2,y-s//2,x-s//3,y-s,x+s//2,y-s+1,x+s,y-3,x+s,y)
    poly(stone[1],x-s+2,y-2,x-s+3,y-s//2,x,y-s+1,x+3,y-2)
    poly(stone[2],x-s+3,y-s//2,x-2,y-s+1,x+s//2,y-s+2,x+2,y-s//2)

def forest():
    box(0,0,240,60,far[1])
    for x in range(0,240,11):
        box(x,0,5+r.randrange(4),61,far[0])
        oval(x,56,12,r.randrange(7,18),far[2])
    track()
    for x in [7,34,67,91,155,186,210,237]:
        y=79-abs(x-30)%19
        oval(x,y,25,5,grass[0])
        poly(wood[0],x-11,0,x+11,0,x+7,y-14,x+22,y,x+6,y-3,x+2,y+4,x-4,y-2,x-22,y,x-9,y-13)
        poly(wood[1],x-7,0,x+3,0,x+1,y-17,x+10,y-5,x,y-9,x-3,y,x-4,y-11,x-14,y-3,x-6,y-18)
        box(x-5,30,2,y-48,wood[2])
        box(x+3,38,2,15,wood[0])
        foliage(x-15,y-3,10)
    for x in range(0,259,22):
        foliage(x,8+abs(x-120)//5+(x//22%3)*3,18+x//22%4)
    for x in range(-3,255,28):
        foliage(x,-7+(x//28%3)*4,18+x//28%5)
    for x,y in ((103,25),(73,33),(132,20),(186,29),(32,40)):
        pen.line([(x,y),(x+3,y+6),(x+3,y+13),(x,y+17)],leaf[0],2)
        for j in (3,8,12):
            u=x+3+(2 if j%2 else -3)
            oval(u,y+j,2,2,leaf[2])
            box(u-1,y+j-1,2,1,leaf[3])
    for x in (48,81,143,168,210):
        for i in range(15):
            box(x+i//6,27+i,1,2,leaf[0])
            if i%4==0: box(x-2+i//6,27+i,4,2,leaf[2])
    for x in range(0,240,8):
        if abs(x-120)>68:
            turf(x,108+r.randrange(5))
    for x,y in [(22,85),(83,78),(93,81),(189,84),(201,80)]:
        box(x,y-5,3,6,sand[2])
        oval(x+1,y-6,5,3,'#e65b49' if not night else '#56d5d4')
        box(x,y-8,2,2,glint)

def peak(x,y,w,colors,snow=False):
    dark,mid,lit=colors
    poly(dark,x-w,70,x-15,y+15,x-10,y+14,x,y,x+24,y+22,x+29,y+21,x+w,70)
    poly(mid,x-w,70,x-15,y+15,x-10,y+14,x,y,x+4,y+21,x-6,y+16,x-14,54)
    poly(lit,x-w+10,65,x-15,y+15,x-10,y+14,x,y,x-13,y+23,x-17,y+20)
    if snow:
        poly(ice[2],x-15,y+16,x-10,y+14,x,y,x+20,y+19,x+9,y+14,x+7,y+19,x-1,y+10,x-9,y+19,x-9,y+14)

def ledge(x,y,w,h):
    # Broken strata with bevelled lips, seams and diagonal fracture lines.
    for i in range(0,h,9):
        a=x+(i//9%2)*3
        b=y+i
        box(a,b,w,10,stone[0])
        j=a
        while j<a+w-5:
            n=min(a+w-j,13+(j*7+i*5)%21)
            bevel=min(n//2,3+(j+i)%5)
            poly(stone[1],j,b+4,j+bevel,b,j+n-1,b,j+n-4,b+7,j+1,b+7)
            poly(stone[2],j,b+4,j+bevel,b,j+n-2,b,j+n-5,b+2,j+bevel+2,b+2,j+2,b+5)
            box(j+bevel,b+5,3,1,stone[2])
            j+=n
    box(x,y-3,w,4,stone[2])

def ridge():
    global stone,ice
    ash=biome==3
    frozen=biome==5
    ice=palette('4774a4 89cce5 f0ffff','33477c 618ec4 b7e8ff')
    if ash:
        stone=palette('4e3646 895052 c77a58','231f38 4e354f 955259')
        box(0,0,240,62,palette('f9b07c','392844')[0])
        box(0,35,240,28,palette('ffd096','693654')[0])
        distant=palette('a95f60 cb7464 e99169','502e4c 633251 893f56')
        for x in (45,193): peak(x,32,81,distant)
        smoke=palette('755362 a67475 e9a47c','372d4c 58425e 895664')
        for u,v,w in [(122,20,3),(126,16,4),(121,12,5),(129,9,7),(136,5,8),(146,5,5),(141,-1,7)]:
            oval(u,v,w,w-1,smoke[0])
            oval(u-1,v-1,w-1,w-2,smoke[1])
            box(u-w+1,v-2,3,1,smoke[2])
        poly(stone[0],42,69,98,41,114,22,134,22,151,43,211,69)
        poly(stone[1],43,69,98,41,114,22,124,24,103,58,94,52)
        poly(stone[2],65,60,104,39,115,23,120,23,103,46)
        ember='#ff9750' if night else '#ffca66'
        box(114,22,21,2,ember)
        pen.line([(129,23),(132,32),(129,36),(137,45)],ember,2)
        for _ in range(33): box(r.randrange(240),r.randrange(60),2,1,stone[1])
    else:
        distant=palette('6692ad 84b7cd b6dce0','323e72 435d90 6682ad')
        for x,y in [(45,28),(162,16),(216,23)]:
            peak(x,y,65,distant,True)
        if frozen:
            stone=palette('395780 6393bc 95c5da','222e57 364878 5e7faa')
        else:
            stone=palette('574651 91685a ce9665','292944 504369 896684')
        peak(110,18 if frozen else 24,67,stone,frozen)
        peak(69,33,60,stone,frozen)
    ground=ice if frozen else (palette('684557 9f665c be8370','342640 513555 734963') if ash else sand)
    box(0,65,240,47,ground[2])
    for i in range(25):
        oval(r.randrange(240),r.randrange(65,77),r.randrange(5,25),3,ground[1])
    for x,y,w in [(-10,45,86),(165,50,80),(53,57,45),(135,61,43)]:
        if ash:
            for i in range(x,x+w,21):
                rock(i,y+22,r.randrange(12,22))
                rock(i+6,y+26,r.randrange(8,14))
        else:
            ledge(x,y,w,23)
        if not ash:
            box(x,y-5,w,6,ice[2] if frozen else grass[1])
            box(x,y-5,w,2,ice[2] if frozen else grass[3])
            if not frozen:
                for j in range(x+6,x+w,12): turf(j,y-5)
    for _ in range(45):
        box(r.randrange(240),r.randrange(78,112),r.randrange(2,9),1,ground[1])
    for x,y,s in [(3,97,18),(20,92,13),(69,79,9),(82,82,6),(157,78,12),(201,90,17),(227,94,15),(223,111,9),(21,111,8)]:
        rock(x,y,s)
        if frozen:
            oval(x,y-s+3,s-2,3,ice[2])
        elif ash:
            box(x-4,y+2,7,1,ember)
        else:
            turf(x+7,y)
    if frozen:
        # Break the hard edges with wind-loaded overhangs and icicles.
        for x,y,w in [(-10,45,86),(165,50,80),(53,57,45),(135,61,43)]:
            for u in range(x+3,x+w-3,8):
                oval(u,y-2,6,3+(u%3),ice[2])
                if u%5==1:
                    poly(ice[1],u-1,y,u+3,y,u,y+9)
                    box(u,y,1,5,ice[2])
        for x,y in [(42,44),(60,45),(187,50)]:
            box(x-2,y-13,4,13,stone[0])
            for t in (6,13,20):
                poly(leaf[0],x-10,y-t,x,y-t-16,x+10,y-t)
                poly(ice[2],x-8,y-t-4,x,y-t-16,x+8,y-t-4,x,y-t-7)
        for x,y,h in [(28,91,26),(36,95,16),(194,82,22),(208,86,32),(101,76,14)]:
            poly(ice[0],x-6,y-2,x-6,y-h+7,x,y-h,x+6,y-h+7,x+6,y-2,x,y)
            poly(ice[1],x-5,y-3,x-5,y-h+7,x,y-h+2,x,y-2)
            box(x-4,y-h+8,2,h-12,ice[2])
            box(x-2,y-h+5,4,2,ice[2])
        for _ in range(39): box(r.randrange(240),r.randrange(75),2,2,ice[2])
    elif not ash:
        # A high rope crossing emerging from behind the ridge.
        for x in (75,150):
            box(x,38,4,17,wood[0])
            box(x,38,2,14,wood[2])
        for i in range(76):
            y=41+i*(75-i)//190
            box(77+i,y,1,1,wood[0])
            box(77+i,y+6,1,3,wood[0])
            if i%7!=0: box(77+i,y+6,1,1,wood[2])
            if i%12==0: box(77+i,y,1,7,wood[1])
        # Switchback stair climbing the pass.
        for i in range(5):
            box(107-i*2,61+i*4,23+4*i,4,stone[1])
            box(107-i*2,61+i*4,23+4*i,2,sand[2])
    elif night:
        for x,y in [(92,55),(145,34),(121,17),(153,61),(100,39),(80,72)]:
            box(x,y,2,3,ember)

for biome,scene in enumerate([meadow,beach,forest,ridge,ridge,ridge]):
    for night in (False,True):
        r=Random(88+biome)
        im=Image.new('RGB',(240,112))
        pen=ImageDraw.Draw(im)
        leaf=palette('204c49 217658 47af5a 98d857','112841 164461 257377 4b9b88')
        grass=palette('318055 65b754 8fd967 c2ec79','204168 2b6080 367b82 65a990')
        wood=palette('633e3a ae6442 f2b664','262441 644265 a87573')
        sand=palette('bc784f e3af69 ffdb93','554565 816487 b28a99')
        far=palette('58acac 7bcdbc 419b87','2c4776 375789 203b62')
        stone=palette('514455 84727b bda49a','292845 42446d 747598')
        sky()
        scene()
        if night and biome in (0,2):
            for x,y in [(85,53),(115,46),(140,63),(62,65),(39,42),(192,54)]:
                oval(x,y,2,2,'#89ad77')
                box(x,y-1,1,2,glint)
        atlas.paste(im,(240*night,112*biome))
atlas.save(ART/'landscapes.png')

# Shop mural at two display pixels per source pixel. Center under x=233.
im=Image.new('RGB',(233,180),'#d8f2ef')
pen=ImageDraw.Draw(im)
ink,blue,aqua,white,red,gold,skin,hair = ['#'+s for s in
    '233759 3475b8 75cce2 fffdeb e84849 ffb841 ffbc86 693a48'.split()]
for y in range(0,180,14):
    for x in range(0,233,14):
        box(x,y,14,1,'#94cedb')
        box(x,y,1,14,'#94cedb')
        if (x+y)%28: box(x+1,y+1,13,13,'#c2e4eb')
box(0,0,233,38,blue)
for y,h,c in [(4,2,aqua),(7,2,white),(10,17,'#b0e4ef'),(27,3,aqua),(36,2,ink)]:
    box(0,y,233,h,c)

def ball(x,y):
    oval(x,y,4,4,ink)
    oval(x,y,3,3,white)
    box(x-3,y-2,7,2,red)
    box(x-1,y-3,3,1,red)
    box(x-3,y,7,1,ink)
    box(x-1,y-1,3,3,ink)
    box(x,y,1,1,white)
    box(x-2,y-2,1,1,white)

def shelf(x,y,rows):
    box(x,y,30,rows*13+5,ink)
    box(x+1,y+1,28,rows*13+2,blue)
    box(x+1,y+1,28,2,aqua)
    for k in range(rows):
        v=y+10+13*k
        for j in range(3):
            u=x+6+9*j
            if k%3==0:
                ball(u,v-2)
            else:
                c=[gold,red,'#78d85f','#da87e0'][(j+k)%4]
                box(u-3,v-5,7,7,ink)
                box(u-2,v-4,5,5,c)
                box(u-1,v-7,3,3,white)
                box(u-1,v-2,3,2,white)
        box(x+1,v+2,28,2,white)
        box(x+3,v+4,24,1,aqua)
for x in (63,140):
    shelf(x,10,2)
for x in (7,196):
    shelf(x,55,7)
# Clerk with peaked cap, badge and apron.
box(108,22,17,10,ink)
box(109,23,15,8,blue)
box(113,23,7,7,white)
box(120,26,3,2,gold)
oval(116,17,9,8,ink)
oval(116,17,8,7,hair)
box(110,15,13,8,skin)
box(112,22,9,2,skin)
for x in (112,119):
    box(x,17,2,3,ink)
    box(x-1,20,3,1,'#f28566')
box(115,21,3,1,hair)
oval(116,12,9,6,ink)
oval(116,12,8,5,blue)
box(110,10,13,3,aqua)
box(107,13,20,2,ink)
box(108,13,18,1,white)
box(115,8,3,4,white)
box(91,29,51,9,ink)
box(92,30,49,6,aqua)
box(92,30,49,2,white)
box(94,34,45,2,blue)
ball(134,27)
box(96,22,12,8,ink)
box(97,23,10,6,white)
box(98,24,8,3,'#4caa91')
im.save(ART/'mart.png')
