"""Boundary probes for optional TPK2 art. No downloaded art or device files."""
from pathlib import Path
from concurrent.futures import ThreadPoolExecutor
import struct, subprocess, tempfile, sys
from PIL import Image, ImageDraw

def probe(out, large=64):
    grid = Image.new('RGB',(466*4,466*3))
    def shot(k):
        with tempfile.TemporaryDirectory(dir=out) as tmp:
            root=Path(tmp)
            size=large if k%2 else 12
            sprite=Image.new('L',(size,size),255)
            pen=ImageDraw.Draw(sprite)
            pen.rounded_rectangle((0,0,size-1,size-1),size//5,fill=1,outline=0,width=max(1,size//16))
            for x in (size//3,2*size//3):
                pen.rectangle((x,size//4,x+size//10,size//2),0)
            blob=b'TPK2'+struct.pack('<BHHH',6,2,0x18e6,0xfd04)
            for a in range(6):
                blob+=struct.pack('<BBBBH',a,size,size,1,200)+sprite.tobytes()
            for dex in (1,4,7,16,27,124):
                (root/f'p{dex:03}.bin').write_bytes(blob)
            name=f'tide-{k//2}{"n" if k%2 else "d"}w'
            subprocess.run([out/'tamapoke-emu.exe','--sprites',root,'--shot',name,'--out',root/'pack.ppm'],
                           check=True,cwd=root,stdout=subprocess.DEVNULL)
            with Image.open(root/'pack.ppm') as im:
                # Require both fixture bodies and check the outer silhouette against the bezel.
                for cx,cy in [(108,222),(310,122)]:
                    assert im.getpixel((cx,cy)) == (255,161,32)
                if large > 64 and k%2:
                    assert im.getpixel((310,62)) == (24,28,49)
                return im.copy()
    with ThreadPoolExecutor(6) as pool:
        for k,im in enumerate(pool.map(shot,range(12))):
            grid.paste(im,(466*(k%4),466*(k//4)))
    grid.save(out/f'packs-{large}.png')
    grid.resize((932,699),0).save(out/f'pack-summary-{large}.png')

if __name__ == "__main__":
    for folder in sys.argv[1:]:
        for out in Path(folder).resolve().glob("windows-native-hybrid*"):
            probe(out)
            probe(out,128)
