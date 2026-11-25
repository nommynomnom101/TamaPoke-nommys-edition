# Save system and integrity

Hybrid gameplay uses the `tamapoke` NVS namespace and `/collection` SD root.
Personal mode uses `tp_personal1` and `/tp-personal1` instead. Do not mix those
namespaces or treat isolation as a backup. Existing schemas and namespace strings
were not changed for this export.

Player/Pokémon checkpoints, snapshot codecs, persistent identities and ownership
records allow the authority layer to decide which state can be admitted. SD
collection records preserve stored Pokémon; transfer/migration journals allow
interrupted operations to be reconciled. Gameplay commits coordinate player and
Pokémon state. Recovery paths must refuse inconsistent state rather than silently
replace it with a new collection. Native tests exercise faults and interrupted writes.

These safeguards are not a data-loss warranty. SD failure, NVS corruption,
incompatible partitions or unverified upgrades remain risks. Keep verified copies
of BOTH flash/NVS and SD, and never post actual saves or identifiers in bug reports.
Frozen storage exists; autonomous Farm growth/production is not implemented here.
