param(
  [string]$Version = "",
  [string]$BuildDir = "build",
  [string]$ISCC = ""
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

# Debug and Release share build/out. A Debug build has assertions enabled and
# runs several times slower, so refuse to package one by mistake.
function Assert-ReleaseBinary([string]$path) {
  $bytes = [IO.File]::ReadAllBytes($path)
  if ([Text.Encoding]::ASCII.GetString($bytes).Contains('Assertion failed')) {
    throw "Refusing to package ${path}: it is a Debug build (assertions enabled). Run build-release.cmd or rebuild Release first."
  }
}

Assert-ReleaseBinary $exe
Get-ChildItem $vst3 -Recurse -Filter *.vst3 -File | ForEach-Object { Assert-ReleaseBinary $_.FullName }

if (-not $ISCC) {
  $cmd = Get-Command iscc.exe -ErrorAction SilentlyContinue
  if ($cmd) { $ISCC = $cmd.Source }
}
if (-not $ISCC) {
  $candidates = @(
    "${env:ProgramFiles(x86)}\Inno Setup 7\ISCC.exe",
    "${env:ProgramFiles}\Inno Setup 7\ISCC.exe",
    "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe",
    "${env:ProgramFiles}\Inno Setup 6\ISCC.exe"
  )
  $ISCC = $candidates | Where-Object { Test-Path $_ } | Select-Object -First 1
}
if (-not $ISCC -or -not (Test-Path $ISCC)) {
  throw "Inno Setup compiler (ISCC.exe) not found. Install Inno Setup 6.6+ (7 recommended) or pass -ISCC <path>."
}

New-Item -ItemType Directory -Force -Path (Join-Path $BuildDir 'installer') | Out-Null
& $ISCC "/DMyAppVersion=$Version" "installer/DropbearLoader.iss"
if ($LASTEXITCODE -ne 0) { throw "ISCC failed with exit code $LASTEXITCODE" }

Write-Host "Installer created in $(Join-Path $BuildDir 'installer')"
