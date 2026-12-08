"""Build a metadata-only catalog from a pinned SpriteCollab checkout (Pillow 11.3).
With --fetch, use Git sparse checkout to retrieve credited donor sheets locally.
Only the catalog, contributor names and hashes are distributed.
"""
from pathlib import Path
import argparse
import hashlib
import json
import re
import struct
import subprocess
import xml.etree.ElementTree as ET
import zlib
from PIL import Image

REV = "81c126715dbf8e333ed940113c223f4fa1b88921"
ACTIONS = [(0, "Idle", 0), (1, "Walk", 2), (2, "Walk", 6), (3, "Sleep", 0),
           (4, "Eat", 0), (5, "Hurt", 0), (6, "Attack", 0), (7, "Pose", 0),
           (8, "Hop", 0), (9, "Nod", 0), (10, "DeepBreath", 0), (11, "Sit", 0)]
TERMS = {"PMDCollab_1", "PMDCollab_2", "CC_BY-NC_4"}
ROOT = Path(__file__).resolve().parents[1]
def digest(b):
    return hashlib.sha256(b).hexdigest()

def credits(path, people):
    if not path.exists(): return None
    rows = [line.split("\t") for line in path.read_text("utf-8-sig").splitlines()]
    if not rows or any(len(r) < 5 or r[3] not in TERMS or r[1] not in people or
                       r[1].upper() in {"CHUNSOFT", "GAMEFREAK", "NINTENDO"} for r in rows):
        return None
    return sorted(set((people[r[1]], r[3]) for r in rows))

def encode(folder):
    xml = ET.parse(folder / "AnimData.xml").getroot().find("Anims")
    defs = {a.findtext("Name"): a for a in xml}
    palette, acts, sources, sheets = {}, [], {}, {}
    payload = bytearray()
    for aid, name, row in ACTIONS:
        seen = set()
        while name in defs and defs[name].findtext("CopyOf"):
            if name in seen: raise ValueError("alias cycle")
            seen.add(name)
            name = defs[name].findtext("CopyOf")
        source = folder / (name+"-Anim.png")
        if name not in defs or not source.exists(): continue
        a = defs[name]
        w, h = (int(a.findtext(k)) for k in ("FrameWidth", "FrameHeight"))
        if not 0 < w <= 255 or not 0 < h <= 255: continue
        if name not in sheets:
            sheets[name] = Image.open(source).convert("RGBA")
            raw = source.read_bytes()
            sources[name] = [len(raw), digest(raw)]
        im = sheets[name]
        row = row if (row+1)*h <= im.height else 0
        times = [min(65535,max(50,(int(d.text)*1000+30)//60)) for d in a.find("Durations")][:min(24, im.width//w)]
        if not times: continue
        acts.append([aid,name,row,w,h,times])
        payload += bytes([aid,w,h,len(times)]) + struct.pack("<"+"H"*len(times),*times)
        for i in range(len(times)):
            for r,g,b,alpha in im.crop((w*i,h*row,w*(i+1),h*(row+1))).getdata():
                if alpha < 128: payload.append(255); continue
                c = (r>>3)<<11 | (g>>2)<<5 | b>>3
                if c not in palette and len(palette)>=255: raise ValueError("palette")
                payload.append(palette.setdefault(c,len(palette)))
    if not acts or acts[0][0]!=0: raise ValueError("missing idle")
    data = b"TPK2"+struct.pack("<BH",len(acts),len(palette))+struct.pack("<"+"H"*len(palette),*palette)+payload
    if len(data)>3*1024*1024: raise ValueError("too large")
    return dict(actions=acts, sources=sources, size=len(data), sha256=digest(data),
                crc=f"{zlib.crc32(data):08X}")

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source",type=Path)
    parser.add_argument("--fetch",action="store_true")
    args=parser.parse_args()
    repo=args.source.resolve()
    def git(*args,**kw):
        return subprocess.check_output(["git","-C",str(repo),*args],text=True,**kw)
    assert git("rev-parse","HEAD").strip()==REV
    if args.fetch:
        git("sparse-checkout","add","/credit_names.txt")
    names={}
    for line in (repo/"credit_names.txt").read_text("utf-8-sig").splitlines()[1:]:
        cols=line.split("\t")
        if len(cols)>=2 and cols[0]: names[cols[1]]=cols[0]
    regions=re.findall(r'\{ "(KANTO|JOHTO|HOENN|SINNOH|UNOVA|KALOS|ALOLA)", (\d+), (\d+),',(ROOT/"dex.h").read_text())
    if args.fetch:
        git("sparse-checkout","add","/tracker.json","/sprite/**/credits.txt")
    tracker=json.loads((repo/"tracker.json").read_text("utf-8"))
    selected=[]
    for reg,lo,hi in regions:
        for dex in range(int(lo),int(hi)+1):
            normal=repo/"sprite"/f"{dex:04}"
            base=credits(normal/"credits.txt",names)
            if not base:
                for key, form in tracker[f"{dex:04}"]["subgroups"].items():
                    if form["name"] == "Alternate":
                        alt=normal/key
                        base=credits(alt/"credits.txt",names)
                        if base:
                            normal=alt
                            break
            if not base: continue
            for shiny,folder in [(False,normal),(True,(normal/"0001" if len(normal.relative_to(repo/"sprite").parts)>1 else normal/"0000/0001"))]:
                artists=credits(folder/"credits.txt",names)
                if artists: selected.append((reg,dex,shiny,folder,sorted(set(base+artists))))
    if args.fetch:
        patterns=["/credit_names.txt","/license_history/*","/sprite/*/credits.txt",
                  "/tracker.json","/sprite/**/credits.txt"]
        # Group Git object downloads instead of issuing a request per sheet.
        for _,_,_,folder,_ in selected:
            prefix="/"+folder.relative_to(repo).as_posix()+"/"
            patterns += [prefix+"AnimData.xml",prefix+"*-Anim.png"]
        git("sparse-checkout","set","--no-cone","--stdin",input="\n".join(patterns)+"\n")
    dest=ROOT/"installer/catalog"
    dest.mkdir(exist_ok=True)
    index=[]
    for reg,lo,hi in regions:
        records=[]
        for rr,dex,shiny,folder,artists in selected:
            if rr!=reg: continue
            try: meta=encode(folder)
            except (ValueError,FileNotFoundError) as exc:
                print("Excluded",dex,shiny,str(exc)); continue
            records.append(dict(dex=dex,shiny=shiny,folder=folder.relative_to(repo/"sprite").as_posix(),credits=artists,**meta))
        raw=json.dumps(records,separators=(",",":"),ensure_ascii=True).encode()
        filename=reg.lower()+"-"+digest(raw)[:12]+".json"
        (dest/filename).write_bytes(raw)
        normal=sum(not r["shiny"] for r in records)
        index.append(dict(region=reg,lo=int(lo),hi=int(hi),file=filename,hash=digest(raw),
                          normal=normal,shiny=len(records)-normal,
                          bytes=sum(s[0] for r in records for s in r["sources"].values())))
    (dest/"index.json").write_text(json.dumps(dict(revision=REV,regions=index),indent=2)+"\n")
    print(index)
if __name__=="__main__": main()
