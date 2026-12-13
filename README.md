# Dropbear Loader

![Dropbear Loader standalone app](assets/screenshots/standalone-main.png)

Dropbear Loader is a Windows VST3/standalone guitar and bass processor built on
[iPlug2](https://github.com/iPlug2/iPlug2). It loads Neural Amp Modeler (`.nam`)
captures and impulse responses (`.wav`) and runs them either as parallel
full-range amps or as a multi-band crossover chain.

It is an AI-native experiment: AI models write the code and generate the
original artwork, while people direct the work, review the output and test the
result.

## Quick start

1. Open the standalone app or load the VST3 in your host.
2. Choose **AMP** or **SPLIT** and **1 / 2 / 3** active blocks.
3. Use **LIBRARY** to import NAM models and IRs, then load them in each block.
4. Set **INPUT** / **OUTPUT** so the RMS bar sits around -12 dBFS.
5. Save your setup with the preset controls in the top strip.

Every dial shows its current value underneath. Click the value to type an exact
number; right-clicking a dial opens the same editor.

## Documentation

- [User manual](docs/user-manual.md) - routing, controls, gate, presets, library,
  file requirements and known bugs.
- [Technical reference](docs/technical-reference.md) - implementation notes for
  maintainers.

## Build from source

The repository is at
<https://github.com/Koalatee-Audio/Dropbear-Loader>.

Requirements: Visual Studio 2022 or 2026 with Desktop development with C++,
CMake 3.21+ and Git.

```powershell
git clone https://github.com/Koalatee-Audio/Dropbear-Loader.git
cd dropbear-loader
powershell -ExecutionPolicy Bypass -File scripts/setup.ps1
```

`scripts/setup.ps1` initializes submodules and downloads the VST3 SDK.
Implementation notes for maintainers are in
[docs/technical-reference.md](docs/technical-reference.md).

Build with CMake presets:

```powershell
# Visual Studio 2026
cmake --preset windows-x64
cmake --build build --preset release

# Visual Studio 2022
cmake --preset windows-x64-vs2022
cmake --build build-vs2022 --preset release-vs2022
```

Outputs:

```text
build/out/DropbearLoader.exe
build/out/DropbearLoader.vst3
```

Run the regression checks with:

```powershell
.\build\tests\Release\dropbear_loader_tests.exe
```

## Windows installer

The Windows x64 installer is built with [Inno Setup](https://jrsoftware.org/isinfo.php)
6.6 or later (7 recommended). After a Release build, run:

```powershell
powershell -ExecutionPolicy Bypass -File scripts/package-installer.ps1
```

Or run `build-release.cmd`, which configures, builds Release and packages the
installer in one step. It clears `build/out` first, because Debug and Release
share that directory and a stale Debug binary must never be packaged.

The script reads the version from `src/DropbearLoader/config.h`, checks for
`build/out/DropbearLoader.exe` and `build/out/DropbearLoader.vst3`, and writes
`DropbearLoader-<version>-win-x64-setup.exe` to `build/installer/`.
The installer lets the user choose the standalone app folder and the VST3
plugin folder, and can install the VST3 bundle to the common VST3 location by
default. On uninstall it asks whether to also delete the current user's
presets and settings in `%LOCALAPPDATA%\Dropbear Loader`. It does not implement
in-app auto-update; future releases can publish new installer assets.
Pushing a `v*` tag runs `.github/workflows/release.yml`, which builds the
installer and also packages portable standalone and VST3 zips, then attaches
all three to the GitHub release.

## License and credits

Dropbear Loader is released under the [MIT License](LICENSE). Third-party
dependencies and bundled fonts remain under their own licenses; see
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) and `LICENSES/`.

Built on [iPlug2](https://github.com/iPlug2/iPlug2) and
[Neural Amp Modeler Core](https://github.com/sdatkinson/NeuralAmpModelerCore).
UI text uses IBM Plex Sans Medium (SIL OFL 1.1); the header wordmark uses Space
Grotesk Medium (SIL OFL 1.1), and Space Mono Regular (SIL OFL 1.1) remains
bundled for tabular readouts. Icon fonts are fontaudio (SIL OFL 1.1) and Remix
Icon (Apache 2.0).
