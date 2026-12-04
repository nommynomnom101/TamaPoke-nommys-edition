"""Package only the four Hybrid images. Run from a clean public checkout."""
import hashlib
import json
import re
import shutil
import struct
import subprocess
import tarfile
from pathlib import Path

BUILD = Path("build/hybrid-rc-final-esp32")
SITE = Path("build/site")
SRC = Path("installer")
VERSION = "3.12-community-rc.1"
FQBN = "esp32:esp32:esp32s3:CDCOnBoot=cdc,FlashSize=16M,PSRAM=opi,PartitionScheme=app3M_fat9M_16MB"
# Reviewed limits. Take addresses and filenames from flash_args, reject drift.
PROFILE = [
    (0, "TamaPoke.ino.bootloader.bin", 0x8000),
    (0x8000, "TamaPoke.ino.partitions.bin", 0x9000),
    (0xe000, "boot_app0.bin", 0x10000),
    (0x10000, "TamaPoke.ino.bin", 0x310000),
]
LAYOUT = [
    ("nvs", 1, 2, 0x9000, 0x5000),
    ("otadata", 1, 0, 0xe000, 0x2000),
    ("app0", 0, 16, 0x10000, 0x300000),
    ("app1", 0, 17, 0x310000, 0x300000),
    ("ffat", 1, 0x81, 0x610000, 0x9e0000),
    ("coredump", 1, 3, 0xff0000, 0x10000),
]


def check(ok, reason):
    if not ok:
        raise ValueError(reason)


def sha(data):
    return hashlib.sha256(data).hexdigest()


