"""Run against real build artifacts and a disposable native save; never opens USB."""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import tempfile
from types import SimpleNamespace
from unittest.mock import patch
import zlib

from application_update import FLASH_SIZE, FQBN, firmware, plan, update, verify_backup


def entry(path, data):
    return dict(path=path, size=len(data), sha256=hashlib.sha256(data).hexdigest())


def write_manifest(backup, image):
    raw = (backup / "nvs-save.bin").read_bytes()
    lines = [f"# TamaPoke save, {len(raw)} bytes. Paste this whole block back."]
    lines += ["IMPORT " + raw[i:i+48].hex() for i in range(0, len(raw), 48)]
    lines += ["IMPORT"]
    (backup / "nvs-export.txt").write_text("\n".join(lines) + "\n")
    (backup / "esp32-fullflash.bin").write_bytes(image)
    card = backup / "sdcard"
    dirs, files = ["/"], []
    for path in card.rglob("*"):
        name = "/" + path.relative_to(card).as_posix()
        if path.is_dir():
            dirs.append(name)
        else:
            data = path.read_bytes()
            files.append(dict(entry(name, data), deviceCrc32=f"{zlib.crc32(data):08x}"))
    (backup / "sd-manifest.json").write_text(json.dumps(dict(protocol=1, directories=dirs, files=files)))
    components = [entry(p, (backup/p).read_bytes()) for p in
                  ("nvs-save.bin", "nvs-export.txt", "esp32-fullflash.bin", "sd-manifest.json")]
    manifest = dict(status="VERIFIED", protocol=2, holdForReset=True, flashBytes=FLASH_SIZE,
                    fqbn=FQBN, port="SIMULATED", sdFiles=len(files), sdDirectories=len(dirs),
                    components=components)
    (backup / "backup-manifest.json").write_text(json.dumps(manifest))


def reject(action, label):
    try:
        action()
    except (ValueError, OSError):
        print("PASS", label)
    else:
        raise AssertionError(label)


def exercise(args, directory):
    backup = directory / "pair"
    backup.mkdir()
    subprocess.run([str(args.producer.resolve()), "--cold-produce-matched"], cwd=backup,
                   check=True, stdout=subprocess.DEVNULL)
    (backup / "cold.tkps").rename(backup / "nvs-save.bin")
    (backup / "sd").rename(backup / "sdcard")
    source = firmware(args.source, allow_package=True)
    target = firmware(args.target)
    # Synthetic flash layout. Real NVS is represented by the separate real
    # native TKPS fixture; the simulated flash bytes are not an NVS dump.
    image = bytearray(b"\xff" * FLASH_SIZE)
    image[:len(source["boot"])] = source["boot"]
    image[0x8000:0x8c00] = source["table"]
    image[0x9000:0x9008] = b"sentinel"
    offset = 0x310000
    image[offset:offset+len(source["data"])] = source["data"]
    struct.pack_into("<I", image, 0xe000, 2)
    struct.pack_into("<II", image, 0xe018, 2, zlib.crc32(image[0xe000:0xe004], 0xffffffff))
    write_manifest(backup, image)
    inspect = lambda: plan(backup, args.source, args.target, args.inspector)
    manifest, flash, old, new, selection = inspect()
    assert selection["slot"] == "app1" and int(selection["offset"], 16) == offset
    print("PASS exact source, full partition table, OTA slot 1, paired read-only save admission")
    if target["version"].startswith("3.12-farm-") and not source["version"].startswith("3.12-farm-"):
        with patch("application_update.firmware", side_effect=[target, source]):
            try:
                inspect()
            except ValueError as error:
                assert "Farm downgrade" in str(error)
                print("PASS protected Farm to earlier firmware downgrade")
            else:
                raise AssertionError("Downgrade accepted")
    slot0 = bytearray(image)
    slot0[0xe000:0x10000] = b"\xff"*0x2000
    slot0[0x10000:0x10000+len(source["data"])] = source["data"]
    write_manifest(backup, slot0)
    assert inspect()[-1]["slot"] == "app0"
    print("PASS erased OTA metadata selects exact app0")
    write_manifest(backup, image)

    extra = backup / "sdcard" / "extra"
    extra.write_text("unexpected")
    reject(lambda: verify_backup(backup), "extra SD file")
    extra.unlink()
    data = (backup / "nvs-save.bin").read_bytes()
    (backup / "nvs-save.bin").write_bytes(data[:-1] + bytes([data[-1] ^ 1]))
    reject(lambda: verify_backup(backup), "corrupt TKPS")
    (backup / "nvs-save.bin").write_bytes(data)
    broken = bytearray(image)
    broken[0x8000] ^= 1
    write_manifest(backup, broken)
    reject(inspect, "wrong partition")
    broken = bytearray(image)
    broken[offset+30] ^= 1
    write_manifest(backup, broken)
    reject(inspect, "wrong selected application")
    write_manifest(backup, image)

    cli = SimpleNamespace(backup=backup, confirm="APP-ONLY", port="SIMULATED",
                          esptool=directory/"never-open-esptool")
    memory = bytearray(image)
    calls = []
    fault = None

    def emulated_esptool(command, **kwargs):
        operation = command[command.index("no-reset", command.index("--after")) + 1]
        calls.append(operation)
        if operation == "read-flash":
            Path(command[-1]).write_bytes(memory)
        elif operation == "write-flash":
            assert int(command[-2], 16) == offset
            app = Path(command[-1]).read_bytes()
            assert app == target["data"]
            if fault == "partial":
                memory[offset:offset+4096] = app[:4096]
                raise subprocess.CalledProcessError(1, command)
            memory[offset:offset+len(app)] = app
            if fault == "outside":
                memory[0x9000] ^= 1
        else:
            raise AssertionError("Unexpected serial command")
        return SimpleNamespace(returncode=0)

    with patch("application_update.subprocess.run", emulated_esptool):
        memory[0x9000] ^= 1
        reject(lambda: update(cli, manifest, flash, old, new, selection), "stale physical flash refused")
        assert calls == ["read-flash"]
        memory[:] = image
        calls.clear()
        fault = "outside"
        reject(lambda: update(cli, manifest, flash, old, new, selection), "unexpected protected byte change")
        receipt = backup.parent / (backup.name + "-update.json")
        assert not json.loads(receipt.read_text())["verified"]
        cli.recover_partial = True
        reject(lambda: update(cli, manifest, flash, old, new, selection), "recovery refuses changed protected storage")
        cli.recover_partial = False
        receipt.rename(directory / "failed-update.json")
        memory[:] = image
        calls.clear()
        fault = "partial"
        try:
            update(cli, manifest, flash, old, new, selection)
            raise AssertionError("Partial write must fail")
        except subprocess.CalledProcessError:
            assert not json.loads(receipt.read_text())["verified"]
        cli.recover_partial = True
        calls.clear()
        fault = None
        update(cli, manifest, flash, old, new, selection)
        assert calls == ["read-flash", "write-flash", "read-flash"]
        assert json.loads(receipt.read_text())["verified"]
        assert memory[:offset] == image[:offset]
        print("PASS exact-slot partial recovery, app-only readback, protected regions unchanged, no reset/erase")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for option in ("source", "target", "producer", "inspector"):
        parser.add_argument("--" + option, required=True, type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="synthetic-recovery-") as directory:
        exercise(args, Path(directory))


if __name__ == "__main__":
    main()
