#pragma once

// Effect metadata, knob specifications and param read/write helpers for the FX pedal board.


#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "IControls.h"
#include "IconsFontaudio.h"
#include "IconsFontRemix.h"
#include "UiFont.h"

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
const IColor kCompressor(255, 56, 42, 28);
const IColor kCompressorDark(255, 36, 27, 18);
const IColor kCompressorAccent(255, 224, 158, 70);
const IColor kReverb(255, 28, 42, 56);
const IColor kReverbDark(255, 17, 27, 38);
const IColor kReverbAccent(255, 96, 168, 220);
const IColor kDelay(255, 30, 46, 34);
const IColor kDelayDark(255, 18, 30, 22);
const IColor kDelayAccent(255, 110, 210, 150);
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

// Dark enclosure: the style every pedal uses today.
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

// Light enclosure variant for future pedals: pale body, dark ink and a light
// knob face. Pass the effect's own body/accent tints so it keeps its identity.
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
 * Per-pedal theme selection, in code. Every pedal shipped today keeps the dark
 * enclosure; to give one pedal the light variant, return
 * MakeLightPedalTheme(...) from its branch here (the tints below are the dark
 * bodies; a light body can reuse them or pass its own).
 */
inline FxPedalTheme PedalThemeFor(const EffectNode& node)
{
  if (std::holds_alternative<CompressorParams>(node.params))
    return MakeDarkPedalTheme(FxBoardColors::kCompressor, FxBoardColors::kCompressorDark,
                              FxBoardColors::kCompressorAccent);
  if (std::holds_alternative<ConvolutionReverbParams>(node.params) ||
      std::holds_alternative<BasicReverbParams>(node.params))
    return MakeDarkPedalTheme(FxBoardColors::kReverb, FxBoardColors::kReverbDark, FxBoardColors::kReverbAccent);
  return MakeDarkPedalTheme(FxBoardColors::kDelay, FxBoardColors::kDelayDark, FxBoardColors::kDelayAccent);
}

/**
 * Callbacks that connect the pedal board to the plugin's chain storage. The
 * board only ever draws and edits a plain EffectChain description; it never
 * touches DSP runtime directly.
 */
struct FxBoardCallbacks
{
  // Apply an edited description to every path in the group. `structural` is
  // true for add/remove/reorder (runtime must be rebuilt), false for a knob or
  // footswitch tweak (parameter refresh only).
  std::function<void(const EffectChain& edited, bool structural)> commit;
  // Open a WAV IR picker for a Convolution Reverb node; call onChosen(path)
  // with the chosen path ("" = cancelled).
  std::function<void(int nodeIndex, std::function<void(const char*)> onChosen)> chooseIR;
  // Open the ADD EFFECT picker; front=true inserts at the front, false appends.
  // The board itself no longer draws a menu - it is a separate modal popup.
  std::function<void(bool front)> openAddEffect;
};

// Knob metadata for one effect type.
struct FxKnobSpec
{
  const char* label;
  double minValue;
  double maxValue;
  double defaultValue;
  const char* unit;
};

inline const std::vector<FxKnobSpec>& CompressorKnobs()
{
  static const std::vector<FxKnobSpec> specs = {
    {"AMOUNT", 0.0, 100.0, BandCompressor::kDefaultAmountPercent, "%"},
    {"ATTACK", 0.1, 100.0, BandCompressor::kDefaultAttackMs, "ms"},
    {"RELEASE", 10.0, 2000.0, BandCompressor::kDefaultReleaseMs, "ms"},
    {"RATIO", 1.0, 20.0, BandCompressor::kDefaultRatio, ":1"},
    {"MIX", 0.0, 100.0, BandCompressor::kDefaultMixPercent, "%"},
  };
  return specs;
}

inline const std::vector<FxKnobSpec>& ReverbKnobs()
{
  static const std::vector<FxKnobSpec> specs = {
    {"MIX", 0.0, 100.0, 35.0, "%"},
    {"PRE-DELAY", 0.0, 250.0, 20.0, "ms"},
  };
  return specs;
}

