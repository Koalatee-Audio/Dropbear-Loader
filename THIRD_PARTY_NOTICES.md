# Third-party notices

This project builds on the third-party software listed below. The full license
texts are in the `LICENSES` directory. The two main dependencies are included
as git submodules under `external/` and also carry their own license files
there.

## iPlug 2

- Project: https://github.com/iPlug2/iPlug2
- Location: `external/iPlug2` (git submodule, pinned at
  `v1.0.0-beta-840-g0cf04038e`)
- License: zlib-like (see `LICENSES/iPlug2.txt`)
- Copyright (C) the iPlug 2 Developers. Based on WDL-OL/iPlug by Oli Larkin
  (2011-2018) and the original iPlug v1 (2008) by John Schwartz / Cockos.

iPlug 2 bundles the following third-party libraries. This plugin builds the
iPlug 2 core plus its graphics and audio backends; the remaining libraries are
listed because they ship with iPlug 2 and may be part of a source distribution.

| Library | License | License text |
| --- | --- | --- |
| Cockos WDL | zlib-like | `LICENSES/WDL.txt` |
| NanoVG | zlib | `LICENSES/NanoVG.txt` |
| NanoSVG | zlib | `LICENSES/NanoSVG.txt` |
| Yoga (FlexBox) | MIT | `LICENSES/Yoga-MIT.txt` |
| RTAudio | MIT | `LICENSES/RTAudio-MIT.txt` |
| RTMidi | MIT | `LICENSES/RTMidi-MIT.txt` |
| HIIR | WTFPL v2 | `LICENSES/HIIR-WTFPL.txt` |
| STB (`stb_textedit`, `stb_image_write`) | MIT / public domain | `LICENSES/STB-MIT.txt` |
| glad (OpenGL loader) | MIT, with Khronos header notices | `LICENSES/glad.txt` |
| zlib | zlib | `LICENSES/zlib.txt` |
| libpng | libpng | `LICENSES/libpng.txt` |
| giflib | MIT-like | `LICENSES/giflib.txt` |
| VST 3 SDK (VST3 build only) | Steinberg VST 3 License **or** GPLv3 | `LICENSES/VST3-SDK.txt` |

The VST 3 SDK is dual-licensed. This project does not grant a Steinberg
proprietary license; anyone redistributing the VST3 build is responsible for
choosing and complying with one of the two options.

iPlug 2 also ships optional components that this plugin does not compile into
the product: MetalNanoVG (MIT), Skia (BSD-3-Clause), glad_GL3, freetype, the
Extras libraries (civetweb and nlohmann/json), the WebView extras (MIT, using
Microsoft WIL and the WebView2 SDK), and the AAX, CLAP, VST2, REAPER and WAM
SDK wrappers. See the iPlug 2 source tree for their notices.

## Neural Amp Modeler Core

- Project: https://github.com/sdatkinson/NeuralAmpModelerCore
- Location: `external/NeuralAmpModelerCore` (git submodule, pinned at
  `v0.6.0-1-gd3189ed`)
- License: MIT (see `LICENSES/NeuralAmpModelerCore-MIT.txt`)
- Copyright (c) 2023 Steven Atkinson

Its bundled dependencies, used by this plugin:

| Library | License | License text |
| --- | --- | --- |
| AudioDSPTools | MIT | `LICENSES/AudioDSPTools-MIT.txt` |
| Eigen | MPL 2.0 (some files are BSD or other MPL2-compatible licenses) | `LICENSES/eigen-MPL2.txt` |
| nlohmann/json | MIT | `LICENSES/nlohmann-json-MIT.txt` |

Eigen is primarily MPL 2.0. The `COPYING.*` files in
`external/NeuralAmpModelerCore/Dependencies/eigen` carry the per-file notices.

## Build-only dependencies

These are fetched automatically by iPlug 2's CMake configuration for its
optional WebView support. They are not compiled into this plugin, but they may
appear in a build tree.

- Microsoft WIL (Windows Implementation Library) - MIT (see
  `LICENSES/WIL-MIT.txt`)
