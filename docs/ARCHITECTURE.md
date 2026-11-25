# Architecture

The root layout remains an Arduino sketch to avoid a risky firmware refactor.
`TamaPoke.ino` owns UI and orchestration; `pet`, `party`, `battle`, `wild`, `items`
and `pedometer` provide gameplay. `rtcbat`, `audio`, `sdmon` and `pin_config` bind
the target hardware. `power_policy.h` isolates power decisions.

`collection` owns SD records and indexes; `pokemon_snapshot_codec` and the wire
headers define persisted data. `save_authority`, `boot_authority`,
`gameplay_save`, `ownership`, `transfer` and `collection_migration` coordinate
admission, recovery and transitions. NVS write guards are linked for hybrid builds.
`link`/`linknow` implement peer communication; possession/identity checks do not
constitute cryptographic authentication against hostile peers.

`tools/emu` compiles real logic against host stubs. Synthetic SD/NVS faults test
recovery invariants without accessing hardware. Hardware drivers and electrical
timing still require separate board acceptance. Preview asset interfaces are
unchanged, but their rendered content and tone sequences have been replaced.
