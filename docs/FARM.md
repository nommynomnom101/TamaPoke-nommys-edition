# Berry Farm · 3.12-farm-rc.1

Local Standard and isolated Personal candidates for the Waveshare ESP32-S3-Touch-AMOLED-1.75, 466 × 466, 16 MiB flash and OPI PSRAM. The public installer is unchanged. Physical acceptance is pending.

![Six ripe beds with Collection helpers](screens/farm-ready.png)

## First harvest

1. From Home swipe **left** to Party/Box and **left again** to Berry Farm. The last Box page also leads to Farm. Tap any soil bed and **Plant seeds**. Pick a free seed. Seeds are unlimited, so spending the last dollar or feeding the last berry never blocks a new planting.
2. Tap a bed and **Add helper**. Pick a Pokémon from the Box. To make one available, deposit it from Party first. A helper is optional. It stays in the Collection and keeps its stats.
3. The soil changes through seed, sprout, leaves, flowers and fruit. Tap a bed for seconds remaining. A yellow **Pick** label means the bush is ready. Tap it and **Harvest**. Each plot waits indefinitely and never awards a second crop by itself.
4. Open **Basket**, select a berry and feed it to the awake active Pokémon or sell it. Feeding uses the usual red, blue or green preference, fullness, affection and care rules. Regular care remains available. Sales credit the same wallet used by the Mart. **Sell all** requires confirmation.
5. Tap **Back** or swipe to return one screen. Swipe right from the field to return to Party/Box or tap **Home** to go straight home. From Home swipe **right** for Battles and **right again** for the Mart. Swipe left to retrace the route. Swipe up or down on the Battles chooser for more regions. The Farm uses English labels like the Hybrid Mart.

| Crop | Color | Time | Each | Two berries | With helper |
| --- | --- | ---: | ---: | ---: | ---: |
| Cheri | Red | 15 min | $6 | $12 | $18 |
| Oran | Blue | 45 min | $15 | $30 | $45 |
| Lum | Green | 2 h | $35 | $70 | $105 |

A short visit suits Cheri, while Lum pays more per visit. Six Cheri plots without helpers give $72, equal to 72 credited steps. Add 128 steps for a $200 Poké Ball. Six helped Lum plots give $630 after two hours, enough for one Great Ball. Each color holds 99. A full basket leaves the bush ready. A sale above the $999,999 wallet cap leaves the berries intact.

## Helpers and time

The extra berry depends on eligibility **at harvest**. A helper can move between plots and help with successive harvests. There is no speed multiplier or attendance requirement. Choosing an occupied helper shows the original plot and requests confirmation. Replacing a helper only changes the assignment. **Remove** clears it. The small ID suffix helps distinguish namesakes.

An active, Party or missing worker appears as **Away** on reopening the field and earns no bonus. A returning eligible ID resumes before harvest. Harvest clears an absent reference. An unreadable record blocks the operation. Repair the card and reopen the field. Embedded starters, the gallery thumbnails and optional PMD art supply the portraits. Without art, the numbered tile identifies the helper.

Live growth uses elapsed milliseconds, including time with the display off. It shares normal player saves and creates no periodic Farm writes. On boot the authority must corroborate a certain, nondecreasing RTC anchor. A long absence matures at most one crop per bed. An invalid clock cannot spend the unknown interval. Manual settings checkpoint an uncertain anchor before setting the RTC. An external forward change while powered off can look like genuine elapsed time. Physical RTC retention, sleep current and power-loss timing still need board tests.

## Save and rollback

Keep a verified, matching pre-update flash/NVS and SD pair. Never mix the Standard and Personal roots. Existing v1 and v2 players remain readable. The first successful Farm action publishes a v3 player and corresponding authority intent. Normal NVS export includes these through the existing keys. No independent Farm file, Pokémon copy, new currency or experimental boot flag is required.

The 70-byte extension contains schema 1, three counts and six 11-byte rows. Each row holds a little-endian 64-bit Collection ID, seconds remaining and a crop code. The CRC-protected player frame is 390 bytes and the replay intent is 620 bytes. Recovery validates crop ranges, timer bounds, stock and unique references. A missing or damaged player can be reconstructed from its exact paired intent. Unresolved damage stops admission. Never clear storage as a repair.

**RC5 cannot read a v3 Farm save.** The old inspectors rejected both synthetic Farm pairs. An application-only downgrade is unsafe. Returning to the previous game requires the matching pre-Farm firmware and complete pre-Farm storage pair. Changes after that backup would be lost. A physical restore has not been tested.

## Candidate handling

Use the source checkout's local paired application updater for an existing game. The offline plan requires an exact known source build, the correct profile's native inspector and a complete verified paired backup. The target must be the local Arduino build with its linked map. Keep the versioned four-part manifest for blank spare boards only. Full layout installation changes boot selection. Check every hash before use.

The application partitions each have 3,145,728 bytes at 0x10000 and 0x310000. The blank-board images are the bootloader at 0, partition table at 0x8000, boot selector at 0xe000 and app at 0x10000. Never use this layout as a save-preserving update. No physical installation, flash erase or card format was performed.

## Hardware checklist

On an authorized spare board and disposable paired card, verify the exact board revision, RTC continuity, loaded stack margin, PSRAM with six optional sprites, tap boundaries, wake suppression, full-card behavior, brownouts during each operation, long idle battery use and paired recovery. Check every ID and balance before and after switching active Pokémon and restarting. Follow the controlled validation checklist. Keep publication pending until those checks and release approval.
