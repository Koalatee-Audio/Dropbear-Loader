#pragma once

#include <algorithm>
#include <cmath>
#include <memory>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "effects/IEffect.h"
#include "effects/CompressorEffect.h"
#include "effects/ConvolutionReverbEffect.h"
#include "effects/DigitalDelayEffect.h"
#include "effects/BasicReverbEffect.h"
#include "effects/OverdriveEffect.h"
#include "effects/DistortionEffect.h"
#include "effects/FuzzEffect.h"
#include "effects/BassOverdriveEffect.h"
#include "effects/SaturationEffect.h"
#include "effects/BassSaturationEffect.h"
#include "effects/ChorusEffect.h"
#include "effects/PhaserEffect.h"
#include "effects/TremoloEffect.h"
#include "effects/EnvelopeFilterEffect.h"
#include "effects/AnalogDelayEffect.h"
#include "effects/TapeDelayEffect.h"
#include "effects/SlapbackEffect.h"
#include "effects/OctaverEffect.h"
#include "effects/BassChorusEffect.h"
#include "effects/BassPreampEffect.h"
#include "effects/OptoCompressorEffect.h"
#include "effects/FetCompressorEffect.h"
#include "effects/ShimmerReverbEffect.h"
#include "effects/GraphicEqEffect.h"

/**
 * The parameters of a single effect node. Adding a third effect type means
 * adding an alternative here, a concrete IEffect class under effects/, and a
 * case in EffectTypeOf(), CreateEffect()/ApplyEffectParams() and the
 * StateFormat read/write.
 */
using EffectParams = std::variant<CompressorParams, ConvolutionReverbParams, DigitalDelayParams, TempoDigitalDelayParams, BasicReverbParams, OverdriveParams, DistortionParams, FuzzParams, BassOverdriveParams, SaturationParams, BassSaturationParams, ChorusParams, PhaserParams, TremoloParams, EnvelopeFilterParams, AnalogDelayParams, TapeDelayParams, SlapbackParams, OctaverParams, BassChorusParams, BassPreampParams, OptoCompressorParams, FetCompressorParams, ShimmerReverbParams, GraphicEqParams>;

/**
 * Pure description of one slot in a chain. It carries no DSP state, so it can be
 * serialized, added, removed and reordered freely. The runtime instances live in
 * EffectChain::mEffects and are kept in lock-step with this vector.
 */
struct EffectNode
{
  bool enabled = true;
  EffectParams params; // default-constructs to CompressorParams{}
};

inline EffectNode MakeEffectNode(EffectParams params, bool enabled = true)
{
  EffectNode node;
  node.enabled = enabled;
  node.params = std::move(params);
  return node;
}

inline EffectType EffectTypeOf(const EffectParams& params)
{
  if (std::holds_alternative<CompressorParams>(params)) return EffectType::Compressor;
  if (std::holds_alternative<ConvolutionReverbParams>(params)) return EffectType::ConvolutionReverb;
  if (std::holds_alternative<DigitalDelayParams>(params)) return EffectType::DigitalDelay;
  if (std::holds_alternative<TempoDigitalDelayParams>(params)) return EffectType::TempoDigitalDelay;
  if (std::holds_alternative<OverdriveParams>(params)) return EffectType::Overdrive;
  if (std::holds_alternative<DistortionParams>(params)) return EffectType::Distortion;
  if (std::holds_alternative<FuzzParams>(params)) return EffectType::Fuzz;
  if (std::holds_alternative<BassOverdriveParams>(params)) return EffectType::BassOverdrive;
  if (std::holds_alternative<SaturationParams>(params)) return EffectType::Saturation;
  if (std::holds_alternative<BassSaturationParams>(params)) return EffectType::BassSaturation;
  if (std::holds_alternative<ChorusParams>(params)) return EffectType::Chorus;
  if (std::holds_alternative<PhaserParams>(params)) return EffectType::Phaser;
  if (std::holds_alternative<TremoloParams>(params)) return EffectType::Tremolo;
  if (std::holds_alternative<EnvelopeFilterParams>(params)) return EffectType::EnvelopeFilter;
  if (std::holds_alternative<AnalogDelayParams>(params)) return EffectType::AnalogDelay;
  if (std::holds_alternative<TapeDelayParams>(params)) return EffectType::TapeDelay;
  if (std::holds_alternative<SlapbackParams>(params)) return EffectType::Slapback;
  if (std::holds_alternative<OctaverParams>(params)) return EffectType::Octaver;
  if (std::holds_alternative<BassChorusParams>(params)) return EffectType::BassChorus;
  if (std::holds_alternative<BassPreampParams>(params)) return EffectType::BassPreamp;
  if (std::holds_alternative<OptoCompressorParams>(params)) return EffectType::OptoCompressor;
  if (std::holds_alternative<FetCompressorParams>(params)) return EffectType::FetCompressor;
  if (std::holds_alternative<ShimmerReverbParams>(params)) return EffectType::ShimmerReverb;
  if (std::holds_alternative<GraphicEqParams>(params)) return EffectType::GraphicEq;
  return EffectType::BasicReverb;
}

