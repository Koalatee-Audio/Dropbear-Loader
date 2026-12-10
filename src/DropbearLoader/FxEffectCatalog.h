#pragma once

// Effect catalog, knob metadata and per-effect titles for the pedal board.

#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <vector>

#include "EffectChain.h"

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
  static const char* const stageLabels[] = {"4 STAGE", "6 STAGE", "8 STAGE", "12 STAGE"};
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
  return BasicReverbEffect::EffectName;
}
