"""Offline validation of the installed partition table, OTA selection and app image."""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import zlib


def select_slot(expected, installed, ota):
    if len(expected) != 0xc00 or len(installed) != 0x1000 or installed != expected + b'\xff' * 0x400:
        raise ValueError('Installed partition layout differs from release; no upload')
    apps = {}
    for offset in range(0, 0xc00, 32):
        magic, kind, subtype, start, size = struct.unpack_from('<HBBII', expected, offset)
        if magic != 0x50aa:
            break
        if kind == 0:
            if not 0x10 <= subtype <= 0x1f:
                raise ValueError('Unexpected non-OTA application partition')
            apps[subtype - 0x10] = (start, size)
    if sorted(apps) != [0, 1] or apps[0] != (0x10000, 0x300000) or apps[1] != (0x310000, 0x300000):
        raise ValueError('Expected original two 3 MiB OTA slots')
    if len(ota) != 0x2000:
        raise ValueError('Incomplete OTA metadata')
    if ota == b'\xff' * 0x2000:
        selected = 0
    else:
        entries = []
        for offset in (0, 0x1000):
            seq, = struct.unpack_from('<I', ota, offset)
            state, crc = struct.unpack_from('<II', ota, offset + 24)
            if seq == 0xffffffff or seq == 0 or crc != zlib.crc32(ota[offset:offset+4], 0xffffffff):
                continue
            if state in (0, 1):
                raise ValueError('Pending verification/rollback selection requires manual diagnosis')
            if state in (3, 4):  # Invalid or aborted cannot be selected by the bootloader.
                continue
            if state not in (0, 2, 0xffffffff):
                raise ValueError('Unknown OTA state')
            entries.append(seq)
        if not entries:
            raise ValueError('No valid OTA selection; do not guess a fallback slot')
        selected = (max(entries) - 1) % len(apps)
    # Equal sequences mapping to different slots cannot occur for two slots.
    start, size = apps[selected]
    return {'slot': f'app{selected}', 'offset': hex(start), 'size': hex(size)}


def verify_image(data):
    if len(data) < 24 or data[0] != 0xe9 or not 1 <= data[1] <= 16 or struct.unpack_from('<H', data, 12)[0] != 9:
        raise ValueError('Selected image is not an ESP32-S3 application')
    offset, checksum = 24, 0xef
    for _ in range(data[1]):
        if offset + 8 > len(data):
            raise ValueError('Truncated image segment header')
        _, size = struct.unpack_from('<II', data, offset)
        offset += 8
        if offset + size > len(data):
            raise ValueError('Truncated image segment')
        for byte in data[offset:offset+size]:
            checksum ^= byte
        offset += size
    end = (offset + 16) & ~15
    if end > len(data) or data[end - 1] != checksum:
        raise ValueError('Selected app checksum invalid; running fallback slot is unknown')
    if data[23] != 1 or data[end:end+32] != hashlib.sha256(data[:end]).digest():
        raise ValueError('Selected app SHA-256 invalid or absent; do not guess running slot')
    return end + 32


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('expected', type=Path)
    parser.add_argument('installed', type=Path)
    parser.add_argument('ota', type=Path)
    parser.add_argument('--selected-image', type=Path)
    args = parser.parse_args()
    try:
        result = select_slot(args.expected.read_bytes(), args.installed.read_bytes(), args.ota.read_bytes())
        if args.selected_image:
            verify_image(args.selected_image.read_bytes())
        print(json.dumps(result))
    except ValueError as error:
        parser.exit(1, f'{error}\n')
