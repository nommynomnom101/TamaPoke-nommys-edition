# Building and host testing

Install Python 3.13 and Arduino CLI on Windows, then reopen PowerShell and check that `python --version` and `arduino-cli version` work. Use the stable Espressif package index and these dependency versions. [Arduino CLI installation](https://arduino.github.io/arduino-cli/latest/installation/) · [Espressif package index instructions](https://docs.espressif.com/projects/arduino-esp32/en/latest/installing.html)

```powershell
$espIndex = 'https://espressif.github.io/arduino-esp32/package_esp32_index.json'
arduino-cli core update-index --additional-urls $espIndex
arduino-cli core install esp32:esp32@3.3.12 --additional-urls $espIndex
arduino-cli lib install "GFX Library for Arduino@1.6.9" "SensorLib@0.5.2" "XPowersLib@0.3.3"
```

Choose **Code → Download ZIP** on GitHub and extract it. Name the folder containing `TamaPoke.ino` **TamaPoke**. Open PowerShell in that folder and run the following commands. The compiler uses the built-in geometry and tones.

```powershell
python tools/generate_preview_assets.py --check
pwsh -ExecutionPolicy Bypass -File tools/build-esp32.ps1 -Mode Hybrid
```

The script stages only root firmware files, writes ignored build output, and only
compiles. It never uploads. Its FQBN is
`esp32:esp32:esp32s3:CDCOnBoot=cdc,FlashSize=16M,PSRAM=opi,PartitionScheme=app3M_fat9M_16MB`.
Hybrid enables `TAMAPOKE_AUTHORITY_BOOT=1`, `TAMAPOKE_AUTHORITY_GAMEPLAY=1`,
`TAMAPOKE_ESP32_HYBRID_WRITES=1` and the partition write/erase linker wrappers.
Do not drop those wrappers. Preview mode is authority-preview, not the full game;
Legacy and Personal remain developer configurations, with distinct version labels.
Personal uses separate storage namespaces and is not a migration mechanism.
The Standard compiled images are under `build/hybrid-rc-final-esp32/`.
Build the isolated Personal configuration with
`pwsh -ExecutionPolicy Bypass -File tools/build-esp32.ps1 -Mode Personal`.
Its output is `build/hybrid-personal-esp32/`. Both use the same 3 MiB application partition. See
[installation](INSTALLATION.md) for the spare-board first-install procedure and
the separate requirements for updating an existing game.

To stage local Farm archives after both builds and the tests, run the following
from a clean, committed Farm checkout. Choose an unused output directory.
The script checks the staged sources, profile, linked safeguards, image format,
partitions, hashes and archive contents. It does not publish or flash anything.

```powershell
python tools/package_farm.py --hybrid build/hybrid-rc-final-esp32 --personal build/hybrid-personal-esp32 --tide 3 --output build/tide3-candidate
```

Use PowerShell 7 (`pwsh`) for the build helper when the Windows profile path contains spaces.
Native tests require Visual Studio 2022 C++ Build Tools, x64 Developer PowerShell:

```powershell
python tools/emu/tests/run-windows.py legacy
python tools/emu/tests/run-windows.py preview
python tools/emu/tests/run-windows.py hybrid
python tools/emu/tests/run-windows.py hybrid --personal
python tools/emu/tests/audiohw/run-windows.py
python tools/emu/tests/sensorlib/run-windows.py --sensorlib <SensorLib-src-directory>
```

All native saves are temporary synthetic fixtures. The runner generates synthetic
sprite inputs automatically; it does not need bundled artwork. Optional SDL smoke
testing requires the SDL2 VC SDK via `--sdl-sdk`. The inherited Unix runner remains
available, but is not the validated portable preview path yet.

The build helper remaps the local profile path in C and C++ compiler diagnostics. The browser packager verifies this flag and rejects personal paths in the firmware images. Build metadata and debug output may still contain machine-specific paths. Distribute only the verified installer artifacts, and keep the build directory private.
Reproducible asset generation is checked; byte-identical firmware builds are not claimed.
