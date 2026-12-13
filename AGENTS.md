# Agent instructions

Workspace-specific constraints (running the app, real input, scratch folder,
verification scripts) live in `.agent/AGENT_INSTRUCTIONS.md`; read it before
starting. The project-wide rules below apply everywhere.

## Project rules

- **Do not use code, assets, dependencies, or other resources that would prevent releasing this project under the MIT license.** Prefer MIT/BSD/Apache/zlib/OFL/public-domain-compatible inputs as appropriate, and flag any license conflict before adding it.
- **Keep changes uncommitted** unless the user explicitly asks for a commit.
- **Keep `README.md` a short landing page**: what the product is, one
  screenshot, quick start, documentation links, build basics and license. Put
  feature detail (controls, presets, library, limitations, known bugs) in
  `docs/user-manual.md`, and update `docs/technical-reference.md` when
  implementation details need to be recorded or revised.

## Code style

- **Keep files focused on one responsibility.** Split a header or translation unit when it mixes concerns (UI construction, DSP, state I/O, matching, preset storage) or grows past a few hundred lines. Prefer one class or one closely related cluster per header, and keep an umbrella header for call sites.
- **Include what you use.** A split header includes its own dependencies; only layout/call-site code includes the umbrella.
- **Keep geometry in one place.** Rects used by both drawing and hit-testing must come from shared helpers - never copy-paste the same layout math into `Draw`, `HitTest` and mouse handlers.
- **Prefer small named stage functions over giant ones** (for example, decompose `ProcessBlock` into input, per-band, output and reverb stages).
- **Reuse the shared scales and tokens** (`UiFont`, `UiStyle`, `StateFormat`) instead of ad-hoc font sizes, colours or magic numbers.
- **Version and document state-format changes** in `docs/technical-reference.md`; never silently reinterpret old chunks.
- **Keep DSP realtime-safe**: no allocation, locks or file I/O on the audio thread.
- **Fix ownership, not call sites.** When a shared helper needs a caller-specific exception (a `keepX` flag, an "except this control" list), move the policy into the layer that owns the state instead of threading flags through callers.
- **One owner per UI layer.** Modal visibility is owned by `ModalStack` (`UiModal.h`); openers must not hide sibling popups or decide which other popup survives.

## Verification

- **Exercise nested UI paths both ways.** For modal/layer changes, verify the parent is restored after both confirm/select and cancel/close, not just that the top popup appears.

## iPlug2 framework

The iPlug2 checkout under `external/iPlug2/` carries its own agent instructions
at `external/iPlug2/CLAUDE.md`. Read that file before working on framework code
or when an iPlug2 API behaves unexpectedly; do not modify the submodule unless
the user asks.
