[CmdletBinding()]
param(
  [Parameter(Mandatory=$true)][string]$Port,
  [string]$DestinationRoot = (Join-Path $PSScriptRoot '../../backups'),
  [string]$EsptoolPath,
  [switch]$SkipFlash
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$Fqbn = 'esp32:esp32:esp32s3:CDCOnBoot=cdc,FlashSize=16M,PSRAM=opi,PartitionScheme=app3M_fat9M_16MB'
$FlashBytes = 16777216L
. (Join-Path $PSScriptRoot 'nvs-export.ps1')
. (Join-Path $PSScriptRoot 'sd-inventory.ps1')
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
New-Item -ItemType Directory -Force -Path $DestinationRoot | Out-Null
$session = Join-Path $DestinationRoot ("TamaPoke-$stamp")
if (Test-Path -LiteralPath $session) { throw "Backup session already exists: $session" }
New-Item -ItemType Directory -Path $session | Out-Null
$sdRoot = Join-Path $session 'sdcard'
New-Item -ItemType Directory -Path $sdRoot | Out-Null
$logPath = Join-Path $session 'backup-log.txt'
$backupManifest = Join-Path $session 'backup-manifest.json'

function Write-Log([string]$Message) {
  $line = "$(Get-Date -Format o) $Message"
  Write-Host $line
  Add-Content -LiteralPath $logPath -Value $line -Encoding UTF8
}

function Get-LocalPath([string]$SdPath) {
  if ($SdPath -notmatch '^/[^/]+(?:/[^/]+)*$' -or $SdPath -match '[\\:*?"<>|]' -or
      @($SdPath.TrimStart('/').Split('/') | Where-Object { $_ -in '.', '..' -or $_ -match '[. ]$' -or $_ -match '^(?i:CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9])(?:\.|$)' }).Count) {
    throw "Unsafe SD path: $SdPath"
  }
  $relative = $SdPath.TrimStart('/').Replace('/',[IO.Path]::DirectorySeparatorChar)
  $full = [IO.Path]::GetFullPath((Join-Path $sdRoot $relative))
  $rootFull = [IO.Path]::GetFullPath($sdRoot) + [IO.Path]::DirectorySeparatorChar
  if (!$full.StartsWith($rootFull,[StringComparison]::OrdinalIgnoreCase)) { throw "Path escaped backup root: $SdPath" }
  return $full
}

if (-not ('TamaPoke.Crc32' -as [type])) {
  Add-Type -TypeDefinition @'
namespace TamaPoke {
  public sealed class Crc32 {
    private uint crc = 0xffffffffu;
    public void Update(byte[] data, int count) {
      for (int i=0;i<count;i++) { crc ^= data[i]; for(int b=0;b<8;b++) crc=(crc>>1)^((crc&1)!=0?0xedb88320u:0u); }
    }
    public uint Value { get { return crc ^ 0xffffffffu; } }
  }
}
'@
}

$serial = $null
$backupLocked = $false
$status = 'FAILED'
$stage = 'checking the local tools'
try {
  $esptoolVersion=$null
  if (!$SkipFlash) {
    if (!$EsptoolPath) {
      $toolRoot=Join-Path $env:LOCALAPPDATA 'Arduino15\packages\esp32\tools\esptool_py'
      $EsptoolPath=(Get-ChildItem -Path $toolRoot -Recurse -File -Filter esptool.exe|Sort-Object FullName -Descending|Select-Object -First 1 -ExpandProperty FullName)
    }
    if (!$EsptoolPath -or !(Test-Path -LiteralPath $EsptoolPath -PathType Leaf)) { throw 'Installed esptool.exe was not found; specify -EsptoolPath' }
    $esptoolVersion=((& $EsptoolPath version) 2>&1|Out-String).Trim()
    if ($LASTEXITCODE -ne 0) { throw "Could not run esptool version (exit ${LASTEXITCODE}): $esptoolVersion" }
  }
  $stage = "opening $Port"
  $ports = [IO.Ports.SerialPort]::GetPortNames()
  if ($ports -notcontains $Port) { throw "Serial port $Port is not present. Available: $($ports -join ', ')" }
  $serial = [IO.Ports.SerialPort]::new($Port,921600,'None',8,'One')
  $serial.NewLine = "`n"; $serial.ReadTimeout = 120000; $serial.WriteTimeout = 30000
  $serial.DtrEnable = $true; $serial.RtsEnable = $false; $serial.Open()
  Start-Sleep -Seconds 3
  $serial.DiscardInBuffer(); $serial.DiscardOutBuffer()
  Write-Log "Connected to $Port at 921600 baud"

  $stage = 'locking the SD snapshot'
  $serial.WriteLine('SDBEGIN')
  $begin = $serial.ReadLine().Trim()
  if ($begin -cnotmatch '^SDBEGIN OK [0-9A-F]{8}$') { throw "Could not lock SD backup: $begin" }
  $backupLocked = $true
  Write-Log $begin

  # Export NVS only after gameplay and SD writers are frozen, so NVS, SD, and
  # the following full-flash read describe one paired point in time.
  $stage = 'exporting NVS'
  $serial.WriteLine('EXPORT')
  $export = Read-NvsExport $serial
  [IO.File]::WriteAllLines((Join-Path $session 'nvs-export.txt'),$export.Lines,[Text.UTF8Encoding]::new($false))
  [IO.File]::WriteAllBytes((Join-Path $session 'nvs-save.bin'),$export.Bytes)
  Write-Log "NVS export verified and saved ($($export.Bytes.Length) bytes)"

  $stage = 'reading the SD inventory'
  $serial.WriteLine('SDWALK')
  $inventory = Read-SdInventory $serial
  $manifestDirs = $inventory.Directories; $expectedDirs = $manifestDirs.Count
  $manifestEntries = $inventory.Files; $expectedFiles = $manifestEntries.Count
  foreach ($sdPath in $manifestDirs) {
    if ($sdPath -cne '/') { [IO.Directory]::CreateDirectory((Get-LocalPath $sdPath)) | Out-Null }
  }
  Write-Log "SD inventory: $expectedFiles files, $expectedDirs directories"

  $index=0
  foreach($entry in $manifestEntries) {
    $stage = "reading SD file $($entry.path)"
    $index++;$local=Get-LocalPath $entry.path
    $pathBytes=[Text.Encoding]::UTF8.GetBytes($entry.path)
    $pathHex=-join ($pathBytes|ForEach-Object{$_.ToString('X2')})
    $serial.WriteLine("SDGET $pathHex")
    $header=$serial.ReadLine().Trim();if(!$header.StartsWith('SDDATA ')){throw "SDGET failed for $($entry.path): $header"}
    $declared=[long]$header.Substring(7)
    if($declared -ne $entry.size){throw "Size changed after inventory: $($entry.path)"}
    $crc=[TamaPoke.Crc32]::new();$sha=[Security.Cryptography.IncrementalHash]::CreateHash([Security.Cryptography.HashAlgorithmName]::SHA256)
    $out=[IO.File]::Open($local,[IO.FileMode]::CreateNew,[IO.FileAccess]::Write,[IO.FileShare]::None)
    try {
      $remaining=$declared;$buffer=New-Object byte[] 8192
      while($remaining -gt 0){$want=[int][Math]::Min($buffer.Length,$remaining);$got=$serial.Read($buffer,0,$want)
        if($got -le 0){throw "Interrupted transfer: $($entry.path)"};$out.Write($buffer,0,$got);$crc.Update($buffer,$got);$sha.AppendData($buffer,0,$got);$remaining-=$got}
    } finally { $out.Dispose() }
    $trailer=$serial.ReadLine().Trim();$tp=$trailer.Split(' ')
    if($tp.Count-ne3-or$tp[0]-ne'SDDONE'){throw "Incomplete transfer trailer for $($entry.path): $trailer"}
    $pcCrc=('{0:X8}' -f $crc.Value);$deviceCrc=$tp[2].ToUpperInvariant()
    $pcSha=(-join ($sha.GetHashAndReset()|ForEach-Object{$_.ToString('x2')}));$sha.Dispose()
    if([long]$tp[1]-ne$declared-or$deviceCrc-ne$entry.deviceCrc32-or$pcCrc-ne$deviceCrc){throw "Integrity mismatch: $($entry.path)"}
    if((Get-Item -LiteralPath $local).Length-ne$declared){throw "Local size mismatch: $($entry.path)"}
    $entry.sha256=$pcSha
    Write-Progress -Activity 'Backing up TamaPoke SD' -Status $entry.path -PercentComplete (($index*100)/[Math]::Max(1,$expectedFiles))
  }
  $stage = 'writing the SD manifest'
  Write-Progress -Activity 'Backing up TamaPoke SD' -Completed
  $sdManifest=Join-Path $session 'sd-manifest.json'
  [pscustomobject]@{protocol=1;created=(Get-Date).ToString('o');directories=$manifestDirs;files=$manifestEntries}|ConvertTo-Json -Depth 5|Set-Content -LiteralPath $sdManifest -Encoding UTF8
  Write-Log 'All SD files matched inventory size and CRC-32; PC SHA-256 manifest written'

  $stage = 'rechecking frozen NVS before reset'
  $serial.WriteLine('EXPORT')
  $second = Read-NvsExport $serial
  if ([Convert]::ToBase64String($second.Bytes) -cne [Convert]::ToBase64String($export.Bytes)) {
    throw 'NVS changed during the SD copy; pair cannot be verified'
  }
  $stage = 'finishing the SD snapshot'
  if($SkipFlash){$serial.WriteLine('SDEND');$end=$serial.ReadLine().Trim();if($end-ne'SDEND OK'){throw "SD lock did not close cleanly: $end"}}
  else{$serial.WriteLine('SDFINISH');$end=$serial.ReadLine().Trim();if($end-ne'SDFINISH OK HOLD_FOR_RESET'){throw "SD snapshot did not enter reset hold: $end"}}
  $backupLocked=$false;$serial.Close();$serial.Dispose();$serial=$null

  $flashPath=Join-Path $session 'esp32-fullflash.bin'
  if(!$SkipFlash) {
    $stage = 'reading the full flash image'
    Write-Log "Reading complete 16 MiB flash with $EsptoolPath"
    & $EsptoolPath --chip esp32s3 --port $Port --baud 921600 --after no-reset read-flash 0x0 0x1000000 $flashPath 2>&1 | ForEach-Object { Write-Log $_.ToString() }
    if($LASTEXITCODE-ne0){throw "esptool read-flash failed with exit code $LASTEXITCODE"}
    if((Get-Item -LiteralPath $flashPath).Length-ne$FlashBytes){throw 'Full-flash image is not exactly 16,777,216 bytes'}
  } else { Write-Log 'Flash read skipped by explicit -SkipFlash request' }

  $stage = 'finalizing verified artifacts'
  $gitRevision=(& git -C $repo rev-parse HEAD).Trim()
  $components=New-Object System.Collections.Generic.List[object]
  foreach($p in @('nvs-save.bin','nvs-export.txt','sd-manifest.json')){$fp=Join-Path $session $p;$components.Add([pscustomobject]@{path=$p;size=(Get-Item -LiteralPath $fp).Length;sha256=(Get-FileHash -LiteralPath $fp -Algorithm SHA256).Hash.ToLowerInvariant()})}
  if(!$SkipFlash){$components.Add([pscustomobject]@{path='esp32-fullflash.bin';size=$FlashBytes;sha256=(Get-FileHash -LiteralPath $flashPath -Algorithm SHA256).Hash.ToLowerInvariant()})}
  $finalStatus=if($SkipFlash){'INCOMPLETE_FLASH_SKIPPED'}else{'VERIFIED'}
  $manifest = [pscustomobject]@{status=$finalStatus;protocol=2;holdForReset=(-not $SkipFlash);created=(Get-Date).ToString('o');port=$Port;board='Waveshare ESP32-S3';flashBytes=$FlashBytes;fqbn=$Fqbn;gitRevision=$gitRevision;esptool=$esptoolVersion;sdFiles=$expectedFiles;sdDirectories=$expectedDirs;components=$components}
  $checksumLines=New-Object System.Collections.Generic.List[string]
  foreach($c in $components){$checksumLines.Add("$($c.sha256)  $($c.path)")}
  foreach($e in $manifestEntries){$checksumLines.Add("$($e.sha256)  sdcard$($e.path)")}
  [IO.File]::WriteAllLines((Join-Path $session 'checksums.sha256'),$checksumLines,[Text.UTF8Encoding]::new($false))
  # Publish the final status only after every required artifact exists. An
  # interrupted run before the rename has no success marker.
  $manifest | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath "$backupManifest.tmp" -Encoding UTF8
  [IO.File]::Move("$backupManifest.tmp",$backupManifest)
  $status=$finalStatus
  if($status-eq'VERIFIED'){Write-Log "BACKUP BYTES VERIFIED: $session. Board remains in download mode. Run the offline pair verifier before any update."}
  else{Write-Log "SD VERIFIED BUT COMPLETE BACKUP NOT CREATED: $session"}
} catch {
  Write-Log "BACKUP FAILED while ${stage}: $($_.Exception.Message)"
  throw
} finally {
  if($serial) {
    try { if($backupLocked -and $serial.IsOpen){$serial.WriteLine('SDEND');Start-Sleep -Milliseconds 100} } catch {}
    try { if($serial.IsOpen){$serial.Close()};$serial.Dispose() } catch {}
  }
  if($status-eq'FAILED') {
    [pscustomobject]@{status='FAILED';created=(Get-Date).ToString('o');port=$Port;note='See backup-log.txt; do not use as a complete paired backup'}|ConvertTo-Json|Set-Content -LiteralPath (Join-Path $session 'backup-manifest.json') -Encoding UTF8
  }
}
