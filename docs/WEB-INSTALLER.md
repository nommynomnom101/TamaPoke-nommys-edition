# Hybrid browser installer

[Open the installer](https://nommynomnom101.github.io/TamaPoke-nommys-edition/).
The public flash action is disabled. There is no updater. GitHub Pages hosts
first-install test files only. No physical installation or upgrade is verified.

## Build and safety review

The Hybrid installer workflow compiles the same complete game as the
[build guide](BUILDING.md). The in-game version is unchanged. The manifest
adds the full build commit to the version. Check the corresponding Actions
run, build.json and SHA256SUMS.txt together. Rebuilds can differ.

The packager verifies the compiler options, linked partition wrappers, ESP
image checksums and SHA-256 trailers, version string, partition binary and
CSV. It reads flash_args and rejects changes to the reviewed layout.
Only four separate files are published. With 4 KiB sector rounding the
writes start at 0x0 (bootloader), 0x8000 (partition table), 0xe000 (OTA
initialization) and 0x10000 (app0). No image covers NVS at 0x9000–0xdfff,
app1, FFat or coredump. The application can write storage once it boots.
The OTA initializer and partition table make this unsuitable for upgrades.

[ESP Web Tools](https://esphome.github.io/esp-web-tools/) can erase on new
installation. Setting new_install_prompt_erase to true alone merely offers
a choice. Never load this manifest into an unmodified installer.
The packager verifies the npm 10.5.2 archive by SHA-256 and modifies the
standalone bundle. Improv, its update/reset UI and the erase question are
bypassed. Explicit erase throws. The write method only runs on loopback.
It checks chip, flash size, the exact offsets, sizes and SHA-256 of the
downloaded buffers, and the stub MD5 of the entire blank flash. It keeps
the image headers and checks the written ranges by stub MD5. This cannot
verify the display, PSRAM, card, wiring or safe handling of an existing save.
A factory demo also counts as occupied. Stop without erasing it.

## First-install acceptance for maintainers

1. Save the exact github-pages artifact from the successful run and extract
   artifact.tar into an empty directory. Check SHA256SUMS.txt against the
   hosted copy and run `sha256sum -c SHA256SUMS.txt` there. Record the
   revision, run, hashes, browser, board markings and memory. Use only an
   expendable exact-model board and disposable writable FAT32 card.
2. In this **local copy only**, move the esp-web-install-button element out
   of its template in index.html, replacing the disabled first-install button.
   Run `python -m http.server 8000 --bind 127.0.0.1` there and open
   `http://127.0.0.1:8000/` in desktop Chrome or Edge. The public hold notice
   still describes the hosted site. The local copy now permits a real write.
3. On a sacrificial occupied unit, verify refusal and unchanged flash.
   On an independently verified blank spare, confirm the four write addresses
   and no chip erase. Capture the serial trace and compare image readback and
   untouched sectors against baseline before application writes (hold BOOT
   through final reset). Stop on any mismatch. Never erase to pass the check.
4. Boot with no sprites. Check version, display, touch, RTC, starter, Explore,
   capture and deposit/withdraw. Cold boot and verify party, progress and SD
   Collection. Test that missing storage blocks capture without spending
   a ball. Repeat rendering with permitted optional assets.
5. Record results without publishing saves. Only after all checks pass, pin
   the **tested bytes** and reviewed loader in a new deployment, require
   explicit model and blank-board confirmation, allow the exact HTTPS site
   in the write guard and mount only the first-install control. Update hold
   notices and tests. A new binary or loader requires new acceptance.

An upgrade requires its own layout and active-slot checks, paired flash/SD
backup and restore, and preservation and interruption tests covering NVS,
OTA metadata, flash storage, ownership and Collection. Keep it disabled.
