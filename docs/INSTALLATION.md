# Hardware and installation

The source targets the Waveshare ESP32-S3-Touch-AMOLED-1.75 with a 466×466 display, 16 MB flash and 8 MB OPI PSRAM. Use a USB data cable and a FAT32 microSD card. A writable, verified card is required for Hybrid storage. Sprite files are optional. The `-C` and other board variants are outside this validation. [Waveshare board documentation](https://docs.waveshare.com/ESP32-S3-Touch-AMOLED-1.75)

## Install from the browser

**Back up both stores. Clean installation permanently erases internal progress.** Physical installation and save preservation are unverified. Read the backup section before connecting any device with a game.

1. On a computer, open the [installer](https://nommynomnom101.github.io/TamaPoke-nommys-edition/) directly in Chrome or Edge. Use a spare FAT32 card for a new game. Verify that a test file survives ejection and reinsertion. Never format an existing game card.
2. Connect with a USB-C data cable. Select **Update Firmware** for supported Standard games or **Clean Installation** for a deliberate wipe and choose the port that appeared when you plugged in the board. Connecting may reset it. Check the printed model yourself. Web Serial cannot confirm display, wiring, PSRAM or board revision.
3. Acknowledge the model and risk. **Update Firmware** verifies the installed Standard application, app0 selection, bootloader and partition table. It writes only the app sectors. If refused, stop and review [compatibility](TIDE5.md).
4. Only for an intentional wipe, use **Clean Installation**, click **Review erase**, type **ERASE** and confirm. All internal flash will be erased. Your card is left alone but its Collection can become inaccessible.
5. Keep the tab and cable connected through readback verification. Power off, insert the writable FAT32 card and restart without holding BOOT. Tap RESET if necessary. Built-in visuals work without [optional sprites](ASSETS.md).

If the port is missing, try a different data cable or direct USB port. Close serial monitors and other tabs. To enter download mode, hold BOOT, tap RESET and release BOOT, or hold BOOT through a power cycle. Select the port again. See the [Waveshare guide](https://docs.waveshare.com/ESP32-S3-Touch-AMOLED-1.75/Firmware-Flashing) for download mode only. Avoid its demo and erase steps.

After a write or verification failure, flash may be incomplete. Record the error and preserve the device and card. Never erase to troubleshoot a connection. [Test coverage and limitations](WEB-INSTALLER.md) · [Local Hybrid compilation](BUILDING.md)

## Existing games and recovery

Flashing can destroy existing games. Do not perform erase-all operations or format the SD card as routine update steps. Removing the card during play can block storage-dependent actions. Before updating an in-use device, create independently verified, paired backups of flash/NVS and the complete SD card. Identify the running firmware, installed partition table and active OTA slot. Use a board-validated, save-preserving upgrade procedure for that specific layout. Preserve NVS, OTA metadata and Collection files. A first-install image, erase, reset or repartition is unsuitable for an upgrade. [Espressif OTA and slot selection](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/system/ota.html)

See [the local paired-backup and application-only updater](../tools/recovery/README.md) for the controlled validation workflow.

If storage or authority recovery blocks boot, keep the device and card available for diagnosis and test recovery with disposable copies. See [SAVE-SYSTEM.md](SAVE-SYSTEM.md) and [RELEASE-CHECKLIST.md](RELEASE-CHECKLIST.md).

## Add sprites after boot

Use the separate **Install Pokémon sprites** section in normal gameplay mode with a writable FAT32 card. USB artwork installation requires rc.2. Select the port and region, install, then disconnect and restart. The firmware pauses gameplay during transfer, stages one file at a time in `/mons`, verifies it, and merges thumbnails across regions. Resume after an interruption by reconnecting and selecting the region again. Manual ZIPs can be used with rc.1 without flashing. Hardware acceptance of rc.2 remains pending. [Regional coverage, artist credits and troubleshooting](ASSETS.md)
