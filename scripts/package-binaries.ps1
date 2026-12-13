param(
  [string]$Version = "",
  [string]$BuildDir = "build"
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root

if (-not $Version) {
  $cfg = Get-Content 'src/DropbearLoader/config.h' -Raw
  $m = [regex]::Match($cfg, '#define\s+PLUG_VERSION_STR\s+"([^"]+)"')
  if (-not $m.Success) { throw "Could not read PLUG_VERSION_STR from src/DropbearLoader/config.h" }
  $Version = $m.Groups[1].Value
}

$exe = Join-Path $BuildDir 'out/DropbearLoader.exe'
$vst3 = Join-Path $BuildDir 'out/DropbearLoader.vst3'
if (-not (Test-Path $exe)) { throw "Missing standalone app: $exe. Build Release first." }
if (-not (Test-Path $vst3)) { throw "Missing VST3 bundle: $vst3. Build Release first." }

$outDir = Join-Path $BuildDir 'packages'
if (Test-Path $outDir) { Remove-Item $outDir -Recurse -Force }
New-Item -ItemType Directory -Force -Path $outDir | Out-Null

Add-Type -AssemblyName System.IO.Compression.FileSystem

function New-Zip([string]$sourceDir, [string]$zipPath) {
  if (Test-Path $zipPath) { Remove-Item $zipPath -Force }
  [IO.Compression.ZipFile]::CreateFromDirectory($sourceDir, $zipPath)
}

# Standalone: the exe plus the licence files the installer also ships.
$standaloneStage = Join-Path $outDir 'standalone'
New-Item -ItemType Directory -Force -Path $standaloneStage | Out-Null
Copy-Item $exe $standaloneStage

foreach ($file in @('LICENSE', 'THIRD_PARTY_NOTICES.md')) {
  if (Test-Path $file) { Copy-Item $file $standaloneStage }
}

if (Test-Path 'LICENSES') { Copy-Item 'LICENSES' $standaloneStage -Recurse }

New-Zip $standaloneStage (Join-Path $outDir "DropbearLoader-$Version-win-x64-standalone.zip")

# VST3: stage the bundle so the zip root is DropbearLoader.vst3/ and the user
# can extract it straight into the VST3 folder.
$vst3Stage = Join-Path $outDir 'vst3'
New-Item -ItemType Directory -Force -Path $vst3Stage | Out-Null
Copy-Item $vst3 (Join-Path $vst3Stage 'DropbearLoader.vst3') -Recurse

New-Zip $vst3Stage (Join-Path $outDir "DropbearLoader-$Version-win-x64-vst3.zip")

Remove-Item $standaloneStage -Recurse -Force
Remove-Item $vst3Stage -Recurse -Force

Get-ChildItem $outDir -Filter *.zip | ForEach-Object { Write-Host "Packaged $($_.FullName)" }
