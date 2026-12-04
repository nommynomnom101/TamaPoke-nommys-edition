# TamaPoke nommys edition

[**Open the Hybrid web installer**](https://nommynomnom101.github.io/TamaPoke-nommys-edition/)

**Flashing is disabled.** The page verifies downloads and lists the build commit.
First-install test images replace the partition table and OTA boot selection.
Never use them on an existing game. No physical installation or save-preserving
update has passed acceptance. [Safety review and board checklist](docs/WEB-INSTALLER.md)

## About

Raise a Pokémon on a wrist-sized ESP32-S3 handheld. Care for it between battles, take it exploring, and build a Collection that survives a reboot. This free, unofficial modification builds on Quique Tortosa’s TamaPoke, Dylan Dao’s expanded gameplay fork, and selected features from Squithy’s TamaPokeLAN. [Credits](CREDITS.md)

**Source version `3.12-community-rc.1`. Hybrid gameplay requires a verified writable FAT32 microSD card, even when you use the built-in graphics.** This release has passed automated checks. Physical board and upgrade acceptance are still pending.

![The gameplay screen rendered by the emulator using built-in fallback art](docs/screens/gameplay.png)

## Features

- Raise, level and evolve Pokémon from the full 809-species table. Choose moves and manage your party.
- Explore seven regions, encounter and capture wild Pokémon, battle trainers and progress through gyms.
- Earn coins and buy supplies at the Poké Mart. Deposit and withdraw Pokémon through the SD-backed Collection.
- Play with the board’s touchscreen, wake and power controls, RTC, audio and motion-sensor pedometer. Physical behavior still needs testing on the target board.

## What's different

The upstream projects supply the virtual pet, battle and party systems, and much of the expanded gameplay. This edition integrates persistent player and Pokémon identities with SD Collection records, paired checkpoints and ownership checks. Transfer journals let the game reconcile interrupted moves between the party and Collection. Hybrid also checks storage before committing actions such as a capture. [Save system](docs/SAVE-SYSTEM.md)

Regional progression and Explore work with an empty sprite folder. Explore prefers encounters with artwork when a compatible pack is detected and uses the regional encounter pool when one is absent. The integration also incorporates touch timing, display wake and power handling changes. [Integration notes](docs/UPSTREAM-REVIEW.md)

## Hardware requirements

| Component | Target |
| --- | --- |
| Board and display | Waveshare ESP32-S3-Touch-AMOLED-1.75 with a 466 × 466 round touch display |
| Memory | 16 MB flash, 8 MB OPI PSRAM |
| Storage and connection | Verified writable FAT32 microSD card and a USB data cable |
| Windows build tools | PowerShell, Python 3.13, Arduino CLI, Arduino-ESP32 3.3.12, GFX Library for Arduino 1.6.9, SensorLib 0.5.2 and XPowersLib 0.3.3 |

## Installation

1. Choose **Code → Download ZIP**, extract it, and name the folder containing `TamaPoke.ino` **TamaPoke**. Open PowerShell in that folder.
2. Install the pinned dependencies in the [build guide](docs/BUILDING.md). Run `python tools/generate_preview_assets.py --check`.
3. Run `powershell -ExecutionPolicy Bypass -File tools/build-esp32.ps1 -Mode Hybrid`. It compiles the complete game, including the save-write guards. Build outputs appear in `build/hybrid-rc-final-esp32/`. Compiling alone leaves the board untouched.
4. **Fresh install on a spare board:** follow the first-install procedure with a disposable card and the images from one build. **Existing game:** back up both flash/NVS and the complete SD card first. A save-preserving upgrade procedure still needs board validation. [Hardware and installation guide](docs/INSTALLATION.md)

## Important warnings

Flashing can erase Pokémon and player progress. Keep verified paired backups before attempting an upgrade. Avoid erase-all, repartitioning and SD formatting as routine update steps. Removing the card can interrupt gameplay and block storage-dependent actions, including capture. If recovery blocks boot, preserve the device and card for diagnosis. [Recovery and storage](docs/SAVE-SYSTEM.md)

## Optional sprites

Sprite packs are optional and excluded from this repository. Without sprites, screens use built-in geometry, names or dex numbers. To supply compatible assets you have permission to use, power down the board, copy them into `/mons` on the card, and leave `/collection` intact. The guide explains supported formats, filenames, shiny variants and thumbnails. [Optional sprite setup](docs/ASSETS.md)

## Validation

All 94 native regression suite runs passed across Legacy (50), Authority Preview (40), Standard Hybrid (2) and Personal Hybrid (2). The ESP32-S3 Hybrid build passed. The no-sprite regression exercised battle, capture, persistence and recovery, and checked that removing storage prevented capture and ball debit. Mocked audio and sensor tests and the SDL emulator smoke test passed. First install, physical board behavior and upgrades of existing games remain unverified. [Validation results](docs/VALIDATION.md)

## Known issues

The `-C` variant and other boards are unvalidated. Touch/wake behavior, battery and audio performance, power-loss recovery and peer play still need physical testing. The Collection stores frozen Pokémon records. Farm simulation remains planned. [Known issues](docs/KNOWN-ISSUES.md)

## Credits

Quique Tortosa created TamaPoke. Dylan Dao and contributors expanded battles, gyms, parties and the emulator. Squithy and contributors provided the basis for the pedometer, shop catalogue and Explore drops. TheVaan and PR 32 contributors supplied selected SD and battle AI work. Nommy integrated the SD Collection, ownership, checkpoints and recovery. ShadowEnemyx’s fork was reviewed as a distribution reference. [Original TamaPoke](https://github.com/socquique/TamaPoke) · [Dylan’s fork](https://github.com/DylanPDao/TamaPoke) · [TamaPokeLAN](https://github.com/Squithy/TamaPokeLAN) · [Full credits](CREDITS.md)

## License and disclaimer

The traced firmware lineage carries the inherited MIT notice. Additional notices apply to the emulator font and data sources. Rights questions remain for bulk Pokémon data, named trainers and teams, fictional relationships, and branding. Free distribution, asset exclusions and the disclaimer below do not establish permission for those materials. [License](LICENSE) · [Provenance and third-party notices](docs/LICENSING.md)

This is an unofficial, non-commercial fan-made project. TamaPoke nommys edition is not affiliated with, sponsored by, or endorsed by Nintendo, Game Freak, Creatures Inc., or The Pokémon Company. Pokémon-related names, characters, and trademarks belong to their respective rights holders. No third-party Pokémon sprite packs or extracted game music are distributed with this repository.

## Contributing

Use GitHub Issues to report a bug or suggest an improvement. Include the firmware version, board model and steps that reproduce the issue using synthetic data. Code contributions are welcome through pull requests. [Issues](https://github.com/nommynomnom101/TamaPoke-nommys-edition/issues) · [Contribution guide](CONTRIBUTING.md) · [Security reporting](SECURITY.md)
