"""Verify a paired backup and update only its exact selected OTA application.

The default is an offline plan. Real writes require --write, a port, esptool,
and explicit confirmation. The board must stay in download mode after capture.
"""
import argparse
import binascii
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import re
import struct
import subprocess
import tempfile
import zlib

from select_app_slot import select_slot, verify_image

FLASH_SIZE = 0x1000000
PARTITIONS = 0x8000
OTA = 0xe000
FQBN = ("esp32:esp32:esp32s3:CDCOnBoot=cdc,FlashSize=16M,"
        "PSRAM=opi,PartitionScheme=app3M_fat9M_16MB")
VERSIONS = {
    "3.12-farm-rc.1-tide5": "Hybrid",
    "3.12-farm-rc.1-tide5-personal": "Personal",
    "3.12-farm-rc.1-tide4": "Hybrid",
    "3.12-farm-rc.1-tide4-personal": "Personal",
    "3.12-farm-rc.1-tide3": "Hybrid",
    "3.12-farm-rc.1-tide3-personal": "Personal",
    "3.12-farm-rc.1-tide2": "Hybrid",
    "3.12-farm-rc.1-tide2-personal": "Personal",
    "3.12-farm-rc.1-tide1": "Hybrid",
    "3.12-farm-rc.1-tide1-personal": "Personal",
    "3.12-farm-rc.1": "Hybrid",
    "3.12-farm-rc.1-personal": "Personal",
    "3.12-stabilization-1": "Hybrid",
    "3.12-stabilization-test-1": "Personal",
    "3.12-stabilization-5": "Hybrid",
    "3.12-stabilization-test-3": "Personal",
    **{f"3.12-community-rc.{n}": "Hybrid" for n in (3, 4, 5)},
    **{f"3.12-community-rc.{n}-personal": "Personal" for n in (3, 4, 5)},
}


def require(condition, message):
    if not condition:
        raise ValueError(message)


def sha(data):
    return hashlib.sha256(data).hexdigest()


def read_json(path):
    return json.loads(path.read_text(encoding="utf-8-sig"))


def regular(path):
    require(not path.is_symlink() and not getattr(path.lstat(), "st_file_attributes", 0) & 0x400,
            f"Link or reparse point in backup: {path.name}")
    require(path.is_file(), f"Missing file: {path.name}")
    return path.read_bytes()


def check_entry(path, entry):
    data = regular(path)
    require(len(data) == entry["size"] and sha(data) == entry["sha256"].lower(),
            f"Size or SHA-256 mismatch: {path.name}")
    return data


def verify_export(raw, text):
    lines = text.decode("utf-8-sig").splitlines()
    require(len(lines) >= 3 and lines[0] ==
            f"# TamaPoke save, {len(raw)} bytes. Paste this whole block back."
            and lines[-1] == "IMPORT", "Malformed textual export")
    require(all(re.fullmatch(r"IMPORT (?:[0-9a-fA-F]{2}){1,48}", x) for x in lines[1:-1]),
            "Invalid export chunks")
    require(bytes.fromhex("".join(x[7:] for x in lines[1:-1])) == raw,
            "Text and binary exports disagree")
    require(10 < len(raw) <= 65536 and raw[:5] == b"TKPS\x01" and raw[7] == 0
            and binascii.crc_hqx(raw[:-2], 0xffff) == int.from_bytes(raw[-2:], "little"),
            "Invalid TKPS header or CRC")
    count = int.from_bytes(raw[5:7], "little")
    cursor, keys = 8, set()
    for _ in range(count):
        require(cursor < len(raw) - 2, "Truncated TKPS")
        n = raw[cursor]
        cursor += 1
        require(1 <= n <= 15 and cursor + n + 3 <= len(raw) - 2, "Invalid TKPS key")
        key = raw[cursor:cursor+n]
        require(b"\0" not in key and key not in keys, "Duplicate or invalid TKPS key")
        keys.add(key)
        cursor += n
        kind, size = struct.unpack_from("<BH", raw, cursor)
        cursor += 3
        require(1 <= kind <= 8 and size <= 4096 and cursor + size <= len(raw) - 2,
                "Truncated or invalid TKPS value")
        value = raw[cursor:cursor+size]
        require((kind <= 6 and size == (0, 1, 1, 1, 2, 2, 4)[kind]
                 and (kind != 3 or value[0] <= 1))
                or (kind == 7 and size > 0)
                or (kind == 8 and size < 256 and b"\0" not in value), "Invalid TKPS type")
        cursor += size
    require(cursor == len(raw) - 2 and count, "Trailing or empty TKPS")


