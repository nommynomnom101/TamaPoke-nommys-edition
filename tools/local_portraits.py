"""Convert an authorized, locally supplied eight-slot header without executing it."""
import argparse
import hashlib
from pathlib import Path
import re
import struct
import zlib

ROOT = Path(__file__).resolve().parents[1]
DIGEST = "25bda143eac68434efaf6122e78775819e2d84c65279705b64808ef310d4e72b"


def convert(data):
    data = data.replace(b"\r\n", b"\n")
    if hashlib.sha256(data).hexdigest() != DIGEST:
        raise ValueError("Expected the unmodified local historical header")
    source = data.decode()
    arrays = {key: [int(n, 16) for n in re.findall(r"0x[0-9a-fA-F]+", body)]
              for key, body in re.findall(r"(AV_\w+)\[\d+\] = \{([^}]+)\}", source)}
    payload = bytearray()
    for idx, pal, label in re.findall(r'(AV_\w+_IDX), (AV_\w+_PAL), "([^"]+)"', source):
        pixels = arrays[idx]
        if len(pixels) != 256 or set(pixels) - {0, 1, 2, 255}:
            raise ValueError("Invalid palette index")
        payload += struct.pack("<12s3H", label.encode("ascii"), *arrays[pal])
        for pos in range(0, 256, 4):
            payload.append(sum((n & 3) << (2*j) for j,n in enumerate(pixels[pos:pos+4])))
    if len(payload) != 656:
        raise ValueError("Expected eight 82-byte records")
    return struct.pack("<4s4BI", b"TPA1", 8, 16, 16, 3, zlib.crc32(payload)) + payload


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("header", type=Path)
    data = convert(parser.parse_args().header.read_bytes())
    out = ROOT / "build/private-portraits/mons/portraits.bin"
    out.parent.mkdir(parents=True, exist_ok=True)
    if out.exists() and out.read_bytes() != data:
        raise FileExistsError(out)
    if not out.exists():
        with out.open("xb") as f:
            f.write(data)
    print("Private local pack only. Do not distribute.", out)
