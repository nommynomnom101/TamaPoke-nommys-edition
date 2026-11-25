# Upstream integration

Quique Tortosa’s TamaPoke supplies the original pet firmware. Dylan Dao’s fork expands the battle, gym, party, link, synth and emulator systems. This edition builds on that lineage and adapts pedometer, shop catalogue, Explore rarity and weighted drops from Squithy’s TamaPokeLAN. [Original project](https://github.com/socquique/TamaPoke) · [Dylan’s fork](https://github.com/DylanPDao/TamaPoke) · [Squithy’s revision](https://github.com/Squithy/TamaPokeLAN/tree/2ab120c9f24f715fb024cec31e25d3d2f41d8cc0)

Selected changes from TheVaan and the PR 32 contributors include SD thumbnail bounds and battle AI scoring fixes. The Hybrid storage system coordinates Collection, checkpoints, ownership and transfer journals. It commits rewards and party changes through its own save path. This edition also integrates touch timing, screen wake and power handling, and permits regional Explore with fallback graphics. [PR 32](https://github.com/DylanPDao/TamaPoke/pull/32) · [Save design](SAVE-SYSTEM.md)

ShadowEnemyx’s separate fork was reviewed as a distribution reference. No code change from that fork was identified in this candidate. [Credits](../CREDITS.md)
