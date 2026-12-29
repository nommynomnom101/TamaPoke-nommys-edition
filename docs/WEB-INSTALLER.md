# Hybrid browser installer

For [Tide 5](TIDE5.md), Pages first validates a fresh source build. It then checks the matching Standard release application against the SHA-256 in `installer/standard.json` and validates the four final images again. Only the pinned application may be served. Keep a verified paired backup. Farm saves cannot be opened by RC5.

[Install from GitHub Pages](https://nommynomnom101.github.io/TamaPoke-nommys-edition/) · [Setup and troubleshooting](INSTALLATION.md)

Back up internal flash and the complete matching SD card together. Physical browser validation remains pending. The browser cannot verify the card, save contents or backup. Use the [local recovery tools](../tools/recovery/README.md) for a controlled procedure with paired backups.

**Update Firmware** verifies known Standard application bytes, bootloader, partition table and the complete app0 OTA initializer before writing only app0. Unknown firmware, other editions and other OTA states stop without writes. A damaged update may prevent boot and require local recovery. **Clean Installation** requires separate confirmation and erases all internal flash. A surviving SD card cannot restore an erased device identity.

## Build and browser safety

The Hybrid installer workflow compiles the [complete game](BUILDING.md).
The packager checks the build flags and linked partition wrappers, firmware
version, ESP headers, checksums, SHA-256 trailers, partition entries, MD5
and CSV, OTA initialization bytes and flash_args. It rejects layout drift.
The manifest adds the full source revision to the in-game version.
Compare build.json, SHA256SUMS.txt and the corresponding Actions run.
Rebuilds of the same source can differ.

| Firmware region | Start | Effect |
| --- | --- | --- |
| Bootloader | 0x0000 | Replaces the startup code |
| Partition table | 0x8000 | Defines the new layout |
| OTA metadata | 0xe000 | Initializes boot selection |
| Application | 0x10000 | Writes the complete Hybrid game into app0 |

Only clean installation writes the first three images. Update erases 4 KiB sectors covering the application only. It skips NVS at 0x9000–0xdfff, app1, FFat and coredump. The game can change storage once it starts.
Neither browser operation accesses the microSD.

The build bundles npm-locked [ESP Web Tools](https://esphome.github.io/esp-web-tools/)
10.5.2 and [Espressif esptool-js](https://github.com/espressif/esptool-js)
0.7.1 locally. The install button requests Web Serial directly. A subclass
of EwtInstallDialog supplies custom installation screens and handles
connection and consent. The integration depends on pinned dialog methods.
No generated/minified library is patched. Re-test the dialog on dependency changes.

Before consent the loader identifies the chip, checks for secure boot or
encryption, uploads a temporary RAM stub and checks flash capacity. These
steps can restart the board. They do not write firmware. The browser cannot
verify the board marking, wiring, PSRAM or card.

The HTML pins the script by subresource integrity and both JSON files by
SHA-256. The installer validates the revision and all four downloaded buffers
before erasing or writing. The manifest requests an erase prompt and disables
Improv. The page uses separate buttons. Full erase
requires typing ERASE and confirming. Only this path calls eraseFlash.
Both use writeFlash with eraseAll false, unchanged headers and separate images.
The dialog checks stub MD5 for each written range, then reads and compares all application sectors including erased padding. It does not verify successful
boot or gameplay. Reconnects require fresh consent.

## Automated tests

Actions runs the native suites including the empty-artwork scenario. The
installer workflow runs Chrome before deployment, checks HTTPS file hashes
after deployment and repeats browser tests against Pages on Windows Chrome
and Edge. The browser tests substitute Web Serial streams only in the test
process. A protocol peer handles ROM sync, security info, RAM upload, JEDEC
ID, chip erase, compressed writes, framed flash reads with acknowledgements, and MD5. Tests compare the resulting
synthetic flash, including gaps, with the expected bytes and inject failures.
No device or real saves are used. Mobile and in-app browsers are unsupported.

For a clean Linux build, follow the compile and package steps in
[installer.yml](../.github/workflows/installer.yml). Run
`python installer/test-page.py` with Playwright and Chrome installed.
Add `--live` to test Pages or `--channel msedge` to test Edge.

## Outstanding hardware checks

Use expendable exact-model boards and disposable writable FAT32 cards.
Record the revision, hashes, browser and board markings. Test application-only update and clean installation separately. Verify flash readback and unaffected
sectors against a baseline. Check cold boot, version, touch, RTC, capture and
Collection transfers without sprites. Verify persistence and that missing
storage blocks capture without ball debit. Save-preservation claims require
separate layout, migration, recovery and paired restore tests.

## Add sprites after boot

Use the separate **Install Pokémon sprites** section in normal gameplay mode with a writable FAT32 card. USB artwork installation requires rc.2 or later. Select the port and region, install, then disconnect and restart. The firmware pauses gameplay during transfer, stages one file at a time in `/mons`, verifies it, and merges thumbnails across regions. Resume after an interruption by reconnecting and selecting the region again. Manual ZIPs can be used with rc.1 without flashing. Hardware acceptance of rc.2 remains pending. [Regional coverage, artist credits and troubleshooting](ASSETS.md)

## Maintaining the Standard update list

Before changing the pinned release, review the prior Standard checkpoint schema, NVS namespaces, card ownership and transfer journal, bootloader, partitions and OTA state against the new firmware. If compatible, add the outgoing pinned application length and exact SHA-256 from its verified release asset to the released list in installer/update.mjs. Remove entries that no longer meet those checks. Never admit a build from its version string alone. The current application is compared directly against the verified download. Keep Personal and unverified builds excluded.

Run the browser protocol suite with the previous release bytes, current Personal rejection fixture and a simulated interrupted write. Verify that only app0 sectors change. Keep the source commit and SHA-256 in installer/standard.json, the packager version and the workflow release tag consistent. Publish the reviewed application before advancing public main, then verify the live manifest, served bytes and both live browser jobs.
