# Dropbear Loader

Dropbear Loader is a Windows VST3/standalone guitar and bass processor built on
[iPlug2](https://github.com/iPlug2/iPlug2). It loads Neural Amp Modeler (`.nam`)
captures and impulse responses (`.wav`) and runs them either as parallel full-range
amps or as a multi-band crossover chain.

## An AI-native experiment

Dropbear Loader is an experiment in AI-native programming. AI models write all
of the code, and the artwork and other original assets are AI-generated as
well. People direct the work, review the output and test the result.

## Quick start

1. Open the standalone app or load the VST3 in your host.
2. Choose **AMP** or **SPLIT** with the icon-only selector near the band count.
   **AMP** is the default and sends full range to one, two or three parallel NAM
   blocks. **SPLIT** uses one, two or three frequency bands.
3. Pick **1 / 2 / 3** for the number of active blocks.
4. In each active block, click **LOAD NAM MODEL** and choose a `.nam` file,
   either from the library or with **Browse Files**. Import models first with
   the header **LIBRARY** button. Leave **NAM** enabled in the footer's
   **OUTPUT MATCH** group unless you want to set levels manually.
5. Optionally load cabinet/mic IRs with **LOAD IR A** / **LOAD IR B**. Use **MIX**
   (or **L MIX** / **R MIX** in stereo) to balance them.
6. Optionally load a room IR in the separate **REVERB** block. Leave
   **REVERB** on in the **OUTPUT MATCH** group so different rooms start at a
   similar ambience level.
7. Watch the **IN** and **OUT** meters and set **INPUT**/**OUTPUT** so the RMS
   bar sits in the highlighted band around -12 dBFS.
8. Save your setup with the preset controls in the top strip.

Every dial shows its current value underneath. Click the value to type an exact
number; right-clicking a dial opens the same editor.

## Modes and routing

### AMP

AMP mode has no crossover. Each active block receives the full-range signal.

- **1 AMP** uses one block copied to left and right.
- **2 AMPS** use internal LEFT/RIGHT paths and force stereo output.
- **3 AMPS** use internal LEFT/CENTER/RIGHT paths. The centre is folded into
  both outputs at -6 dB; there is no third host output.

### SPLIT

SPLIT mode divides the signal into bands:

- **1 BAND** runs full range through a single block; no crossover is used.
- **2 BANDS** uses a **Low Split**: LOW and MID + HIGH.
- **3 BANDS** uses both crossovers: LOW, MID and HIGH.

The footer's **BAND SPLIT** group selects the alignment:

- **BW2**: 12 dB/oct Butterworth, with the natural +3 dB crossover lift.
- **LR2**: 12 dB/oct, flat sum when the high side is inverted.
- **LR4**: 24 dB/oct, flat sum, the default.

**Band Limit** reapplies each band's split filter after its model to keep model
harmonics inside the band and help the bands sum correctly. It has no effect in
AMP mode.

### Mono and stereo

**INPUT** and **OUTPUT** each have a MONO/STEREO toggle.

- With both off, connected inputs are summed and the result is copied to every
  output. This is the default for SPLIT and one-amp mode.
- **INPUT STEREO** feeds the two chains from the first two host channels; a mono
  source is duplicated. Stereo input locks the output to stereo.
- **OUTPUT STEREO** sends the two processed chains to outputs 1 and 2. A single
  connected output receives their average.
- Multi-amp mode always uses independent internal paths folded into stereo.

With **INPUT MONO** and more than one processed path, the middle and right
segments of the **OUTPUT** control add stereo widening: a width control and a
5–15 ms delay on one path. This is off by default, disabled for stereo input,
and is not reported to the host as plugin delay compensation.

## Controls at a glance

### Top row

- **IN / OUT gain**: both range from -48 to +48 dB in 0.1 dB steps, with 0 dB
  centred. Older presets above +48 dB load as +48 dB.
- **IN / OUT meters**: -48 to +6 dBFS with L/R bars. RMS fill and held peak are
  shown together. The highlighted range is -16 to -8 dBFS RMS, centred on the
  -12 dBFS gain-match reference.
- **Clip indication**: a peak at or above 0 dBFS turns the **IN** or **OUT**
  label background solid red for about 1.5 seconds.
- **IN meter** shows the signal after the gate and INPUT gain, i.e. what the
  models receive. **OUT** shows the final post-output-gain, post-reverb signal.
- **GATE**: enable/disable the gate and set its raw-input dBFS threshold.
- **Auto level** (icon beside a dial's dB value): re-measures offline and sets
  that dial to the exact value that matches the section's default volume; an
  unchanged section snaps its dial back to 0.0 dB. The **OUTPUT** dial's
  button targets the plain signal right after the INPUT knob - feeding -12
  dBFS leaves the OUT meter around -12 dBFS again, assuming your input peaks
  around the -12 dBFS target the IN meter highlights. Measurements run in
  the background; the button lights up while one is running.

### Per block

- **NAM model**: load, browse with the arrow buttons, unload, or open settings.
  The status line shows gain-match state and model size.
- **Drive**: -24 to +24 dB into the model. NAM output matching is measured before
  Drive, so Drive intentionally pushes the capture harder.
- **Out Level**: the block's contribution level after the model, match, EQ and
  band limit. Its **auto level** button sets the dial to the exact value that
  restores the block's default volume (Drive 0 dB, flat NAM EQ, POST COMP off);
  unchanged settings snap it to 0.0 dB.
- **NAM Settings**: FULL/LITE size for models that support it, plus three-band
  EQ: 120 Hz low shelf, 1.2 kHz bell and 5 kHz high shelf, each ±15 dB.
- **Mute / Solo**: audition blocks. Mute always wins.
- **Bypass IR**: route this block around the shared IR stage.
- **POST COMP**: optional compressor after EQ and band limit. Click the label
  to enable it, then the cog for Amount, Attack, Release, Ratio and Mix.

### Shared stages

- **IR A / IR B**: two cabinet/mic IR slots after the blocks are mixed. In mono,
  **MIX** crossfades between them. Stereo routing uses **L MIX** / **R MIX**, and
  three amps also shows **C MIX**. **IR A dB** and **IR B dB** trim each slot.
  **IR OUT** trims the whole stage, and its **auto level** button sets the dial
  to the exact value that restores the stage's default volume (IR IN 0 dB,
  default blend, 0 dB slot trims); unchanged settings snap it to 0.0 dB.
- **CAB**: in the **OUTPUT MATCH** group, keeps cabinet/mic IRs A and B near
  unity level.
- **REVERB OUT**: a final room-IR stage after the output fold. The **REVERB
  OUT** dial is a dB send from -60 dB (off) to +12 dB, default 0 dB; the dry
  signal is never attenuated. At 0 dB a matched room sits about 12 dB below dry.
  **IR TRIM** adds ±24 dB of manual correction after matching. **HIGH PASS** and
  **LOW PASS** shape the reverb tail. The **auto level** button sets the dial to
  the exact value that restores the wet send's default volume (IR TRIM 0 dB,
  fully open filters); unchanged settings snap it to 0.0 dB.

### Footer

- Standalone CPU and latency readouts.
- **BW2 / LR2 / LR4** crossover alignment selector for SPLIT mode, with a
  separate **Band Limit** toggle beside it.
- **OUTPUT MATCH** with independent **NAM**, **CAB** and **REVERB** master
  switches.

## Noise gate

The gate sits before INPUT gain. Its threshold reads the raw input level in
dBFS. The settings cog exposes:

- **ATTACK** (default 1.5 ms): how quickly the gate opens.
- **CLOSE FADE** (default 50 ms): how long the fade to silence takes.
- **DETECT SMOOTH** (default 2 ms): smooths the detector.
- **HOLD** (default 10 ms): minimum time the gate stays open.
- **HYSTERESIS** (default 6 dB): separation between open and close thresholds.

A fast peak path opens the gate; peak/RMS hold decides when it may close. Noise
spikes do not refresh the hold, so palm-muted passages close about 50–100 ms
after the last note peak. Stereo and three-amp paths share one linked detector
but keep independent gain multipliers.

Any hiss still audible after the gate closes is usually the reverb or IR tail.

## Presets

Preset controls sit in the top strip. A new instance opens as **New Preset**;
changes add a `*` until saved.

- Click the preset name to browse, then click a preset to load it and close the
  browser.
- **Save** overwrites the loaded preset. **Save As** writes a new named preset;
  pick a folder in the dialog, which defaults to **All Presets** (the root).
- **New** resets every setting to its default and starts an unnamed preset.
  **Rename** changes the loaded preset's name. **Reset** discards unsaved edits
  and reloads the saved preset. New and Reset ask before discarding changes,
  and buttons grey out when there is nothing to do.
- The browser includes folder and preset lists, **All Presets**, folder creation,
  rename and delete actions.
- Presets are shared by the standalone app and VST3 and live in:
  `Documents\Dropbear Loader\Presets` on Windows by default. The data folder
  is configurable from the library browser.

Preset files are `.dlpreset` state chunks. Host state stores all parameters and
file paths, but not the preset folder or name. There is no preset migration:
presets saved by earlier versions are rejected, so re-save them from this
build.

### Upgrading from AudioPlugin

Dropbear Loader is a clean break from AudioPlugin. The plugin name, plugin IDs,
state format and preset extension all changed. Host projects that refer to the
old VST3 need the Dropbear Loader VST3 inserted again.

Old `.apreset` files and old host state chunks are not loaded. Keep them as a
backup if needed; start a new preset in Dropbear Loader and save it as
`.dlpreset`. Old presets under `%LOCALAPPDATA%\AudioPlugin\Presets` are not
discovered by the new preset browser.

## Library

The library keeps NAM models and IR WAVs in one place, so the load buttons can show a ready list instead of opening a file dialog every time.

- Open it with **LIBRARY** in the top strip. From there you can:
  - **IMPORT FILES** (one or more) or **IMPORT FOLDER** (including subfolders). The tag editor opens before the import starts, so you can set instrument, type, gear, tone and IR role for the batch.
  - **RESCAN** if files were added or removed on disk; **CANCEL** stops a running job.
  - **SET FOLDER** to change the shared data folder.
  - Select an entry and **RENAME**, **FAV** (favourite), **DETAILS** (edit every tag) or **DELETE** it. **REMOVE DUPES** deletes files whose content is already stored under another name.
- The filter chips beside the search cover kind, instrument, model type, gear type and tone type; the search field filters by name. Kind is a single choice, and filters that cannot match it (for example tone on a cab IR) are disabled. Gear and tone tags are read from NAM metadata when the file provides them.
- **DETAILS** edits every tag with option lists (including `(none)` to clear one) and applies them with **Save**. Rows show `NAM`, `Cab IR` or `Reverb IR` plus their tags, and the star marks favourites.
- Every NAM or IR load button opens the same list filtered to the right type. **BROWSE FILES...** still loads a file without importing it.
- Imported files are copied into the library and deduplicated by content. The same file is never stored twice. Cabinet IRs and reverb IRs live in separate folders.
- Presets and library files share one data folder: `Documents\Dropbear Loader` by default on Windows. The installer asks for a location on first install, and **SET FOLDER** changes it later.
- Presets store a content hash next to each file path. If the data folder moved or an imported file was renamed, the preset still finds the same content. Files outside the library still resolve by their original path.
- Deleting a library entry can break presets that reference it; the confirmation warns first.

Keep the licensing of your captures and IRs in mind: commercial NAM models and IRs are usually licensed to one user, so do not share them.

## File requirements and limitations

- Windows 10/11 x64. The VST3 and standalone expose at most stereo host I/O;
  there is no third host output.
- NAM models and the two shared cabinet IR slots must be mono. The final reverb
  slot accepts mono or stereo WAV IRs; stereo files there run as a true 2×2
  reverb.
- Sample-rate differences are resampled internally. Reported latency covers
  the active resampler stages; the standalone also estimates the device buffer
  round trip in its on-screen readout.
- Widening uses a time offset with one undelayed reference path, so it is not
  reported to the host as plugin delay compensation.
- Audio is processed internally in chunks of up to 512 samples.

## Known bugs

- **Standalone audio settings can crash when several changes are applied at
  once.** Changing the audio driver together with the buffer size (or sample
  rate) in the standalone app's audio settings and then applying them can crash
  the app. Apply one setting at a time as a workaround. This is an iPlug2 bug,
  already fixed upstream in
  [iPlug2 commit 169bfe7c0](https://github.com/iPlug2/iPlug2/commit/169bfe7c0d430783b73dd148c17d6aaa33d32b87);
  Dropbear Loader will pick the fix up with a future iPlug2 update.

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
installer and attaches it to the GitHub release.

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
