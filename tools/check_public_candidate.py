"""Conservative distribution gate; prints categories/relative paths, never values."""
from pathlib import Path
import re
import subprocess
import sys
import argparse
import struct

ROOT=Path(__file__).resolve().parents[1]
PATTERNS={
 'personal-path': rb'(?i)(?:[a-z]:[\\/](?:Users|Documents and Settings)[\\/][^\s"\r\n]+|/(?:Users|home)/[a-z][^\s"\r\n]+)',
 'private-key': rb'-----BEGIN (?:RSA |EC |OPENSSH |DSA )?PRIVATE KEY-----',
 'token': rb'(?:gh[pousr]_[A-Za-z0-9]{30,}|github_pat_[A-Za-z0-9_]{40,}|AKIA[A-Z0-9]{16}|sk-[A-Za-z0-9]{40,})',
 'private-ip': rb'\b(?:192\.168\.\d{1,3}\.\d{1,3}|10\.\d{1,3}\.\d{1,3}\.\d{1,3}|172\.(?:1[6-9]|2\d|3[01])\.\d{1,3}\.\d{1,3})\b',
}
def public_files():
    # Explicitly ignored local build output is never part of the distribution.
    for p in ROOT.rglob('*'):
        rel=p.relative_to(ROOT)
        if any(x in {'.git','build','__pycache__'} for x in rel.parts): continue
        if p.is_file(): yield p

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--allow-remote',action='store_true',help='For CI clones only; local unpublished export must have none')
    args=parser.parse_args()
    failures=[]; count=0
    for p in public_files():
        rel=p.relative_to(ROOT).as_posix();count+=1
        if p.is_symlink(): failures.append(('symlink',rel));continue
        if p.suffix.lower() in {'.bin','.pak','.elf','.map','.log','.nvs','.dmp','.pem','.key','.zip'}:
            failures.append(('excluded-artifact',rel))
        data=p.read_bytes()
        if p.suffix.lower()=='.png':
            pos=8
            if data[:8]!=b'\x89PNG\r\n\x1a\n': failures.append(('invalid-image',rel))
            while pos+12<=len(data):
                length=struct.unpack('>I',data[pos:pos+4])[0]
                kind=data[pos+4:pos+8]
                if kind not in (b'IHDR',b'IDAT',b'IEND'):
                    failures.append(('image-metadata-review',rel));break
                pos+=length+12
        for category,pattern in PATTERNS.items():
            if re.search(pattern,data): failures.append((category,rel))
    for forbidden in ['web/manifest.json','web/index.html','tools/flash.sh','tools/backup','CLAUDE.md','HANDOVER.md']:
        if (ROOT/forbidden).exists(): failures.append(('excluded-path',forbidden))
    if (ROOT/'.git').exists():
        remotes=subprocess.check_output(['git','remote'],cwd=ROOT)
        if remotes.strip() and not args.allow_remote: failures.append(('remote-configured','.git/config'))
    for category,rel in failures: print(category,rel)
    print(f'Scanned {count} candidate files; {len(failures)} gate findings. Manual review still required.')
    return bool(failures)
if __name__=='__main__': sys.exit(main())
