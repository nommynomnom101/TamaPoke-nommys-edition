"""Make a local TPA2 portrait library from a JSON list of authorized PNGs."""
import argparse
import json
from pathlib import Path
import struct
import zlib
from PIL import Image


def pack(manifest):
    rows = json.loads(manifest.read_text(encoding="utf-8"))
    if not isinstance(rows, list) or not 1 <= len(rows) <= 1024:
        raise ValueError("Expected 1 to 1024 entries")
    payload = bytearray()
    seen = set()
    for row in rows:
        key, label = row["id"], row["name"].encode("ascii")
        if type(key) is not int or key in seen or not 0 <= key <= 1023:
            raise ValueError("Duplicate or invalid ID")
        seen.add(key)
        if not 1 <= len(label) <= 11 or any(c < 32 or c > 126 for c in label):
            raise ValueError("Use 1 to 11 printable ASCII characters")
        palette, pixels = [], bytearray(64)
        with Image.open(manifest.parent / row["file"], formats=["PNG"]) as src:
            if src.size != (16, 16) or getattr(src, "is_animated", False):
                raise ValueError("Expected a single 16 by 16 PNG")
            img = src.convert("RGBA")
            for i in range(256):
                r, g, b, alpha = img.getpixel((i % 16, i // 16))
                index = 3
                if alpha == 255:
                    color = ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)
                    if color not in palette:
                        palette.append(color)
                    if len(palette) > 3:
                        raise ValueError("Use at most three RGB565 colors")
                    index = palette.index(color)
                elif alpha:
                    raise ValueError("Use only opaque or transparent pixels")
                pixels[i // 4] |= index << (2 * (i % 4))
        if not palette:
            raise ValueError("Empty portrait")
        payload.extend(struct.pack("<H12s3H64s", key, label, *(palette+[0]*3)[:3], pixels))
    return struct.pack("<4sHHII", b"TPA2", len(rows), 84, 16, zlib.crc32(payload)) + payload


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("manifest", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    data = pack(args.manifest)
    with args.output.open("xb") as target:
        target.write(data)
    print(len(data), "bytes", "CRC32 %08X" % zlib.crc32(data))
