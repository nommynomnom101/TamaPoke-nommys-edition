param(
  [ValidateSet('Legacy', 'Preview', 'Hybrid', 'Personal')]
  [string]$Mode = 'Hybrid',
  [ValidateRange(1, 64)]
  [int]$Jobs = 4,
  [string]$BuildDirectory,
  [switch]$ReuseBuildDirectory
)

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..')).Path
$build = Join-Path $root 'build'
$stage = Join-Path $build ('esp32-source-' + [guid]::NewGuid().ToString('N'))
$sketch = Join-Path $stage 'TamaPoke'
$fqbn = 'esp32:esp32:esp32s3:CDCOnBoot=cdc,FlashSize=16M,PSRAM=opi,PartitionScheme=app3M_fat9M_16MB'
$wrap = '-Wl,--wrap=esp_partition_write,--wrap=esp_partition_write_raw,--wrap=esp_partition_erase_range'
$flags = @()
switch ($Mode) {
  'Legacy' { $output = 'hybrid-rc-legacy-esp32' }
  'Preview' {
    $output = 'hybrid-rc-preview-esp32'
    $flags = @('--build-property', 'compiler.cpp.extra_flags=-DTAMAPOKE_AUTHORITY_BOOT=1',
      '--build-property', "compiler.c.elf.extra_flags=$wrap,-u,tamapoke_gameplay_save_link")
  }
  'Hybrid' {
    $output = 'hybrid-rc-final-esp32'
    $flags = @('--build-property', 'compiler.cpp.extra_flags=-DTAMAPOKE_AUTHORITY_BOOT=1 -DTAMAPOKE_AUTHORITY_GAMEPLAY=1 -DTAMAPOKE_ESP32_HYBRID_WRITES=1 -fstack-usage',
      '--build-property', "compiler.c.elf.extra_flags=$wrap")
  }
  'Personal' {
    $output = 'hybrid-personal-esp32'
    $flags = @('--build-property', 'compiler.cpp.extra_flags=-DTAMAPOKE_AUTHORITY_BOOT=1 -DTAMAPOKE_AUTHORITY_GAMEPLAY=1 -DTAMAPOKE_ESP32_HYBRID_WRITES=1 -DTAMAPOKE_PERSONAL_TEST=1 -fstack-usage',
      '--build-property', "compiler.c.elf.extra_flags=$wrap")
  }
}

# GCC can embed absolute __FILE__ strings from the Arduino core and third
# party libraries in the application. Remap the local profile for both C and
# C++ compilation. These machine-specific flags belong only in build metadata.
$profilePath = if ([IO.Path]::DirectorySeparatorChar -eq '\') { $env:USERPROFILE } else { $env:HOME }
if (!$profilePath) { throw 'Cannot identify a local profile path for firmware path remapping' }
$pathMap = '"-ffile-prefix-map=' + $profilePath + '=/build-profile"'
$cppIndex = -1
for ($i = 0; $i -lt $flags.Count; ++$i) {
  if ($flags[$i].StartsWith('compiler.cpp.extra_flags=')) { $cppIndex = $i; break }
}
if ($cppIndex -ge 0) { $flags[$cppIndex] += ' ' + $pathMap }
else { $flags += @('--build-property', "compiler.cpp.extra_flags=$pathMap") }
$flags += @('--build-property', "compiler.c.extra_flags=$pathMap")

if ($BuildDirectory) {
  $outputPath=[IO.Path]::GetFullPath((Join-Path $root $BuildDirectory))
  $buildPrefix=$build+[IO.Path]::DirectorySeparatorChar
  if (!$outputPath.StartsWith($buildPrefix,[StringComparison]::OrdinalIgnoreCase)) {
    throw 'BuildDirectory must be inside the repository build directory'
  }
  if ((Test-Path -LiteralPath $outputPath) -and !$ReuseBuildDirectory) {
    throw 'Dedicated build directory must not already exist (or explicitly use -ReuseBuildDirectory)'
  }
} else { $outputPath=Join-Path $build $output }

New-Item -ItemType Directory -Path $sketch -Force | Out-Null
try {
  # Arduino scans the sketch directory recursively. Compile only the firmware
  # sources so a parallel emulator run can create and remove test fixtures.
  Get-ChildItem -LiteralPath $root -File | Where-Object Extension -in '.ino', '.cpp', '.h' |
    ForEach-Object { Copy-Item -LiteralPath $_.FullName -Destination $sketch }
  & arduino-cli compile --fqbn $fqbn --jobs $Jobs --build-path $outputPath @flags $sketch
  $status = $LASTEXITCODE
  if ($status -ne 0) { throw "Arduino compilation failed with exit code $status" }
} finally {
  $resolved = (Resolve-Path -LiteralPath $stage).Path
  $buildPrefix = (Resolve-Path -LiteralPath $build).Path + [IO.Path]::DirectorySeparatorChar + 'esp32-source-'
  if ($resolved.StartsWith($buildPrefix, [StringComparison]::OrdinalIgnoreCase)) {
    Remove-Item -LiteralPath $resolved -Recurse -Force
  }
}
