# Agent instructions

Dropbear Loader is a C++20 audio plugin and standalone app built on iPlug2.
These rules apply to every agent and every change in this repository.
Workspace-specific operational constraints live in `.agent/AGENT_INSTRUCTIONS.md`;
read it before starting.

## Precedence

1. Explicit user instruction.
2. Workspace constraints in `.agent/AGENT_INSTRUCTIONS.md`.
3. This file.

If a request conflicts with licensing, real-time audio safety or state-format
rules, stop and ask instead of guessing. A user instruction may change behaviour
or format only after explicit informed confirmation; never silently override the
invariants below.

## Project invariants

- **Stay MIT-compatible.** Do not add code, assets, dependencies or other
  resources that would prevent releasing this project under the MIT license.
  Prefer MIT/BSD/Apache/zlib/OFL/public-domain-compatible inputs, and flag any
  conflict before adding it.
- **Leave changes uncommitted** unless the user explicitly asks for a commit.
- **Never change the state format silently.** Version it and document it in
  `docs/technical-reference.md`; never reinterpret old chunks.
- **Keep the audio thread real-time-safe:** no allocation, locks, file I/O,
  logging or blocking calls in `ProcessBlock`.
- **Do not modify `external/iPlug2/`** unless the user asks. Read
  `external/iPlug2/CLAUDE.md` before working on framework code.
- **Never take over the UI or synthesize input** (mouse, keyboard, window
  focus) unless the user grants permission in the current conversation.
  Permission can be revoked and must then be re-requested.

## Documentation

- `README.md` stays a short landing page: product, one screenshot, quick start,
  documentation links, build basics, license.
- User-facing detail belongs in `docs/user-manual.md`.
- Implementation detail, state format, threading, architecture and known
  constraints belong in `docs/technical-reference.md`.
- Multi-step work belongs in `.agent/plans/`; update checkboxes and record
  deviations there. `.agent/` is gitignored, so copy a plan to a tracked
  location such as `docs/plans/` if it must survive a fresh clone or handoff.
- Scratch files belong in `.agent/temp/<branch>/` and are removed when no
  longer needed.

## Architecture map

- **Plugin shell:** `DropbearLoader.h/.cpp` plus the split `DropbearLoader*.cpp`
  TUs. The shell owns lifecycle, parameters and the top-level audio path.
- **Subsystem state:** `EditorControls.h` (the one inherited mixin),
  `AudioBuffers.h` (`mAudio`), `FxChainController.h` (`mFx`),
  `MatchController.h` (`mMatch`), `PresetController.h` (`mPreset`) and
  `LibraryController.h` (`mLibrary`). These hold editor, audio-buffer, FX,
  matching, preset and library state.
- **DSP:** `BandSplitter.h`, `BandCompressor.h`, `NoiseGate.h`, `ToneEq.h`,
  `ReverbStage.h`, `ReverbMix.h`, `ReverbNormalizer.h`, `DspUtils.h`,
  `NamProcessor.h`, `ModelSweep.h`, `AutoLevel.h`.
- **Effects:** `effects/IEffect.h`, `effects/DriveDsp.h` and one header per
  effect. Keep them uniform: params struct plus effect class.
- **FX model and pedal board:** `EffectChain.h`, `FxEffectCatalog.h`,
  `FxNodeParams.h/.cpp`, `FxPedalModel.h`, `FxPedalTheme.h`,
  `FxPedalBoardControl.h`, `FxChainGainControl.h`, `FxHandoff.h`.
- **UI controls:** `Ui*.h`, with `UiControls.h` as the call-site umbrella.
- **Presets, library and storage:** `PresetManager.h`, `PresetList.h`,
  `LibraryIndex.h`, `LibraryManager.h`, `LibrarySession.h`, `LibraryWorker.h`,
  `LibraryLocation.h`, `DataRoot.h`, `NameUtils.h`, `Sha256.h/.cpp`.
- **External:** iPlug2 (IPlug/IGraphics), WDL, nlohmann JSON,
  NeuralAmpModelerCore and AudioDSPTools.

Keep dependency direction intentional. If a lower-level utility needs a higher
level type, stop and move the type or invert the dependency.

## Ownership and layering

- **One owner per piece of state or UI layer.** Do not let two components both
  decide visibility, routing or lifetime.
- **Modal visibility is owned by `ModalStack` (`UiModal.h`).** Openers must not
  hide sibling popups or decide which other popup survives.
- **Fix ownership, not call sites.** If a shared helper needs a caller-specific
  exception (a `keepX` flag, an "except this control" list), move the policy
  into the layer that owns the state instead of threading flags through callers.
- **Prefer composition over inheritance for state.** Do not add another mixin
  without explicit approval; removing existing ones is tracked in the cleanup
  plan.