// Factory: build the runtime effect that corresponds to a node's params.
inline std::unique_ptr<IEffect> CreateEffect(const EffectParams& params)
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
inline void ApplyEffectParams(IEffect& effect, const EffectParams& params)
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

/**
 * Plain, serializable description of one chain: everything the UI edits and
 * the state format stores, and nothing the audio thread runs. Descriptions are
 * cheap to copy (a node vector) and can be handed between threads freely.
 */
struct EffectChainDescription
{
  bool enabled = false; // all FX chains start inactive
  std::vector<EffectNode> nodes;
  double outputGainDb = 0.0; // per-chain output volume (dB), applied after the effects
};

/**
 * An ordered list of effects with an on/off switch. The description (enabled,
 * nodes, output gain) is the base class; the runtime instances (mEffects) are
 * kept in lock-step with it:
 *   - RebuildRuntime() (via Reset/SyncNodesToRuntime) recreates instances after
 *     structural changes and clears DSP state;
 *   - SyncParamsToRuntime() only refreshes parameter values, so detector/tail
 *     state survives and is safe to call every audio block.
 *
 * Ownership rule: the audio thread owns live EffectChain instances exclusively.
 * UI code only touches EffectChainDescription copies (see FxChainSet below) and
 * hands replacements over through DropbearLoader's staged command queue.
 *
 * Process() accepts one or more audio signals. The single-buffer overload is a
 * convenience for the per-path mono chains used by the plugin today.
 */
class EffectChain final : public EffectChainDescription
{
public:
  EffectChain() = default;

  // Copying a chain copies its *description* and rebuilds fresh runtime
  // instances from those nodes. Runtime DSP state is never shared or copied -
  // two chains always own independent effect instances.
  EffectChain(const EffectChain& other)
  : EffectChainDescription(other)
  , mSampleRate(other.mSampleRate)
  , mMaxBlockSize(other.mMaxBlockSize)
  {
    RebuildRuntime(mSampleRate, mMaxBlockSize);
  }

  EffectChain& operator=(const EffectChain& other)
  {
    if (this != &other)
    {
      EffectChainDescription::operator=(other);
      mSampleRate = other.mSampleRate;
      mMaxBlockSize = other.mMaxBlockSize;
      RebuildRuntime(mSampleRate, mMaxBlockSize);
    }
    return *this;
  }

  EffectChain(EffectChain&&) = default;
  EffectChain& operator=(EffectChain&&) = default;

  // Description-only handoff: copies no runtime state and creates no effects.
  EffectChainDescription Description() const
  {
    return static_cast<const EffectChainDescription&>(*this);
  }

  void SetDescription(const EffectChainDescription& description)
  {
    static_cast<EffectChainDescription&>(*this) = description;
  }

