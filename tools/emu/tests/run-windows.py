"""Build and run the firmware's native tests from an x64 MSVC Developer PowerShell."""

from argparse import ArgumentParser
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import json


ROOT = Path(__file__).resolve().parents[3]
EMU = ROOT / "tools" / "emu"
TESTS = EMU / "tests"
SIM_SD = TESTS / "sim_sd"
CORE = (
    "gbsynth pet i18n party battle link save wild collection_codec collection_migration_codec "
    "transfer pokemon_snapshot_codec pet_snapshot pokemon_checkpoint checkpoint_wire "
    "player_checkpoint save_authority legacy_save save_clock"
).split()
SKETCH = ["sketch", "host_impl", "font", "clock"]
STORAGE = ["collection", "collection_migration", "save_ownership"]
RECOVERY = ["recovery_test", "ownership_test"]
SKETCH_TESTS = {
    "boot_test", "touch_test", "flush_test", "joy_test", "anim_test", "swipe_test",
    "lan_test", "console_test", "hit_test", "starter_test", "release_test", "gameplay_save_test",
}


def extract_test_art(destination):
    """Create original synthetic fixtures; no downloaded artwork is used."""
    import importlib.util
    spec = importlib.util.spec_from_file_location("preview_assets", ROOT / "tools/generate_preview_assets.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    module.fixtures(destination)


class NativeRun:
    def __init__(self, args):
        self.args = args
        self.boot = args.mode != "legacy"
        self.hybrid = args.mode == "hybrid"
        batch = os.getenv("TAMA_NATIVE_DIR", "")
        if batch and not re.fullmatch(r"[a-zA-Z0-9_-]+", batch):
            raise ValueError("TAMA_NATIVE_DIR must be a single directory name")
        self.out = ROOT / "build" / batch / f"windows-native-{args.mode}{'-personal' if args.personal else ''}"
        self.out.mkdir(parents=True, exist_ok=True)
        self.tests = [source for source in sorted(TESTS.glob("*_test.cpp")) if self.includes(source.stem)]
        sprites = args.sprites.resolve() if args.sprites else self.out / "mons"
        if args.sprites is None and any(test.stem == "sprite_test" for test in self.tests):
            extract_test_art(sprites)
        config = self.out / "test_config.h"
        config.write_text(f'#define SPRITE_DIR "{sprites.as_posix()}"\n#include "authority_config.h"\n', encoding="utf-8")
        subprocess.run([sys.executable, str(EMU / "genproto.py"), str(ROOT / "TamaPoke.ino")],
                       cwd=self.out, check=True)
        (self.out / "sketch.cpp").write_bytes(b'#include "proto.h"\n' + (ROOT / "TamaPoke.ino").read_bytes())
        self.flags = ["cl.exe", "/nologo", "/W0", "/utf-8", "/EHsc", "/std:c++17", "/O1", "/c",
                      "/DNOMINMAX", f"/I{EMU}", f"/I{TESTS}", f"/I{ROOT}", f"/I{self.out}", f"/FI{config}",
                      f"/DTAMAPOKE_AUTHORITY_BOOT={int(self.boot)}",
                      f"/DTAMAPOKE_AUTHORITY_GAMEPLAY={int(self.hybrid)}"]
        if args.personal:
            self.flags.append('/DTAMAPOKE_PERSONAL_TEST=1')

    def includes(self, name):
        if name != "power_policy_test" and (name in {"gameplay_save_test", "art_upload_test"}) != self.hybrid:
            return False
        if self.boot and not self.hybrid and name in SKETCH_TESTS and name != "boot_test":
            return False
        return not self.args.suite or any(pattern in name for pattern in self.args.suite)

    def logged(self, cmd, filename, cwd=None):
        result = subprocess.run(cmd, cwd=cwd or self.out, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        (self.out / filename).write_bytes(result.stdout)
        if result.returncode:
            output = result.stdout.decode(errors="replace")
            print("\n".join(output.splitlines()[-45:]), flush=True)
        return result.returncode == 0

    def compile(self, source, recovery=False, includes=()):
        name = ("recovery_" if recovery else "") + source.stem
        if self.args.personal and source.parent == TESTS:
            # Run the same gameplay scenarios against the selected storage.
            # Only fixture namespace/path literals change; production sources
            # are always compiled directly and never rewritten by this runner.
            fixture = source.read_text(encoding='utf-8').replace('"tamapoke"', 'TAMAPOKE_SAVE_NAMESPACE')
            fixture = re.sub(r'"(/collection[^"\n]*)"',
                             lambda m: 'TAMAPOKE_COLLECTION_ROOT "' + m[1][11:] + '"', fixture)
            fixture = fixture.replace('"collection"', '"tp-personal1"')
            source = self.out / source.name
            source.write_text(fixture, encoding='utf-8')
        flags = self.flags + list(includes)
        if self.boot or recovery or source.stem in {*STORAGE, "collection_sd_test", "boot_test"}:
            flags.append(f"/I{SIM_SD}")
        if recovery:
            flags.append("/DTAMAPOKE_HOST_RECOVERY=1")
        return self.logged([*flags, str(source), f"/Fo{name}.obj"], f"{name}.compile.log")

    def run_test(self, source):
        name = source.stem
        test_obj = name
        objects = [*CORE, "collection_stub"]
        if name == "transfer_test":
            objects = CORE
        elif name in {"boot_test", "collection_sd_test"}:
            objects = [*CORE, *STORAGE]
            if name == "boot_test":
                objects += SKETCH
                if self.boot:
                    objects.append("boot_authority")
        elif name == "gameplay_save_test":
            objects = [*CORE, *STORAGE, *SKETCH[:-1], "boot_authority", "gameplay_save", "ownership", "pedometer"]
        elif name == "synth_test":
            objects = ["gbsynth"]
        elif name in {"sd_backup_test", "power_policy_test", "art_upload_test"}:
            objects = []
        elif name == "sprite_test":
            objects += ["host_impl", "font"]
        elif name in SKETCH_TESTS:
            objects += SKETCH
        if name in RECOVERY:
            objects = [f"recovery_{obj}" for obj in [*CORE, *STORAGE, "ownership"]]
            test_obj = f"recovery_{name}"
        binary = self.out / f"{name}.exe"
        cmd = ["link.exe", "/nologo", f"/OUT:{binary}", f"{test_obj}.obj", *(f"{n}.obj" for n in objects)]
        if not self.logged(cmd, f"{name}.link.log"):
            return False
        with tempfile.TemporaryDirectory(dir=self.out) as fixture:
            passed = self.logged([str(binary)], f"{name}.run.log", fixture)
            if passed and name == "gameplay_save_test":
                if not self.args.personal:
                    case = Path(fixture) / 'cold-egg'
                    case.mkdir()
                    for boot in range(5):
                        if passed:
                            mode = '--cold-egg-produce' if boot == 0 else '--cold-egg-boot'
                            passed = self.logged([str(binary), mode], f'cold-egg-{boot}.run.log', case)
                if not self.args.personal:
                    for kind in ("--legacy-fresh-touch", "--mismatch-fresh-touch"):
                        case = Path(fixture) / kind[2:]
                        case.mkdir()
                        if passed:
                            passed = self.logged([str(binary), kind], f"{kind[2:]}.run.log", case)
                for kind in ("--legacy-touch", "--cold-produce", "--cold-produce-matched"):
                    case = Path(fixture) / kind[2:]
                    case.mkdir()
                    if passed:
                        passed = self.logged([str(binary), kind], f"{kind[2:]}.run.log", case)
                    if kind != "--legacy-touch":
                        for boot in range(4):
                            if passed:
                                passed = self.logged([str(binary), "--cold-boot"],
                                                     f"{kind[2:]}-{boot}.run.log", case)
                        for operation in ("--cold-cut", "--cold-recover", "--cold-boot"):
                            if passed:
                                passed = self.logged([str(binary), operation],
                                                     f"{kind[2:]}-{operation[2:]}.run.log", case)
        print(f"{'PASS' if passed else 'FAIL'} {name}", flush=True)
        return passed

    def sdl_smoke(self, sdk):
        lib = sdk / "lib" / "x64"
        shutil.copyfile(lib / "SDL2.dll", self.out / "SDL2.dll")
        if not all(self.compile(EMU / f"{name}.cpp", includes=[f"/I{sdk / 'include'}"])
                   for name in ("main_sdl", "wavout")):
            return False
        objects = [*CORE, *SKETCH, "main_sdl", "wavout"]
        if self.boot:
            objects += [*STORAGE, "boot_authority"]
        else:
            objects.append("collection_stub")
        if self.hybrid:
            objects += ["gameplay_save", "ownership", "pedometer"]
        binary = self.out / "tamapoke-emu.exe"
        if not self.logged(["link.exe", "/nologo", "/SUBSYSTEM:CONSOLE", f"/OUT:{binary}",
                            *(f"{n}.obj" for n in objects), str(lib / "SDL2main.lib"),
                            str(lib / "SDL2.lib"), "shell32.lib"], "sdl.link.log"):
            return False
        shots = ["starter", "gameplay", "mart", "menu", "clock", "box", "explore", "gyms", "ladder", "battle-art", "trial-art", "recovery", "home-level", "battle-level", "battle-reward", "training-max", "battle-switch-2", "farm-empty", "farm-partial", "farm-growing", "farm-ready", "farm-crew", "farm-seeds", "farm-plot", "farm-basket", "farm-away", "party-hub", "terminal-team", "terminal-box", "terminal-next", *[f"portrait-{i}" for i in range(8)]] if self.hybrid else ["main" if self.boot else "starter"]
        with tempfile.TemporaryDirectory(dir=self.out) as fixture:
            root = Path(fixture)
            card = root / "sd"
            card.mkdir()
            options = [] if self.hybrid else ["--save", str(root / "fixture.nvs"), "--sd", str(card)]
            images = []
            for shot in shots:
                name = self.out / f"{shot}.ppm"
                if not self.logged([str(binary), *options, "--shot", shot, "--out", str(name)],
                                   f"sdl-{shot}.run.log", root):
                    return False
                images.append(name.read_bytes())
            if len(set(images)) != len(images):
                print("SDL screens rendered identical frames", flush=True)
                return False
            try:
                loop = subprocess.run([str(binary), *options, "--frames", "60"], cwd=root, timeout=20,
                                      env={**os.environ, "SDL_VIDEODRIVER": "dummy", "SDL_AUDIODRIVER": "dummy"})
            except subprocess.TimeoutExpired:
                return False
            if self.boot and not self.hybrid and ((root / "fixture.nvs").exists() or (card / "collection").exists()):
                print("SDL authority preview wrote to the fixture", flush=True)
                return False
            return loop.returncode == 0

    def run(self):
        host_sources = ["host_impl", "font", "clock", "collection_stub"]
        sources = [*(ROOT / f"{n}.cpp" for n in [*CORE, *STORAGE]),
                   *(EMU / f"{n}.cpp" for n in host_sources), self.out / "sketch.cpp"]
        if self.boot:
            sources.append(ROOT / "boot_authority.cpp")
        if self.hybrid:
            sources += [ROOT / f"{n}.cpp" for n in ("gameplay_save", "ownership", "pedometer")]
        with ThreadPoolExecutor(max_workers=self.args.jobs) as workers:
            regular = sources + [source for source in self.tests if source.stem not in RECOVERY]
            if not all(list(workers.map(self.compile, regular))):
                return False
            recovery = [source for source in self.tests if source.stem in RECOVERY]
            if recovery:
                recovery += [ROOT / f"{n}.cpp" for n in [*CORE, *STORAGE, "ownership"]]
                if not all(list(workers.map(lambda source: self.compile(source, recovery=True), recovery))):
                    return False
            passed = list(workers.map(self.run_test, self.tests))
        print(f"suites passed: {sum(passed)}, failed: {len(passed) - sum(passed)}", flush=True)
        (self.out / 'test-summary.json').write_text(json.dumps({
            'mode': self.args.mode, 'passed': sum(passed), 'failed': len(passed) - sum(passed),
            'suites': {source.stem: ok for source, ok in zip(self.tests, passed)}}, indent=2))
        return bool(passed) and all(passed) and (not self.args.sdl_sdk or self.sdl_smoke(self.args.sdl_sdk.resolve()))


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("mode", choices=["legacy", "preview", "hybrid"])
    parser.add_argument('--personal', action='store_true', help='Isolated personal hybrid storage configuration')
    parser.add_argument("--suite", action="append", help="Only names containing one of these fragments")
    parser.add_argument("--sprites", type=Path, help="Existing emulator sprite fixture directory")
    parser.add_argument("--sdl-sdk", type=Path, help="SDL2 VC SDK root for an additional SDL smoke run")
    parser.add_argument("--jobs", type=int, default=8)
    args = parser.parse_args()
    if args.personal and args.mode != 'hybrid':
        parser.error('--personal requires hybrid')
    if not shutil.which("cl.exe") or not shutil.which("link.exe"):
        parser.error("Run from an x64 MSVC Developer PowerShell with cl.exe and link.exe on PATH")
    return 0 if NativeRun(args).run() else 1


if __name__ == "__main__":
    raise SystemExit(main())
