Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot '../nvs-export.ps1')

function Parse-Fixture([string[]]$Lines) {
  $reader = [IO.StringReader]::new(($Lines -join "`r`n"))
  try { Read-NvsExport $reader } finally { $reader.Dispose() }
}

function Assert-Rejected([string]$Name, [string[]]$Lines, [string]$Reason) {
  try { $null = Parse-Fixture $Lines }
  catch {
    if ($_.Exception.Message -notlike "*$Reason*") { throw }
    Write-Host "PASS $Name"
    return
  }
  throw "Accepted invalid export: $Name"
}

# TKPS v1 with one U8 field (full = 80). CRC-16/CCITT-FALSE trailer is
# 0x64D8, little endian; fixture generated independently with binascii.crc_hqx.
$header = '# TamaPoke save, 19 bytes. Paste this whole block back.'
$hex = '544B5053010100000466756C6C01010050D864'
$parsed = Parse-Fixture @($header, "IMPORT $($hex.Substring(0, 16))", "IMPORT $($hex.Substring(16))", 'IMPORT')
if (([BitConverter]::ToString($parsed.Bytes).Replace('-', '')) -cne $hex -or $parsed.Lines.Count -ne 4) {
  throw 'Did not preserve the complete valid export'
}
Write-Host 'PASS valid multichunk export with a nonzero high CRC byte'

Assert-Rejected 'changed payload' @($header, "IMPORT $($hex.Replace('50D864', '51D864'))", 'IMPORT') 'CRC-16 mismatch'
Assert-Rejected 'changed high CRC byte' @($header, "IMPORT $($hex.Replace('D864', 'D800'))", 'IMPORT') 'CRC-16 mismatch'
Assert-Rejected 'missing chunk' @($header, "IMPORT $($hex.Substring(0, 16))", 'IMPORT') 'length mismatch'
Assert-Rejected 'missing terminator' @($header, "IMPORT $hex") 'missing NVS export terminator'
Assert-Rejected 'wrong declared length' @($header.Replace('19 bytes', '18 bytes'), "IMPORT $hex", 'IMPORT') 'exceeds declared length'
Assert-Rejected 'garbled line' @($header, 'RTC message', "IMPORT $hex", 'IMPORT') 'invalid NVS export chunk at byte 0'
Assert-Rejected 'odd hex' @($header, 'IMPORT 544', 'IMPORT') 'invalid NVS export chunk at byte 0'
Assert-Rejected 'firmware read failure' @('EXPORT FAIL NVS_READ age') 'NVS_READ age'

# TKPS with a legacy scalar and two complete TPNC/TPC1 records. Generated
# independently with Python struct, zlib.crc32 and binascii.crc_hqx.
$checkpointHexChunks = @(
  '544B5053010300000466756C6C0101005006706B63705F61077A0054504E43010014007A000000E2595ADC0100000054'
  '5043310200100066000000CECE04E6EFCDAB89674523010200000085000000C8011F161109584D4201535041524B0000'
  '000000000001080644EB0400003E00000044160000EEE73F29611925025403113B063A18021813160305070900000000'
  '008A51000006706B63705F62077A0054504E43010014007A00000095A8276F02000000545043310200100066000000B8'
  'F774F7EFCDAB89674523010200000085000000C8011F161109584D4201535041524B0000000000000001080644F10400'
  '003E00000044160000EEE73F29611925025403113B063A18021813160305070900000000008A510000CB39'
)
$checkpointExport = @('# TamaPoke save, 283 bytes. Paste this whole block back.') +
  @($checkpointHexChunks | ForEach-Object { "IMPORT $_" }) + @('IMPORT')
$parsed = Parse-Fixture $checkpointExport
if (([BitConverter]::ToString($parsed.Bytes).Replace('-', '')) -cne ($checkpointHexChunks -join '')) {
  throw 'Did not preserve both complete checkpoint fields'
}
Write-Host 'PASS complete legacy scalar and both opaque checkpoint blobs'

function New-ChecksummedExport([byte[]]$Body) {
  $crc = [TamaPoke.Crc16]::Compute($Body, $Body.Length)
  $bytes = $Body + @([byte]($crc -band 255), [byte]($crc -shr 8))
  "# TamaPoke save, $($bytes.Length) bytes. Paste this whole block back."
  for ($at = 0; $at -lt $bytes.Length; $at += 48) {
    $length = [Math]::Min(48, $bytes.Length - $at)
    "IMPORT $([BitConverter]::ToString([byte[]]$bytes, $at, $length).Replace('-', ''))"
  }
  'IMPORT'
}

$shortBody = $parsed.Bytes[0..278]
Assert-Rejected 'rechecksummed short checkpoint field' (New-ChecksummedExport $shortBody) 'incomplete TKPS value for pkcp_b'
$wrongCount = $parsed.Bytes[0..280]
$wrongCount[5] = 2
Assert-Rejected 'rechecksummed checkpoint count mismatch' (New-ChecksummedExport $wrongCount) 'field count leaves trailing data'

