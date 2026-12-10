<#
  Try the Store package on this machine without the Store.

      make msix
      powershell -ExecutionPolicy Bypass -File scripts\msix\try-locally.ps1
      powershell -ExecutionPolicy Bypass -File scripts\msix\try-locally.ps1 -Remove

  An .msix built here is unsigned (the Store signs the real one), so it can't
  simply be double-clicked. Instead this registers the package's unpacked
  files, which Windows allows with Developer Mode on (Settings > System >
  Advanced > Developer Mode).

  It registers under a separate test identity ("gesslar.mdv.devtest", shown
  as "mdv (msix test)"), so a Store-installed mdv is left alone and the two sit
  side by side. Everything else — the manifest, the files, the logos, the file
  associations — is exactly what `make msix` packed.

  Run it from a normal desktop session: Windows refuses app registration from
  an SSH session ("Access is denied").
#>
param([switch]$Remove)
$ErrorActionPreference = 'Stop'

$testName = 'gesslar.mdv.devtest'
$copy = Join-Path $env:LOCALAPPDATA 'mdv-msix-devtest'

Get-AppxPackage -Name $testName | Remove-AppxPackage
if (Test-Path $copy) { Remove-Item -Recurse -Force $copy }
if ($Remove) { "Removed the test package."; return }

$repo = Resolve-Path (Join-Path $PSScriptRoot '..\..')
$layout = Join-Path $repo 'build-release\_msix_work\layout'
if (-not (Test-Path (Join-Path $layout 'AppxManifest.xml'))) {
    throw "No packed layout at $layout. Run 'make msix' first."
}

Copy-Item -Recurse $layout $copy
$manifest = Join-Path $copy 'AppxManifest.xml'
$xml = Get-Content $manifest -Raw
$xml = $xml -replace 'Identity Name="gesslar\.mdv"', "Identity Name=`"$testName`""
$xml = $xml -replace '<DisplayName>mdv</DisplayName>', '<DisplayName>mdv (msix test)</DisplayName>'
$xml = $xml -replace 'VisualElements DisplayName="mdv"', 'VisualElements DisplayName="mdv (msix test)"'
Set-Content -Path $manifest -Value $xml -Encoding UTF8

Add-AppxPackage -Register $manifest
$pkg = Get-AppxPackage -Name $testName
"Registered $($pkg.Name) $($pkg.Version)."
"Start it from the Start menu as 'mdv (msix test)', or:"
"  explorer.exe shell:AppsFolder\$($pkg.PackageFamilyName)!MDV"
"Remove it again with: -Remove"