def sd_path(name):
    require(isinstance(name, str) and name.startswith("/") and
            not re.search(r'[\\:*?"<>|\x00-\x1f]', name), "Unsafe SD path")
    if name == "/":
        return "."
    parts = name[1:].split("/")
    require(all(p and p not in (".", "..") and not p.endswith((".", " "))
                and not re.fullmatch(r"(?i:CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9])(?:\..*)?", p)
                for p in parts), "Unsafe SD path")
    return PurePosixPath(*parts).as_posix()


def verify_backup(root):
    manifest = read_json(root / "backup-manifest.json")
    require(manifest["status"] == "VERIFIED" and manifest["flashBytes"] == FLASH_SIZE
            and manifest["fqbn"] == FQBN, "Incomplete or unsupported backup")
    components = manifest["components"]
    names = {e["path"] for e in components}
    require(len(components) == 4 and names == {"esp32-fullflash.bin", "nvs-save.bin",
            "nvs-export.txt", "sd-manifest.json"}, "Missing or duplicate backup components")
    files = {e["path"]: check_entry(root / e["path"], e) for e in components}
    flash = files["esp32-fullflash.bin"]
    require(len(flash) == FLASH_SIZE, "Flash image must be exactly 16 MiB")
    verify_export(files["nvs-save.bin"], files["nvs-export.txt"])
    inventory = json.loads(files["sd-manifest.json"].decode("utf-8-sig"))
    require(inventory["protocol"] == 1, "Unsupported SD inventory")
    dirs = [sd_path(d) for d in inventory["directories"]]
    entries = inventory["files"]
    paths = [sd_path(e["path"]) for e in entries]
    require("." in dirs and "." not in paths and len(dirs) == manifest["sdDirectories"]
            and len(paths) == manifest["sdFiles"], "Incorrect SD inventory count")
    names = dirs + paths
    require(len({p.casefold() for p in names}) == len(names), "Aliased SD inventory paths")
    card = root / "sdcard"
    actual_files, actual_dirs = set(), {"."}
    require(card.is_dir() and not card.is_symlink() and
            not getattr(card.lstat(), "st_file_attributes", 0) & 0x400, "Invalid SD snapshot root")
    # Do not follow a link, even if it points to another backup.
    pending = [card]
    while pending:
        parent = pending.pop()
        for path in parent.iterdir():
            require(not path.is_symlink() and not getattr(path.lstat(), "st_file_attributes", 0) & 0x400,
                    "Link or reparse point on SD snapshot")
            rel = path.relative_to(card).as_posix()
            if path.is_dir():
                actual_dirs.add(rel)
                pending.append(path)
            else:
                require(path.is_file(), "Unsupported SD file")
                actual_files.add(rel)
    require(actual_dirs == set(dirs) and actual_files == set(paths), "SD snapshot inventory differs")
    for path, entry in zip(paths, entries):
        data = check_entry(card / path, entry)
        require(f"{zlib.crc32(data):08x}" == entry["deviceCrc32"].lower(),
                f"Device CRC mismatch: {path}")
    return manifest, flash


