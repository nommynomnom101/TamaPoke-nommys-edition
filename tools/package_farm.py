"""Produce local-only Farm candidates from two verified Arduino outputs. No upload."""
import argparse
import json
from pathlib import Path
import re
import subprocess
import sys
from zipfile import ZipFile, ZIP_DEFLATED

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools" / "recovery"))
from application_update import firmware, require, FQBN, sha
from check_public_candidate import PATTERNS

VERSION = "3.12-farm-rc.1"
PARTS = [(0, "TamaPoke.ino.bootloader.bin"), (0x8000, "TamaPoke.ino.partitions.bin"),
         (0xe000, "boot_app0.bin"), (0x10000, "TamaPoke.ino.bin")]


def git(*args):
    return subprocess.check_output(["git", *args], cwd=ROOT).decode().strip()


def verify_sources(build):
    """Arduino adds a #line directive to each staged source file."""
    inputs = {}
    for p in sorted(ROOT.iterdir()):
        if p.suffix not in (".cpp", ".h", ".ino"):
            continue
        stage = build / "sketch" / (p.name + (".cpp.merged" if p.suffix == ".ino" else ""))
        header, _, body = stage.read_bytes().partition(b"\n")
        data = p.read_bytes().replace(b"\r\n", b"\n").rstrip()
        require(header.startswith(b"#line 1 ") and body.replace(b"\r\n", b"\n").rstrip() == data,
                f"Arduino input differs from checkout: {p.name}")
        inputs[p.name] = sha(data)
    return inputs


def candidate(build, mode, revision, output, tide=None):
    info = firmware(build)
    version = VERSION + (f"-tide{tide}" if tide else "") + ("-personal" if mode == "Personal" else "")
    require(info["mode"] == mode and info["version"] == version, "Wrong candidate")
    inputs = verify_sources(build)
    args = (build / "flash_args").read_text().splitlines()
    require(args[0].strip() == "--flash-mode dio --flash-freq 80m --flash-size 16MB" and
            [(int(a, 0), b) for a, b in (s.split() for s in args[1:] if s.strip())] == PARTS,
            "Unexpected flash layout")
    files, images = {}, []
    for (offset, name), end in zip(PARTS, [0x8000, 0x9000, 0x10000, 0x310000]):
        data = (build / name).read_bytes()
        require(0 < len(data) <= end-offset, f"Invalid part length: {name}")
        if offset == 0xe000:
            require(sha(data) == "f94c5d786a7a8fab06ac5d10e33bf37711a6697636dc037559ea19cc410a17f0",
                    "OTA initializer mismatch")
        require(not any(re.search(pattern, data) for pattern in PATTERNS.values()),
                f"Candidate needs privacy review: {name}")
        files[name] = data
        images.append(dict(path=name, offset=offset, size=len(data), sha256=sha(data)))
    require(files["TamaPoke.ino.bin"] == info["data"] and
            files["TamaPoke.ino.bootloader.bin"] == info["boot"] and
            files["TamaPoke.ino.partitions.bin"] == info["table"], "Build changed during inspection")
    parts = [dict(path=i["path"], offset=i["offset"]) for i in images]
    manifest = dict(name=("TamaPoke Tide " if tide else "TamaPoke Farm ") + ("Standard" if mode == "Hybrid" else mode),
                    version=version, builds=[dict(chipFamily="ESP32-S3", parts=parts)])
    metadata = dict(version=version, mode=mode, revision=revision, fqbn=FQBN,
                    hardwareValidated=False, publicRelease=False, images=images,
                    appSlotBytes=0x300000, appFreeBytes=0x300000-len(info["data"]),
                    schema=dict(player=3, authorityIntent=3, farm=1), firmwareInputs=inputs)
    for name, content in [(f"manifest-{version}.json", manifest), ("candidate.json", metadata)]:
        files[name] = (json.dumps(content, indent=2) + "\n").encode()
    for name in ("LICENSE", "CREDITS.md", "docs/FARM.md", "docs/CONTROLLED-VALIDATION.md"):
        files[name] = (ROOT / name).read_bytes()
    files["docs/screens/farm-ready.png"] = (ROOT / "docs/screens/farm-ready.png").read_bytes()
    if tide:
        files["docs/TIDE.md"] = (ROOT / "docs/TIDE.md").read_bytes()
        if tide == 5:
            files["docs/TIDE5.md"] = (ROOT / "docs/TIDE5.md").read_bytes()
        if tide >= 4:
            files["docs/HOME18.md"] = (ROOT / "docs/HOME18.md").read_bytes()
        if tide >= 3:
            files["docs/TIDE3.md"] = (ROOT / "docs/TIDE3.md").read_bytes()
        if tide >= 2:
            files["docs/TIDE2.md"] = (ROOT / "docs/TIDE2.md").read_bytes()
    files["flash_args"] = (build / "flash_args").read_bytes()
    files["README.txt"] = (
        f"{manifest['name']} {version}\nLocal spare-board candidate. Hardware validation pending.\n"
        "The four-part manifest and flash_args are for a blank supported board only.\n"
        "Full layout installation changes the boot selection and can destroy progress.\n"
        "For an existing game use the paired application-only procedure in the source checkout.\n"
        "Keep a verified matching pre-Farm flash and card pair. RC5 cannot read Farm saves.\n"
        "See docs/FARM.md for controls, save compatibility and validation limits.\n"
        + ("Read docs/TIDE2.md for this battle revision and application-only precautions.\n" if tide==2 else "See docs/TIDE3.md for menu and update notes.\n" if tide==3 else "Read docs/HOME18.md before installing.\n" if tide==4 else "Read docs/TIDE5.md before installing.\n" if tide==5 else "")).encode()
    files["SHA256SUMS.txt"] = "".join(f"{sha(data)}  {name}\n" for name, data in files.items()).encode()
    folder = output / version
    folder.mkdir(parents=True, exist_ok=False)
    package = output / ("TamaPoke-" + version + ".zip")
    with ZipFile(package, "x", compression=ZIP_DEFLATED) as z:
        for name, data in files.items():
            path = folder / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
            z.write(path, name)
    with ZipFile(package) as z:
        require(z.testzip() is None and set(z.namelist()) == set(files) and
                all(z.read(name) == data for name, data in files.items()), "Archive check failed")
    print(version, "app", len(info["data"]), "free", metadata["appFreeBytes"], sha(info["data"]))
    return package


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for flag in ("hybrid", "personal", "output"):
        parser.add_argument("--" + flag, type=Path, required=True)
    parser.add_argument("--tide", nargs="?", const=1, type=int, choices=(1, 2, 3, 4, 5), help="Tide generation (default 1 when supplied)")
    args = parser.parse_args()
    require(not git("status", "--porcelain"), "Commit and verify the candidate first")
    revision = git("rev-parse", "HEAD")
    checksums = []
    for mode, path in [("Hybrid", args.hybrid), ("Personal", args.personal)]:
        pkg = candidate(path, mode, revision, args.output, args.tide)
        checksums.append(f"{sha(pkg.read_bytes())}  {pkg.name}\n")
    with (args.output / "SHA256SUMS.txt").open("x", encoding="utf8", newline="\n") as out:
        out.writelines(checksums)
    print("".join(checksums))


if __name__ == "__main__":
    main()
