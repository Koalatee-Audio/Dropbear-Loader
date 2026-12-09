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
const IColor kDrive(255, 54, 30, 26);
const IColor kDriveDark(255, 35, 18, 15);
const IColor kDriveAccent(255, 232, 120, 68);
const IColor kModulation(255, 40, 28, 54);
const IColor kModulationDark(255, 25, 16, 36);
const IColor kModulationAccent(255, 168, 120, 230);
const IColor kEq(255, 24, 46, 46);
const IColor kEqDark(255, 13, 29, 29);
const IColor kEqAccent(255, 100, 210, 190);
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
 * Pedal-board grouping for an effect node. Mirrors each effect class's
 * Category so drawing can pick a tint without a variant-by-variant switch.
 */
inline EffectCategory PedalCategoryFor(const EffectNode& node)
{
  if (std::holds_alternative<CompressorParams>(node.params) ||
      std::holds_alternative<OptoCompressorParams>(node.params) ||
      std::holds_alternative<FetCompressorParams>(node.params))
    return EffectCategory::Dynamics;
  if (std::holds_alternative<ConvolutionReverbParams>(node.params) ||
      std::holds_alternative<BasicReverbParams>(node.params) ||
      std::holds_alternative<ShimmerReverbParams>(node.params))
    return EffectCategory::Reverb;
  if (std::holds_alternative<DigitalDelayParams>(node.params) ||
      std::holds_alternative<TempoDigitalDelayParams>(node.params) ||
      std::holds_alternative<AnalogDelayParams>(node.params) ||
      std::holds_alternative<TapeDelayParams>(node.params) ||
      std::holds_alternative<SlapbackParams>(node.params))
    return EffectCategory::Delay;
  if (std::holds_alternative<BassPreampParams>(node.params) ||
      std::holds_alternative<GraphicEqParams>(node.params) ||
      std::holds_alternative<ParametricEqParams>(node.params))
    return EffectCategory::EQ;
  if (std::holds_alternative<OverdriveParams>(node.params) ||
      std::holds_alternative<DistortionParams>(node.params) ||
      std::holds_alternative<FuzzParams>(node.params) ||
      std::holds_alternative<BassOverdriveParams>(node.params) ||
      std::holds_alternative<SaturationParams>(node.params) ||
      std::holds_alternative<BassSaturationParams>(node.params))
    return EffectCategory::Drive;
  return EffectCategory::Modulation;
}

/**
 * Per-pedal theme selection, in code. Every pedal shipped today keeps the dark
 * enclosure; to give one pedal the light variant, return
 * MakeLightPedalTheme(...) from its branch here (the tints below are the dark
 * bodies; a light body can reuse them or pass its own).
 */