# The transport parser preserves the whole TLV envelope. Native authority
# tests validate the checkpoint schemas and commit/intent relationship.
$phase1cBody = [Collections.Generic.List[byte]]::new()
$phase1cBody.AddRange([byte[]](84, 75, 80, 83, 1, 6, 0, 0))
$newRecords = [ordered]@{
  pkcp_a = 122
  pkcp_b = 122
  plcp_a = 300
  plcp_b = 300
  svcp_a = 530
  svcp_b = 88
}
foreach ($record in $newRecords.GetEnumerator()) {
  $fieldKey = [Text.Encoding]::ASCII.GetBytes($record.Key)
  $phase1cBody.Add([byte]$fieldKey.Length)
  $phase1cBody.AddRange($fieldKey)
  $phase1cBody.AddRange([byte[]]@(7, ($record.Value -band 255), ($record.Value -shr 8)))
  for ($index = 0; $index -lt $record.Value; $index++) {
    $phase1cBody.Add([byte](($index + $record.Value) -band 255))
  }
}
$phase1cExport = New-ChecksummedExport $phase1cBody.ToArray()
$phase1cParsed = Parse-Fixture $phase1cExport
if ($phase1cParsed.Bytes.Length -ne $phase1cBody.Count + 2 -or
    [BitConverter]::ToString($phase1cParsed.Bytes, 0, $phase1cBody.Count) -cne
    [BitConverter]::ToString($phase1cBody.ToArray())) {
  throw 'Did not preserve complete Phase 1C-B slot bytes'
}
Write-Host 'PASS complete six-slot Phase 1C-B export'
$truncatedAuthority = $phase1cBody.ToArray()[0..($phase1cBody.Count - 2)]
Assert-Rejected 'rechecksummed short authority slot' (New-ChecksummedExport $truncatedAuthority) 'incomplete TKPS value for svcp_b'

$phase1cBody[5] = 8
foreach ($field in @(@('own_roster', 124), @('own_tx', 380))) {
  $key = [Text.Encoding]::ASCII.GetBytes($field[0])
  $size = [int]$field[1]
  $phase1cBody.Add([byte]$key.Length)
  $phase1cBody.AddRange($key)
  $phase1cBody.AddRange([byte[]]@(7, ($size -band 255), ($size -shr 8)))
  for ($i = 0; $i -lt $size; $i++) {
    $phase1cBody.Add([byte](($i + $size) -band 255))
  }
}
$ownershipExport = Parse-Fixture (New-ChecksummedExport $phase1cBody.ToArray())
if ([BitConverter]::ToString($ownershipExport.Bytes, 0, $phase1cBody.Count) -cne
    [BitConverter]::ToString($phase1cBody.ToArray())) {
  throw 'Did not preserve the complete ownership roster and pending journal'
}
Write-Host 'PASS complete opaque Phase 1C-C2B2 roster and journal'
$truncatedOwnership = $phase1cBody.ToArray()[0..($phase1cBody.Count - 2)]
Assert-Rejected 'rechecksummed short ownership journal' (New-ChecksummedExport $truncatedOwnership) 'incomplete TKPS value for own_tx'

$economyBody = [Collections.Generic.List[byte]]::new()
$economyBody.AddRange([byte[]](84, 75, 80, 83, 1, 3, 0, 0))
foreach ($field in @(@('plcp_a', 300), @('plcp_b', 320), @('svcp_a', 550))) {
  $key = [Text.Encoding]::ASCII.GetBytes($field[0])
  $size = [int]$field[1]
  $economyBody.Add([byte]$key.Length)
  $economyBody.AddRange($key)
  $economyBody.AddRange([byte[]]@(7, ($size -band 255), ($size -shr 8)))
  for ($i = 0; $i -lt $size; $i++) { $economyBody.Add([byte](($i + $size) -band 255)) }
}
$mixedEconomy = Parse-Fixture (New-ChecksummedExport $economyBody.ToArray())
if ([BitConverter]::ToString($mixedEconomy.Bytes, 0, $economyBody.Count) -cne
    [BitConverter]::ToString($economyBody.ToArray())) {
  throw 'Did not preserve the v1 player generation, v2 player generation and v2 authority intent'
}
Write-Host 'PASS mixed player generations and v2 economy authority intent'

$farmBody = [Collections.Generic.List[byte]]::new()
$farmBody.AddRange([byte[]](84, 75, 80, 83, 1, 3, 0, 0))
foreach ($field in @(@('plcp_a', 320), @('plcp_b', 390), @('svcp_a', 620))) {
  $key = [Text.Encoding]::ASCII.GetBytes($field[0])
  $size = [int]$field[1]
  $farmBody.Add([byte]$key.Length)
  $farmBody.AddRange($key)
  $farmBody.AddRange([byte[]]@(7, ($size -band 255), ($size -shr 8)))
  for ($i = 0; $i -lt $size; $i++) { $farmBody.Add([byte](($i + $size) -band 255)) }
}
$farm = Parse-Fixture (New-ChecksummedExport $farmBody.ToArray())
if ([BitConverter]::ToString($farm.Bytes, 0, $farmBody.Count) -cne
    [BitConverter]::ToString($farmBody.ToArray())) {
  throw 'Farm export changed bytes'
}
Write-Host 'PASS mixed v2 player, v3 player and v3 Farm authority intent'
