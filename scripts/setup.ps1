#requires -Version 5.1
<#
  Sets up the third-party dependencies for Dropbear Loader:
    1. Initializes the git submodules (iPlug2 + NeuralAmpModelerCore and its
       own nested submodules).
    2. Downloads the Steinberg VST3 SDK into the location iPlug2 expects.
#>

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent $PSScriptRoot
Set-Location $root

Write-Host 'Initializing git submodules...'
git submodule update --init --recursive

Write-Host 'Initializing NeuralAmpModelerCore dependencies...'
git -C 'external/NeuralAmpModelerCore' submodule update --init --recursive

$vst3Version = 'v3.8.0_build_66'
$vst3Dir = Join-Path $root 'external/iPlug2/Dependencies/IPlug/VST3_SDK'
$vst3LicensePath = Join-Path $vst3Dir 'LICENSE.txt'
$vst3MitMarker = 'MIT License'

$vst3Installed = (Test-Path (Join-Path $vst3Dir 'pluginterfaces/base')) -and
  (Test-Path $vst3LicensePath) -and
  (Select-String -Path $vst3LicensePath -Pattern $vst3MitMarker -SimpleMatch -Quiet)

if ($vst3Installed) {
  Write-Host "VST3 SDK (MIT) already present at $vst3Dir"
  exit 0
}

Write-Host "Downloading VST3 SDK $vst3Version..."
$temp = Join-Path $env:TEMP ('vst3sdk-' + [guid]::NewGuid().ToString('N'))

try {
  git clone --depth 1 --branch $vst3Version https://github.com/steinbergmedia/vst3sdk.git $temp
  git -C $temp submodule update --init --depth 1 pluginterfaces base public.sdk cmake

  if (Test-Path $vst3Dir) {
    Remove-Item $vst3Dir -Recurse -Force
  }

  New-Item -ItemType Directory -Force $vst3Dir | Out-Null
  robocopy $temp $vst3Dir /E /NFL /NDL /NJH /NJS /NP | Out-Null

  # robocopy uses exit codes 0-7 for success.
  if ($LASTEXITCODE -ge 8) {
    throw "robocopy failed with exit code $LASTEXITCODE"
  }

  # Keep the dependency directory as plain files. The upstream clone's git
  # metadata is not needed and would make the iPlug2 checkout look nested/dirty.
  Get-ChildItem -Path $vst3Dir -Force -Filter '.git*' | Remove-Item -Recurse -Force
  Get-ChildItem -Path $vst3Dir -Directory -Force | ForEach-Object {
    Get-ChildItem -Path $_.FullName -Force -Filter '.git*' | Remove-Item -Recurse -Force
  }

  # iPlug2 tracks this placeholder README; preserve it so the submodule stays clean.
  $iPlug2Root = Join-Path $root 'external/iPlug2'
  git -C $iPlug2Root checkout -- Dependencies/IPlug/VST3_SDK/README.md

  Write-Host "VST3 SDK installed to $vst3Dir"
}
finally {
  if (Test-Path $temp) {
    Remove-Item $temp -Recurse -Force
  }
}

Write-Host 'Setup complete. Configure with: cmake --preset windows-x64 (VS 2026) or cmake --preset windows-x64-vs2022 (VS 2022)'
