#include "EffectChain.h"

// Factory: build the runtime effect that corresponds to a node's params.
std::unique_ptr<IEffect> CreateEffect(const EffectParams& params)
{
  return std::visit(
    [](const auto& p) -> std::unique_ptr<IEffect> {
      using P = std::decay_t<decltype(p)>;
      if constexpr (std::is_same_v<P, CompressorParams>)
        return std::make_unique<CompressorEffect>(p);
      else if constexpr (std::is_same_v<P, ConvolutionReverbParams>)
        return std::make_unique<ConvolutionReverbEffect>(p);
      else if constexpr (std::is_same_v<P, DigitalDelayParams>)
        return std::make_unique<DigitalDelayEffect>(p);
      else if constexpr (std::is_same_v<P, TempoDigitalDelayParams>)
        return std::make_unique<TempoDigitalDelayEffect>(p);
      else if constexpr (std::is_same_v<P, OverdriveParams>)
        return std::make_unique<OverdriveEffect>(p);
      else if constexpr (std::is_same_v<P, DistortionParams>)
        return std::make_unique<DistortionEffect>(p);
      else if constexpr (std::is_same_v<P, FuzzParams>)
        return std::make_unique<FuzzEffect>(p);
      else if constexpr (std::is_same_v<P, BassOverdriveParams>)
        return std::make_unique<BassOverdriveEffect>(p);
      else if constexpr (std::is_same_v<P, SaturationParams>)
        return std::make_unique<SaturationEffect>(p);
      else if constexpr (std::is_same_v<P, BassSaturationParams>)
        return std::make_unique<BassSaturationEffect>(p);
      else if constexpr (std::is_same_v<P, ChorusParams>)
        return std::make_unique<ChorusEffect>(p);
      else if constexpr (std::is_same_v<P, PhaserParams>)
        return std::make_unique<PhaserEffect>(p);
      else if constexpr (std::is_same_v<P, TremoloParams>)
        return std::make_unique<TremoloEffect>(p);
      else if constexpr (std::is_same_v<P, EnvelopeFilterParams>)
        return std::make_unique<EnvelopeFilterEffect>(p);
      else if constexpr (std::is_same_v<P, AnalogDelayParams>)
        return std::make_unique<AnalogDelayEffect>(p);
      else if constexpr (std::is_same_v<P, TapeDelayParams>)
        return std::make_unique<TapeDelayEffect>(p);
      else if constexpr (std::is_same_v<P, SlapbackParams>)
        return std::make_unique<SlapbackEffect>(p);
      else if constexpr (std::is_same_v<P, OctaverParams>)
        return std::make_unique<OctaverEffect>(p);
      else if constexpr (std::is_same_v<P, BassChorusParams>)
        return std::make_unique<BassChorusEffect>(p);
      else if constexpr (std::is_same_v<P, BassPreampParams>)
        return std::make_unique<BassPreampEffect>(p);
      else if constexpr (std::is_same_v<P, OptoCompressorParams>)
        return std::make_unique<OptoCompressorEffect>(p);
      else if constexpr (std::is_same_v<P, FetCompressorParams>)
        return std::make_unique<FetCompressorEffect>(p);
      else if constexpr (std::is_same_v<P, ShimmerReverbParams>)
        return std::make_unique<ShimmerReverbEffect>(p);
      else if constexpr (std::is_same_v<P, GraphicEqParams>)
        return std::make_unique<GraphicEqEffect>(p);
      else
        return std::make_unique<BasicReverbEffect>(p);
    },
    params);
}