inline const std::vector<FxKnobSpec>& BasicReverbKnobs()
{
  static const std::vector<FxKnobSpec> specs = {
    {"MODE", 0.0, 2.0, 1.0, "revmode"},
    {"REVERB", 0.0, 100.0, 35.0, "%"},
  };
  return specs;
}

inline const std::vector<FxKnobSpec>& DigitalDelayKnobs()
{
  static const std::vector<FxKnobSpec> specs = {
    {"MIX", 0.0, 100.0, 50.0, "%"},
    {"FEEDBACK", 0.0, 95.0, 35.0, "%"},
    {"TIME", 1.0, 3000.0, 375.0, "ms"},
  };
  return specs;
}

inline const std::vector<FxKnobSpec>& TempoDigitalDelayKnobs()
{
  static const std::vector<FxKnobSpec> specs = {
    {"MIX", 0.0, 100.0, 50.0, "%"},
    {"FEEDBACK", 0.0, 95.0, 35.0, "%"},
    // TIME replaced by subdivision selector in UI
    {"SUBDIV", 0.0, 4.0, 1.0, "sub"},
  };
  return specs;
}

/**
 * One selectable entry in the pedal-board add menu. Display name and category
 * come from the effect classes themselves, so adding an effect only needs a
 * descriptor here plus the usual EffectChain/StateFormat cases.
 */
struct FxEffectDescriptor
{
  const char* name;
  EffectCategory category;
  std::function<EffectNode()> makeNode;
};

inline const std::vector<FxEffectDescriptor>& AvailableEffects()
{
  static const std::vector<FxEffectDescriptor> effects = {
    { CompressorEffect::DisplayName, CompressorEffect::Category,
      []() { return MakeEffectNode(CompressorParams{}, true); } },
    { DigitalDelayEffect::DisplayName, DigitalDelayEffect::Category,
      []() { return MakeEffectNode(DigitalDelayParams{}, true); } },
    { TempoDigitalDelayEffect::DisplayName, TempoDigitalDelayEffect::Category,
      []() { return MakeEffectNode(TempoDigitalDelayParams{}, true); } },
    { BasicReverbEffect::DisplayName, BasicReverbEffect::Category,
      []() { return MakeEffectNode(BasicReverbParams{}, true); } },
    { ConvolutionReverbEffect::DisplayName, ConvolutionReverbEffect::Category,
      []() { return MakeEffectNode(ConvolutionReverbParams{}, true); } },
  };
  return effects;
}

inline const std::vector<FxKnobSpec>& KnobSpecs(const EffectNode& node)
{
  if (std::holds_alternative<CompressorParams>(node.params)) return CompressorKnobs();
  if (std::holds_alternative<ConvolutionReverbParams>(node.params)) return ReverbKnobs();
  if (std::holds_alternative<DigitalDelayParams>(node.params)) return DigitalDelayKnobs();
  if (std::holds_alternative<TempoDigitalDelayParams>(node.params)) return TempoDigitalDelayKnobs();
  return BasicReverbKnobs();
}

/** Pedal title: the plain effect name (e.g. "Reverb"), never an abbreviation. */
inline const char* EffectTitle(const EffectNode& node)
{
  if (std::holds_alternative<CompressorParams>(node.params)) return CompressorEffect::EffectName;
  if (std::holds_alternative<ConvolutionReverbParams>(node.params)) return ConvolutionReverbEffect::EffectName;
  if (std::holds_alternative<DigitalDelayParams>(node.params)) return DigitalDelayEffect::EffectName;
  if (std::holds_alternative<TempoDigitalDelayParams>(node.params)) return TempoDigitalDelayEffect::EffectName;
  return BasicReverbEffect::EffectName;
}

