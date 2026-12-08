# Known issues in TamaPoke nommys edition

- Rights questions remain for the game data, trainers, fictional associations and branding. See [LICENSING.md](LICENSING.md).
- Hybrid requires verified writable Collection storage on microSD. A card without sprites works with built-in visuals. Empty artwork and unavailable or inconsistent save storage are separate conditions.
- Hybrid opens every region without a sprite pack. Explore prefers detectable installed artwork when available and falls back to the ordinary regional pool otherwise. Legacy and Authority Preview retain their developer-mode behavior.
- The [public installer](WEB-INSTALLER.md) can replace existing firmware. Both choices overwrite boot selection and the partition table. Full erase also destroys internal saves. Recovery can block boot with a mismatched SD card. There is no verified upgrade or rollback procedure.
- Physical acceptance, older-save migration, paired peer testing and install/rollback verification remain outstanding. See [INSTALLATION.md](INSTALLATION.md).
- Personal mode uses isolated storage and asks for consent on the first boot of an empty isolated game, including after reset.
- Pokémon Farm remains planned. The implemented Collection stores frozen records.

USB sprite transfer requires ART2 firmware and desktop Web Serial. The built-in catalog covers part of each region. Physical rc.2 transfer, card power-loss recovery and sustained performance remain unverified. [Coverage and manual SD copy](ASSETS.md)
