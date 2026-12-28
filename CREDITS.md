# Credits for TamaPoke nommys edition

- **Quique Tortosa** — original TamaPoke firmware and foundation:
  https://github.com/socquique/TamaPoke
- **Dylan Dao and contributors** — battle, gym, party/box, link, emulator,
  synth and expanded gameplay foundation: https://github.com/DylanPDao/TamaPoke
- **TheVaan and the PR 32 contributors** — SD and battle AI changes reviewed and
  adapted for preview.2. [Upstream pull request](https://github.com/DylanPDao/TamaPoke/pull/32)
- **Squithy and contributors** — adapted pedometer, shop catalogue, Explore rarity
  and weighted item drops from revision `2ab120c9f24f715fb024cec31e25d3d2f41d8cc0`:
  https://github.com/Squithy/TamaPokeLAN/tree/2ab120c9f24f715fb024cec31e25d3d2f41d8cc0
- **Nommy** — SD collection, identity/ownership, checkpoint/recovery integration,
  gameplay integration and stabilization work in this candidate.
- **ShadowEnemyx** — separate community fork reviewed as a distribution
  reference at `b91a02e`. The release incorporates no changes from that fork.
  [ShadowEnemyx's TamaPoke fork](https://github.com/ShadowEnemyx/TamaPoke)
- **Adafruit Industries** — emulator bitmap font derived from Adafruit_GFX.
  The BSD notice, conditions and disclaimer are preserved in `tools/emu/font.cpp`.
- **moononournation**, **Lewis He**, and **Waveshare** — external display,
  SensorLib, XPowersLib and board support. These libraries are not vendored.
- **Paul Hallett, PokéAPI contributors and Veekun** — data sources for the dex
  and learnsets. The original generators also contain hand-curated tables.
  The gym-team verifier refers to pret's Crystal, Emerald and Platinum data.
  See [provenance and notices](docs/LICENSING.md).

## Embedded and optional art

- Stephen Griffiths (SteGriff), 2011. **Pokémon Badges**, vector redraws traced from Bulbapedia. This release restores the first 40 upstream indexed adaptations with palette and scale changes. The Creative Commons attribution license covers Griffiths’ contribution. Rights in the game’s badge designs remain with their respective owners. [Original vectors and notice](https://github.com/SteGriff/pokemon-badges) · [CC BY 3.0](https://creativecommons.org/licenses/by/3.0/)
- The nine hand-drawn starter arrays come from TamaPoke's upstream drawing pipeline. The original MIT notice applies within the contributors’ rights. [Drawing source](https://github.com/DylanPDao/TamaPoke/blob/7555af981e2956642d5b415af65c7144e91c9e2f/tools/sprites.py)
- Tide 2 adds twelve original battlefields drawn by `tools/draw_battlefields.py`. For sources, composition references and packing instructions see [Tide 2](docs/TIDE2.md).
- Tide 1 replaces the landscape sheet with original integer-coordinate drawings made for this project in `tools/tide_art.py`. The Mart interior comes from the same script. No source tiles, sprite sheets, screenshots or textures were imported for these illustrations.
- Nommy supplied the twelve original retro pixel-art battle scenes in rc.3, using Dylan Dao’s work as a stylistic reference. Eight traveler portraits, eight Kalos medals and eight Alola trial medals were prepared for this edition. The bundled tones and synthetic test fixtures were created for the public source release.
- PMD Sprite Collaboration artists supply the optional source sheets. Each converted file and its associated thumbnail credits its named contributors under the terms in the pinned catalog. Retain these credits with shared conversions. [Per-file credits](https://nommynomnom101.github.io/TamaPoke-nommys-edition/catalog/credits.txt) · [Contributors’ terms](https://github.com/PMDCollab/SpriteCollab/tree/81c126715dbf8e333ed940113c223f4fa1b88921/license_history)

Extracted trainer art and music, the old Kalos sheet and backgrounds with unresolved provenance are excluded. Pokémon and associated character designs belong to their respective owners.
