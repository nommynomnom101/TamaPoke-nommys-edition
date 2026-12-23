Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot '../sd-inventory.ps1')

function Parse-Fixture([string[]]$Lines) {
  $reader = [IO.StringReader]::new(($Lines -join "`n"))
  try { Read-SdInventory $reader } finally { $reader.Dispose() }
}
function Assert-Rejected([string]$Name, [string[]]$Lines, [string]$Reason) {
  try { $null = Parse-Fixture $Lines }
  catch {
    if ($_.Exception.Message -notlike "*$Reason*") { throw }
    Write-Host "PASS $Name"
    return
  }
  throw "Accepted invalid inventory: $Name"
}

$root = 'D 2F'  # /
$dir = 'D 2F636F6C6C656374696F6E' # /collection
$file = 'F 2F636F6C6C656374696F6E2F612E706B6D 96 0123abcd' # /collection/a.pkm
$p = Parse-Fixture @($root, $dir, $file, 'SDWALK DONE 1 2')
if ($p.Directories.Count -ne 2 -or $p.Files.Count -ne 1 -or $p.Files[0].path -cne '/collection/a.pkm' -or
    $p.Files[0].size -ne 96 -or $p.Files[0].deviceCrc32 -cne '0123ABCD') { throw 'Wrong inventory' }
Write-Host 'PASS nested directory and file inventory'
Assert-Rejected 'missing DONE' @($root, $dir, $file) 'ended before its DONE trailer'
Assert-Rejected 'explicit I/O error after a partial listing' @($root, $dir, 'SDWALK ERR DIR 2F 5') 'ERR DIR 2F 5'
Assert-Rejected 'missing nested file' @($root, $dir, 'SDWALK DONE 1 2') 'inventory count mismatch'
Assert-Rejected 'missing root' @('SDWALK DONE 0 0') 'missing the card root'
Assert-Rejected 'missing parent' @($root, $file, 'SDWALK DONE 1 1') 'missing parent /collection'
Assert-Rejected 'case alias' @($root, $dir, $file, $file.Replace('2F61', '2F41'), 'SDWALK DONE 2 2') 'duplicate SD inventory path'
Assert-Rejected 'trailing dot alias' @($root, 'D 2F612E', 'SDWALK DONE 0 2') 'cannot be represented safely'
Assert-Rejected 'Windows device name' @($root, 'D 2F4E554C', 'SDWALK DONE 0 2') 'cannot be represented safely'
