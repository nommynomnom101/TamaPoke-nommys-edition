# Hardware and installation

The source targets the Waveshare ESP32-S3-Touch-AMOLED-1.75 with a 466×466 display, 16 MB flash and 8 MB OPI PSRAM. Use a USB data cable and a FAT32 microSD card. A writable, verified card is required for Hybrid storage. Sprite files are optional. The `-C` and other board variants are outside this validation. [Waveshare board documentation](https://docs.waveshare.com/ESP32-S3-Touch-AMOLED-1.75)

## Build and prepare a first-install test

1. Extract the source ZIP and compile Hybrid using [BUILDING.md](BUILDING.md). Keep the bootloader, partition table, initialization image and application from the same build. Outputs are under `build/hybrid-rc-final-esp32/`.
2. For authorized first-install testing, use a spare board and a blank disposable FAT32 card. Compare the board marking and flash configuration with the build profile. Keep a separate copy of any factory image you may need for rollback.
3. Connect the board using a USB data cable. Use the exact board's documented download-mode and serial-port procedure. Use the candidate build's `flash_args` to verify the paired image names and offsets before writing. The Waveshare guide's example image describes its own demo. [Waveshare flashing guide](https://docs.waveshare.com/ESP32-S3-Touch-AMOLED-1.75/Firmware-Flashing) · [Espressif partition documentation](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-guides/partition-tables.html)
4. First-boot acceptance on the spare board covers display, touch, RTC, starter selection and checkpoint creation. Exercise Explore, capture, deposit/withdraw and a cold reboot with no `/mons` folder. Then repeat rendering with compatible optional assets. See [ASSETS.md](ASSETS.md).

This candidate ships source. The first-install sequence is for hardware acceptance and remains unverified on a board. An approved installer and binary release require that acceptance.

For that spare-board test only, the Arduino CLI form below selects the compiled
images and disables full-chip erase. Replace the example COM port with the
download-mode port reported on the test computer. The uploader still writes the
bootloader, partition and application images for a first install.

```powershell
arduino-cli upload --port COM7 --fqbn esp32:esp32:esp32s3:CDCOnBoot=cdc,FlashSize=16M,PSRAM=opi,PartitionScheme=app3M_fat9M_16MB,EraseFlash=none --input-dir build/hybrid-rc-final-esp32 .
```

Use the output from the Hybrid build script so the application includes the
save-authority flags and partition-write guards. [Arduino CLI upload reference](https://arduino.github.io/arduino-cli/latest/commands/arduino-cli_upload/)

## Existing games and recovery

Flashing can destroy existing games. Do not perform erase-all operations or format the SD card as routine update steps. Removing the card during play can block storage-dependent actions. Before updating an in-use device, create independently verified, paired backups of flash/NVS and the complete SD card. Identify the running firmware, installed partition table and active OTA slot. Use a board-validated, save-preserving upgrade procedure for that specific layout. Preserve NVS, OTA metadata and Collection files. A first-install image, erase, reset or repartition is unsuitable for an upgrade. [Espressif OTA and slot selection](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/system/ota.html)

If storage or authority recovery blocks boot, keep the device and card available for diagnosis and test recovery with disposable copies. See [SAVE-SYSTEM.md](SAVE-SYSTEM.md) and [RELEASE-CHECKLIST.md](RELEASE-CHECKLIST.md).