def image(data):
    check(data[0] == 0xe9 and data[2:4] == b"\x02\x4f"
          and data[12:14] == b"\x09\x00" and data[23] == 1,
          "Expected ESP32-S3, DIO, 80 MHz, 16 MB and appended SHA-256")
    pos, xor = 24, 0xef
    for _ in range(data[1]):
        size = struct.unpack_from("<I", data, pos + 4)[0]
        pos += 8
        for b in data[pos:pos+size]:
            xor ^= b
        pos += size
    end = (pos // 16 + 1) * 16
    check(data[end-1] == xor and hashlib.sha256(data[:end]).digest() == data[end:],
          "Invalid image checksum, size or hash")


def partitions(data):
    entries = b"".join(struct.pack("<HBBII16sI", 0x50aa, t, sub, off, size, name.encode(), 0)
                       for name, t, sub, off, size in LAYOUT)
    trailer = b"\xeb\xeb" + b"\xff"*14 + hashlib.md5(entries).digest()
    check(data == (entries + trailer).ljust(3072, b"\xff"), "Unexpected partition table or MD5")
    rows = []
    for line in (BUILD / "partitions.csv").read_text().splitlines():
        if line.strip() and not line.strip().startswith("#"):
            name, _, _, offset, size, *_ = line.split(",")
            rows.append((name.strip(), int(offset, 0), int(size, 0)))
    check(rows == [(n, o, z) for n, _, _, o, z in LAYOUT], "CSV mismatch")


def verify():
    opts = json.loads((BUILD / "build.options.json").read_text())
    wrappers = ["esp_partition_write", "esp_partition_write_raw", "esp_partition_erase_range"]
    flags = ("compiler.cpp.extra_flags=-DTAMAPOKE_AUTHORITY_BOOT=1 -DTAMAPOKE_AUTHORITY_GAMEPLAY=1 "
             "-DTAMAPOKE_ESP32_HYBRID_WRITES=1 -fstack-usage,compiler.c.elf.extra_flags=-Wl,"
             + ",".join("--wrap=" + w for w in wrappers))
    check(opts["fqbn"] == FQBN and opts["customBuildProperties"] == flags
          and "3.3.12" in opts["hardwareFolders"], "Not the reviewed Hybrid profile")
    symbols = (BUILD / "TamaPoke.ino.map").read_text(encoding="utf-8")
    for w in wrappers:
        check(re.search(r"0x[0-9a-f]+\s+__wrap_" + w + r"\s", symbols), w)
    args = (BUILD / "flash_args").read_text().split()
    check(args[:6] == "--flash-mode dio --flash-freq 80m --flash-size 16MB".split()
          and len(args) == 14, "Unexpected flash_args")
    parts = []
    for (expected, filename, limit), addr, name in zip(PROFILE, args[6::2], args[7::2]):
        offset = int(addr, 0)
        check((offset, name) == (expected, filename), "Unexpected image or offset")
        data = (BUILD / name).read_bytes()
        check(0 < len(data) <= limit-offset and len(data) % 4 == 0, "Image out of bounds")
        if offset == 0x8000:
            partitions(data)
        elif offset == 0xe000:
            check(sha(data) == "f94c5d786a7a8fab06ac5d10e33bf37711a6697636dc037559ea19cc410a17f0",
                  "Unexpected OTA initializer")
        else:
            image(data)
        parts.append(dict(path=name, offset=offset, size=len(data), sha256=sha(data),
                          md5=hashlib.md5(data).hexdigest()))
    check(re.findall(rb"3\.12-community[^\0]*", data) == [VERSION.encode()]
          and f'#define FW_VERSION "{VERSION}"' in Path("TamaPoke.ino").read_text("utf-8"),
          "Wrong in-game version")
    return parts, flags


def vendor(parts):
    # Official standalone bundle. Refuse any change until the erase paths are re-audited.
    archive = Path("build/tools.tgz")
    check(sha(archive.read_bytes()) == "35681b4f1910a95f51a592ad9701f059ff60d2902ad94df9e1ad7ee59ab6b7ca",
          "Unexpected esp-web-tools@10.5.2 archive")
    out = SITE / "esp"
    out.mkdir()
    with tarfile.open(archive) as tar:
        for entry in tar:
            if entry.name == "package/LICENSE" or re.fullmatch(r"package/dist/web/[\w-]+\.js", entry.name):
                (out / Path(entry.name).name).write_bytes(tar.extractfile(entry).read())
    dialog, = out.glob("install-dialog-*.js")
    js = dialog.read_text("utf-8")

    def patch(before, after, count=1):
        nonlocal js
        check(js.count(before) == count, "ESP Web Tools integration drift: " + before)
        js = js.replace(before, after)

    patch('this._manifest.new_install_prompt_erase?this._state="ASK_ERASE":this._startInstall(!0)',
          'this._startInstall(!1)', 2)
    patch('if(0===this._manifest.new_install_improv_wait_time)',
          'if(true)')  # Never enter the Improv update/reset dashboard.
    patch('_startInstall(t){', '_startInstall(t){if(t!==false)throw Error("Erase blocked");')
    patch('async eraseFlash(){', 'async eraseFlash(){throw Error("Erase blocked");')
    patch('window.esploader=h,', '')
    patch('async writeFlash(t){', '''async writeFlash(t){
      if(location.hostname!=="127.0.0.1")throw Error("Hardware acceptance pending");
      await preflight(this,t,images);
      await this.writeCheckedImages(t);
      for(const item of images)
        if(await this.flashMd5sum(item.offset,item.size)!==item.md5)
          throw Error("Flash readback failed. Stop testing.");
    }async writeCheckedImages(t){''')
    dialog.write_text('// Modified for TamaPoke: blank-board check, no erase, local acceptance only.\n'
                      'import {preflight} from "../guard.mjs";\nconst images='
                      + json.dumps(parts) + ';\n' + js, encoding="utf-8")


def main():
    revision = subprocess.check_output(["git", "rev-parse", "HEAD"], text=True).strip()
    check(not subprocess.check_output(["git", "status", "--porcelain"]), "Dirty checkout")
    parts, flags = verify()
    SITE.mkdir()
    for p in parts:
        data = (BUILD / p["path"]).read_bytes()
        check(not re.search(rb"(?i)[a-z]:[\\/]users[\\/]", data), "Local user path in firmware")
        p["path"] = p["sha256"][:16] + "-" + p["path"]
        (SITE / p["path"]).write_bytes(data)
    manifest = dict(name="TamaPoke nommys edition", version=VERSION+"+"+revision,
                    new_install_prompt_erase=True, new_install_improv_wait_time=0,
                    builds=[dict(chipFamily="ESP32-S3", parts=[
                        dict(path=p["path"], offset=p["offset"]) for p in parts])])
    metadata = dict(version=VERSION, revision=revision, mode="Hybrid", fqbn=FQBN, flags=flags,
                    flash_args=(BUILD / "flash_args").read_text(), images=parts,
                    partitions=[dict(name=n,offset=o,size=z) for n,_,_,o,z in LAYOUT])
    for name, obj in [("manifest", manifest), ("build", metadata)]:
        (SITE / (name+".json")).write_text(json.dumps(obj, indent=2)+"\n")
    vendor(parts)
    for file in ["style.css", "page.mjs", "guard.mjs", "egg.svg"]:
        shutil.copy(SRC / file, SITE)
    for file in ["LICENSE", "CREDITS.md", "docs/LICENSING.md"]:
        shutil.copy(file, SITE)
    html = (SRC / "index.html").read_text("utf-8")
    (SITE/"index.html").write_text(html.replace("@VERSION@", VERSION).replace("@SHA@", revision)
                                  .replace("@SHORT@", revision[:10]), encoding="utf-8")
    sums = "".join(f"{sha(p.read_bytes())}  {p.relative_to(SITE).as_posix()}\n"
                   for p in sorted(SITE.rglob("*")) if p.is_file())
    (SITE/"SHA256SUMS.txt").write_text(sums)
    print(json.dumps(metadata, indent=2))


if __name__ == "__main__":
    main()