def firmware(directory, allow_package=False):
    """Read original Arduino artifacts or a trusted, retained Standard installer."""
    prefix = directory / "TamaPoke.ino"
    wrappers = ("esp_partition_write", "esp_partition_write_raw", "esp_partition_erase_range")
    packaged = allow_package and not (directory / "build.options.json").exists()
    if packaged:
        release = read_json(directory / "build.json")
        require(release["fqbn"] == FQBN and release["mode"] == "Hybrid" and
                re.fullmatch(r"[0-9a-f]{40}", release["revision"]), "Unsupported installer source")
        flags = release["flags"]
        images = {}
        for entry in release["images"]:
            name = entry["path"]
            require(re.fullmatch(r"[0-9a-f]{16}-(?:TamaPoke\.ino(?:\.bootloader|\.partitions)?|boot_app0)\.bin", name)
                    and name[:16] == entry["sha256"][:16] and entry["offset"] not in images,
                    "Invalid installer image inventory")
            images[entry["offset"]] = (name[17:], check_entry(directory / name, entry))
        require({offset: item[0] for offset, item in images.items()} ==
                {0: "TamaPoke.ino.bootloader.bin", PARTITIONS: "TamaPoke.ino.partitions.bin",
                 OTA: "boot_app0.bin", 0x10000: "TamaPoke.ino.bin"},
                "Installer source layout differs")
        boot, table, data = (images[offset][1] for offset in (0, PARTITIONS, 0x10000))
        require(sha(images[OTA][1]) == "f94c5d786a7a8fab06ac5d10e33bf37711a6697636dc037559ea19cc410a17f0",
                "Unknown installer OTA initializer")
    else:
        opts = read_json(directory / "build.options.json")
        flags = opts["customBuildProperties"]
        require(opts["fqbn"] == FQBN and "3.3.12" in opts["hardwareFolders"],
                "Unsupported hardware/core profile")
        data = regular(Path(str(prefix) + ".bin"))
        table = regular(Path(str(prefix) + ".partitions.bin"))
        boot = regular(Path(str(prefix) + ".bootloader.bin"))
        symbols = (directory / "TamaPoke.ino.map").read_text(encoding="utf-8")
        require(all(re.search(r"0x[0-9a-f]+\s+__wrap_" + name + r"\s", symbols) for name in wrappers),
                "Partition safeguards missing from linked image")
    require(all(flag in flags.replace("compiler.cpp.extra_flags=", "").replace(",", " ").split() for flag in
                ("-DTAMAPOKE_AUTHORITY_BOOT=1", "-DTAMAPOKE_AUTHORITY_GAMEPLAY=1",
                 "-DTAMAPOKE_ESP32_HYBRID_WRITES=1")), "Hybrid flags missing")
    require(all("--wrap=" + name in flags for name in wrappers),
            "Missing partition write safeguards")
    require(len(data) <= 0x300000 and verify_image(data) == len(data)
            and data[2:4] == b"\x02\x4f" and data[14] == 0
            and struct.unpack_from("<HH", data, 15) == (0, 0xffff),
            "Unsupported application format")
    versions = [v for v in VERSIONS if (v + "\0").encode() in data]
    require(len(versions) == 1, "Unknown or ambiguous firmware version")
    version = versions[0]
    mode = VERSIONS[version]
    require(("-DTAMAPOKE_PERSONAL_TEST=1" in flags) == (mode == "Personal"), "Build mode mismatch")
    if packaged:
        require(release["version"] == version and mode == "Hybrid", "Installer version mismatch")
    # Review the entire six-entry partition table including MD5 and flags.
    layout = [("nvs", 1, 2, 0x9000, 0x5000), ("otadata", 1, 0, 0xe000, 0x2000),
              ("app0", 0, 16, 0x10000, 0x300000), ("app1", 0, 17, 0x310000, 0x300000),
              ("ffat", 1, 0x81, 0x610000, 0x9e0000), ("coredump", 1, 3, 0xff0000, 0x10000)]
    rows = b"".join(struct.pack("<HBBII16sI", 0x50aa, t, sub, off, size, name.encode(), 0)
                    for name, t, sub, off, size in layout)
    require(table == (rows + b"\xeb\xeb" + b"\xff"*14 + hashlib.md5(rows).digest()).ljust(3072, b"\xff"),
            "Unsupported partition table")
    require(verify_image(boot) == len(boot), "Invalid bootloader")
    return dict(data=data, table=table, boot=boot, version=version, mode=mode)


def plan(backup, source, target, inspector):
    manifest, flash = verify_backup(backup)
    old, new = firmware(source, allow_package=True), firmware(target)
    require(old["mode"] == new["mode"], "Standard/Personal conversion is not an update")
    # A Farm player or replay intent is larger than the older reader limits.
    target_farm = new["version"].startswith("3.12-farm-rc.1")
    require(target_farm or not old["version"].startswith("3.12-farm-rc.1"),
            "Farm downgrade requires restoring the complete matched pre-Farm backup")
    # Forward updates only. RC4 cannot read an RC5 wallet above lifetime steps.
    target_rc5 = new["version"].startswith("3.12-community-rc.5")
    target_rc4 = new["version"].startswith("3.12-community-rc.4")
    require(target_farm or target_rc5 or (target_rc4 and not old["version"].startswith("3.12-community-rc.5")),
            "Unsupported target release or RC5 downgrade")
    require(old["table"] == new["table"] and old["boot"] == new["boot"],
            "Bootloader or partition change")
    require(flash[:len(old["boot"])] == old["boot"], "Installed bootloader differs")
    selection = select_slot(old["table"], flash[PARTITIONS:PARTITIONS+0x1000], flash[OTA:OTA+0x2000])
    offset = int(selection["offset"], 16)
    require(flash[offset:offset+len(old["data"])] == old["data"],
            "Selected installed image differs from exact source artifact")
    inspected = subprocess.run([str(inspector.resolve()), "--validate-pair",
                                str((backup/"nvs-save.bin").resolve()),
                                str((backup/"sdcard").resolve())], capture_output=True, text=True)
    require(inspected.returncode == 0 and f"OFFLINE PAIR ADMISSION=PASS mode={old['mode']}" in inspected.stdout,
            "Paired save failed native read-only admission or inspector mode differs")

    return manifest, flash, old, new, selection


