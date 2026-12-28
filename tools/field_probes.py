"""Native battle contact tests, real SDL entry point and synthetic external files."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from tempfile import TemporaryDirectory
import struct
import subprocess
import sys
from PIL import Image, ImageDraw

ROOT=Path(__file__).resolve().parents[1]
SIZES=(12,32,64,128,'thumb')
FRAMES=[f'tide-{b}{n}w' for b in range(6) for n in 'dn']
INK=(24,28,49)
GOLD=(255,161,32)

def fixtures(root,kind):
    n=40 if kind=='thumb' else kind
    pad=6 if kind in (32,'thumb') else 0
    sprite=Image.new('L',(n,n),255)
    pen=ImageDraw.Draw(sprite)
    pen.rounded_rectangle((0,0,n-1,n-1-pad),n//5,fill=1,outline=0,width=max(1,n//16))
    for x in (n//3,2*n//3):
        pen.rectangle((x,n//4,x+n//10,n//2),0)
    pal=struct.pack('<HH',0x18e6,0xfd04)
    if kind=='thumb':
        count=124
        record=bytes([n,n,2])+pal+sprite.tobytes()
        (root/'thumbs.bin').write_bytes(b'TPTH'+struct.pack('<H',count)+
            struct.pack('<I',6+4*count)*count+record)
    else:
        blob=b'TPK2'+struct.pack('<BH',6,2)+pal
        for action in range(6):
            blob+=struct.pack('<BBBBH',action,n,n,1,200)+sprite.tobytes()
        for dex in (1,4,7,16,27,124):
            (root/f'p{dex:03}.bin').write_bytes(blob)

def capture(args):
    folder,kind,name=args
    with TemporaryDirectory(dir=folder) as tmp:
        root=Path(tmp)
        fixtures(root,kind)
        shot=root/'frame.ppm'
        subprocess.run([folder/'tamapoke-emu.exe','--sprites',root,'--shot',name,'--out',shot],
                       cwd=tmp,check=True,stdout=subprocess.DEVNULL)
        with Image.open(shot) as im:
            for x,y in [(108,246),(310,146)]:
                assert im.getpixel((x,y-1))==INK,(name,kind,x,im.getpixel((x,y-1)))
                assert im.getpixel((x,y-9))==GOLD,(name,kind,x)
                assert im.getpixel((x,y)) not in (INK,GOLD),(name,kind,x)
            return im.copy()

def run(folder):
    with ThreadPoolExecutor(4) as pool:
        for kind in SIZES:
            grid=Image.new('RGB',(466*4,254*3))
            images=pool.map(capture,[(folder,kind,name) for name in FRAMES])
            for k,im in enumerate(images):
                grid.paste(im.crop((0,0,466,254)),(466*(k%4),254*(k//4)))
            grid.save(folder/f'contact-{kind}.png')
            print(folder.name,kind,'12 fields, both contact lines passed',flush=True)

if __name__=='__main__':
    for name in sys.argv[1:] or ['windows-native-hybrid','windows-native-hybrid-personal']:
        run(ROOT/'build/tide-two'/name)
