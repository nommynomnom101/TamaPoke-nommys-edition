# Hybrid browser installer

For [Tide 3](TIDE3.md), Pages first validates a fresh source build. It then checks the matching Standard release application against the SHA-256 in `installer/standard.json` and validates the four final images again. Only the pinned application may be served. Keep a verified paired backup. Farm saves cannot be opened by RC5.

[Install from GitHub Pages](https://nommynomnom101.github.io/TamaPoke-nommys-edition/) · [Setup and troubleshooting](INSTALLATION.md)

Public flashing is enabled. **Physical flashing, boot and save migration remain unverified.**
The default rewrites four regions. The optional erase permanently wipes internal
flash first. Either choice may destroy progress or invalidate SD ownership. The browser has no verified application-only update path. Before connecting, back up flash and the whole card
as a pair. A factory demo or existing game does not prevent installation.

For existing games, the [local recovery tools](../tools/recovery/README.md) verify a paired
backup, the exact installed source image, partition table, bootloader and OTA selection.
They require a compatible build profile and a disposable-copy validation before use.
Browser Web Serial has no authoritative paired SD snapshot or verified source application
admission, so the browser retains the explicitly confirmed layout-install and clean-install
paths.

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

Writes erase the affected sectors (rounded to 4 KiB). In this specific layout,
without full erase they skip NVS at 0x9000–0xdfff, app1, FFat and coredump.
Previous layouts can differ. The game can change storage once it starts.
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
Improv. Our dialog always starts without full erase. Full erase additionally
requires typing ERASE and confirming. Only this path calls eraseFlash.
Both use writeFlash with eraseAll false, unchanged headers and separate images.
The dialog reports completion only after the stub checks MD5 for all four
ranges. MD5 is the device readback protocol. It does not verify successful
boot or gameplay. Reconnects require fresh consent.

## Automated tests

Actions runs the native suites including the empty-artwork scenario. The
installer workflow runs Chrome before deployment, checks HTTPS file hashes
after deployment and repeats browser tests against Pages on Windows Chrome
and Edge. The browser tests substitute Web Serial streams only in the test
process. A protocol peer handles ROM sync, security info, RAM upload, JEDEC
ID, chip erase, compressed writes and MD5. Tests compare the resulting
synthetic flash, including gaps, with the expected bytes and inject failures.
No device or real saves are used. Mobile and in-app browsers are unsupported.

For a clean Linux build, follow the compile and package steps in
[installer.yml](../.github/workflows/installer.yml). Run
`python installer/test-page.py` with Playwright and Chrome installed.
Add `--live` to test Pages or `--channel msedge` to test Edge.

## Outstanding hardware checks

Use expendable exact-model boards and disposable writable FAT32 cards.
Record the revision, hashes, browser and board markings. Test factory
overwrite and optional erase separately. Verify flash readback and unaffected
sectors against a baseline. Check cold boot, version, touch, RTC, capture and
Collection transfers without sprites. Verify persistence and that missing
storage blocks capture without ball debit. Save-preservation claims require
separate layout, migration, recovery and paired restore tests.

## Add sprites after boot

Use the separate **Install Pokémon sprites** section in normal gameplay mode with a writable FAT32 card. USB artwork installation requires rc.2 or later. Select the port and region, install, then disconnect and restart. The firmware pauses gameplay during transfer, stages one file at a time in `/mons`, verifies it, and merges thumbnails across regions. Resume after an interruption by reconnecting and selecting the region again. Manual ZIPs can be used with rc.1 without flashing. Hardware acceptance of rc.2 remains pending. [Regional coverage, artist credits and troubleshooting](ASSETS.md)
