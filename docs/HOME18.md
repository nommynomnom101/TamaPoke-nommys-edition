# Tide 4 • local Home review

This candidate is based on released Tide 3 at 21b2b96754eb7144990ca88a9684aee4ce8affd3. The public installer and release lock still target Tide 3. Do not deploy or flash this review build.

## Trainer Card limitation

**Favorite interaction-time tracking is not implemented.** No interaction history exists in the current individual records. Unattended time, age and battle experience are not used as proxies. The profile reports this as unavailable. Existing identity, portrait selection, registered species, badges, medals, streaks and Party counts use the current saved values. Swipe left for Kanto and the six remaining regional badge pages, then the medal ledger. No save migration.

## Home

Every Home render looks up the live species primary type. Eggs, invalid IDs and unknown types select Meadow. Sleep and hours before 06:00 or from 20:00 still select night. No extra save field or override is needed. The original biome on each species remains authoritative for battle and the minigame. The six existing Home maps remain unchanged.

| Primary | Landscape |
|---|---|
| Normal | Meadow (retained) |
| Fire | Volcano (retained) |
| Water | Beach (retained) |
| Grass | Forest (retained) |
| Ice | Snow (retained) |
| Rock | Mountain (retained) |
| Electric | Power station, cooling towers and wire spans |
| Fighting | Mountain dojo courtyard with lanterns |
| Poison | Mangrove marsh with bubbling pools |
| Ground | Dune field with layered mesas and cacti |
| Flying | Wind pennants above a cloud bank |
| Psychic | Ruined lintels and floating crystal rings |
| Bug | Tall stems, broad leaves and mushroom caps |
| Ghost | Iron fences, gravestones and night wisps |
| Dragon | Carved guardian gates |
| Dark | Crooked woodland and watchful eyes |
| Steel | Foundry, furnaces and gears |
| Fairy | Blossom canopy and flower beds |

Run `python tools/home_art.py` with Pillow to regenerate the new 240 by 112 scenes. Each pair uses a common byte-index map for 26,880 pixels. Each index identifies two RGB565 colors, allowing night-only lights and silhouettes. This uses the existing BackScene renderer and 2x horizontal runs. No new buffer, filesystem asset or per-frame allocation is required. The optional artwork retains its origin and scale. Home draws the name and status after the pet so oversized frames cannot hide them. Missing-art text has an opaque backing. Battle and menu renderers are unchanged.

## Reproduction and limits

Use the existing native Windows runner with TAMA_NATIVE_DIR=home18 and the SDL SDK, for Hybrid and Hybrid --personal. Retain the previous build/tide3-final emulator outputs for comparison. Run tools/home_gallery.py and tools/home_probes.py after both finish. The habitat fixture starts a game through the real starter and hatch controls, substitutes a representative species and time in synthetic memory and calls the production sprite loader and renderer. The stress packs are synthetic. The day and night sheets use the round display mask. Individual native and 2x PNGs preserve the emulator framebuffer.

Use tools/build-esp32.ps1 with Hybrid and Personal under build/home18, followed by tools/package_farm.py --tide 4. The application slot is 3 MiB. The local full installer layout writes bootloader, partitions, OTA initializer and app at 0, 0x8000, 0xe000 and 0x10000. It can destroy progress. Never assume the active slot on a live device or mix editions. No installation, release, SD changes or hardware timing measurements are part of this review.
