# Artwork and regional sprites

The [Tide 2 battle revision](TIDE2.md) adds an independent 12-cell field atlas and aligns both combatants to terrain. The earlier local [Tide 1 candidate](TIDE.md) uses a new environment sheet and an embedded Mart interior. The rc.3 and Farm screenshots below are historical.

Hybrid embeds twelve 240 × 112 battle scenes, eight 16 × 16 traveler avatars, seven sets of eight 32 × 32 badges and the nine upstream hand-drawn starter sprites. The original small icons and egg patterns remain in the firmware. The game uses a built-in or text fallback for other species when card art is absent. Hybrid requires a writable FAT32 card for gameplay.

| Embedded asset | Firmware artwork |
| --- | --- |
| Backgrounds | Original retro pixel-art illustrations of meadow, beach, forest, volcano, mountain and snow. Each biome uses a matching day and night pair. |
| Gym badges | Restored the first five regions’ indexed adaptations of Stephen Griffiths’ badge vectors. Eight new Kalos medal designs replace the uncertain original sheet. Eight original Alola trial medals follow the existing captains and kahunas in order. |
| Avatars | Eight new pixel-art travelers occupy the original selection indices. The earlier avatars were extracted from game graphics. |
| Starters | Restored the nine starter poses from the MIT-licensed upstream drawing tables. Species indices, stats, avatars’ saved indices and badge bits retain their original meanings. |

The editable sheets and reference hashes are in `tools/art`. Run `python tools/pack_embedded_art.py --check` with Pillow to repack in memory and compare the indexed arrays. The previous preview generator now only verifies hashes or emits synthetic sprites into an explicit fixture folder.

| Battle screen in the Hybrid emulator | Earned Alola medals in the Hybrid emulator |
| --- | --- |
| ![Night battle overlooking the coast](screens/battle-art.png) | ![Eight trial medals in saved ladder order](screens/trial-art.png) |

## Install animations

Open [Install Pokémon sprites](https://nommynomnom101.github.io/TamaPoke-nommys-edition/#sprites) in desktop Chrome or Edge. Boot into normal gameplay with writable storage. Connect with a data cable, click **Connect TamaPoke**, select the port and choose a region or all available regions. The browser checks the existing files, converts missing artwork and transfers one file at a time. Wait for the verified file count, disconnect and restart to reload the shared thumbnail index. For an interrupted transfer, wait up to two minutes, reconnect and repeat. Completed matching files are skipped.

On rc.1, Hybrid blocks serial uploads. Use the regional ZIP and merge its `mons` folder into the card while the board is powered off, or review the risks of a firmware update. Manual copying of a regional `thumbs.bin` over an existing index can hide previously installed thumbnails. Keep the old index or use USB merging.

| Region | Dex | Normal and thumbnail | Shiny |
| --- | --- | ---: | ---: |
| Kanto | 1–151 | 17 | 6 |
| Johto | 152–251 | 13 | 5 |
| Hoenn | 252–386 | 11 | 3 |
| Sinnoh | 387–493 | 3 | 1 |
| Unova | 494–649 | 143 | 142 |
| Kalos | 650–721 | 71 | 71 |
| Alola | 722–809 | 84 | 84 |
| Total | 809 species | 342 | 312 |

The catalog verifier re-encoded all 654 animations (100,608,202 packed bytes) and validated all 342 normal thumbnails. Run `node installer/test-catalog.mjs path/to/SpriteCollab` after installing the pinned browser dependencies under `build`. The page shows exact catalog coverage and source transfer estimates before caching. Every normal catalog entry supplies an Idle-frame thumbnail. Missing shinies fall back to normal sprites. Missing sprites and thumbnails leave the ordinary game fallback available. Partial installations cover only the files actually present.

## Source and formats

The public site hosts regional conversion recipes, hashes and individual credits. Your browser fetches source sheets directly from a pinned SpriteCollab revision, checks SHA-256 before decoding and verifies the packed TPK2 output against an independent Python conversion. The catalog accepts named contributors with documented PMDCollab_1, PMDCollab_2 or CC_BY-NC_4 contributions, including credited alternate depictions of the same species. Official-game credits, unknown terms and unresolved artist names are excluded. Converted downloads include credits. Character rights are separate. [Artist credits and terms](https://nommynomnom101.github.io/TamaPoke-nommys-edition/catalog/credits.txt) · [Pinned source and license history](https://github.com/PMDCollab/SpriteCollab/tree/81c126715dbf8e333ed940113c223f4fa1b88921/license_history)

To reproduce the catalog, use a checkout of that exact revision with Pillow and `python tools/sprite_catalog.py path/to/SpriteCollab`. A partial clone in non-cone sparse mode can use `--fetch` to retrieve the required sources.

Under Manual SD copy and personal packs, select compatible .bin files or a TPAK .pak you have permission to use. The page validates names, sizes, headers, palettes and animation bounds. Personal files have no published reference hash. TPK2 names are `p001.bin` and `ps001.bin`, legacy TPK1 names are `001.bin` and `s001.bin`, and the TPTH index is `thumbs.bin`. The game uses three-digit dex numbers through 809. USB uploads use only these canonical files in `/mons`.

The firmware streams acknowledged 2,048-byte chunks to a temporary sibling, checks length and CRC32 on readback, then swaps the completed file into place. It retains the previous file during the swap. A repeated install checks the existing file before writing. Back up valuable cards. Physical card behavior during power loss and sustained USB throughput await real-board testing.