- **Keep runtime and UI mirrors one-way and explicit.** Audio-thread state is
  not edited by UI code directly; use the existing command handoff.
- **Geometry has one source of truth.** Rects shared by drawing and hit-testing
  come from shared helpers, never copy-pasted into `Draw`, `HitTest` and mouse
  handlers.
- **Effects own their DSP, not the chain.** The chain stores descriptions and
  hands them to the runtime; the pedal board edits descriptions, not DSP.

## File and header rules

- **One responsibility per file.** Split a header or TU when it mixes concerns
  (UI construction, DSP, state I/O, matching, preset storage) or grows past a
  few hundred lines for unrelated reasons. Line count alone is not a reason.
- **Include what you use.** A header includes its own dependencies; only
  layout/call-site code includes an umbrella.
- **Headers are self-contained.** Do not rely on a `using namespace` directive
  from another header. Qualify iPlug types or include the header that provides
  them.
- **Component headers do not include umbrellas** such as `UiControls.h`,
  `FxPedalModel.h` or `UiPresetPopups.h`.
- **Forward declare where possible**, especially in headers that only hold
  pointers or references.
- **Do not add responsibilities to hub headers.** `DropbearLoader.h`,
  `EffectChain.h`, `DspUtils.h` and `UiStyle.h` are already high fan-in.
- **Keep `DropbearLoaderInternal.h` honest.** An "internal" header must not
  include the public plugin header unless the name and direction are revised.

## Code style

- **Match the surrounding style** before introducing a new idiom.
- **Prefer small named functions** over giant ones (for example, decompose
  `ProcessBlock` into input, per-band, output and reverb stages).
- **Reuse shared scales and tokens** (`UiFont`, `UiStyle`, `StateFormat`)
  instead of ad-hoc font sizes, colours or magic numbers.
- **Use standard C++20 cleanly:** RAII, value semantics, `std::string`,
  `std::filesystem`, `std::atomic`. Follow iPlug2 ownership: attached controls
  are owned by `IGraphics`; raw pointers are non-owning references. Use smart
  pointers for new ownership outside iPlug2.
- **Keep names explicit.** `fx`, `ir`, `nam`, `cab`, `reverb` and `preset` are
  established terms; use them consistently.
- **Do not mix reformatting with behaviour changes.**
- **Delete dead code only after proving it has no callers.**

## Change discipline

- Read the whole call path before editing; search for every caller.
- A bug fix is the smallest correct change. Do not add drive-by refactors.
- If a fix needs an exception in shared code, stop and reconsider ownership.
- Preserve user-visible behaviour unless the task explicitly changes it.
  Behaviour changes to UI, state, DSP topology or file layout need confirmation.
- Update tests and docs in the same change when behaviour or format changes.
- If you are unsure, ask a focused question instead of choosing silently.

## State, presets and library data

- Preset and library files are user data. Never rewrite them in place.
- Use the existing atomic-save and path-length helpers.
- Keep presets and library files under the shared data root.
- Preset state is the normal DBLR payload; do not add a second format.
- Round-trip tests are required for any serialization change.

## UI rules

- Modal paths are a stack: opening a child hides the parent, closing the child
  restores it.
- Verify nested UI paths both ways: confirm/select and cancel/close, not just
  that the top popup appears.
- Keep panel geometry derived from `EditorRects` and shared helpers.
- Text must fit its control; use the shared fitting helpers.
- Respect the minimum editor size and the fixed-pixel layout.
- Disabled controls stay visible but inert when the design calls for it.

## Verification

Default build and tests:

```powershell
cmake --preset windows-x64
cmake --build build --config Release --target DropbearLoader-app DropbearLoader-vst3 dropbear_loader_tests
.\build\tests\Release\dropbear_loader_tests.exe
```

Additional expectations:

- DSP or memory-sensitive changes: run the ASan test preset if available.
- State changes: round-trip a saved preset and a host chunk.
- Library/file changes: use temporary roots, never the user's real library.
- UI changes: static review plus tests first; interactive verification only with
  current permission.
- Report exactly what was and was not verified. Do not claim a fix is verified
  from code reading alone.

## Plans and handoff

- Put plans in `.agent/plans/` with status, dependencies, tasks, acceptance
  criteria and verification.
- Pick one task at a time; update checkboxes and the progress log.
- Record new decisions or blocked items in the plan instead of leaving them in
  chat.
- A later agent must be able to resume from the plan without reading the whole
  conversation.

## Definition of done

- The change builds for the standalone app and VST3.
- Tests pass, or the unverified part is explicitly reported.
- Docs and plans are updated when needed.
- The diff is focused and follows the ownership rules above.
- No scratch files or build artifacts are left outside the approved folders.
- Changes remain uncommitted unless the user asked for a commit.