def update(args, manifest, flash, old, new, selection):
    require(manifest.get("protocol") == 2 and manifest.get("holdForReset") is True,
            "Live update requires new hold-for-reset capture")
    require(args.confirm == "APP-ONLY" and args.port and args.esptool,
            "Write requires --confirm APP-ONLY, --port and --esptool")
    require(manifest["port"].casefold() == args.port.casefold(), "Backup port differs")
    offset = int(selection["offset"], 16)
    end = offset + int(selection["size"], 16)
    with tempfile.TemporaryDirectory(prefix="app-update-", dir=args.backup.parent) as temp:
        temp = Path(temp)
        command = [str(args.esptool.resolve()), "--chip", "esp32s3", "--port", args.port,
                   "--baud", "921600", "--before", "no-reset", "--after", "no-reset"]
        def invoke(*cmd):
            subprocess.run(command + list(map(str, cmd)), check=True, timeout=600)
        def read_flash(name):
            path = temp / name
            invoke("read-flash", "0", hex(FLASH_SIZE), path)
            return regular(path)
        current = read_flash("before.bin")
        # The backup includes both application slots. Preserve write evidence
        # permanently before calling esptool; a partial write must be visible.
        receipt = args.backup.parent / (args.backup.name + "-update.json")
        result = {**selection, "source": old["version"], "target": new["version"],
                  "sourceSha256": sha(old["data"]), "targetSha256": sha(new["data"]),
                  "backupSha256": sha(flash),
                  "pairedManifestSha256": sha(json.dumps(manifest, sort_keys=True).encode()),
                  "verified": False}
        recovering = getattr(args, "recover_partial", False)
        if recovering:
            require(read_json(receipt) == result, "Recovery receipt does not identify this exact backup and target")
            require(len(current) == FLASH_SIZE and current[:offset] == flash[:offset]
                    and current[end:] == flash[end:], "Protected flash changed; cannot recover this slot")
        else:
            require(current == flash, "Live flash has changed since the paired capture")
            with receipt.open("x", encoding="utf-8") as out:
                json.dump(result, out, indent=2)
                out.flush()
                os.fsync(out.fileno())
        image = temp / "application.bin"
        image.write_bytes(new["data"])
        if not recovering or current[offset:offset+len(new["data"])] != new["data"]:
            invoke("write-flash", hex(offset), image)
        after = read_flash("after.bin")
        require(len(after) == FLASH_SIZE and after[offset:offset+len(new["data"])] == new["data"]
                and after[:offset] == flash[:offset] and after[end:] == flash[end:],
                "POST-WRITE VERIFICATION FAILED; keep board in download mode")
        result["verified"] = True
        replacement = temp / "verified-receipt.json"
        with replacement.open("x", encoding="utf-8") as out:
            json.dump(result, out, indent=2)
            out.flush()
            os.fsync(out.fileno())
        replacement.replace(receipt)
        print("Application readback and every byte outside the selected slot verified. "
              "Device remains in download mode; runtime and SD freshness require controlled validation.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--backup", required=True, type=Path)
    parser.add_argument("--source", required=True, type=Path)
    parser.add_argument("--target", required=True, type=Path)
    parser.add_argument("--inspector", required=True, type=Path)
    parser.add_argument("--write", action="store_true")
    parser.add_argument("--recover-partial", action="store_true",
                        help="Retry only the exact target and slot recorded by an unverified receipt")
    parser.add_argument("--port")
    parser.add_argument("--esptool", type=Path)
    parser.add_argument("--confirm")
    args = parser.parse_args()
    if args.recover_partial and not args.write:
        parser.error("--recover-partial requires --write")
    try:
        manifest, flash, old, new, selection = plan(args.backup, args.source, args.target, args.inspector)
        print(json.dumps({**selection, "source": old["version"], "target": new["version"],
                          "sourceSha256": sha(old["data"]), "targetSha256": sha(new["data"])}))
        if args.write:
            update(args, manifest, flash, old, new, selection)
        else:
            print("Offline plan passed; no device opened. Save preservation is not established.")
    except (OSError, ValueError, KeyError, TypeError, subprocess.SubprocessError) as error:
        parser.exit(1, f"UPDATE STOPPED: {error}\n")


if __name__ == "__main__":
    main()
