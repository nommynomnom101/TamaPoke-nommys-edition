"""Compare captured firmware frames and save a portable local QA record."""
from hashlib import sha256
from pathlib import Path
import json
import tempfile
import subprocess
from PIL import Image, ImageDraw

ROOT=Path(__file__).resolve().parents[1]
build=ROOT/'build'
out=build/'tide-review'
out.mkdir(exist_ok=True)

def digest(path):
    return sha256(path.read_bytes()).hexdigest()

def record(suffix):
    old,new=[build/stage/('windows-native-hybrid'+suffix) for stage in ('tide-before','tide-after')]
    results=json.loads((new/'test-summary.json').read_text())
    farm={p.name:digest(p) for p in old.glob("farm-*.ppm") if "probe" not in p.name}
    assert len(farm)==9
    for name,value in farm.items():
        if digest(new/name)==value:
            continue
        # Ready uses millis()/420. Retain mismatched originals and require
        # identical independent samples of the same phase on BOTH builds.
        assert name=="farm-ready.ppm",name
        sets=[]
        for d in (old,new):
            samples=[]
            for i in range(6):
                frame=d/f"farm-ready-probe{i}.ppm"
                if not frame.exists():
                    with tempfile.TemporaryDirectory(dir=d) as tmp:
                        subprocess.run([d/"tamapoke-emu.exe","--shot","farm-ready","--out",frame],
                                       cwd=tmp,check=True,stdout=subprocess.DEVNULL)
                samples.append(digest(frame))
            sets.append(samples)
        assert sets[0]==sets[1] and digest(new/name) in sets[0]
        results["readyPhaseSamples"]=sets
    assert results['passed']==3 and not results['failed']
    results['farmBaseline']=farm
    results['farmFrames']={n:digest(new/n) for n in farm}
    for suite in results['suites']:
        results[suite]=sum(line.startswith(b'PASS') for line in (new/(suite+'.run.log')).read_bytes().splitlines())
    for stage,d in [('before',old),('after',new)]:
        for group in ('tw','w'):
            shots={p.name:digest(p) for p in d.glob('tide-*.png') if p.stem[-1] in group}
            assert len(shots)==len(set(shots.values()))==12*len(group)
        results[stage]={p.name:digest(p) for p in d.glob('*.png')}
        for name,target in [('gallery0','battle'),('gallery1','wild'),('gallery2','shop')]:
            image=Image.open(d/(name+'.png'))
            image.save(out/f'{target}-{stage}{suffix}.png')
    # Compare untouched controls below the background for each encounter.
    for p in old.glob('tide-*.png'):
        rect=(0,254,466,466)
        assert Image.open(p).crop(rect).tobytes()==Image.open(new/p.name).crop(rect).tobytes(),p
    for name in ('route-gym','route-explore','route-day','mart-low','mart-confirm','mart-buy','mart-page'):
        assert (new/(name+'.png')).exists()
    return results

subprocess.run(['git','diff','--exit-code','recovery/pre-tide','--','farm.h','farm_ui.h',
                'tools/emu/tests/farm_cases.inc','docs/screens/farm*'],cwd=ROOT,check=True)
results={"standard":record(""),"personal":record("-personal")}
(out/'results.json').write_text(json.dumps(results,indent=2))
a=Image.open(ROOT/'tools/art/landscapes.png')
a.resize((1440,2016),Image.Resampling.NEAREST).save(out/'enlarged.png')
mask=Image.new('L',(466,466))
ImageDraw.Draw(mask).ellipse((0,0,465,465),255)
grid=Image.new('RGB',(466*3,466*2))
for i,name in enumerate(['route-day','route-gym','route-explore','mart-buy','mart-page','mart-low']):
    grid.paste(Image.open(build/'tide-after/windows-native-hybrid'/(name+'.png')),(466*(i%3),466*(i//3)),mask)
grid.save(out/'routes.png')
for edition,data in results.items():
    print(edition,{suite:data[suite] for suite in data['suites']},'Farm comparisons',len(data['farmFrames']))
