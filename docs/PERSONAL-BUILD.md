# Personal builds from the shared source

The same source builds Standard Hybrid and Personal Hybrid. Both use the
reviewed 16 MiB ESP32-S3 partition layout and the same guarded checkpoint code.
Personal selects `tp_personal1` NVS and `/tp-personal1` on the card, with
explicit first-use consent. Standard uses `tamapoke` and `/collection`.
Use a separate card with Personal artwork and disposable saves for testing.

```powershell
& tools/build-esp32.ps1 -Mode Hybrid
& tools/build-esp32.ps1 -Mode Personal
```

The Standard build needs only tracked firmware sources and pinned toolchain
dependencies. See [BUILDING.md](BUILDING.md). Personal uses the same build
inputs with the additional `TAMAPOKE_PERSONAL_TEST=1` compile flag. It does not
automatically transfer an existing Standard game to the Personal namespace.
Use a matching source/target mode when testing the updater.

Create `local-only/` for personal notes, permitted artwork packs and local
configuration files. Keep local secrets outside the source files. Keep
device-specific saves, firmware build artifacts and flash/card backups in the
ignored `build/` and `backups/` directories or secure separate storage.
Player-configurable settings live in the selected runtime namespace. The build
script copies only the top-level firmware sources into its temporary sketch,
and it never packages the ignored artwork directory.

Use the browser artwork installer with files or packs you have permission to
use, or copy compatible TPK2, legacy TPK1 and TPTH files to `/mons` on the
separate card while the board is powered off. Preserve artist credits and
applicable terms. An absent or invalid animation falls back to built-in art or
a visible species number. The gameplay catalog remains available.

Before distribution, run `python tools/check_public_candidate.py --allow-remote`.
It checks tracked and non-ignored candidate files, including files force-added
from ignored local directories. The Standard browser packager validates the
exact Standard compile flags and requires a clean checkout. A Personal build
cannot be packaged by the Standard packager.
