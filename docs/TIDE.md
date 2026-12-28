# TamaPoke Tide 1 • local candidate

Tide 1 builds on SWIPE-RC1 at fe83e78. Standard is 3.12-farm-rc.1-tide1 and Personal is 3.12-farm-rc.1-tide1-personal. No public deployment or physical validation is included.

## Player changes

The home habitat and battles share six environments with individual daytime and nighttime designs. The status band stays clear, and the battle sky reaches the bezel. Home uses static landscape art in place of the old moving clouds and water glints. Snow still falls. The minigame retains its simple high-contrast playfield and the existing 25 fps drawing path. Explore, regional ladders and gym selectors still use the same menu layouts. Their battles use the new environments.

Swipe right twice from Home to shop. A clerk, register and merchandise shelves surround the purchasing panel. Read the price and owned count on the right of each row. Tap a row and confirm one purchase or cancel it. The Bag tab switches views. Use the arrows for more products and the bottom control to return to Battles. Prices, page size, hit areas, save format, item limits and player progression are unchanged.

Optional pack combatants now fit inside dedicated battle bounds. Oversized frames are sampled directly from the source into the existing canvas. This can reduce fine detail. Built-in sprites and numbered fallback plates remain available. There are no new required SD assets. The existing writable gameplay card requirement still applies.

## Art sources and packing

All new artwork was drawn for this project with Pillow integer primitives and seeded placement in `tools/tide_art.py`. No imported tiles, character art or store layouts are used by the generator. The prior editable sheet and firmware arrays are retained on `recovery/pre-tide`.

| Source in tools/art | Contents | Firmware |
| --- | --- | --- |
| landscapes.png | 480 × 672, day left and night right, 240 × 112 per cell | backs.h, BACKS[6][2] |
| mart.png | 233 × 180, clerk and checkout above a tiled aisle | mart_art.h, MART_ART[0] |
| hashes.json | SHA-256 for sheets and generated headers, including unchanged artwork | Verification only |

Rows in order show the fenced meadow, palm coast, root-lined forest, ash cone, rope crossing and ice pass. Night uses separate palettes and details including insects, reflected moonlight, luminous fungi and embers. Day starts at 06:00 and night at 20:00. Sleeping also selects night at home.

From the checkout with Python and Pillow installed, run the following commands. The first redraws both sheets, replacing manual PNG edits. Skip it when packing deliberate sheet edits and update the generator before the next redraw.

```powershell
python tools/tide_art.py
python tools/pack_embedded_art.py
python tools/pack_embedded_art.py --check
python tools/generate_preview_assets.py --check
```

Packing uses a byte index into each cell's RGB565 palette, reserving 255 for transparency and rejecting transparency in these opaque scenes. Landscapes use 14–26 colors per cell. The Mart uses 16 colors and 41,940 index bytes. The renderer doubles each axis. Battle art starts at x = −7, y = 30, with a 30-pixel cap. Home starts at y = 110 and the bottom panel covers its lower edge. Mart starts at the origin. The display is a 466 × 466 circle. The existing PSRAM canvas holds 434,312 RGB565 bytes. No second framebuffer or runtime image decompressor is required.

The previous scenes took 626–1,520 horizontal runs per frame. Tide takes 1,777–4,980 and the static shop takes 6,520. This increases draw calls. Check home animation and battle transitions on hardware, particularly in the forest. Host smoke results do not establish board refresh rate, power use or available PSRAM.

## Native verification

Run in an x64 Visual Studio developer shell. The SDL path below uses the existing local SDK. Each headless shot uses a simulated save and isolated storage.

```powershell
$env:TAMA_NATIVE_DIR = 'tide-after'
python tools/emu/tests/run-windows.py hybrid --sdl-sdk ../../phase0b-sdl/SDL2-2.28.2
python tools/emu/tests/run-windows.py hybrid --personal --sdl-sdk ../../phase0b-sdl/SDL2-2.28.2
python tools/tide_gallery.py build/tide-after
python tools/tide_packs.py build/tide-after
python tools/tide_review.py
python tools/tide_timing.py ../../phase0b-sdl/SDL2-2.28.2
```

The final comparison needs the retained `build/tide-before` captures from fe83e78 with the emulator probes. It checks nine Farm frame hashes per edition, the lower control area for every wild and regular battle, and distinct frames for every environment. See `build/tide-review` for native galleries, a 3× enlargement and results. The pack fixtures are synthetic 12, 64 and 128 pixel squares. They test bounds and loading without redistributing any optional pack. Actual pack coverage, live link play and physical timing remain unverified.

### Results on December 28

Both native runs passed the gameplay suite (478 Standard and 488 Personal checks), three power checks and the art upload check, plus 60 SDL loop iterations each. Home → Battles → Mart showed $2,400 before buying and $2,200 after buying a $200 ball, with the stack going from five to six. A zero balance produced the insufficient-funds notice. The suites cover cancellation, an interrupted purchase, saving, inventory updates, Collection ownership and Farm navigation. Real route taps opened a gym leader and an Explore encounter. Forced biome probes cover all 12 regular and 12 wild backgrounds per edition.

The Farm headers and tests have no source changes. Seventeen of eighteen initial comparisons were byte-identical. The Standard ready animation uses a 420 ms phase. Six additional paired captures matched byte for byte. Both original captures and repeat hashes are retained.

On the Windows host during compilation, median per-render times across five batches of 100 Standard frames were 1.10 → 0.94 ms for Home and 1.78 → 2.11 ms for the Mart. The four sampled battles ranged from 1.58–1.68 ms before and 1.52–1.60 ms after. Measurements include host scheduling variation. The timing probe requires the native object files from both runs and can be regenerated before reclaiming compiler intermediates.

## Local firmware and installation

Use ESP32 core 3.3.12 with 16 MiB flash, OPI PSRAM and the original app3M_fat9M_16MB layout. From a clean committed checkout use fresh build paths, or add `-ReuseBuildDirectory` only for the dedicated Tide build paths. Choose a new empty package destination on every export.

```powershell
./tools/build-esp32.ps1 -Mode Hybrid -BuildDirectory build/tide-Hybrid
./tools/build-esp32.ps1 -Mode Personal -BuildDirectory build/tide-Personal
python tools/package_farm.py --tide --hybrid build/tide-Hybrid --personal build/tide-Personal --output build/tide-release
```

For a blank supported spare board only, extract the desired edition, verify SHA256SUMS.txt and use its four-part installer manifest or flash_args with that same folder. The layout places the bootloader at 0, table at 0x8000, OTA initializer at 0xe000 and first application at 0x10000. A full install can destroy progress.

**Existing game** — Do not use the four-part installer, merged image or a guessed slot. Preserve the exact installed edition and verified paired backup. Follow the offline plan in `tools/recovery/application_update.py` with the matching source build, target build and native inspector. It checks the installed image, bootloader, partition table, save pair and OTA selection. Both application slots are 0x300000 bytes. Their offsets are 0x10000 and 0x310000. Only the selected application slot is eligible for the matching `TamaPoke.ino.bin`. Leave both saves, card art, NVS and OTA metadata untouched. The historical pre-Farm flash-only capture lacks a complete SD pair. It cannot establish the current device state. See [Controlled validation](CONTROLLED-VALIDATION.md).
