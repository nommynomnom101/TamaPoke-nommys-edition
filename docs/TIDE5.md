# Tide 5 · Standard updates and local Trainer libraries

Version 3.12-farm-rc.1-tide5. Use desktop Chrome or Edge on the Waveshare ESP32-S3-Touch-AMOLED-1.75 with 16 MiB flash and 8 MiB OPI PSRAM. Check the board marking yourself. Browser and native tests use simulated devices. Physical browser installation and recovery after actual SD power failure remain unverified. Favorite interaction tracking remains unavailable.

## Choose an operation

1. **Update Firmware — Keep Existing Progress** is for supported Standard games. First [back up both stores](INSTALLATION.md). In download mode, choose Update, check the model and confirm. The browser checks ESP32-S3, flash size, security state, bootloader, partition image, both OTA sectors and application. Only exact released Standard Tide 3, Tide 4 or the current pinned Standard image with the original app0 selection can proceed. Personal, RC5, app1, rebuilt images with different hashes and unknown layouts are refused. There is no automatic clean fallback. It cannot confirm save health, SD pairing or backups.
2. **Clean Installation — Erase and Install** is for an intentional wipe. Open the separate disclosure, review the warning, type ERASE and confirm. All internal flash is erased permanently, including NVS, player identity, settings, progress and both app slots. Four separate images are written at 0, 0x8000, 0xe000 and 0x10000. The installer never formats microSD, but keeping the card alone cannot recover the game.
3. **Artwork Installer** runs independently in gameplay mode, BOOT released, with a writable FAT32 card. Choose Pokémon, Trainer portraits or both. Portrait uploads require Tide 5 or compatible firmware and a local library you have permission to use. Connect, check the selected artwork, back up any differing library, explicitly enable replacement if desired, then install. Disconnect and restart to reload. With both selected, portraits go first. Each verified file is independent and can be skipped on retry. A later failure leaves earlier files in place.

Application-only updates use a 3 MiB app0 at 0x10000. The end, exclusive, is 0x10000 plus the application length rounded up to 4096. The operation skips NVS, boot metadata, app1, the SD and all later sectors. The stub checks MD5 for each image written. The browser also compares application bytes and sector padding read back over USB. An interrupted write may prevent boot and the browser may refuse a damaged image. Preserve the board and card, record the message and use [local recovery](../tools/recovery/README.md). Never erase to troubleshoot.

## Trainer Card

Tap the portrait to cycle among eight embedded travelers, indexed drawings packed from tools/art/travelers.png by tools/pack_embedded_art.py into avatars.h. The historical eight are **not included**. [Tide 3 provenance](TIDE3.md) documents the unlicensed source, DylanPDao commit 29c2578e420acc848bb21df6f5f841dd1c546232. No historical art is fetched. A locally supplied 668-byte TPA1 retains the tap cycle and existing saved index.

With TPA2, tap the portrait to see eight entries per page. Swipe or use the arrows, jump ten pages, tap a portrait to save, or tap Back. The device stores a separate two-byte trainer_id in its edition-specific settings namespace. Without a preference, it tries the legacy slot as an ID. Reordering and adding entries preserve selection. If that ID disappears, the embedded traveler appears without deleting the preference. Missing or invalid packs fall back to travelers unless an interrupted transaction left a valid backup. No game checkpoint migration is required.

## Make a local library

Install Pillow. Make 16 × 16 PNGs with at most three opaque RGB565 colors plus fully transparent pixels. Create a UTF-8 list.json alongside them, for example

    [{"id":42,"name":"Tess","file":"tess.png"},{"id":7,"name":"Oak","file":"oak.png"}]

Run the following command with a new output filename.

    python tools/trainer_pack.py list.json portraits.bin

Keep a copy of the list and never reuse IDs for unrelated portraits. IDs 0 through 7 can preserve legacy meanings. The browser validates the pack locally. A powered-off card reader installation uses /mons/portraits.bin.

TPA2 uses little endian. Header bytes 0–3 are TPA2, then uint16 count (1–1024), uint16 stride (84), uint32 data offset (16), and uint32 CRC32 of the payload. Each record is a unique uint16 ID (0–1023), a terminated 12-byte field containing 1–11 printable ASCII characters, three uint16 RGB565 colors and 64 packed bytes. Pixel order is row-major with the lowest two bits first and 3 transparent. TPA1 retains the original 12-byte header and exactly eight 82-byte records without IDs. CRC detects accidental corruption and cannot authenticate authorship.

The largest pack is 86,032 bytes. Startup validates it sequentially with a 128-byte duplicate bitmap and keeps a 2,048-byte ID index. A profile fetch reads 100 bytes and a full page reads 688 including the header. Firmware never allocates a complete TPA2 library. Only portraits.bin was added to the ART2 filename list. ARTPUT requires the prior CRC or NEW. Data goes to /mons/portraits.bin.tp-new, is closed, reread and validated before replacing the primary via .tp-old. On restart the previous pack is readable if the new one was not committed. A conflicting invalid primary and backup stop replacement. Preserve both for recovery. FAT and the card controller cannot guarantee survival of media damage. If interrupted, wait for the session timeout, reconnect and check before retrying.