  // Structural sync: (re)create runtime effects from nodes and clear state.
  void Reset(double sampleRate, int maxBlockSize = 512)
  {
    RebuildRuntime(sampleRate, maxBlockSize);
  }

  void SyncNodesToRuntime(double sampleRate, int maxBlockSize = 512)
  {
    RebuildRuntime(sampleRate, maxBlockSize);
  }

  // Non-destructive: copy node parameter values into the existing effects.
  void SyncParamsToRuntime()
  {
    const size_t count = std::min(nodes.size(), mEffects.size());
    for (size_t i = 0; i < count; i++)
      if (mEffects[i]) ApplyEffectParams(*mEffects[i], nodes[i].params);
  }

  void Flush()
  {
    for (auto& effect : mEffects)
      if (effect) effect->Flush();
  }

  void SetTempo(double bpm)
  {
    for (auto& effect : mEffects)
      if (effect) effect->SetTempo(bpm);
  }

  void Process(iplug::sample** buffers, int numBuffers, int nFrames)
  {
    if (!enabled || buffers == nullptr || nFrames <= 0)
      return;
    const size_t count = std::min(nodes.size(), mEffects.size());
    for (size_t i = 0; i < count; i++)
    {
      if (!nodes[i].enabled || !mEffects[i])
        continue;
      mEffects[i]->Process(buffers, numBuffers, nFrames);
    }

    // Per-chain output volume. A short one-pole ramp avoids zipper noise while
    // the dial moves (the gain is a plain description field, so it can change
    // between blocks without rebuilding any effect).
    const double target = std::pow(10.0, std::clamp(outputGainDb, -48.0, 48.0) / 20.0);
    if (std::fabs(target - mCurrentGain) <= 1e-9)
      return;
    const double coeff = 1.0 - std::exp(-1.0 / std::max(1.0, 0.01 * mSampleRate));
    for (int i = 0; i < nFrames; i++)
    {
      mCurrentGain += (target - mCurrentGain) * coeff;
      const iplug::sample gain = static_cast<iplug::sample>(mCurrentGain);
      for (int b = 0; b < numBuffers; b++)
        if (buffers[b]) buffers[b][i] *= gain;
    }
  }

  void Process(iplug::sample* buffer, int nFrames)
  {
    if (buffer == nullptr)
      return;
    iplug::sample* buffers[1] = {buffer};
    Process(buffers, 1, nFrames);
  }

  // Access to the built runtime effects, e.g. to feed a ConvolutionReverb node
  // an impulse response from a loader. Returns nullptr if the index is out of
  // range or the runtime has not been built yet.
  IEffect* EffectAt(size_t index)
  {
    return index < mEffects.size() ? mEffects[index].get() : nullptr;
  }

private:
  void RebuildRuntime(double sampleRate, int maxBlockSize)
  {
    mSampleRate = sampleRate;
    mMaxBlockSize = maxBlockSize;
    mEffects.clear();
    mEffects.reserve(nodes.size());
    for (const auto& node : nodes)
    {
      std::unique_ptr<IEffect> effect = CreateEffect(node.params);
      if (effect) effect->Reset(sampleRate, maxBlockSize);
      mEffects.push_back(std::move(effect));
    }
  }

  std::vector<std::unique_ptr<IEffect>> mEffects;
  double mSampleRate = 48000.0;
  int mMaxBlockSize = 512;
  double mCurrentGain = 1.0; // smoothed linear output gain (runtime only)
};

/**
 * The 24 chains of the plugin: global Pre/Post per path and block Pre/Post per
 * band/path. Instantiated with descriptions for the UI/state side and with
 * EffectChain for the audio-owned runtime graph.
 */
template <typename Chain>
struct FxChainSetT
{
  Chain globalPre[3];
  Chain globalPost[3];
  Chain blockPre[3][3];
  Chain blockPost[3][3];
};

using FxChainSet = FxChainSetT<EffectChainDescription>;
using FxRuntimeSet = FxChainSetT<EffectChain>;
