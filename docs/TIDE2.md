# Tide 2 • battle revision for local review

The Standard application is 3.12-farm-rc.1-tide2. Personal uses the same version with the -personal suffix. Both descend from Tide 1 at ebd0a451691be6264c64cfd24dbcc76040b565b9, retained on recovery/tide-1 and codex/tide. The SWIPE-RC1 checkpoint remains at fe83e78 on recovery/pre-tide. These are local candidates. No hardware installation or public upload was performed.

## What changed

The battle renderer draws a dedicated field above the command panel. The distant opponent stands at (310,146) and the foreground player at (108,246) on the 466 × 466 display. The near island continues under the panel at y = 254. The last resting sprite rows are 145 and 245. The two shadows are painted into the field. Entry, fainting, attacks and hit motion retain their offsets. Idle packed artwork retains its animation baseline. The renderer now accounts for bottom padding in built-in and thumbnail artwork, aligns numbered plates by their bottom edge and samples the last occupied row of oversized packed frames.

Wild encounters, regular battles and gym leaders share the battle renderer. Home retains Tide 1's scenic drawings. Explore remains a region and difficulty selector and transitions into the wild battle renderer. The Mart, controls, economy, Farm, storage and encounter rules are unchanged. No new SD files are required.

## Original artwork

The composition follows the foreground and far-side staging described in the [Emerald manual battle illustrations](https://www.videogamemanual.com/gba/Pokemon%20-%20Emerald%20Version%20%28USA%29.pdf#page=24). Direct screenshot retrieval was unavailable. No image, tile, palette or binary was taken from the game. All field artwork comes from the original coordinate drawings and independently selected palettes in tools/draw_battlefields.py.

The editable tools/art/battlefields.png sheet is 466 × 762. Each 233 × 127 cell is drawn at twice its authored dimensions. Columns are day and night, with night before 06:00 and from 20:00. Rows follow the foe's biome ID.

| ID | Distant layer | Ground |
| --- | --- | --- |
| 0 | Rolling hedges | Short turf, bright grass lip |
| 1 | Palm silhouettes | Sand shoals, foam and shallow water |
| 2 | Trunks and overhanging leaves | Soil bordered by roots |
| 3 | Ash plume and muted cone | Dark stone, ember cracks |
| 4 | Layered bluffs | Compacted ochre, broken slabs |
| 5 | Snowy ridges | Pale ice, blue crystal clusters |

The packer maps opaque pixels to RGB565 and verifies each scanline by expanding its encoded spans. Each 16-bit span stores its length in the upper byte and palette index below. The 15,025 spans and 182 palette entries use 30,414 bytes excluding tables and alignment. The battle renderer issues 1,104–1,492 horizontal fills per frame, down from Tide 1's 1,777–4,980. It draws directly to the existing canvas. These counts do not measure physical frame time.

## Reproduce

From the checkout, use Python with Pillow. The first command replaces the field PNG from source. The second regenerates the packed sheets and reference hashes. Use the existing x64 Visual Studio developer shell and local SDL SDK for the native commands.

```powershell
python tools/draw_battlefields.py
python tools/pack_embedded_art.py
python tools/pack_embedded_art.py --check
python tools/generate_preview_assets.py --check
$env:TAMA_NATIVE_DIR = 'tide-two'
python tools/emu/tests/run-windows.py hybrid --sdl-sdk ../../phase0b-sdl/SDL2-2.28.2
python tools/emu/tests/run-windows.py hybrid --personal --sdl-sdk ../../phase0b-sdl/SDL2-2.28.2
python tools/tide_gallery.py build/tide-two
python tools/field_probes.py
python tools/field_review.py
```

The comparison needs the preserved build/tide-after native runs from Tide 1. Outputs are in build/tide2-review. The galleries pair each day with its night version, two biomes per row. Route sheets show day and night home, Explore, an Explore encounter, Gyms, a gym battle, Mart and a successful purchase.

## Verification record

- Both editions passed native gameplay (478 Standard and 488 Personal checks), power (three per edition), art upload (one each) and 60 SDL loop iterations. Tests include save admission, transaction recovery and Farm navigation.
- 48 no-pack emulator captures across the two editions cover each regular and wild scene. The reviewer checks RGB565 samples and the final occupied scanline against the new field, then compares HP panel interiors and the entire control area against Tide 1.
- 120 additional wild captures exercise all 12 fields in both editions with 12, 32, 64 and 128 pixel synthetic TPK2 fixtures and 40 pixel thumbnail-only fixtures. The 32 and 40 pixel fixtures include transparent bottom padding. Synthetic fixtures do not establish compatibility with every third-party animation.
- Ten nonbattle frames per edition matched Tide 1 byte for byte, including the home, Explore, Gyms and shop flows. Seventeen of eighteen initial Farm frames matched. The Personal growing frame had a different 420 ms animation phase. Repeated captures reproduced its exact Tide 2 hash on Tide 1. Farm source and regression cases have no diff.
- Physical refresh rate, real card behavior, link play, active OTA slot and installed edition remain unverified.

## Firmware and installer handoff

Use ESP32 core 3.3.12 and clean, dedicated output directories. For subsequent compiles only, the build script supports -ReuseBuildDirectory. Package from a clean commit into an unused destination.

```powershell
./tools/build-esp32.ps1 -Mode Hybrid -BuildDirectory build/tide2-Hybrid
./tools/build-esp32.ps1 -Mode Personal -BuildDirectory build/tide2-Personal
python tools/package_farm.py --tide 2 --hybrid build/tide2-Hybrid --personal build/tide2-Personal --output build/tide2-release
```

The four-part manifest and flash_args in each ZIP are for a blank supported spare board only. Verify SHA256SUMS.txt after extraction and keep the four parts together. A full layout install can destroy existing progress.

For an existing board, use the original build/tide2-Hybrid or build/tide2-Personal directory and the matching TamaPoke.ino.bin only after the separate application-only checks. Confirm the installed edition, exact source image, current paired flash and card backup, bootloader, partition table and active OTA selection using tools/recovery/application_update.py in its offline planning mode. The historical flash-only backup cannot establish the current card state. Slot 0 starts at 0x10000 and slot 1 at 0x310000, each 0x300000 bytes. Never infer the active slot from the blank-board manifest. Preserve NVS, OTA selection, bootloader, partition table, other application slot and SD contents. See [Controlled validation](CONTROLLED-VALIDATION.md).
