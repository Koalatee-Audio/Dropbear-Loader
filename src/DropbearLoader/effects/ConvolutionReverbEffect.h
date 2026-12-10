#pragma once

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "IEffect.h"

/**
 * Serializable parameters for a convolution reverb effect node.
 *
 * `irPath` points at a WAV impulse response owned by this pedal; the plugin
 * decodes it at load time and feeds the samples to SetIR(). The always-on-screen
 * final Reverb stage remains a separate post-amp room simulation. Until an IR
 * is present the effect is fully transparent (dry, no level change).
 */
struct ConvolutionReverbParams
{
  double mix = 0.35;          // wet/dry crossfade, 0 = fully dry, 1 = fully wet
  double preDelayMs = 20.0;   // wet pre-delay, 0..250 ms
  std::string irPath;         // WAV impulse response for this pedal
};

/**
 * Streaming direct-form FIR convolution reverb - the second effect in the
 * framework, proving a chain can hold and run more than one effect type.
 *
 * It performs genuine convolution against a (possibly multi-channel, down-mixed
 * to mono) impulse response supplied with SetIR(), with a wet/dry crossfade and
 * an optional pre-delay. It keeps a per-signal ring buffer so one or more audio
 * signals can be sent through it.
 *
 * This is a compact reference implementation (O(IR length) per sample, IR
 * capped at kMaxIRTaps), not the partitioned-FFT engine used by the on-screen
 * final Reverb stage. Long IRs, resampling and normalisation belong to that
 * stage and will be connected to this node in a later pass; keeping them out is
 * what lets this effect be a standalone, testable module today.
 */
class ConvolutionReverbEffect final : public IEffect
{
public:
  /** Metadata for the pedal-board add menu. */
  static constexpr EffectCategory Category = EffectCategory::Reverb;
  static constexpr const char* EffectName = "IR Reverb";
  static constexpr const char* DisplayName = "STD IR Reverb";

  static constexpr int kMaxIRTaps = 8192;

  explicit ConvolutionReverbEffect(const ConvolutionReverbParams& p) : mParams(p) {}

  EffectType Type() const override { return EffectType::ConvolutionReverb; }

  void Reset(double sampleRate, int /*maxBlockSize*/) override
  {
    mSampleRate = sampleRate > 0.0 ? sampleRate : 48000.0;
    RebuildEffectiveIR();
    Flush();
  }

  void Flush() override
  {
    for (auto& history : mHistory)
      std::fill(history.begin(), history.end(), 0.0);
    std::fill(mWritePos.begin(), mWritePos.end(), 0);
  }

  // Non-destructive parameter update (safe to call on every audio block). The
  // effective IR only depends on pre-delay, so avoid rebuilding it when just
  // mix/enabled changed - this keeps a per-block param sync cheap. The IR path
  // is assigned only when it really changed (a structural edit), so the common
  // path never touches the string's storage.
  void SetParams(const ConvolutionReverbParams& p)
  {
    const bool preDelayChanged = (p.preDelayMs != mParams.preDelayMs);
    mParams.mix = p.mix;
    mParams.preDelayMs = p.preDelayMs;
    if (p.irPath != mParams.irPath)
      mParams.irPath = p.irPath;
    if (preDelayChanged)
      RebuildEffectiveIR();
  }

  /**
   * Supply an impulse response already at the host sample rate. Multi-channel
   * IRs are down-mixed to mono. Passing a null pointer or zero frames clears
   * the IR, which makes the effect transparent (dry signal untouched).
   */
  void SetIR(const float* samples, int numFrames, int numChannels)
  {
    mRawIR.clear();
    if (samples != nullptr && numFrames > 0 && numChannels > 0)
    {
      const int n = std::min(numFrames, kMaxIRTaps);
      mRawIR.resize(static_cast<size_t>(n));
      for (int i = 0; i < n; i++)
      {
        double v = 0.0;
        for (int c = 0; c < numChannels; c++)
          v += samples[static_cast<size_t>(i) * static_cast<size_t>(numChannels) + static_cast<size_t>(c)];
        mRawIR[static_cast<size_t>(i)] = v / static_cast<double>(numChannels);
      }
    }
    RebuildEffectiveIR();
    Flush();
  }

  void Process(iplug::sample** buffers, int numBuffers, int nFrames) override
  {
    if (buffers == nullptr || numBuffers <= 0 || nFrames <= 0)
      return;
    const int length = static_cast<int>(mIR.size());
    if (length == 0) // no IR loaded: fully transparent, no level change
      return;
    const double mix = std::clamp(mParams.mix, 0.0, 1.0);
    if (mix <= 0.0)
      return;

    EnsureHistory(numBuffers, length);
    const double dryGain = 1.0 - mix;

    for (int s = 0; s < numBuffers; s++)
    {
      iplug::sample* buffer = buffers[s];
      if (buffer == nullptr)
        continue;
      std::vector<double>& history = mHistory[static_cast<size_t>(s)];
      int& write = mWritePos[static_cast<size_t>(s)];
      for (int i = 0; i < nFrames; i++)
      {
        const double x = static_cast<double>(buffer[i]);
        history[static_cast<size_t>(write)] = x;
        double wet = 0.0;
        int idx = write;
        for (int k = 0; k < length; k++)
        {
          wet += mIR[static_cast<size_t>(k)] * history[static_cast<size_t>(idx)];
          if (--idx < 0) idx = length - 1;
        }
        buffer[i] = static_cast<iplug::sample>(dryGain * x + mix * wet);
        if (++write >= length) write = 0;
      }
    }
  }

private:
  void RebuildEffectiveIR()
  {
    if (mRawIR.empty())
    {
      mIR.clear();
      return;
    }
    const int preDelay = static_cast<int>(std::lround(
      std::clamp(mParams.preDelayMs, 0.0, 250.0) * mSampleRate / 1000.0));
    const int total = std::min(preDelay + static_cast<int>(mRawIR.size()), kMaxIRTaps);
    mIR.assign(static_cast<size_t>(total), 0.0);
    const int copyCount = std::min(static_cast<int>(mRawIR.size()), total - preDelay);
    for (int i = 0; i < copyCount; i++)
      mIR[static_cast<size_t>(preDelay + i)] = mRawIR[static_cast<size_t>(i)];
  }

  void EnsureHistory(int numBuffers, int length)
  {
    if (static_cast<int>(mHistory.size()) < numBuffers)
    {
      mHistory.resize(static_cast<size_t>(numBuffers));
      mWritePos.resize(static_cast<size_t>(numBuffers), 0);
    }
    for (int s = 0; s < numBuffers; s++)
    {
      if (static_cast<int>(mHistory[static_cast<size_t>(s)].size()) != length)
      {
        mHistory[static_cast<size_t>(s)].assign(static_cast<size_t>(length), 0.0);
        mWritePos[static_cast<size_t>(s)] = 0;
      }
    }
  }

  ConvolutionReverbParams mParams;
  double mSampleRate = 48000.0;
  std::vector<double> mRawIR;                 // mono, host-rate impulse response
  std::vector<double> mIR;                    // pre-delay zeros + raw IR
  std::vector<std::vector<double>> mHistory;  // per-signal ring buffers
  std::vector<int> mWritePos;                 // per-signal write cursor
};
