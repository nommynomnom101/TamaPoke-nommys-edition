"""Compare the native Home candidate against the frozen Tide 3 emulator."""
import json, subprocess, tempfile
from pathlib import Path
from concurrent.futures import ThreadPoolExecutor
from PIL import Image
import field_probes as probes

root=Path(__file__).resolve().parents[1]/'build'
out=root/'home18/gallery'
old,new=[root/b/'windows-native-hybrid' for b in ('tide3-final','home18')]
def snap(folder,name,art=None):
    with tempfile.TemporaryDirectory(dir=out) as td:
        dest=Path(td)/'frame.ppm'
        args=['--sprites',art] if art else []
        subprocess.run([folder/'tamapoke-emu.exe',*args,'--shot',name,'--out',dest],
                       cwd=td,check=True,stdout=subprocess.DEVNULL)
        return Image.open(dest).convert('RGB')
def compare(name):
    a,b=[snap(folder,name) for folder in (old,new)]
    assert a.tobytes()==b.tobytes(),name
    return name
def sample(size):
    with tempfile.TemporaryDirectory(dir=out) as td:
        art=Path(td)
        probes.fixtures(art,size)
        (art/'p025.bin').write_bytes((art/'p001.bin').read_bytes())
        im=snap(new,'habitat-3d',art)
        im.save(out/f'optional-{size}.png')
        colors=im.getcolors(466*466)
        assert any(c==probes.GOLD and n>60 for n,c in colors),size
        return size
with ThreadPoolExecutor(3) as pool:
    matched=list(pool.map(compare,probes.FRAMES))
    sizes=list(pool.map(sample,[12,32,64,128]))
    for i,img in enumerate(pool.map(probes.capture,[(new,32,n) for n in probes.FRAMES])):
        assert img.size==(466,466)
print('Matched Tide 3, contact tested:',matched,'Home packs:',sizes)
result={'battle':matched,'optional':sizes}
for suffix in ('','-personal'):
    a,b=[d.parent/(d.name+suffix) for d in (old,new)]
    names=['gyms','explore','box','party-hub','terminal-team','terminal-box','terminal-next','mart','ladder','portrait-0']+[p.stem for p in a.glob('farm-*.ppm')]
    for n in names:
        baseline=(a/(n+'.ppm')).read_bytes()
        current=(b/(n+'.ppm')).read_bytes()
        if baseline==current: continue
        for i in range(8):
            if snap(a,n).tobytes()==Image.open(b/(n+'.ppm')).tobytes() or snap(b,n).tobytes()==Image.open(a/(n+'.ppm')).tobytes():break
        else: raise AssertionError(n)
    result[suffix or 'standard']=names
(out/'probes.json').write_text(json.dumps(result,indent=2))
