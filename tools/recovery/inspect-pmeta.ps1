[CmdletBinding()]
param(
  [Parameter(Mandatory=$true)][string]$ExportPath,
  [Parameter(Mandatory=$true)][string]$SdDirectory,
  [string]$NativeInspector
)
# Offline only: validates an existing export, loads it into native test RAM,
# and reads the supplied SD snapshot. No serial port or live-device writes.
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
if (!$NativeInspector) {
  $NativeInspector = Join-Path $PSScriptRoot '../../build/windows-native-hybrid/gameplay_save_test.exe'
}
. (Join-Path $PSScriptRoot 'nvs-export.ps1')
$export = (Resolve-Path -LiteralPath $ExportPath).Path
$sd = (Resolve-Path -LiteralPath $SdDirectory).Path
$inspector = (Resolve-Path -LiteralPath $NativeInspector).Path
if (!(Test-Path -LiteralPath $sd -PathType Container)) { throw 'SD snapshot directory required' }
$reader = [IO.File]::OpenText($export)
try { $parsed = Read-NvsExport $reader } finally { $reader.Dispose() }
$temporary = [IO.Path]::GetTempFileName()
try {
  [IO.File]::WriteAllBytes($temporary, $parsed.Bytes)
  & $inspector --inspect-pmeta $temporary $sd
  if ($LASTEXITCODE) { throw "Native read-only inspection failed ($LASTEXITCODE)" }
} finally {
  Remove-Item -LiteralPath $temporary -Force
}
