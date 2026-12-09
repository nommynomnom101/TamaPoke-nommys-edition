# Validation

## 3.12-community-rc.3

The supplied atlas and all twelve RGB565 tiles were verified against the generated firmware tables. The Hybrid emulator rendered each biome by day and night. The night beach capture shows the new backgrounds in the existing battle layout. The Legacy, Authority Preview, Standard Hybrid and Personal Hybrid suites passed, including production artwork transfer in both Hybrid modes. [Battle capture](ASSETS.md)

The rc.2 rollback reference is commit `44d31afab2329ac95fe7e1698994286d66819a23`. Its published Hybrid application image was 1,882,848 bytes with SHA-256 `112af82737c1a15f61d081f398c0184186f0f8946366949c9858c86d88612791`. Physical installation and upgrade validation for rc.3 remain pending.

## 3.12-community-rc.2

The Hybrid emulator renders twelve scenes with synthetic state, including the illustrated battle screen and the earned Alola medals. The storage harness runs the production artwork commands against a disposable filesystem. It exercises creation of a missing mons directory, CRC and byte-count failures, stale replacement, short transfer, failed FAT rename, recovery of the previous file, path restrictions, free space and backup locking. The browser checks cover source and packed hashes, complete regional transfer, manual ZIPs, card verification, retry and thumbnail merging. Each release workflow checks its published files and simulates USB on Chrome and Edge. [Installer checks](../.github/workflows/installer.yml) · [Emulator captures](ASSETS.md)

No rc.2 real-card throughput, on-device heap high-water mark, physical power-cut behavior or save-preserving migration has been measured. The earlier community installation report concerns rc.1.

## 3.12-community-rc.1 baseline

The release source was staged into a ZIP, extracted into a clean directory
without a Git checkout or prebuilt binaries, then tested. The final archive
check confirms that the tested firmware, asset placeholders, tools and fixtures
match the delivered bytes. Only documentation changed after staging the test
archive.

| Clean-extraction check | Result |
|---|---|
| ESP32-S3 Hybrid compile | Passed with Arduino-ESP32 3.3.12. Sketch size was 1,522,999 bytes (48% of the 3 MiB application slot). Static RAM was 66,024 bytes (20% of reported memory). The application image was 1,523,152 bytes. |
| Windows Legacy, Authority Preview, Standard Hybrid and Personal Hybrid | 50, 40, 2 and 2 suites passed respectively. [Per-suite results](test-results.json) |
| Empty-art Hybrid card | All regions available. The egg and its stored state survive disabled exploration before hatching. Hoenn Explore renders a fallback opponent without writing saved state. Winning and capture commit rewards and ownership, and the export/import round trip recovers the same snapshots. |
| Missing storage and optional art | Removing the SD during an Explore encounter blocks capture and ball debit. Complete and partial synthetic packs are detected without changing saved state or locking other regions. |
| SDL2 2.28.2 | Ten distinct Hybrid scenes without an external sprite pack and 60 loop iterations. Gameplay, Mart and menu match the retained PNGs. |
| Audio and SensorLib | Audio lifecycle passed with hardware stubs. SensorLib 0.5.2 passed 100 real-driver lifetimes against mocked hardware, including error cases. |
| Generated assets and distribution scan | Embedded asset regeneration passed, with zero findings from the source privacy/configuration gate. |
| Physical release and upgrade acceptance | Pending. See [INSTALLATION.md](INSTALLATION.md) and [RELEASE-CHECKLIST.md](RELEASE-CHECKLIST.md). |

The full species, move and trainer tables use the same blobs as `9758877`.
The storage namespace, schema and recovery implementation remain those of the
validated baseline. The current behavior change is Hybrid access to regions and
Explore when compatible art is absent.

## Publication verification

The input archive contained 183 files at sanitized commit `86d9b176e29f9573ecd87968e945253345802b5e`. The publication reran the Hybrid build, the 94 Windows suite runs, the SDL smoke test, the asset check, mocked audio and SensorLib checks from a separate extraction. The no-sprite scenarios used disposable storage. The distributed firmware and tests match the archived blobs. [Publication baseline and checksums](BASELINE.md)

Physical touch, RTC, battery, audio, sensors, SD power loss, peer transfers, first installation, save-preserving upgrades and rollback remain outstanding. The board was never flashed as part of this verification.