inline FxPedalTheme PedalThemeFor(const EffectNode& node)
{
  switch (PedalCategoryFor(node))
  {
    case EffectCategory::Dynamics:
      return MakeDarkPedalTheme(FxBoardColors::kCompressor, FxBoardColors::kCompressorDark,
                                FxBoardColors::kCompressorAccent);
    case EffectCategory::Reverb:
      return MakeDarkPedalTheme(FxBoardColors::kReverb, FxBoardColors::kReverbDark,
                                FxBoardColors::kReverbAccent);
    case EffectCategory::Drive:
      return MakeDarkPedalTheme(FxBoardColors::kDrive, FxBoardColors::kDriveDark,
                                FxBoardColors::kDriveAccent);
    case EffectCategory::Modulation:
      return MakeDarkPedalTheme(FxBoardColors::kModulation, FxBoardColors::kModulationDark,
                                FxBoardColors::kModulationAccent);
    case EffectCategory::EQ:
      return MakeDarkPedalTheme(FxBoardColors::kEq, FxBoardColors::kEqDark, FxBoardColors::kEqAccent);
    case EffectCategory::Delay:
    default:
      return MakeDarkPedalTheme(FxBoardColors::kDelay, FxBoardColors::kDelayDark,
                                FxBoardColors::kDelayAccent);
  }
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
  // For unit "choice": one label per integer step (e.g. a MODEL selector).
  // Points at a static array, so it stays valid for the life of the spec.
  const char* const* choices = nullptr;
  int numChoices = 0;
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
    {"MODE", 0.0, 4.0, 1.0, "revmode"},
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

inline const std::vector<FxKnobSpec>& OverdriveKnobs()
{
  static const std::vector<FxKnobSpec> specs = {
    {"DRIVE", 0.0, 100.0, 35.0, "%"},
    {"TONE", 0.0, 100.0, 50.0, "%"},
    {"LEVEL", 0.0, 100.0, 50.0, "%"},
    {"BLEND", 0.0, 100.0, 100.0, "%"},
  };
  return specs;
}

inline const std::vector<FxKnobSpec>& DistortionKnobs()
{
  static const std::vector<FxKnobSpec> specs = {
    {"DIST", 0.0, 100.0, 40.0, "%"},
    {"FILTER", 0.0, 100.0, 50.0, "%"},
    {"LEVEL", 0.0, 100.0, 45.0, "%"},
  };
  return specs;
}

inline const std::vector<FxKnobSpec>& FuzzKnobs()
{
  static const std::vector<FxKnobSpec> specs = {
    {"FUZZ", 0.0, 100.0, 60.0, "%"},
    {"TONE", 0.0, 100.0, 50.0, "%"},
    {"LEVEL", 0.0, 100.0, 40.0, "%"},
    {"GATE", 0.0, 100.0, 0.0, "%"},
  };
  return specs;
}

inline const std::vector<FxKnobSpec>& BassOverdriveKnobs()
{
  static const std::vector<FxKnobSpec> specs = {
    {"DRIVE", 0.0, 100.0, 30.0, "%"},
    {"TONE", 0.0, 100.0, 50.0, "%"},
    {"BLEND", 0.0, 100.0, 60.0, "%"},
    {"LEVEL", 0.0, 100.0, 50.0, "%"},
  };
  return specs;
}

inline const std::vector<FxKnobSpec>& SaturationKnobs()
{
  static const char* const modelLabels[] = {"TAPE", "TUBE", "DIODE", "CONSOLE"};
  static const std::vector<FxKnobSpec> specs = {
    {"DRIVE", 0.0, 100.0, 30.0, "%"},
    {"TONE", 0.0, 100.0, 50.0, "%"},
    {"MIX", 0.0, 100.0, 100.0, "%"},
    {"LEVEL", 0.0, 100.0, 50.0, "%"},
    {"MODEL", 0.0, 3.0, 0.0, "choice", modelLabels, 4},
  };
  return specs;
}

inline const std::vector<FxKnobSpec>& BassSaturationKnobs()
{
  static const std::vector<FxKnobSpec> specs = {
    {"DRIVE", 0.0, 100.0, 30.0, "%"},
    {"TONE", 0.0, 100.0, 50.0, "%"},
    {"BLEND", 0.0, 100.0, 50.0, "%"},
    {"LEVEL", 0.0, 100.0, 50.0, "%"},
  };
  return specs;
}

inline const std::vector<FxKnobSpec>& ChorusKnobs()
{
  static const std::vector<FxKnobSpec> specs = {
    {"RATE", 0.05, 8.0, 0.8, "Hz"},
    {"DEPTH", 0.0, 100.0, 40.0, "%"},
    {"MIX", 0.0, 100.0, 35.0, "%"},
    {"TONE", 0.0, 100.0, 60.0, "%"},
  };
  return specs;
}

inline const std::vector<FxKnobSpec>& PhaserKnobs()
{
  static const char* const stageLabels[] = {"4", "6", "8", "12"};
  static const std::vector<FxKnobSpec> specs = {
    {"RATE", 0.05, 8.0, 0.4, "Hz"},
    {"DEPTH", 0.0, 100.0, 60.0, "%"},
    {"FEEDBACK", 0.0, 100.0, 40.0, "%"},
    {"MIX", 0.0, 100.0, 50.0, "%"},
    {"STAGES", 0.0, 3.0, 1.0, "choice", stageLabels, 4},
  };
  return specs;
}

inline const std::vector<FxKnobSpec>& TremoloKnobs()
{
  static const char* const shapeLabels[] = {"SINE", "TRI", "SQUARE"};
  static const char* const stereoLabels[] = {"MONO", "PAN"};
  static const std::vector<FxKnobSpec> specs = {
    {"RATE", 0.1, 12.0, 4.0, "Hz"},
    {"DEPTH", 0.0, 100.0, 50.0, "%"},
    {"SHAPE", 0.0, 2.0, 0.0, "choice", shapeLabels, 3},
    {"STEREO", 0.0, 1.0, 0.0, "choice", stereoLabels, 2},
  };
  return specs;
}

inline const std::vector<FxKnobSpec>& EnvelopeFilterKnobs()
{
  static const char* const directionLabels[] = {"UP", "DOWN"};
  static const std::vector<FxKnobSpec> specs = {
    {"SENS", 0.0, 100.0, 50.0, "%"},
    {"Q", 0.0, 100.0, 60.0, "%"},
    {"RANGE", 0.0, 100.0, 50.0, "%"},
    {"DIRECTION", 0.0, 1.0, 0.0, "choice", directionLabels, 2},
  };
  return specs;
}

inline const std::vector<FxKnobSpec>& AnalogDelayKnobs()
{
  static const std::vector<FxKnobSpec> specs = {
    {"TIME", 1.0, 3000.0, 350.0, "ms"},
    {"FEEDBACK", 0.0, 95.0, 35.0, "%"},
    {"MIX", 0.0, 100.0, 35.0, "%"},
    {"TONE", 0.0, 100.0, 45.0, "%"},
  };
  return specs;
}

inline const std::vector<FxKnobSpec>& TapeDelayKnobs()
{
  static const std::vector<FxKnobSpec> specs = {
    {"TIME", 1.0, 3000.0, 400.0, "ms"},
    {"FEEDBACK", 0.0, 95.0, 35.0, "%"},
    {"MIX", 0.0, 100.0, 30.0, "%"},
    {"WOW", 0.0, 100.0, 20.0, "%"},
  };
  return specs;
}

inline const std::vector<FxKnobSpec>& SlapbackKnobs()
{
  static const std::vector<FxKnobSpec> specs = {
    {"TIME", 60.0, 160.0, 110.0, "ms"},
    {"MIX", 0.0, 100.0, 30.0, "%"},
    {"TONE", 0.0, 100.0, 60.0, "%"},
  };
  return specs;
}

inline const std::vector<FxKnobSpec>& OctaverKnobs()
{
  static const std::vector<FxKnobSpec> specs = {
    {"OCT DOWN", 0.0, 100.0, 50.0, "%"},
    {"OCT UP", 0.0, 100.0, 0.0, "%"},
    {"MIX", 0.0, 100.0, 35.0, "%"},
    {"TONE", 0.0, 100.0, 60.0, "%"},
  };
  return specs;
}

inline const std::vector<FxKnobSpec>& BassChorusKnobs()
{
  static const std::vector<FxKnobSpec> specs = {
    {"RATE", 0.05, 8.0, 0.6, "Hz"},
    {"DEPTH", 0.0, 100.0, 40.0, "%"},
    {"MIX", 0.0, 100.0, 40.0, "%"},
    {"CROSS", 0.0, 100.0, 50.0, "%"},
  };
  return specs;
}

inline const std::vector<FxKnobSpec>& BassPreampKnobs()
{
  static const std::vector<FxKnobSpec> specs = {
    {"GAIN", 0.0, 100.0, 35.0, "%"},
    {"BASS", 0.0, 100.0, 50.0, "%"},
    {"MID", 0.0, 100.0, 50.0, "%"},
    {"TREBLE", 0.0, 100.0, 50.0, "%"},
    {"LEVEL", 0.0, 100.0, 50.0, "%"},
  };
  return specs;
}

inline const std::vector<FxKnobSpec>& OptoCompressorKnobs()
{
  static const std::vector<FxKnobSpec> specs = {
    {"AMOUNT", 0.0, 100.0, 35.0, "%"},
    {"RELEASE", 10.0, 1000.0, 300.0, "ms"},
    {"MIX", 0.0, 100.0, 100.0, "%"},
  };
  return specs;
}

inline const std::vector<FxKnobSpec>& FetCompressorKnobs()
{
  static const char* const ratioLabels[] = {"4:1", "8:1", "12:1", "20:1"};
  static const std::vector<FxKnobSpec> specs = {
    {"INPUT", -24.0, 24.0, 0.0, "dB"},
    {"ATTACK", 0.1, 100.0, 5.0, "ms"},
    {"RELEASE", 10.0, 2000.0, 120.0, "ms"},
    {"RATIO", 0.0, 3.0, 0.0, "choice", ratioLabels, 4},
    {"MIX", 0.0, 100.0, 100.0, "%"},
  };
  return specs;
}

inline const std::vector<FxKnobSpec>& ShimmerReverbKnobs()
{
  static const std::vector<FxKnobSpec> specs = {
    {"REVERB", 0.0, 100.0, 35.0, "%"},
    {"SHIMMER", 0.0, 100.0, 25.0, "%"},
    {"TONE", 0.0, 100.0, 50.0, "%"},
  };
  return specs;
}

inline const std::vector<FxKnobSpec>& GraphicEqKnobs()
{
  static const std::vector<FxKnobSpec> specs = {
    {"100", 0.0, 100.0, 50.0, "%"},
    {"300", 0.0, 100.0, 50.0, "%"},
    {"1K", 0.0, 100.0, 50.0, "%"},
    {"3K", 0.0, 100.0, 50.0, "%"},
    {"8K", 0.0, 100.0, 50.0, "%"},
    {"LEVEL", 0.0, 100.0, 50.0, "%"},
  };
  return specs;
}

inline const std::vector<FxKnobSpec>& ParametricEqKnobs()
{
  static const char* const qLabels[] = {"0.5", "1", "2", "4"};
  static const std::vector<FxKnobSpec> specs = {
    {"LOW", 0.0, 100.0, 50.0, "%"},
    {"MID", 0.0, 100.0, 50.0, "%"},
    {"HIGH", 0.0, 100.0, 50.0, "%"},
    {"Q", 0.0, 3.0, 1.0, "choice", qLabels, 4},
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
    { OverdriveEffect::DisplayName, OverdriveEffect::Category,
      []() { return MakeEffectNode(OverdriveParams{}, true); } },
    { DistortionEffect::DisplayName, DistortionEffect::Category,
      []() { return MakeEffectNode(DistortionParams{}, true); } },
    { FuzzEffect::DisplayName, FuzzEffect::Category,
      []() { return MakeEffectNode(FuzzParams{}, true); } },
    { BassOverdriveEffect::DisplayName, BassOverdriveEffect::Category,
      []() { return MakeEffectNode(BassOverdriveParams{}, true); } },
    { SaturationEffect::DisplayName, SaturationEffect::Category,
      []() { return MakeEffectNode(SaturationParams{}, true); } },
    { BassSaturationEffect::DisplayName, BassSaturationEffect::Category,
      []() { return MakeEffectNode(BassSaturationParams{}, true); } },
    { ChorusEffect::DisplayName, ChorusEffect::Category,
      []() { return MakeEffectNode(ChorusParams{}, true); } },
    { PhaserEffect::DisplayName, PhaserEffect::Category,
      []() { return MakeEffectNode(PhaserParams{}, true); } },
    { TremoloEffect::DisplayName, TremoloEffect::Category,
      []() { return MakeEffectNode(TremoloParams{}, true); } },
    { EnvelopeFilterEffect::DisplayName, EnvelopeFilterEffect::Category,
      []() { return MakeEffectNode(EnvelopeFilterParams{}, true); } },
    { AnalogDelayEffect::DisplayName, AnalogDelayEffect::Category,
      []() { return MakeEffectNode(AnalogDelayParams{}, true); } },
    { TapeDelayEffect::DisplayName, TapeDelayEffect::Category,
      []() { return MakeEffectNode(TapeDelayParams{}, true); } },
    { SlapbackEffect::DisplayName, SlapbackEffect::Category,
      []() { return MakeEffectNode(SlapbackParams{}, true); } },
    { OctaverEffect::DisplayName, OctaverEffect::Category,
      []() { return MakeEffectNode(OctaverParams{}, true); } },
    { BassChorusEffect::DisplayName, BassChorusEffect::Category,
      []() { return MakeEffectNode(BassChorusParams{}, true); } },
    { BassPreampEffect::DisplayName, BassPreampEffect::Category,
      []() { return MakeEffectNode(BassPreampParams{}, true); } },
    { OptoCompressorEffect::DisplayName, OptoCompressorEffect::Category,
      []() { return MakeEffectNode(OptoCompressorParams{}, true); } },
    { FetCompressorEffect::DisplayName, FetCompressorEffect::Category,
      []() { return MakeEffectNode(FetCompressorParams{}, true); } },
    { ShimmerReverbEffect::DisplayName, ShimmerReverbEffect::Category,
      []() { return MakeEffectNode(ShimmerReverbParams{}, true); } },
    { GraphicEqEffect::DisplayName, GraphicEqEffect::Category,
      []() { return MakeEffectNode(GraphicEqParams{}, true); } },
    { ParametricEqEffect::DisplayName, ParametricEqEffect::Category,
      []() { return MakeEffectNode(ParametricEqParams{}, true); } },
  };
  return effects;
}

inline const std::vector<FxKnobSpec>& KnobSpecs(const EffectNode& node)
{
  if (std::holds_alternative<CompressorParams>(node.params)) return CompressorKnobs();
  if (std::holds_alternative<ConvolutionReverbParams>(node.params)) return ReverbKnobs();
  if (std::holds_alternative<DigitalDelayParams>(node.params)) return DigitalDelayKnobs();
  if (std::holds_alternative<TempoDigitalDelayParams>(node.params)) return TempoDigitalDelayKnobs();
  if (std::holds_alternative<OverdriveParams>(node.params)) return OverdriveKnobs();
  if (std::holds_alternative<DistortionParams>(node.params)) return DistortionKnobs();
  if (std::holds_alternative<FuzzParams>(node.params)) return FuzzKnobs();
  if (std::holds_alternative<BassOverdriveParams>(node.params)) return BassOverdriveKnobs();
  if (std::holds_alternative<SaturationParams>(node.params)) return SaturationKnobs();
  if (std::holds_alternative<BassSaturationParams>(node.params)) return BassSaturationKnobs();
  if (std::holds_alternative<ChorusParams>(node.params)) return ChorusKnobs();
  if (std::holds_alternative<PhaserParams>(node.params)) return PhaserKnobs();
  if (std::holds_alternative<TremoloParams>(node.params)) return TremoloKnobs();
  if (std::holds_alternative<EnvelopeFilterParams>(node.params)) return EnvelopeFilterKnobs();
  if (std::holds_alternative<AnalogDelayParams>(node.params)) return AnalogDelayKnobs();
  if (std::holds_alternative<TapeDelayParams>(node.params)) return TapeDelayKnobs();
  if (std::holds_alternative<SlapbackParams>(node.params)) return SlapbackKnobs();
  if (std::holds_alternative<OctaverParams>(node.params)) return OctaverKnobs();
  if (std::holds_alternative<BassChorusParams>(node.params)) return BassChorusKnobs();
  if (std::holds_alternative<BassPreampParams>(node.params)) return BassPreampKnobs();
  if (std::holds_alternative<OptoCompressorParams>(node.params)) return OptoCompressorKnobs();
  if (std::holds_alternative<FetCompressorParams>(node.params)) return FetCompressorKnobs();
  if (std::holds_alternative<ShimmerReverbParams>(node.params)) return ShimmerReverbKnobs();
  if (std::holds_alternative<GraphicEqParams>(node.params)) return GraphicEqKnobs();
  if (std::holds_alternative<ParametricEqParams>(node.params)) return ParametricEqKnobs();
  return BasicReverbKnobs();
}

/** Pedal title: the plain effect name (e.g. "Reverb"), never an abbreviation. */
inline const char* EffectTitle(const EffectNode& node)
{
  if (std::holds_alternative<CompressorParams>(node.params)) return CompressorEffect::EffectName;
  if (std::holds_alternative<ConvolutionReverbParams>(node.params)) return ConvolutionReverbEffect::EffectName;
  if (std::holds_alternative<DigitalDelayParams>(node.params)) return DigitalDelayEffect::EffectName;
  if (std::holds_alternative<TempoDigitalDelayParams>(node.params)) return TempoDigitalDelayEffect::EffectName;
  if (std::holds_alternative<OverdriveParams>(node.params)) return OverdriveEffect::EffectName;
  if (std::holds_alternative<DistortionParams>(node.params)) return DistortionEffect::EffectName;
  if (std::holds_alternative<FuzzParams>(node.params)) return FuzzEffect::EffectName;
  if (std::holds_alternative<BassOverdriveParams>(node.params)) return BassOverdriveEffect::EffectName;
  if (std::holds_alternative<SaturationParams>(node.params)) return SaturationEffect::EffectName;
  if (std::holds_alternative<BassSaturationParams>(node.params)) return BassSaturationEffect::EffectName;
  if (std::holds_alternative<ChorusParams>(node.params)) return ChorusEffect::EffectName;
  if (std::holds_alternative<PhaserParams>(node.params)) return PhaserEffect::EffectName;
  if (std::holds_alternative<TremoloParams>(node.params)) return TremoloEffect::EffectName;
  if (std::holds_alternative<EnvelopeFilterParams>(node.params)) return EnvelopeFilterEffect::EffectName;
  if (std::holds_alternative<AnalogDelayParams>(node.params)) return AnalogDelayEffect::EffectName;
  if (std::holds_alternative<TapeDelayParams>(node.params)) return TapeDelayEffect::EffectName;
  if (std::holds_alternative<SlapbackParams>(node.params)) return SlapbackEffect::EffectName;
  if (std::holds_alternative<OctaverParams>(node.params)) return OctaverEffect::EffectName;
  if (std::holds_alternative<BassChorusParams>(node.params)) return BassChorusEffect::EffectName;
  if (std::holds_alternative<BassPreampParams>(node.params)) return BassPreampEffect::EffectName;
  if (std::holds_alternative<OptoCompressorParams>(node.params)) return OptoCompressorEffect::EffectName;
  if (std::holds_alternative<FetCompressorParams>(node.params)) return FetCompressorEffect::EffectName;
  if (std::holds_alternative<ShimmerReverbParams>(node.params)) return ShimmerReverbEffect::EffectName;
  if (std::holds_alternative<GraphicEqParams>(node.params)) return GraphicEqEffect::EffectName;
  if (std::holds_alternative<ParametricEqParams>(node.params)) return ParametricEqEffect::EffectName;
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
  else if (const auto* odp = std::get_if<OverdriveParams>(&node.params))
  {
    switch (index)
    {
      case 0: return odp->drive;
      case 1: return odp->tone;
      case 2: return odp->level;
      case 3: return odp->blend;
    }
  }
  else if (const auto* dsp = std::get_if<DistortionParams>(&node.params))
  {
    switch (index)
    {
      case 0: return dsp->dist;
      case 1: return dsp->filter;
      case 2: return dsp->level;
    }
  }
  else if (const auto* fzp = std::get_if<FuzzParams>(&node.params))
  {
    switch (index)
    {
      case 0: return fzp->fuzz;
      case 1: return fzp->tone;
      case 2: return fzp->level;
      case 3: return fzp->gate;
    }
  }
  else if (const auto* bop = std::get_if<BassOverdriveParams>(&node.params))
  {
    switch (index)
    {
      case 0: return bop->drive;
      case 1: return bop->tone;
      case 2: return bop->blend;
      case 3: return bop->level;
    }
  }
  else if (const auto* satp = std::get_if<SaturationParams>(&node.params))
  {
    switch (index)
    {
      case 0: return satp->drive;
      case 1: return satp->tone;
      case 2: return satp->mix;
      case 3: return satp->level;
      case 4: return static_cast<double>(static_cast<int>(satp->model));
    }
  }
  else if (const auto* bsp = std::get_if<BassSaturationParams>(&node.params))
  {
    switch (index)
    {
      case 0: return bsp->drive;
      case 1: return bsp->tone;
      case 2: return bsp->blend;
      case 3: return bsp->level;
    }
  }
  else if (const auto* chp = std::get_if<ChorusParams>(&node.params))
  {
    switch (index)
    {
      case 0: return chp->rate;
      case 1: return chp->depth;
      case 2: return chp->mix;
      case 3: return chp->tone;
    }
  }
  else if (const auto* php = std::get_if<PhaserParams>(&node.params))
  {
    switch (index)
    {
      case 0: return php->rate;
      case 1: return php->depth;
      case 2: return php->feedback;
      case 3: return php->mix;
      case 4: return php->stages;
    }
  }
  else if (const auto* trp = std::get_if<TremoloParams>(&node.params))
  {
    switch (index)
    {
      case 0: return trp->rate;
      case 1: return trp->depth;
      case 2: return trp->shape;
      case 3: return trp->stereo;
    }
  }
  else if (const auto* efp = std::get_if<EnvelopeFilterParams>(&node.params))
  {
    switch (index)
    {
      case 0: return efp->sens;
      case 1: return efp->q;
      case 2: return efp->range;
      case 3: return efp->direction;
    }
  }
  else if (const auto* adp = std::get_if<AnalogDelayParams>(&node.params))
  {
    switch (index)
    {
      case 0: return adp->timeMs;
      case 1: return adp->feedback;
      case 2: return adp->mix;
      case 3: return adp->tone;
    }
  }
  else if (const auto* tdp = std::get_if<TapeDelayParams>(&node.params))
  {
    switch (index)
    {
      case 0: return tdp->timeMs;
      case 1: return tdp->feedback;
      case 2: return tdp->mix;
      case 3: return tdp->wow;
    }
  }
  else if (const auto* slp = std::get_if<SlapbackParams>(&node.params))
  {
    switch (index)
    {
      case 0: return slp->timeMs;
      case 1: return slp->mix;
      case 2: return slp->tone;
    }
  }
  else if (const auto* ocp = std::get_if<OctaverParams>(&node.params))
  {
    switch (index)
    {
      case 0: return ocp->octDown;
      case 1: return ocp->octUp;
      case 2: return ocp->mix;
      case 3: return ocp->tone;
    }
  }
  else if (const auto* bcp = std::get_if<BassChorusParams>(&node.params))
  {
    switch (index)
    {
      case 0: return bcp->rate;
      case 1: return bcp->depth;
      case 2: return bcp->mix;
      case 3: return bcp->cross;
    }
  }
  else if (const auto* bpp = std::get_if<BassPreampParams>(&node.params))
  {
    switch (index)
    {
      case 0: return bpp->gain;
      case 1: return bpp->bass;
      case 2: return bpp->mid;
      case 3: return bpp->treble;
      case 4: return bpp->level;
    }
  }
  else if (const auto* ocp = std::get_if<OptoCompressorParams>(&node.params))
  {
    switch (index)
    {
      case 0: return ocp->amount;
      case 1: return ocp->releaseMs;
      case 2: return ocp->mix;
    }
  }
  else if (const auto* fcp = std::get_if<FetCompressorParams>(&node.params))
  {
    switch (index)
    {
      case 0: return fcp->inputDb;
      case 1: return fcp->attackMs;
      case 2: return fcp->releaseMs;
      case 3: return fcp->ratio;
      case 4: return fcp->mix;
    }
  }
  else if (const auto* shp = std::get_if<ShimmerReverbParams>(&node.params))
  {
    switch (index)
    {
      case 0: return shp->reverb;
      case 1: return shp->shimmer;
      case 2: return shp->tone;
    }
  }
  else if (const auto* gqp = std::get_if<GraphicEqParams>(&node.params))
  {
    if (index >= 0 && index < 5)
      return gqp->bands[static_cast<size_t>(index)];
    if (index == 5)
      return gqp->level;
  }
  else if (const auto* pqp = std::get_if<ParametricEqParams>(&node.params))
  {
    switch (index)
    {
      case 0: return pqp->low;
      case 1: return pqp->mid;
      case 2: return pqp->high;
      case 3: return pqp->q;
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
      case 0: brp->mode = static_cast<BasicReverbMode>(std::clamp(static_cast<int>(std::lround(value)), 0, 4)); break;
      case 1: brp->reverb = value / 100.0; break;
    }
  }
  else if (auto* odp = std::get_if<OverdriveParams>(&node.params))
  {
    switch (index)
    {
      case 0: odp->drive = value; break;
      case 1: odp->tone = value; break;
      case 2: odp->level = value; break;
      case 3: odp->blend = value; break;
    }
  }
  else if (auto* dsp = std::get_if<DistortionParams>(&node.params))
  {
    switch (index)
    {
      case 0: dsp->dist = value; break;
      case 1: dsp->filter = value; break;
      case 2: dsp->level = value; break;
    }
  }
  else if (auto* fzp = std::get_if<FuzzParams>(&node.params))
  {
    switch (index)
    {
      case 0: fzp->fuzz = value; break;
      case 1: fzp->tone = value; break;
      case 2: fzp->level = value; break;
      case 3: fzp->gate = value; break;
    }
  }
  else if (auto* bop = std::get_if<BassOverdriveParams>(&node.params))
  {
    switch (index)
    {
      case 0: bop->drive = value; break;
      case 1: bop->tone = value; break;
      case 2: bop->blend = value; break;
      case 3: bop->level = value; break;
    }
  }
  else if (auto* satp = std::get_if<SaturationParams>(&node.params))
  {
    switch (index)
    {
      case 0: satp->drive = value; break;
      case 1: satp->tone = value; break;
      case 2: satp->mix = value; break;
      case 3: satp->level = value; break;
      case 4: satp->model = static_cast<SaturationModel>(std::clamp(static_cast<int>(std::lround(value)), 0, 3)); break;
    }
  }
  else if (auto* bsp = std::get_if<BassSaturationParams>(&node.params))
  {
    switch (index)
    {
      case 0: bsp->drive = value; break;
      case 1: bsp->tone = value; break;
      case 2: bsp->blend = value; break;
      case 3: bsp->level = value; break;
    }
  }
  else if (auto* chp = std::get_if<ChorusParams>(&node.params))
  {
    switch (index)
    {
      case 0: chp->rate = value; break;
      case 1: chp->depth = value; break;
      case 2: chp->mix = value; break;
      case 3: chp->tone = value; break;
    }
  }
  else if (auto* php = std::get_if<PhaserParams>(&node.params))
  {
    switch (index)
    {
      case 0: php->rate = value; break;
      case 1: php->depth = value; break;
      case 2: php->feedback = value; break;
      case 3: php->mix = value; break;
      case 4: php->stages = value; break;
    }
  }
  else if (auto* trp = std::get_if<TremoloParams>(&node.params))
  {
    switch (index)
    {
      case 0: trp->rate = value; break;
      case 1: trp->depth = value; break;
      case 2: trp->shape = value; break;
      case 3: trp->stereo = value; break;
    }
  }
  else if (auto* efp = std::get_if<EnvelopeFilterParams>(&node.params))
  {
    switch (index)
    {
      case 0: efp->sens = value; break;
      case 1: efp->q = value; break;
      case 2: efp->range = value; break;
      case 3: efp->direction = value; break;
    }
  }
  else if (auto* adp = std::get_if<AnalogDelayParams>(&node.params))
  {
    switch (index)
    {
      case 0: adp->timeMs = value; break;
      case 1: adp->feedback = value; break;
      case 2: adp->mix = value; break;
      case 3: adp->tone = value; break;
    }
  }
  else if (auto* tdp = std::get_if<TapeDelayParams>(&node.params))
  {
    switch (index)
    {
      case 0: tdp->timeMs = value; break;
      case 1: tdp->feedback = value; break;
      case 2: tdp->mix = value; break;
      case 3: tdp->wow = value; break;
    }
  }
  else if (auto* slp = std::get_if<SlapbackParams>(&node.params))
  {
    switch (index)
    {
      case 0: slp->timeMs = value; break;
      case 1: slp->mix = value; break;
      case 2: slp->tone = value; break;
    }
  }
  else if (auto* ocp = std::get_if<OctaverParams>(&node.params))
  {
    switch (index)
    {
      case 0: ocp->octDown = value; break;
      case 1: ocp->octUp = value; break;
      case 2: ocp->mix = value; break;
      case 3: ocp->tone = value; break;
    }
  }
  else if (auto* bcp = std::get_if<BassChorusParams>(&node.params))
  {
    switch (index)
    {
      case 0: bcp->rate = value; break;
      case 1: bcp->depth = value; break;
      case 2: bcp->mix = value; break;
      case 3: bcp->cross = value; break;
    }
  }
  else if (auto* bpp = std::get_if<BassPreampParams>(&node.params))
  {
    switch (index)
    {
      case 0: bpp->gain = value; break;
      case 1: bpp->bass = value; break;
      case 2: bpp->mid = value; break;
      case 3: bpp->treble = value; break;
      case 4: bpp->level = value; break;
    }
  }
  else if (auto* ocp = std::get_if<OptoCompressorParams>(&node.params))
  {
    switch (index)
    {
      case 0: ocp->amount = value; break;
      case 1: ocp->releaseMs = value; break;
      case 2: ocp->mix = value; break;
    }
  }
  else if (auto* fcp = std::get_if<FetCompressorParams>(&node.params))
  {
    switch (index)
    {
      case 0: fcp->inputDb = value; break;
      case 1: fcp->attackMs = value; break;
      case 2: fcp->releaseMs = value; break;
      case 3: fcp->ratio = value; break;
      case 4: fcp->mix = value; break;
    }
  }
  else if (auto* shp = std::get_if<ShimmerReverbParams>(&node.params))
  {
    switch (index)
    {
      case 0: shp->reverb = value; break;
      case 1: shp->shimmer = value; break;
      case 2: shp->tone = value; break;
    }
  }
  else if (auto* gqp = std::get_if<GraphicEqParams>(&node.params))
  {
    if (index >= 0 && index < 5)
      gqp->bands[static_cast<size_t>(index)] = value;
    else if (index == 5)
      gqp->level = value;
  }
  else if (auto* pqp = std::get_if<ParametricEqParams>(&node.params))
  {
    switch (index)
    {
      case 0: pqp->low = value; break;
      case 1: pqp->mid = value; break;
      case 2: pqp->high = value; break;
      case 3: pqp->q = value; break;
    }
  }
}

inline void FormatKnob(WDL_String& out, double value, const FxKnobSpec& spec)
{
  if (std::strcmp(spec.unit, "choice") == 0 && spec.choices != nullptr && spec.numChoices > 0)
  {
    const int index = std::clamp(static_cast<int>(std::lround(value)), 0, spec.numChoices - 1);
    out.Set(spec.choices[index]);
    return;
  }
  if (std::strcmp(spec.unit, "sub") == 0)
  {
    const int si = std::clamp(static_cast<int>(std::lround(value)), 0, 4);
    out.Set(DelaySubdivisionLabel(static_cast<DelaySubdivision>(si)));
    return;
  }
  if (std::strcmp(spec.unit, "revmode") == 0)
  {
    const int mi = std::clamp(static_cast<int>(std::lround(value)), 0, 4);
    out.Set(BasicReverbModeLabel(static_cast<BasicReverbMode>(mi)));
    return;
  }
  if (std::strcmp(spec.unit, ":1") == 0)
    out.SetFormatted(32, "%.1f:1", value);
  else if (std::strcmp(spec.unit, "dB") == 0)
    out.SetFormatted(32, "%+.1f dB", value);
  else if (std::strcmp(spec.unit, "Hz") == 0)
    out.SetFormatted(32, "%.2f Hz", value);
  else if (std::strcmp(spec.unit, "ms") == 0 && value >= 100.0)
    out.SetFormatted(32, "%.0f ms", value);
  else if (std::strcmp(spec.unit, "ms") == 0)
    out.SetFormatted(32, "%.1f ms", value);
  else if (std::strcmp(spec.unit, "%") == 0)
    out.SetFormatted(32, "%.0f%%", value);
  else
    out.SetFormatted(32, "%.1f", value);
}
