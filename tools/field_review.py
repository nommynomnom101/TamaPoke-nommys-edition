"""Compare native Tide 2 against the preserved Tide 1 run. No simulated device writes."""
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile
from PIL import Image, ImageChops, ImageDraw

ROOT=Path(__file__).resolve().parents[1]
BUILD=ROOT/'build'
OUT=BUILD/'tide2-review'
OUT.mkdir(exist_ok=True)
ATLAS=Image.open(ROOT/'tools/art/battlefields.png').convert('RGB')
MASK=Image.new('L',(466,466))
ImageDraw.Draw(MASK).ellipse((0,0,465,465),255)

def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()

def native(b,n):
    img=ATLAS.crop((233*n,127*b,233*(n+1),127*(b+1)))
    img=img.point([((i>>3)*255//31) for i in range(256)]+
                  [((i>>2)*255//63) for i in range(256)]+
                  [((i>>3)*255//31) for i in range(256)])
    return img.resize((466,254),Image.Resampling.NEAREST)

def check_frame(old,after,b,n):
    a=Image.open(old)
    z=Image.open(after)
    for rect in [(0,254,466,466),(83,77,221,112),(252,184,390,243)]:
        assert a.crop(rect).tobytes()==z.crop(rect).tobytes(),(after,rect)
    # Compare exposed background strips and find the last occupied scanline
    # independently of sprite colors, internal padding or fallback type.
    diff=ImageChops.difference(native(b,n),z.crop((0,0,466,254)))
    for rect in [(130,122,240,159),(238,50,262,139),(150,162,232,241)]:
        assert diff.crop(rect).getbbox() is None,(after,rect)
    for x,y in [(108,246),(310,146)]:
        bounds=diff.crop((x-36,y-76,x+36,y+4)).getbbox()
        assert bounds and bounds[3]==76,(after,x,bounds)
        assert bounds[0]<36<bounds[2],(after,x,bounds)

def capture_set(folder,tag):
    targets=['route-day.png','gameplay.ppm','explore.ppm','route-explore.png',
             'gyms.ppm','route-gym.png','mart.ppm','mart-buy.png']
    grid=Image.new('RGB',(466*4,466*2))
    for i,name in enumerate(targets):
        with Image.open(folder/name) as im:
            grid.paste(im,(466*(i%4),466*(i//4)),MASK)
    grid.save(OUT/f'routes-{tag}.png')
    for i,label in enumerate(('battle','wild')):
        with Image.open(folder/f'gallery{i}.png') as im:
            im.save(OUT/f'{label}-{tag}.png')

def compare(suffix):
    a,z=[BUILD/batch/('windows-native-hybrid'+suffix) for batch in ('tide-after','tide-two')]
    results=json.loads((z/'test-summary.json').read_text())
    assert results['passed']==3 and not results['failed']
    for suite in results['suites']:
        results[suite]=sum(line.startswith(b'PASS') for line in (z/(suite+'.run.log')).read_bytes().splitlines())
    for i in range(6):
        for n,light in enumerate('dn'):
            for route in 'tw':
                name=f'tide-{i}{light}{route}.png'
                check_frame(a/name,z/name,i,n)
    results['frames']={p.name:sha(p) for p in z.glob('*.png') if p.name.startswith(('tide-','route-','contact-'))}
    assert len([p for p in results['frames'] if p.startswith('contact-')])==5
    results['unchanged']={}
    for name in ['explore.ppm','gyms.ppm','ladder.ppm','mart.ppm','mart-buy.png','mart-low.png',
                 'mart-page.png','mart-confirm.png','route-day.png','gameplay.ppm']:
        assert sha(a/name)==sha(z/name),name
        results['unchanged'][name]=sha(z/name)
    results['farm']={}
    for f in a.glob('farm-*.ppm'):
        if 'probe' in f.name: continue
        hashes=[sha(f),sha(z/f.name)]
        if hashes[0]!=hashes[1]:
            assert f.stem in ('farm-ready','farm-growing')
            # Keep both originals. Confirm a common phase of the 420 ms animation.
            phases=[]
            for d in (a,z):
                samples=[]
                with tempfile.TemporaryDirectory(dir=OUT) as tmp:
                    frame=Path(tmp)/'ready.ppm'
                    for _ in range(4):
                        subprocess.run([d/'tamapoke-emu.exe','--shot',f.stem,'--out',frame],
                                       cwd=tmp,check=True,stdout=subprocess.DEVNULL)
                        samples.append(sha(frame))
                phases.append(samples)
            assert set(phases[0]).intersection(phases[1])
            results.setdefault('phaseRepeats',{})[f.stem]=phases
        results['farm'][f.name]=hashes
    assert len(results['farm'])==9
    capture_set(a,'before'+suffix)
    capture_set(z,'after'+suffix)
    return results

if __name__=='__main__':
    subprocess.run(['git','diff','--exit-code','recovery/tide-1','--','farm.h','farm_ui.h',
                    'tools/emu/tests/farm_cases.inc','backs.h','mart_art.h','tools/art/landscapes.png',
                    'tools/art/mart.png','tools/tide_art.py'],cwd=ROOT,check=True)
    report={'standard':compare(''),'personal':compare('-personal')}
    (OUT/'verification.json').write_text(json.dumps(report,indent=2))
    ATLAS.resize((1398,2286),Image.Resampling.NEAREST).save(OUT/'atlas-3x.png')
    for edition,r in report.items():
        print(edition,'gameplay',r['gameplay_save_test'],'Farm',len(r['farm']),
              'phase repeats',list(r.get('phaseRepeats',{})),'unchanged',len(r['unchanged']))
