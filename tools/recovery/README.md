# Paired recovery and application-only updates

Use this procedure only after controlled validation on the supported Waveshare
ESP32-S3-Touch-AMOLED-1.75. Keep the original flash backup, card copy, and exact
source-application build in separate offline storage. Treat these files as
private player data. Use a spare board and disposable copies during validation.

## Capture a pair

From a normally running compatible Hybrid device, close other serial monitors
and use PowerShell. Set the port to the device's verified USB serial port.

```powershell
& tools/recovery/backup-tamapoke.ps1 -Port COMx
```

The script takes the firmware's read-only SD snapshot lock, validates the TKPS
export and its CRC, inventories every SD file, copies each file with device CRC
and SHA-256 checks, and rechecks the frozen NVS export. It requests the firmware's
hold-for-reset state, reads exactly 16 MiB of internal flash, and leaves the
board in download mode. It never formats the card. A skipped or failed flash
capture cannot qualify for an update. Leave the card inserted and the board in
download mode. Any restart, card change or intervening gameplay invalidates
the controlled update procedure.

## Diagnose offline

Build the matching native inspector with MSVC before inspecting a pair.

```powershell
python tools/emu/tests/run-windows.py hybrid --suite gameplay_save
python tools/emu/tests/run-windows.py hybrid --personal --suite gameplay_save
& tools/recovery/inspect-pmeta.ps1 -ExportPath <pair>/nvs-export.txt -SdDirectory <pair>/sdcard
```

For Personal, specify `-NativeInspector build/windows-native-hybrid-personal/gameplay_save_test.exe`.
The inspector imports TKPS into test RAM and reads the supplied Collection with
the production authority and ownership readers. It reports SD, checkpoint,
Party and journal evidence and asserts zero writes. A successful diagnostic
exit establishes read-only inspection, while the stricter updater admission
requires committed matching authority and ownership with healthy storage.
Do not import these files onto a live device during diagnosis.

## Plan an application-only update

Retain the exact trusted original Arduino output directory for the installed
release and the verified target build directory, including the application,
partition table, bootloader, build.options.json and map. A rebuild can differ
from the installed image. For a browser-installed Standard source, a trusted
retained installer directory (its build.json and all four hash-named images,
verified against the original release checksums) is also supported. The
installer's build metadata attests to the linked safeguards, while the raw
source bytes are compared exactly to the selected application in the backup.
The target must be a local verified Arduino output with linked-symbol evidence.
The updater admits reviewed stabilization-1, stabilization-5 and
community rc.3, rc.4, rc.5 and Farm rc.1 Hybrid/Personal source versions.
Targets are community rc.4, rc.5 and Farm rc.1. RC5 to RC4 is refused because
RC4 may reject a wallet containing battle earnings above lifetime steps.
Farm to an earlier version is refused because RC5 cannot read a v3 player
or replay intent. Keep the original matched pre-Farm backup and firmware.
See [Farm save compatibility](../../docs/FARM.md).
It refuses cross-profile conversion, uncommitted or mismatched saves, divergent
bootloaders, unknown OTA selection, and changed partition tables. An earlier
Legacy or unhanded-off populated NVS Box needs a separate staged migration on
disposable copies before this procedure.

```powershell
python tools/recovery/application_update.py --backup <pair> --source <exact-source-build> --target build/hybrid-rc-final-esp32 --inspector build/windows-native-hybrid/gameplay_save_test.exe
```

This command is offline. It checks the complete paired inventory, CRCs, hashes,
TKPS structure, read-only authority/ownership admission, exact source bytes in
the selected slot, reviewed ESP image structure, linked partition safeguards and
partition/OTA layout. For Personal, use the corresponding Personal target and
Personal inspector. Historical captures can be inspected, but live update
requires the new capture protocol with hold-for-reset.

## Controlled write and retry

After authorization and the offline plan passes, repeat the exact command with
`--write --confirm APP-ONLY --port COMx --esptool <path-to-esptool.exe>`.
The board must already be in download mode. The tool first compares all 16 MiB
of current flash with the paired capture. It creates an unverified receipt
before writing the exact selected app slot, reads the entire flash back, checks
the new application and every byte outside that slot, and keeps the board in
download mode.

If interrupted, keep the board in download mode, retain the original paired
backup and receipt, and diagnose the connection. The original command plus
`--recover-partial` can retry the identical target and slot when the unverified
receipt matches and all protected bytes still match the pair. If protected
bytes differ, stop and use a specialist recovery procedure on copies. No
automatic full-erase, partition rewrite or NVS import is provided.

Verified bytes and a matching logical pair do not guarantee successful runtime
upgrade or rollback. Capture pairing depends on the firmware's snapshot lock,
the immediate transition to download mode, and keeping the same untouched card.
The tool verifies the raw flash image and logical TKPS export independently;
it does not independently decode the raw NVS partition into TKPS. An interrupted
checkpoint, pending ownership transfer, unmatched inventory or unsupported
save schema requires recovery on isolated copies before an update. A rollback
after gameplay may require the original paired backup and a compatible
firmware, with all changes after that capture lost. Do not restore a complete
flash dump to an in-use board without a separately approved recovery plan.

The public browser installation still writes the complete four-region layout,
including OTA initialization. Its optional full erase requires the typed
confirmation. Browser Web Serial cannot establish all of the paired-save
admission and source image evidence used here.
