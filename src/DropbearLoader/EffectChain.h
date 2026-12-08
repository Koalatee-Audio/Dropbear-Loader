#pragma once

#include <algorithm>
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

/**
 * The parameters of a single effect node. Adding a third effect type means
 * adding an alternative here, a concrete IEffect class under effects/, and a
 * case in EffectTypeOf(), CreateEffect()/ApplyEffectParams() and the
 * StateFormat read/write.
 */
using EffectParams = std::variant<CompressorParams, ConvolutionReverbParams, DigitalDelayParams, TempoDigitalDelayParams, BasicReverbParams>;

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
      else
      {
        if (auto* br = dynamic_cast<BasicReverbEffect*>(&effect)) br->SetParams(p);
      }
    },
    params);
}

/**
 * An ordered list of effects with an on/off switch. The description (nodes) and
 * the runtime instances (mEffects) are kept in lock-step:
 *   - RebuildRuntime() (via Reset/SyncNodesToRuntime) recreates instances after
 *     structural changes and clears DSP state;
 *   - SyncParamsToRuntime() only refreshes parameter values, so detector/tail
 *     state survives and is safe to call every audio block.
 *
 * Process() accepts one or more audio signals. The single-buffer overload is a
 * convenience for the per-path mono chains used by the plugin today.
 */
class EffectChain final
{
public:
  bool enabled = false; // all FX chains start inactive
  std::vector<EffectNode> nodes;

  EffectChain() = default;

  // Copying a chain copies its *description* (nodes + enabled) and rebuilds
  // fresh runtime instances from those nodes. Runtime DSP state is never
  // shared or copied - two chains always own independent effect instances.
  EffectChain(const EffectChain& other)
  : enabled(other.enabled)
  , nodes(other.nodes)
  , mSampleRate(other.mSampleRate)
  , mMaxBlockSize(other.mMaxBlockSize)
  {
    RebuildRuntime(mSampleRate, mMaxBlockSize);
  }

  EffectChain& operator=(const EffectChain& other)
  {
    if (this != &other)
    {
      enabled = other.enabled;
      nodes = other.nodes;
      mSampleRate = other.mSampleRate;
      mMaxBlockSize = other.mMaxBlockSize;
      RebuildRuntime(mSampleRate, mMaxBlockSize);
    }
    return *this;
  }

  EffectChain(EffectChain&&) = default;
  EffectChain& operator=(EffectChain&&) = default;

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
};
