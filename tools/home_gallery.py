from pathlib import Path
from PIL import Image,ImageDraw,ImageFont
from concurrent.futures import ThreadPoolExecutor
import subprocess as sp, tempfile
root=Path(__file__).resolve().parents[1]
base=root/'build/home18'
out=base/'gallery'
out.mkdir(exist_ok=True)
names='Normal Fire Water Electric Grass Ice Fighting Poison Ground Flying Psychic Bug Rock Ghost Dragon Dark Steel Fairy'.split()
emu=base/'windows-native-hybrid/tamapoke-emu.exe'
def capture(arg):
    i,n=arg
    with tempfile.TemporaryDirectory(dir=out) as td:
        dest=Path(td)/'frame.ppm'
        sp.run([emu,'--shot',f'habitat-{i}{n}','--out',dest],cwd=td,check=True,stdout=sp.DEVNULL)
        im=Image.open(dest).convert('RGB')
    assert im.size==(466,466)
    name=f'{i:02}-{names[i]}-{n}'
    im.save(out/(name+'.png'))
    im.resize((932,932),Image.Resampling.NEAREST).save(out/(name+'-2x.png'))
    mask=Image.new('L',im.size)
    ImageDraw.Draw(mask).ellipse((0,0,465,465),255)
    frame=Image.new('RGB',im.size,'#101824')
    frame.paste(im,mask=mask)
    return frame
for n,title in [('d','Day'),('n','Night')]:
    sheet=Image.new('RGB',(6*480,3*520),'#101824')
    draw=ImageDraw.Draw(sheet)
    font=ImageFont.truetype('C:/Windows/Fonts/arialbd.ttf',26)
    with ThreadPoolExecutor(4) as pool:
        for i,frame in enumerate(pool.map(capture,[(i,n) for i in range(18)])):
            x=i%6*480;y=i//6*520
            sheet.paste(frame,(x+7,y))
            draw.text((x+240,y+487),names[i],anchor='mm',font=font,fill='white')
    sheet.save(out/(title+'.png'))
    sheet.resize((1080,585)).save(out/(title+'-small.png'))
