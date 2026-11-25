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

Original preview geometry, synthetic fixtures and short tone events were generated
for this candidate by `tools/generate_preview_assets.py`, under the MIT terms in
LICENSE. They do not reproduce the removed game art or music.

Historical material excluded: pret/pokered avatars and music (Nintendo/Game Freak/
Creatures), PMD SpriteCollab packs, SteGriff badge derivatives (Stephen Griffiths),
Kalos badge source, unknown-provenance battle backgrounds and old screenshots.
These acknowledgments do not assert permission to redistribute those materials.
See docs/LICENSING.md for revision evidence and outstanding obligations.
