"""Package only the four Hybrid images. Run from a clean public checkout."""
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess
import base64
from pathlib import Path

BUILD = Path("build/hybrid-rc-final-esp32")
SITE = Path("build/site")
SRC = Path("installer")
VERSION = "3.12-farm-rc.1-tide4"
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
    profile = os.environ.get("USERPROFILE" if os.name == "nt" else "HOME")
    check(profile, "Local profile required to verify the compiler path map")
    path_map = f'"-ffile-prefix-map={profile}=/build-profile"'
    actual_flags = flags.replace(",compiler.c.elf.extra_flags=", f" {path_map},compiler.c.elf.extra_flags=")
    actual_flags += f",compiler.c.extra_flags={path_map}"
    check(opts["fqbn"] == FQBN and opts["customBuildProperties"] == actual_flags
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
        check(not re.search(rb"(?i)[a-z]:[\\/]users[\\/]|/(?:users|home)/[^/\x00]+/", data),
              "Local user path in firmware")
        if offset == 0x8000:
            partitions(data)
        elif offset == 0xe000:
            check(sha(data) == "f94c5d786a7a8fab06ac5d10e33bf37711a6697636dc037559ea19cc410a17f0",
                  "Unexpected OTA initializer")
        else:
            image(data)
        parts.append(dict(path=name, offset=offset, size=len(data), sha256=sha(data),
                          md5=hashlib.md5(data).hexdigest()))
    check(re.findall(rb"3\.12-farm[^\0]*", data) == [VERSION.encode()]
          and f'#define FW_VERSION "{VERSION}"' in Path("TamaPoke.ino").read_text("utf-8"),
          "Wrong in-game version")
    return parts, flags


def bundle(name):
    out = SITE / (name + ".js")
    subprocess.run(["node", "installer/bundle.cjs", str(out), f"installer/{name}.mjs"], check=True)
    digest = hashlib.sha256(out.read_bytes()).digest()
    out = out.rename(SITE / (digest.hex()[:16] + "-" + name + ".js"))
    integrity = "sha256-" + base64.b64encode(digest).decode()
    return out.name, integrity


def licenses():
    # Retain the third-party notices alongside the self-hosted browser code.
    notices = []
    modules = Path("build/node_modules")
    for dep in json.loads((SRC/"package-lock.json").read_text())["packages"]:
        if dep and "esbuild" not in dep:
            for f in sorted((modules.parent / dep).iterdir()):
                if f.is_file() and f.name.lower().startswith(("license", "notice", "copying")):
                    notices.append(f"--- {dep}/{f.name} ---\n" + f.read_text("utf-8"))
    (SITE/"browser-licenses.txt").write_text("\n".join(notices), encoding="utf-8")


def catalog():
    origin = SRC / "catalog"
    dest = SITE / "catalog"
    dest.mkdir()
    raw = (origin / "index.json").read_bytes()
    index = json.loads(raw)
    (dest / "index.json").write_bytes(raw)
    source = "https://github.com/PMDCollab/SpriteCollab/tree/" + index["revision"]
    credits = ["Artist credits for browser-converted TPK2 animations and Idle thumbnails",
               "Original sheets and contributor agreements: " + source,
               "Terms: " + source + "/license_history",
               "CC BY-NC 4.0: https://creativecommons.org/licenses/by-nc/4.0/",
               "Character rights belong to their respective owners. Use noncommercially and retain credits."]
    for region in index["regions"]:
        name = region["file"]
        check(re.fullmatch(r"[a-z]+-[0-9a-f]{12}\.json", name), "Invalid catalog filename")
        data = (origin / name).read_bytes()
        check(sha(data) == region["hash"], "Catalog digest mismatch")
        rows = json.loads(data)
        check(len(rows) == region["normal"] + region["shiny"], "Coverage mismatch")
        for r in rows:
            label = ("ps" if r["shiny"] else "p") + str(r["dex"]).zfill(3) + ".bin"
            credits.append(label + "  " + source + "/sprite/" + r["folder"] + "  " +
                           ", ".join(f"{artist} ({terms})" for artist, terms in r["credits"]))
        (dest / name).write_bytes(data)
    (dest / "credits.txt").write_text("\n".join(credits) + "\n", encoding="utf-8")
    return sha(raw)


def main():
    revision = subprocess.check_output(["git", "rev-parse", "HEAD"], text=True).strip()
    check(not subprocess.check_output(["git", "status", "--porcelain"]), "Dirty checkout")
    parts, flags = verify()
    # CI also compiles from source. Serve the hardware-reviewed bytes even
    # when the Linux compiler embeds different build metadata.
    reviewed = Path("build/reviewed-standard.bin")
    if reviewed.exists():
        locked = json.loads((SRC / "standard.json").read_text())
        check(locked["version"] == VERSION, "Stale release lock")
        check(sha(reviewed.read_bytes()) == locked["sha256"], "Unreviewed release application")
        shutil.copyfile(reviewed, BUILD / "TamaPoke.ino.bin")
        parts, flags = verify()
    check(parts[-1]["sha256"] == json.loads((SRC / "standard.json").read_text())["sha256"],
          "Standard application differs from the reviewed device candidate")
    publish(revision, parts, flags)


def publish(revision, parts, flags):
    SITE.mkdir()
    for p in parts:
        data = (BUILD / p["path"]).read_bytes()
        check(sha(data) == p["sha256"], "Image changed during packaging")
        p["path"] = p["sha256"][:16] + "-" + p["path"]
        (SITE / p["path"]).write_bytes(data)
    manifest = dict(name="TamaPoke nommys edition", version=VERSION+"+"+revision,
                    new_install_prompt_erase=True, new_install_improv_wait_time=0,
                    builds=[dict(chipFamily="ESP32-S3", parts=[
                        dict(path=p["path"], offset=p["offset"]) for p in parts])])
    metadata = dict(version=VERSION, revision=revision, mode="Hybrid", fqbn=FQBN, flags=flags,
                    pathRemapping="C/C++ -ffile-prefix-map=<local-profile>=/build-profile",
                    flash_args=(BUILD / "flash_args").read_text(), images=parts,
                    partitions=[dict(name=n,offset=o,size=z) for n,_,_,o,z in LAYOUT])
    for name, obj in [("manifest", manifest), ("build", metadata)]:
        (SITE / (name+".json")).write_text(json.dumps(obj, indent=2)+"\n")
    script, integrity = bundle("page")
    sprites, sprite_sri = bundle("sprites")
    catalog_hash = catalog()
    licenses()
    for file in ["style.css", "egg.svg"]:
        shutil.copy(SRC / file, SITE)
    for file in ["LICENSE", "CREDITS.md", "docs/LICENSING.md"]:
        shutil.copy(file, SITE)
    html = (SRC / "index.html").read_text("utf-8")
    html = html.replace("@SPRITES@", sprites).replace("@SPRITES_SRI@", sprite_sri).replace("@CATALOG@", catalog_hash)
    for name in ("manifest", "build"):
        html = html.replace("@" + name.upper() + "@", sha((SITE / (name + ".json")).read_bytes()))
    html = html.replace("@SCRIPT@", script).replace("@INTEGRITY@", integrity)
    (SITE/"index.html").write_text(html.replace("@VERSION@", VERSION).replace("@SHA@", revision)
                                  .replace("@SHORT@", revision[:10]), encoding="utf-8")
    sums = "".join(f"{sha(p.read_bytes())}  {p.relative_to(SITE).as_posix()}\n"
                   for p in sorted(SITE.rglob("*")) if p.is_file())
    (SITE/"SHA256SUMS.txt").write_text(sums)
    print(json.dumps(metadata, indent=2))


if __name__ == "__main__":
    main()
