# Save system and integrity

Hybrid gameplay uses the `tamapoke` NVS namespace and `/collection` SD root.
Personal mode uses `tp_personal1` and `/tp-personal1` instead. Do not mix those
namespaces or treat isolation as a backup. Existing schemas and namespace strings
remain unchanged in RC5. The player wallet is independent of lifetime steps,
so RC4 may reject a new RC5 balance exceeding lifetime steps. Preserve a paired
pre-update backup for rollback.

Player/Pokémon checkpoints, snapshot codecs, persistent identities and ownership
records allow the authority layer to decide which state can be admitted. SD
collection records preserve stored Pokémon; transfer/migration journals allow
interrupted operations to be reconciled. Gameplay commits coordinate player and
Pokémon state. Recovery paths must refuse inconsistent state rather than silently
replace it with a new collection. Native tests exercise faults and interrupted writes. RC5 rechecks failed
verification at bounded intervals (starting at 500 ms, then up to 5 seconds)
and offers Retry Now. Recovery never exposes a reset action. Persistent
failures remain on the recovery screen until the paired storage passes admission.
Previously interrupted reset markers require service.

These safeguards are not a data-loss warranty. SD failure, NVS corruption,
incompatible partitions or unverified upgrades remain risks. Keep verified copies
of BOTH flash/NVS and SD, and never post actual saves or identifiers in bug reports.
The [Farm candidate](FARM.md) adds a v3 player and v3 authority intent on first use.
The same checkpoint commits plots, berry stock, wallet and care together. Assignments
hold stable IDs only. Inactive Pokémon remain frozen. Preserve the matching pre-Farm
flash and SD pair. RC5 readers reject Farm saves.
