# TamaPoke nommys edition

[**Open the Hybrid web installer**](https://nommynomnom101.github.io/TamaPoke-nommys-edition/)

**This branch contains a local Farm candidate. The public installer does not install Farm. Hardware validation is pending.**
Use desktop Chrome or Edge. Both choices can destroy Pokémon and player progress.
The browser has no verified save-preserving update. See the [local recovery tools](tools/recovery/README.md) for the controlled application-only update procedure. [How it works and what was tested](docs/WEB-INSTALLER.md)

## About

Raise a Pokémon on a wrist-sized ESP32-S3 handheld. Care for it between battles, take it exploring, and build a Collection that survives a reboot. This free, unofficial modification builds on Quique Tortosa’s TamaPoke, Dylan Dao’s expanded gameplay fork, and selected features from Squithy’s TamaPokeLAN. [Credits](CREDITS.md)

**Source version `3.12-farm-rc.1` (local candidate). Hybrid gameplay requires a verified writable FAT32 microSD card, even when you use the built-in graphics.** Physical board and upgrade acceptance are pending.

![The gameplay screen rendered by the emulator using built-in fallback art](docs/screens/gameplay.png)

## Features

Swipe left twice from Home for Party/Box then Farm. Swipe right twice for Battles then Mart. Page Battle regions vertically.

- [Grow berries in six plots](docs/FARM.md), assign Box helpers and feed or sell the harvest. Save a paired backup before upgrading. RC5 cannot read a Farm checkpoint.

- Raise, level and evolve Pokémon from the full 809-species table. Choose moves and manage your party.
- Explore seven regions, encounter and capture wild Pokémon, battle trainers and progress through gyms.
- Earn coins and buy supplies at the Poké Mart. Deposit and withdraw Pokémon through the SD-backed Collection.
- Play with the board’s touchscreen, wake and power controls, RTC, audio and motion-sensor pedometer. Physical behavior still needs testing on the target board.

## What's different

The upstream projects supply the virtual pet, battle and party systems, and much of the expanded gameplay. This edition integrates persistent player and Pokémon identities with SD Collection records, paired checkpoints and ownership checks. Transfer journals let the game reconcile interrupted moves between the party and Collection. Hybrid also checks storage before committing actions such as a capture. [Save system](docs/SAVE-SYSTEM.md)

Regional progression and Explore work with an empty sprite folder. Explore selects from the eligible regional rarity pool independently of installed artwork. Battles use the built-in fallback when artwork is unavailable. The integration also incorporates touch timing, display wake and power handling changes. [Integration notes](docs/UPSTREAM-REVIEW.md)

## Hardware requirements

| Component | Target |
| --- | --- |
| Board and display | Waveshare ESP32-S3-Touch-AMOLED-1.75 with a 466 × 466 round touch display |
| Memory | 16 MB flash, 8 MB OPI PSRAM |
| Storage and connection | Verified writable FAT32 microSD card and a USB data cable |
| Windows build tools | PowerShell, Python 3.13, Arduino CLI, Arduino-ESP32 3.3.12, GFX Library for Arduino 1.6.9, SensorLib 0.5.2 and XPowersLib 0.3.3 |

## Installation

1. Check the hardware above. Back up the complete flash and SD card together before replacing an existing game. Prepare a writable FAT32 microSD.
2. Open the [installer](https://nommynomnom101.github.io/TamaPoke-nommys-edition/), connect with a USB-C data cable, click **Install TamaPoke nommys edition** and select the board's port.
3. Review the risks. The default rewrites four firmware regions including the partition table and OTA boot selection. Optional full erase requires typing **ERASE** and confirming. It permanently wipes internal flash and may break ownership of the SD Collection.
4. Wait for verification. Power off, insert the card and restart without holding BOOT. [Troubleshooting and backup guidance](docs/INSTALLATION.md)

Developers can compile locally using the [Hybrid build guide](docs/BUILDING.md). The browser installer requires no local development tools.

## Important warnings

Flashing can erase Pokémon and player progress. Keep verified paired backups before attempting an upgrade. Avoid erase-all, repartitioning and SD formatting as routine update steps. Removing the card can interrupt gameplay and block storage-dependent actions, including capture. If recovery blocks boot, preserve the device and card for diagnosis. [Recovery and storage](docs/SAVE-SYSTEM.md)

## Optional sprites

Open **Install Pokémon sprites** on the same installer. Boot the game on a writable FAT32 card, connect, choose a region and install. The browser converts credited source sheets and verifies each uploaded file on the card. Regional downloads currently cover 342 normal sprites, 312 shinies and 342 thumbnails across all seven regions. You can also import compatible art for any of the 809 species or download a regional ZIP for manual SD copy. USB artwork transfer requires rc.2 or later. Players on rc.1 can use manual copy without a firmware update. [Artwork and regional coverage](docs/ASSETS.md)

## Validation

The rc.1 baseline passed 94 native regression suite runs. Rc.2 adds a production artwork-transfer test to the Standard and Personal Hybrid runs. The ESP32-S3 Hybrid build passed. The no-sprite regression exercised battle, capture, persistence and recovery, and checked that removing storage prevented capture and ball debit. Mocked audio and sensor tests and the SDL emulator smoke test passed. A community tester reported installation and gameplay on rc.1. Physical validation of rc.2 and save-preserving upgrades is pending. [Validation results](docs/VALIDATION.md)

## Known issues

The `-C` variant and other boards are unvalidated. Touch/wake behavior, battery and audio performance, power-loss recovery and peer play still need physical testing. Farm assignments preserve frozen Collection records. [Known issues](docs/KNOWN-ISSUES.md)

## Credits

Quique Tortosa created TamaPoke. Dylan Dao and contributors expanded battles, gyms, parties and the emulator. Squithy and contributors provided the basis for the pedometer, shop catalogue and Explore drops. TheVaan and PR 32 contributors supplied selected SD and battle AI work. Nommy integrated the SD Collection, ownership, checkpoints and recovery. ShadowEnemyx’s fork was reviewed as a distribution reference. [Original TamaPoke](https://github.com/socquique/TamaPoke) · [Dylan’s fork](https://github.com/DylanPDao/TamaPoke) · [TamaPokeLAN](https://github.com/Squithy/TamaPokeLAN) · [Full credits](CREDITS.md)

## License and disclaimer

The traced firmware lineage carries the inherited MIT notice. Additional notices apply to the emulator font and data sources. Rights questions remain for bulk Pokémon data, named trainers and teams, fictional relationships, and branding. Free distribution, asset exclusions and the disclaimer below do not establish permission for those materials. [License](LICENSE) · [Provenance and third-party notices](docs/LICENSING.md)

This is an unofficial, non-commercial fan-made project. TamaPoke nommys edition is not affiliated with, sponsored by, or endorsed by Nintendo, Game Freak, Creatures Inc., or The Pokémon Company. Pokémon-related names, characters, and trademarks belong to their respective rights holders. No third-party Pokémon sprite packs or extracted game music are distributed with this repository.

## Contributing

Use GitHub Issues to report a bug or suggest an improvement. Include the firmware version, board model and steps that reproduce the issue using synthetic data. Code contributions are welcome through pull requests. [Issues](https://github.com/nommynomnom101/TamaPoke-nommys-edition/issues) · [Contribution guide](CONTRIBUTING.md) · [Security reporting](SECURITY.md)
