# Controlled hardware validation

Physical testing is pending. The offline suites exercise synthetic saves and
simulated serial and flash operations. Use a spare supported 466 × 466,
16 MiB ESP32-S3 board and disposable FAT32 card copies. Obtain separate
authorization before connecting to flash or modify saves. Keep the production
board, its original flash and original card untouched.

1. Record the exact model and board revision, PSRAM, flash ID, toolchain,
   source and target image hashes, source version, namespace, selected OTA
   slot and card identity. Prepare separate, immutable verified flash and
   card backups from a known test game. Keep at least two copies.
2. On the spare device, establish known active species, ID, level, care/EXP,
   Party slots, SD Collection snapshots, Pokédex, badges, item counts,
   wallet, steps, RTC and scheduled encounter. Record read-only diagnostics
   and the paired export before updating. Test Standard and Personal
   independently. Test both OTA slots on known compatible layouts.
3. Follow the [paired recovery procedure](../tools/recovery/README.md).
   Confirm the offline plan and exact byte comparison, then verify the
   application-only write/readback. Check that NVS, OTA metadata, bootloader,
   partition table and the other slot are unchanged. Boot only after
   preserving the receipt. Confirm version, active Pokémon and all recorded
   player/ownership state, allowing only expected RTC progression.
4. On disposable fixtures only, repeat with missing and partial regional
   art, truncated TPK2, TPK1 fallback, thumbnail corruption and a removed
   card. Check Explore rarity/rewards, capture, Party, Box, withdrawals,
   sprite fallback and care/navigation. Measure SD probe latency, free heap,
   PSRAM, and task stack high-water marks. Check physical touch, audio,
   RTC, pedometer, display dim/off, USB/battery behavior and LAN peers.
5. On disposable paired stores, interrupt an application write, checkpoint,
   capture and a Party/Box transfer at controlled write boundaries. Verify
   safe stop, exact-slot retry, and recovery without duplication, loss or
   unexpected format. Compare subsequent exports and the full SD inventory.
6. Validate rollback with the exact source firmware and matching disposable
   paired save, both before and after representative target gameplay.
   Observe the original-release compatibility boundary. Do not use a browser
   layout install or full erase as a rollback. Stop if any ownership,
   partition, NVS, or schema evidence differs unexpectedly.
7. For a populated historical Legacy NVS Box without a completed handoff,
   verify the archived staged migration release on a separate spare copy.
   Verify every migrated record and handoff marker before Hybrid inspection
   and explicit conversion. Keep the old pair and original firmware until
   all identities and ownership counts reconcile.
8. Test the browser's full layout install and explicit clean-install
   confirmation only on an empty disposable board/card. Confirm that
   cancelling either dialog writes nothing, and verify boot and first start.

Record actual test results, logs, hashes, and the disposition of any failed
criterion. A byte-level updater success alone is insufficient for release
approval. Do not cut over active development or approve public publication
until the owner reviews the completed hardware evidence.
