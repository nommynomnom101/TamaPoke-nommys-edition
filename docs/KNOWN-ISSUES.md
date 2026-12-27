# Known issues in TamaPoke nommys edition

- Rights questions remain for the game data, trainers, fictional associations and branding. See [LICENSING.md](LICENSING.md).
- Hybrid requires verified writable Collection storage on microSD. A card without sprites works with built-in visuals. Empty artwork and unavailable or inconsistent save storage are separate conditions.
- Hybrid opens every region without a sprite pack. Explore selects independently of optional artwork. Legacy and Authority Preview retain their developer-mode behavior.
- The [public installer](WEB-INSTALLER.md) can replace existing firmware. Both choices overwrite boot selection and the partition table. Full erase also destroys internal saves. Recovery can block boot with a mismatched SD card. The local application-only update tool supports an offline verified forward plan. Hardware validation is pending.
- RC5 reads existing RC4 player checkpoints and preserves their binary layout. RC4 checks that money is no greater than lifetime steps, so a post-RC5 balance above that threshold requires RC5 to load. Restore a paired pre-update backup for rollback.
- Gym battles retain the deliberate level and hard-mode squad limits. Battle labels identify the stored level and the gym combat cap. LAN battles retain agreed team snapshots.
- Caught Pokémon retain the existing non-prestige training allowance. The training panel measures completion against the currently unlocked cap.
- Scheduled wild encounters retain their free catch action. Explore and Bag balls consume inventory.
- Physical acceptance, paired peer testing and live install/update verification remain outstanding. See [INSTALLATION.md](INSTALLATION.md).
- Personal mode uses isolated storage and asks for consent on the first boot of an empty isolated game, including after reset.
- [Farm](FARM.md) is local-only. Its v3 save blocks RC5 downgrade. Storage errors can suspend gameplay until recovery. Physical RTC continuity, sprite memory use, display responsiveness and power interruptions remain unverified.

USB sprite transfer requires ART2 firmware and desktop Web Serial. The built-in catalog covers part of each region. Physical rc.2 transfer, card power-loss recovery and sustained performance remain unverified. [Coverage and manual SD copy](ASSETS.md)
