"""Run isolated real framebuffer probes after run-windows.py hybrid --sdl-sdk."""
from pathlib import Path
from concurrent.futures import ThreadPoolExecutor
import sys, subprocess, tempfile
from PIL import Image, ImageDraw

def gallery(out):
    probes = [f'tide-{i}{h}{kind}' for kind in 'tw' for i in range(6) for h in 'dn']
    probes += ['mart-low','mart-confirm','mart-buy','mart-page']
    def capture(name):
        with tempfile.TemporaryDirectory(dir=out) as tmp:
            ppm = Path(tmp)/'shot.ppm'
            subprocess.run([out/'tamapoke-emu.exe','--shot',name,'--out',ppm],
                           cwd=tmp, check=True,stdout=subprocess.DEVNULL)
            with Image.open(ppm) as im:
                im.save(out/(name+'.png'))
    with ThreadPoolExecutor(6) as pool:
        list(pool.map(capture, probes + ["route-gym","route-explore","route-day"]))
    for kind in "tw":
        shots = [(out/f"tide-{i}{h}{kind}.png").read_bytes() for i in range(6) for h in "dn"]
        assert len(set(shots)) == 12
    assert len({(out/(n+".png")).read_bytes() for n in probes[24:]}) == 4
    for j, names in enumerate((probes[:12],probes[12:24],['gameplay','explore','gyms','ladder','mart',*probes[24:],'battle-art','battle-level','battle-switch-2'])):
        grid = Image.new('RGB',(466*4,466*3))
        mask = Image.new('L',(466,466))
        ImageDraw.Draw(mask).ellipse((0,0,465,465),255)
        for k,name in enumerate(names):
            with Image.open(out/(name+('.png' if name in probes else '.ppm'))) as im:
                grid.paste(im,(466*(k%4),466*(k//4)),mask)
        grid.save(out/f'gallery{j}.png')
        grid.resize((932,699),0).save(out/f'summary{j}.png')

if __name__ == "__main__":
    for folder in sys.argv[1:]:
        for out in Path(folder).resolve().glob("windows-native-hybrid*"):
            gallery(out)
