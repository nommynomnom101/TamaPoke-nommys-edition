# Upstream integration

Quique Tortosa’s TamaPoke supplies the original pet firmware. Dylan Dao’s fork expands the battle, gym, party, link, synth and emulator systems. This edition builds on that lineage and adapts pedometer, shop catalogue, Explore rarity and weighted drops from Squithy’s TamaPokeLAN. [Original project](https://github.com/socquique/TamaPoke) · [Dylan’s fork](https://github.com/DylanPDao/TamaPoke) · [Squithy’s revision](https://github.com/Squithy/TamaPokeLAN/tree/2ab120c9f24f715fb024cec31e25d3d2f41d8cc0)

Selected changes from TheVaan and the PR 32 contributors include SD thumbnail bounds and battle AI scoring fixes. The Hybrid storage system coordinates Collection, checkpoints, ownership and transfer journals. It commits rewards and party changes through its own save path. This edition also integrates touch timing, screen wake and power handling, and permits regional Explore with fallback graphics. [PR 32](https://github.com/DylanPDao/TamaPoke/pull/32) · [Save design](SAVE-SYSTEM.md)

ShadowEnemyx’s separate fork was reviewed as a distribution reference. No code change from that fork was identified in this candidate. [Credits](../CREDITS.md)

## Consolidation review

The dispositions below apply to the development candidate built from community rc.3.
The storage admission, checkpoint and ownership architecture remain the Hybrid implementation.

| Historical change | Disposition and rationale |
|---|---|
| Short animation and UI deadlines (upstream 3520af0) | Adapted modulo-millis comparisons, inactive sentinel protection and expiration cleanup to existing Pet and sketch timers. The gameplay checkpoint ceremony remains authoritative. |
| File bounds, malformed sprite protection and SD mount (41bbc38) | Adapted the shared strict TPK2 decoder, TPK1 size and palette validation, and native fixture support. The existing safe mount and TPTH boundary checks are retained. On-device formatting is excluded. |
| Save load clamps and candidate pool size (63f8aae) | Expanded the candidate bound to the dex size and retained saturated care mistakes. Existing Hybrid checkpoint codecs reject invalid saves. Automatic replacement of an invalid active creature and legacy move-queue schema changes are deferred pending compatible recovery requirements. |
| Gym persistence, AI, Party and removal safety (e78b189, c1849de, a5cf8d9) | Already integrated in the Hybrid reward, removal and ownership paths or covered by existing tests. Retain the public implementations and review any future navigation improvements independently. |
| PMU reliability and first-frame power behavior (55c2bfd, 237af03, de486b0) | Existing rc.3 power policy and physical boot handling remain. Additional rendering cadence and diagnostics changes are deferred until board evidence is available. |
| Legacy Box migration, handoff markers and guarded writes | Archived migration branch retains the direct legacy Box conversion. Hybrid understands the completed handoff and blocks unhanded-off populated storage. Document staged migration on disposable copies and retain original firmware and pair. The alternate storage architecture is unsuitable for direct integration. The paired backup verifier and guarded application updater are incorporated in local recovery tools. |
| Link keepalive, retry and loop-driven link turns (f4701a7, d6e88f1) | Deferred. These affect two-peer compatibility, UI dispatch and save settlement. Validate both peers and Hybrid reward behavior before porting. |
| Nonblocking serial (1618a88), selective PUT reload (77d4887) | Deferred. ART2 and locked backup commands have binary framing and timeout behavior that require separate device and serial validation. Current ART2 staging, CRC and recovery are retained. |
| Reduced deferred saves, move/avatar writes and health counters (6281b25, d82ecbe, 7a71963, c591f2d) | Hybrid already owns durable reward and player state publication. The upstream Legacy save scheduling and additional diagnostics require an independent checkpoint and write-budget review. |
| Rendering and dex-count caching (b1b627a, 0e83bea, 83e010e, 3425663) | Deferred until measured performance indicates value. Existing public framebuffer, power cadence and checkpoint-backed dex ownership are retained. |
| Screen routing, unreachable return and tests (e5d65ed, 17da4f1, 4c8b516) | Current public screens, release touch flow and tests remain. The divergent language-onboarding routing does not apply directly. |
| Language, farewell, battle-energy and 3.13 installer (8eb6414, 4a0a9e6, 4d611d0, 8b73f70, d7b72bd, 7555af9, c65873f, ee35c7d) | New localization and gameplay preferences are deferred. They change deliberate public rc.3 behavior or require a new compatible save format. No 3.13 installer binaries are imported. |

No historical graphical or audio asset payload is restored. The existing public asset
catalog, licensing and provenance remain in place.