// Push current parameter values into an existing runtime effect WITHOUT
// clearing its DSP state (used for per-block parameter changes).
void ApplyEffectParams(IEffect& effect, const EffectParams& params)
{
  std::visit(
    [&](const auto& p) {
      using P = std::decay_t<decltype(p)>;
      if constexpr (std::is_same_v<P, CompressorParams>)
      {
        if (auto* c = dynamic_cast<CompressorEffect*>(&effect)) c->SetParams(p);
      }
      else if constexpr (std::is_same_v<P, ConvolutionReverbParams>)
      {
        if (auto* r = dynamic_cast<ConvolutionReverbEffect*>(&effect)) r->SetParams(p);
      }
      else if constexpr (std::is_same_v<P, DigitalDelayParams>)
      {
        if (auto* d = dynamic_cast<DigitalDelayEffect*>(&effect)) d->SetParams(p);
      }
      else if constexpr (std::is_same_v<P, TempoDigitalDelayParams>)
      {
        if (auto* td = dynamic_cast<TempoDigitalDelayEffect*>(&effect)) td->SetParams(p);
      }
      else if constexpr (std::is_same_v<P, OverdriveParams>)
      {
        if (auto* fx = dynamic_cast<OverdriveEffect*>(&effect)) fx->SetParams(p);
      }
      else if constexpr (std::is_same_v<P, DistortionParams>)
      {
        if (auto* fx = dynamic_cast<DistortionEffect*>(&effect)) fx->SetParams(p);
      }
      else if constexpr (std::is_same_v<P, FuzzParams>)
      {
        if (auto* fx = dynamic_cast<FuzzEffect*>(&effect)) fx->SetParams(p);
      }
      else if constexpr (std::is_same_v<P, BassOverdriveParams>)
      {
        if (auto* fx = dynamic_cast<BassOverdriveEffect*>(&effect)) fx->SetParams(p);
      }
      else if constexpr (std::is_same_v<P, SaturationParams>)
      {
        if (auto* fx = dynamic_cast<SaturationEffect*>(&effect)) fx->SetParams(p);
      }
      else if constexpr (std::is_same_v<P, BassSaturationParams>)
      {
        if (auto* fx = dynamic_cast<BassSaturationEffect*>(&effect)) fx->SetParams(p);
      }
      else if constexpr (std::is_same_v<P, ChorusParams>)
      {
        if (auto* fx = dynamic_cast<ChorusEffect*>(&effect)) fx->SetParams(p);
      }
      else if constexpr (std::is_same_v<P, PhaserParams>)
      {
        if (auto* fx = dynamic_cast<PhaserEffect*>(&effect)) fx->SetParams(p);
      }
      else if constexpr (std::is_same_v<P, TremoloParams>)
      {
        if (auto* fx = dynamic_cast<TremoloEffect*>(&effect)) fx->SetParams(p);
      }
      else if constexpr (std::is_same_v<P, EnvelopeFilterParams>)
      {
        if (auto* fx = dynamic_cast<EnvelopeFilterEffect*>(&effect)) fx->SetParams(p);
      }
      else if constexpr (std::is_same_v<P, AnalogDelayParams>)
      {
        if (auto* fx = dynamic_cast<AnalogDelayEffect*>(&effect)) fx->SetParams(p);
      }
      else if constexpr (std::is_same_v<P, TapeDelayParams>)
      {
        if (auto* fx = dynamic_cast<TapeDelayEffect*>(&effect)) fx->SetParams(p);
      }
      else if constexpr (std::is_same_v<P, SlapbackParams>)
      {
        if (auto* fx = dynamic_cast<SlapbackEffect*>(&effect)) fx->SetParams(p);
      }
      else if constexpr (std::is_same_v<P, OctaverParams>)
      {
        if (auto* fx = dynamic_cast<OctaverEffect*>(&effect)) fx->SetParams(p);
      }
      else if constexpr (std::is_same_v<P, BassChorusParams>)
      {
        if (auto* fx = dynamic_cast<BassChorusEffect*>(&effect)) fx->SetParams(p);
      }
      else if constexpr (std::is_same_v<P, BassPreampParams>)
      {
        if (auto* fx = dynamic_cast<BassPreampEffect*>(&effect)) fx->SetParams(p);
      }
      else if constexpr (std::is_same_v<P, OptoCompressorParams>)
      {
        if (auto* fx = dynamic_cast<OptoCompressorEffect*>(&effect)) fx->SetParams(p);
      }
      else if constexpr (std::is_same_v<P, FetCompressorParams>)
      {
        if (auto* fx = dynamic_cast<FetCompressorEffect*>(&effect)) fx->SetParams(p);
      }
      else if constexpr (std::is_same_v<P, ShimmerReverbParams>)
      {
        if (auto* fx = dynamic_cast<ShimmerReverbEffect*>(&effect)) fx->SetParams(p);
      }
      else if constexpr (std::is_same_v<P, GraphicEqParams>)
      {
        if (auto* fx = dynamic_cast<GraphicEqEffect*>(&effect)) fx->SetParams(p);
      }
      else
      {
        if (auto* br = dynamic_cast<BasicReverbEffect*>(&effect)) br->SetParams(p);
      }
    },
    params);
}