inline double ReadKnob(const EffectNode& node, int index)
{
  if (const auto* cp = std::get_if<CompressorParams>(&node.params))
  {
    switch (index)
    {
      case 0: return cp->amount;
      case 1: return cp->attackMs;
      case 2: return cp->releaseMs;
      case 3: return cp->ratio;
      case 4: return cp->mix;
    }
  }
  else if (const auto* rp = std::get_if<ConvolutionReverbParams>(&node.params))
  {
    switch (index)
    {
      case 0: return rp->mix * 100.0;
      case 1: return rp->preDelayMs;
    }
  }
  else if (const auto* dp = std::get_if<DigitalDelayParams>(&node.params))
  {
    switch (index)
    {
      case 0: return dp->level * 100.0;
      case 1: return dp->feedback * 100.0;
      case 2: return dp->timeMs;
    }
  }
  else if (const auto* tp = std::get_if<TempoDigitalDelayParams>(&node.params))
  {
    switch (index)
    {
      case 0: return tp->level * 100.0;
      case 1: return tp->feedback * 100.0;
      case 2: return static_cast<double>(static_cast<int>(tp->subdivision));
    }
  }
  else if (const auto* brp = std::get_if<BasicReverbParams>(&node.params))
  {
    switch (index)
    {
      case 0: return static_cast<double>(static_cast<int>(brp->mode));
      case 1: return brp->reverb * 100.0;
    }
  }
  return 0.0;
}

inline void WriteKnob(EffectNode& node, int index, double value)
{
  const auto& specs = KnobSpecs(node);
  if (index < 0 || index >= static_cast<int>(specs.size()))
    return;
  value = std::clamp(value, specs[static_cast<size_t>(index)].minValue, specs[static_cast<size_t>(index)].maxValue);
  if (auto* cp = std::get_if<CompressorParams>(&node.params))
  {
    switch (index)
    {
      case 0: cp->amount = value; break;
      case 1: cp->attackMs = value; break;
      case 2: cp->releaseMs = value; break;
      case 3: cp->ratio = value; break;
      case 4: cp->mix = value; break;
    }
  }
  else if (auto* rp = std::get_if<ConvolutionReverbParams>(&node.params))
  {
    switch (index)
    {
      case 0: rp->mix = value / 100.0; break;
      case 1: rp->preDelayMs = value; break;
    }
  }
  else if (auto* dp = std::get_if<DigitalDelayParams>(&node.params))
  {
    switch (index)
    {
      case 0: dp->level = value / 100.0; break;
      case 1: dp->feedback = value / 100.0; break;
      case 2: dp->timeMs = value; break;
    }
  }
  else if (auto* tp = std::get_if<TempoDigitalDelayParams>(&node.params))
  {
    switch (index)
    {
      case 0: tp->level = value / 100.0; break;
      case 1: tp->feedback = value / 100.0; break;
      case 2: tp->subdivision = static_cast<DelaySubdivision>(std::clamp(static_cast<int>(std::lround(value)), 0, 4)); break;
    }
  }
  else if (auto* brp = std::get_if<BasicReverbParams>(&node.params))
  {
    switch (index)
    {
      case 0: brp->mode = static_cast<BasicReverbMode>(std::clamp(static_cast<int>(std::lround(value)), 0, 2)); break;
      case 1: brp->reverb = value / 100.0; break;
    }
  }
}

inline void FormatKnob(WDL_String& out, double value, const FxKnobSpec& spec)
{
  if (std::strcmp(spec.unit, "sub") == 0)
  {
    const int si = std::clamp(static_cast<int>(std::lround(value)), 0, 4);
    out.Set(DelaySubdivisionLabel(static_cast<DelaySubdivision>(si)));
    return;
  }
  if (std::strcmp(spec.unit, "revmode") == 0)
  {
    const int mi = std::clamp(static_cast<int>(std::lround(value)), 0, 2);
    out.Set(BasicReverbModeLabel(static_cast<BasicReverbMode>(mi)));
    return;
  }
  if (std::strcmp(spec.unit, ":1") == 0)
    out.SetFormatted(32, "%.1f:1", value);
  else if (std::strcmp(spec.unit, "ms") == 0 && value >= 100.0)
    out.SetFormatted(32, "%.0f ms", value);
  else if (std::strcmp(spec.unit, "ms") == 0)
    out.SetFormatted(32, "%.1f ms", value);
  else if (std::strcmp(spec.unit, "%") == 0)
    out.SetFormatted(32, "%.0f%%", value);
  else
    out.SetFormatted(32, "%.1f", value);
}
