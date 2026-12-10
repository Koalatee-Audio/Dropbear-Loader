#pragma once

// Pedal-board colours and per-effect pedal themes.

#include <algorithm>
#include <cmath>

#include "IControls.h"
#include "EffectChain.h"

// Colors for the pedal-board chrome. Pedal enclosures resolve their own theme
// below, so light and dark pedals can coexist on one board.
namespace FxBoardColors
{
const IColor kBoardBack(255, 26, 29, 35);
const IColor kBack(255, 38, 41, 48);
const IColor kBorder(255, 96, 104, 122);
const IColor kText(255, 232, 236, 240);
const IColor kDimText(255, 150, 158, 172);
const IColor kKnob(255, 30, 33, 39);
const IColor kKnobRing(255, 90, 96, 108);
const IColor kPointer(255, 240, 240, 240);
const IColor kLedOn(255, 120, 230, 140);
const IColor kLedOff(255, 70, 74, 82);
const IColor kButton(255, 58, 63, 72);
const IColor kDanger(255, 190, 84, 84);
} // namespace FxBoardColors

/**
 * Per-pedal enclosure palette: everything a pedal draws with, from its body and
 * accent to its knobs, text and LED. The shared FxBoardColors above stay the
 * board chrome; each pedal resolves one of these themes so a single pedal can
 * be light while the rest of the board stays dark.
 */
struct FxPedalTheme
{
  IColor body;
  IColor bodyDark;
  IColor accent;
  IColor text;
  IColor dimText;
  IColor iconText;
  IColor brandText;
  IColor knob;
  IColor knobRing;
  IColor pointer;
  IColor ledOn;
  IColor ledOff;
};

// Dark enclosure: deep tinted body, light ink and a dark knob face.
inline FxPedalTheme MakeDarkPedalTheme(const IColor& body, const IColor& bodyDark, const IColor& accent)
{
  return {body,
          bodyDark,
          accent,
          FxBoardColors::kText,
          FxBoardColors::kDimText,
          IColor(255, 236, 238, 242),
          IColor(80, 236, 238, 242),
          FxBoardColors::kKnob,
          FxBoardColors::kKnobRing,
          FxBoardColors::kPointer,
          FxBoardColors::kLedOn,
          FxBoardColors::kLedOff};
}

// Light enclosure: pale body, dark ink and a light knob face. The generated
// palette passes the effect's own hue tints so it keeps its identity.
inline FxPedalTheme MakeLightPedalTheme(const IColor& body, const IColor& bodyDark, const IColor& accent)
{
  return {body,
          bodyDark,
          accent,
          IColor(255, 38, 42, 50),
          IColor(255, 96, 103, 117),
          IColor(255, 38, 42, 50),
          IColor(60, 38, 42, 50),
          IColor(255, 244, 245, 248),
          IColor(255, 120, 126, 138),
          IColor(255, 38, 42, 50),
          IColor(255, 46, 168, 84),
          IColor(255, 170, 175, 184)};
}

/**
 * Generated per-pedal palette.
 *
 * Accents walk the hue wheel from the app's blue accent with the golden angle,
 * so every effect type gets its own colour and neighbouring types never share
 * one. Bodies keep that hue at enclosure saturation: a deep tint for dark
 * pedals, a pastel wash for light ones.
 *
 * The light/dark assignment is a stable pseudo-random mix keyed by the effect
 * type (EffectType values are append-only), so a board shows both styles while
 * a pedal keeps its look across sessions, reordering and duplicate instances.
 */
inline IColor PedalHslColor(double hueDegrees, double saturation, double lightness)
{
  const double h = std::fmod(std::fmod(hueDegrees, 360.0) + 360.0, 360.0) / 360.0;
  const double s = std::clamp(saturation, 0.0, 1.0);
  const double l = std::clamp(lightness, 0.0, 1.0);

  const double q = l < 0.5 ? l * (1.0 + s) : l + s - l * s;
  const double p = 2.0 * l - q;

  const auto channel = [&](double t) {
    t = t < 0.0 ? t + 1.0 : (t > 1.0 ? t - 1.0 : t);
    double value = p;
    if (t < 1.0 / 6.0)
      value = p + (q - p) * 6.0 * t;
    else if (t < 0.5)
      value = q;
    else if (t < 2.0 / 3.0)
      value = p + (q - p) * (2.0 / 3.0 - t) * 6.0;
    return static_cast<int>(std::lround(value * 255.0));
  };

  return IColor(255, channel(h + 1.0 / 3.0), channel(h), channel(h - 1.0 / 3.0));
}

/** Palette slot for an effect: EffectType values start at 1 and are append-only. */
inline int PedalPaletteIndex(const EffectNode& node)
{
  return std::max(0, static_cast<int>(EffectTypeOf(node.params)) - 1);
}

inline double PedalAccentHue(int index)
{
  constexpr double kGoldenAngleDegrees = 137.507764;
  constexpr double kBaseHueDegrees = 210.0; // the app's primary blue accent

  return std::fmod(kBaseHueDegrees + kGoldenAngleDegrees * static_cast<double>(index), 360.0);
}

inline bool PedalUsesLightEnclosure(int index)
{
  // Cheap integer hash: a stable, roughly 40% light mix rather than a run of
  // same-styled pedals.
  uint32_t hash = static_cast<uint32_t>(index) * 2654435761u;
  hash ^= hash >> 13;
  hash *= 2246822519u;
  hash ^= hash >> 15;
  return (hash % 10u) < 4u;
}

inline FxPedalTheme PedalThemeFor(const EffectNode& node)
{
  const int index = PedalPaletteIndex(node);
  const double hue = PedalAccentHue(index);

  if (PedalUsesLightEnclosure(index))
  {
    return MakeLightPedalTheme(PedalHslColor(hue, 0.42, 0.84), PedalHslColor(hue, 0.36, 0.58),
                               PedalHslColor(hue, 0.62, 0.40));
  }

  return MakeDarkPedalTheme(PedalHslColor(hue, 0.30, 0.17), PedalHslColor(hue, 0.34, 0.10),
                            PedalHslColor(hue, 0.58, 0.64));
}
