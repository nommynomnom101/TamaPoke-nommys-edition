# Farm RC1 verification record

The firmware and test reference is d3aa41948106c69fc335beb92a5341e39a61723e. This record adds documentation and emulator captures only. The final swipe candidate replaces the earlier menu build. Only use the app hashes listed here.
The working branch is codex/farm-rc1. Public release, web installer deployment and hardware acceptance are pending.

## Verified applications

| Version | App image bytes | Free bytes per slot | App SHA-256 |
| --- | ---: | ---: | --- |
| 3.12-farm-rc.1 | 1,892,240 | 1,253,488 | `a3c99e669e680fe93fb1e87e32c40070e432663303c24231d004db10ee1a9a4b` |
| 3.12-farm-rc.1-personal | 1,892,480 | 1,253,248 | `6960537895719f40b008d82d59972e0f47b6d2e9c4e2f953998c717c6166de50` |

The headroom uses complete binary lengths, including image metadata. Both app slots are 3,145,728 bytes. The target is ESP32-S3 with 16 MiB flash, OPI PSRAM and the original app3M_fat9M_16MB partition scheme. The package check matched all 78 staged firmware inputs to the checkout and verified ESP image structure, partition table digest, OTA initializer, build flags and linked partition safeguards. The unchanged 24 KiB loop stack still requires physical high-water measurement. The compiler reports 1,184 bytes for the Farm action frame and 1,248 bytes for the helper portrait loader. These figures exclude callees. Optional fallback portraits allocate at most 12 KiB of retained PSRAM, plus a temporary PMD file during loading.

## Compatibility and testing

- Public main and consolidation were both c55cc451c6c24159ac170f826a429a0bbf17d52f. Private main was 62c2cb3dbde1d1ba8a0291f9ac46faeb19195270. Private stabilization-5 was b25806223dad8cd35557d258697d7287b5d6f1af. The local dirty development root was d28f742beb00bc0cbdfb2a5a3dc4d9ac13263e60. The Farm fork retains the newer RC5 integration.
- The DylanPDao main reference was 6cd04669572fb2980d8520a74ed7f5a4c86dbadb. The Squithy/TamaPokeLAN reference was 2ab120c9f24f715fb024cec31e25d3d2f41d8cc0. Farm uses the existing integrated shop, steps, berry preferences and care code.
- Standard and Personal each passed three native suites and SDL smoke. Legacy passed 50 suites and Preview passed 40. The audio and sensor harnesses, TKPS parser and SD inventory checks passed. See [test detail and emulator captures](VALIDATION.md).
- RC5-to-Farm application-only updates passed offline tests for each profile with real firmware files and simulated flash. Tests checked both OTA selections, incorrect input, stale flash, partial-write retry, protected bytes, cross-version downgrade refusal and paired read-only admission.
- No real flash, card modification or recovery was attempted. A physically matched pre-Farm backup is essential. RC5 rejected the synthetic Farm pairs. See [Farm instructions](FARM.md) and [physical acceptance](CONTROLLED-VALIDATION.md).

Rebuild from the named branch with PowerShell 7 and the pinned tools in [Building](BUILDING.md). Use a new local output directory when running the package script. Build timestamps and toolchain paths may affect binary reproducibility. Treat the archived hashes as specific to this run.
