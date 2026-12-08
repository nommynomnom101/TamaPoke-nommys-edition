"""Verify embedded art or generate synthetic test fixtures. Never write firmware headers."""
from pathlib import Path
import argparse
import hashlib
import json
import struct

ROOT = Path(__file__).resolve().parents[1]

def fixtures(destination):
    destination.mkdir(parents=True,exist_ok=True)
    # Synthetic TPK2 identity fixtures, not real saves or species artwork.
    for dex in range(1,808):
        pal=struct.pack('<HH',dex,0xffff)
        data=b'TPK2'+struct.pack('<BH',6,2)+pal
        for action in range(6):
            data+=bytes([action,8,8,2])+struct.pack('<HH',150,150)+bytes((x+y+action)%2 for _ in range(2) for y in range(8) for x in range(8))
        (destination/f'p{dex:03}.bin').write_bytes(data)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true")
    parser.add_argument("--fixtures", type=Path)
    args = parser.parse_args()
    for name, expected in json.loads((ROOT/"tools/art/hashes.json").read_text()).items():
        data = (ROOT/name).read_bytes()
        if name.endswith(".h"):
            data = data.replace(b"\r\n", b"\n")
        if hashlib.sha256(data).hexdigest() != expected:
            raise SystemExit("Embedded artwork hash mismatch: " + name)
    if args.fixtures:
        fixtures(args.fixtures)
    print("Embedded artwork verified")
