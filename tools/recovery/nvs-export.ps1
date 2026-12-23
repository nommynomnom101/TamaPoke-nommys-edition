# Load only the NVS parser and checksum; safe to dot-source in offline tests.
if (-not ('TamaPoke.Crc16' -as [type])) {
  Add-Type -TypeDefinition @'
namespace TamaPoke {
  public static class Crc16 {
    public static ushort Compute(byte[] data, int count) {
      ushort crc=0xffff;
      for(int i=0;i<count;i++){crc^=(ushort)(data[i]<<8);for(int b=0;b<8;b++)crc=(ushort)(((crc&0x8000)!=0)?((crc<<1)^0x1021):(crc<<1));}
      return crc;
    }
  }
}
'@
}

function Read-NvsExport($Reader) {
  try {
    $header = $Reader.ReadLine()
    if ($null -eq $header) { throw 'Missing NVS export header' }
    $header = $header.TrimEnd("`r")
    if ($header.StartsWith('EXPORT FAIL')) { throw $header }
    if ($header -cnotmatch '^# TamaPoke save, ([0-9]{1,5}) bytes\. Paste this whole block back\.$') {
      throw "Malformed NVS export header: $header"
    }
    $declared = [int]$Matches[1]
    if ($declared -lt 10 -or $declared -gt 65536) { throw "Invalid NVS export size: $declared" }

    $lines = New-Object System.Collections.Generic.List[string]
    $lines.Add($header)
    $bytes = New-Object byte[] $declared
    $offset = 0
    while ($true) {
      $line = $Reader.ReadLine()
      if ($null -eq $line) { throw 'Missing NVS export terminator (IMPORT)' }
      $line = $line.TrimEnd("`r")
      if ($line -ceq 'IMPORT') { $lines.Add($line); break }
      if ($line.StartsWith('EXPORT FAIL')) { throw $line }
      if ($line -cnotmatch '^IMPORT ((?:[0-9A-Fa-f]{2}){1,48})$') {
        throw "Invalid NVS export chunk at byte $offset"
      }
      $hex = $Matches[1]
      if ($offset + $hex.Length / 2 -gt $declared) { throw "NVS export exceeds declared length ($declared bytes)" }
      for ($i = 0; $i -lt $hex.Length; $i += 2) {
        $bytes[$offset++] = [Convert]::ToByte($hex.Substring($i, 2), 16)
      }
      $lines.Add($line)
    }

    if ($offset -ne $declared) { throw "NVS export length mismatch: declared $declared bytes, received $offset" }
    if ([Text.Encoding]::ASCII.GetString($bytes, 0, 4) -cne 'TKPS' -or $bytes[4] -ne 1 -or $bytes[7] -ne 0) {
      throw 'Invalid or unsupported TKPS export header'
    }
    # PowerShell shifts at the width of the left operand. Widen BEFORE shifting.
    $want = ([uint16]$bytes[$offset - 2]) -bor (([uint16]$bytes[$offset - 1]) -shl 8)
    $got = [TamaPoke.Crc16]::Compute($bytes, $offset - 2)
    if ($got -ne $want) {
      throw ('NVS export CRC-16 mismatch: trailer 0x{0:X4}, calculated 0x{1:X4} ({2} bytes)' -f $want, $got, $offset)
    }

    # Check the TLV boundaries and entry count even if the outer checksum is
    # valid. Blob bodies, including the checkpoint slots, travel unchanged.
    $count = [int]$bytes[5] + 256 * [int]$bytes[6]
    $end = $offset - 2
    $at = 8
    $widths = @(0, 1, 1, 1, 2, 2, 4, 0, 0)
    $keys = [System.Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
    for ($entry = 0; $entry -lt $count; $entry++) {
      if ($at -ge $end) { throw 'TKPS field count exceeds available data' }
      $keyLength = [int]$bytes[$at]
      $typeAt = $at + 1 + $keyLength
      $valueAt = $typeAt + 3
      if ($keyLength -lt 1 -or $keyLength -gt 15 -or $valueAt -gt $end) {
        throw "Invalid or incomplete TKPS field header at byte $at"
      }
      $key = [Text.Encoding]::ASCII.GetString($bytes, $at + 1, $keyLength)
      if ($key.Contains([char]0) -or -not $keys.Add($key)) { throw "Invalid or duplicate TKPS key at byte $at" }
      $kind = [int]$bytes[$typeAt]
      $length = [int]$bytes[$typeAt + 1] + 256 * [int]$bytes[$typeAt + 2]
      if ($length -gt 4096 -or $valueAt + $length -gt $end) {
        throw "Invalid or incomplete TKPS value for $key"
      }
      if ($kind -lt 1 -or $kind -gt 8 -or
          ($kind -le 6 -and $length -ne $widths[$kind]) -or
          ($kind -eq 3 -and $bytes[$valueAt] -gt 1) -or
          ($kind -eq 7 -and $length -eq 0) -or
          ($kind -eq 8 -and ($length -ge 256 -or [Array]::IndexOf($bytes, [byte]0, $valueAt, $length) -ge 0))) {
        throw "Invalid TKPS type or size for $key"
      }
      $at = $valueAt + $length
    }
    if ($at -ne $end) { throw 'TKPS field count leaves trailing data' }
    return [pscustomobject]@{ Lines = $lines; Bytes = $bytes }
  } catch {
    throw "EXPORT failed: $($_.Exception.Message)"
  }
}