- Microsoft WebView2 SDK - BSD-3-Clause, plus third-party notices (see
  `LICENSES/WebView2-BSD-3-Clause.txt` and `LICENSES/WebView2-NOTICE.txt`)

## Space Mono

- Font: `src/DropbearLoader/resources/fonts/space-mono-regular.ttf` (Regular,
  static TTF)
- Designer: Colophon Foundry for Google Design
- Project: https://github.com/googlefonts/spacemono
- Source: https://github.com/google/fonts/tree/main/ofl/spacemono
- Copyright 2016 The Space Mono Project Authors
  (https://github.com/googlefonts/spacemono)
- License: SIL Open Font License, Version 1.1 (see
  `LICENSES/SpaceMono-OFL.txt`)

The font file is bundled unmodified. It is registered as `SpaceMono` for
optional tabular/numeric readouts; it is no longer the default UI font.

## IBM Plex Sans

- Font: `src/DropbearLoader/resources/fonts/ibm-plex-sans-medium.ttf` (Medium,
  static TTF)
- Designer: Mike Abbink / IBM Design, with Bold Monday
- Project: https://github.com/IBM/plex
- Source: https://github.com/IBM/plex/tree/master/packages/plex-sans/fonts/complete/ttf
- Copyright 2017 IBM Corp. with Reserved Font Name "Plex"
- License: SIL Open Font License, Version 1.1 (see
  `LICENSES/IBMPlexSans-OFL.txt`)

The font file is bundled unmodified. It is the default UI font, registered
under iPlug2's `DEFAULT_FONT` ID and also as `IBMPlexSans`.

## Space Grotesk

- Font: `src/DropbearLoader/resources/fonts/space-grotesk-medium.ttf` (Medium,
  static TTF)
- Designer: Florian Karsten
- Project: https://github.com/floriankarsten/space-grotesk
- Source: https://github.com/google/fonts/tree/main/ofl/spacegrotesk
- Copyright 2020 The Space Grotesk Project Authors
  (https://github.com/floriankarsten/space-grotesk)
- License: SIL Open Font License, Version 1.1 (see
  `LICENSES/SpaceGrotesk-OFL.txt`)

The font file is bundled unmodified. It is used only for the header wordmark.

## fontaudio

- Font: `src/DropbearLoader/resources/fonts/fontaudio.ttf`
- Icon constants: `src/DropbearLoader/IconsFontaudio.h`
- Project: https://github.com/fefanto/fontaudio
- Author: Michelangelo Nottoli (@fefanto)

The icon font is licensed under the **SIL Open Font License, Version 1.1**
(see `LICENSES/fontaudio-OFL.txt`). No Reserved Font Name is declared. The icon
sources and code in the fontaudio project use other licenses (CC BY 4.0 for the
SVG icons, MIT for the code); only the font file is bundled here.

Attribution notice suggested by the fontaudio project:

```
- fontaudio by @fefanto - https://github.com/fefanto/fontaudio
- license: https://github.com/fefanto/fontaudio/blob/master/README.md#license
  (Icons: CC BY 4.0, Fonts: SIL OFL 1.1, Code: MIT License)
```

## Remix Icon

- Font: `src/DropbearLoader/resources/fonts/remixicon.ttf` (v4.6.0)
- Icon constants: `src/DropbearLoader/IconsFontRemix.h` (hand-picked codepoints
  from `fonts/remixicon.css`)
- Project: https://github.com/Remix-Design/RemixIcon
- Copyright RemixIcon.com
- License: Apache License, Version 2.0 (see
  `LICENSES/RemixIcon-Apache2.txt`)

Only the TTF font file and the handful of codepoint constants used by the UI
are bundled here.

## IconFontCppHeaders

- `src/DropbearLoader/IconsFontaudio.h` was generated by
  https://github.com/juliettef/IconFontCppHeaders
- Copyright (c) 2017 Juliette Foucaut and Doug Binks
- Licensed under the zlib license (see `LICENSES/IconFontCppHeaders-zlib.txt`)
- Altered copy: the generated `u8"..."` literals were rewritten as explicit
  UTF-8 byte escapes so the constants stay `const char*` under C++20.
