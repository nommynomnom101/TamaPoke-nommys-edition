function Convert-HexPath([string]$Hex) {
  if ($Hex -cnotmatch '^(?:[0-9A-Fa-f]{2}){1,255}$') { throw 'Invalid SD path encoding' }
  $bytes = New-Object byte[] ($Hex.Length / 2)
  for ($i = 0; $i -lt $bytes.Length; $i++) { $bytes[$i] = [Convert]::ToByte($Hex.Substring($i * 2, 2), 16) }
  $path = [Text.UTF8Encoding]::new($false, $true).GetString($bytes)
  if ($path -ceq '/') { return $path }
  if (!$path.StartsWith('/') -or $path.Contains('..')) { throw "Unsafe SD path: $path" }
  foreach ($part in $path.Substring(1).Split('/')) {
    if (!$part -or $part -match '[\x00-\x1F<>:"\\|?*]|[. ]$|^(?:CON|PRN|AUX|NUL|(?:COM|LPT)[0-9\u00B9\u00B2\u00B3])(?:[ .]|$)') {
      throw "SD path cannot be represented safely on Windows: $path"
    }
  }
  return $path
}

function Read-SdInventory($Reader) {
  $files = New-Object System.Collections.Generic.List[object]
  $dirs = New-Object System.Collections.Generic.List[string]
  $seen = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
  $parents = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
  while ($true) {
    $line = $Reader.ReadLine()
    if ($null -eq $line) { throw 'SDWALK ended before its DONE trailer' }
    $line = $line.Trim()
    if ($line.StartsWith('SDWALK ERR')) { throw $line }
    if ($line -cmatch '^SDWALK DONE ([0-9]+) ([0-9]+)$') {
      if ($files.Count -ne [int]$Matches[1] -or $dirs.Count -ne [int]$Matches[2]) { throw 'SD inventory count mismatch' }
      if (!$parents.Contains('/')) { throw 'SD inventory is missing the card root' }
      return [pscustomobject]@{ Files = $files; Directories = $dirs }
    }
    if ($line -cmatch '^D (\S+)$') {
      $isDir = $true
    } elseif ($line -cmatch '^F (\S+) ([0-9]+) ([0-9A-Fa-f]{8})$') {
      $isDir = $false
    } else { throw "Malformed SDWALK response: $line" }
    $path = Convert-HexPath $Matches[1]
    if (!$seen.Add($path)) { throw "Duplicate SD inventory path: $path" }
    if ($path -ceq '/') {
      if (!$isDir) { throw 'SD root must be a directory' }
    } else {
      $parent = $path.Substring(0, [Math]::Max(1, $path.LastIndexOf('/')))
      if (!$parents.Contains($parent)) { throw "SD inventory is missing parent $parent of $path" }
    }
    if ($isDir) { $dirs.Add($path); [void]$parents.Add($path) }
    else { $files.Add([pscustomobject]@{path=$path;size=[long]$Matches[2];deviceCrc32=$Matches[3].ToUpperInvariant();sha256=$null}) }
  }
}
