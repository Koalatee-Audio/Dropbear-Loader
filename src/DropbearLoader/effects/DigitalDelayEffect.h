#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#include "IEffect.h"
#include "DspUtils.h"

namespace DelayDsp
{
constexpr int kMaxDelayMs = 3000;
} // namespace DelayDsp

/** Tempo subdivision choices for Tempo Digital Delay. */
enum class DelaySubdivision : int
{
  Quarter = 0,      // 1/4
  Eighth = 1,       // 1/8
  DottedEighth = 2, // 1/8D (3/16)
  TripletEighth = 3,// 1/8T (1/3 beat)
  Sixteenth = 4,    // 1/16
};

inline const char* DelaySubdivisionLabel(DelaySubdivision sub)
{
  switch (sub)
  {
    case DelaySubdivision::Quarter: return "1/4";
    case DelaySubdivision::Eighth: return "1/8";
    case DelaySubdivision::DottedEighth: return "1/8D";
    case DelaySubdivision::TripletEighth: return "1/8T";
    case DelaySubdivision::Sixteenth: return "1/16";
  }
  return "1/8";
}

inline double DelaySubdivisionBeats(DelaySubdivision sub)
{
  switch (sub)
  {
    case DelaySubdivision::Quarter: return 1.0;
    case DelaySubdivision::Eighth: return 0.5;
    case DelaySubdivision::DottedEighth: return 0.375;      // 3/8
    case DelaySubdivision::TripletEighth: return 1.0 / 3.0; // 1/3
    case DelaySubdivision::Sixteenth: return 0.25;
  }
  return 0.5;
}

/** Serializable params for Digital Delay (time in ms). */
struct DigitalDelayParams
{
  double timeMs = 375.0;      // 1..3000 ms
  double feedback = 0.35;     // 0..0.95
  double level = 0.5;         // dry/wet mix (0 = dry, 1 = wet)
};

/** Serializable params for Tempo Digital Delay. */
struct TempoDigitalDelayParams
{
  DelaySubdivision subdivision = DelaySubdivision::Eighth;
  double feedback = 0.35;     // 0..0.95
  double level = 0.5;         // dry/wet mix (0 = dry, 1 = wet)
};

/**
 * Simple stereo/multi-buffer delay line with feedback.
 * Reusable core for delay variants.
 */
class SimpleDelayLine
{
public:
  void Reset(double sampleRate)
  {
    mSampleRate = sampleRate > 0.0 ? sampleRate : 48000.0;
    const int capacity = static_cast<int>(std::ceil(static_cast<double>(DelayDsp::kMaxDelayMs) * 0.001 * mSampleRate)) + 4;
    mCapacity = std::max(4, capacity);
    mBuffers.clear();
    mWritePos.clear();
    mFeedbackLp.clear();
  }

  void EnsureBuffers(int numBuffers)
  {
    if (numBuffers < 0) return;
    if (static_cast<int>(mBuffers.size()) >= numBuffers) return;
    const int old = static_cast<int>(mBuffers.size());
    mBuffers.resize(static_cast<size_t>(numBuffers));
    mWritePos.resize(static_cast<size_t>(numBuffers), 0);
    mFeedbackLp.resize(static_cast<size_t>(numBuffers), 0.0);
    for (int b = old; b < numBuffers; b++)
    {
      mBuffers[static_cast<size_t>(b)].assign(static_cast<size_t>(mCapacity), iplug::sample(0));
      mWritePos[static_cast<size_t>(b)] = 0;
    }
  }

  void Flush()
  {
    for (auto& buf : mBuffers)
      std::fill(buf.begin(), buf.end(), iplug::sample(0));
    std::fill(mWritePos.begin(), mWritePos.end(), 0);
    std::fill(mFeedbackLp.begin(), mFeedbackLp.end(), 0.0);
  }

  // Process: for each buffer, read delayed sample, write (input + feedback*delayed), output = input*(1-level) + delayed*level
  void Process(iplug::sample** buffers, int numBuffers, int nFrames, double delayMs, double feedback, double level)
  {
    if (buffers == nullptr || numBuffers <= 0 || nFrames <= 0) return;
    EnsureBuffers(numBuffers);
    if (mCapacity < 2) return;

    delayMs = std::clamp(delayMs, 0.0, static_cast<double>(DelayDsp::kMaxDelayMs));
    feedback = std::clamp(feedback, 0.0, 0.98);
    level = std::clamp(level, 0.0, 1.0);

    const double delaySamples = delayMs * 0.001 * mSampleRate;
    const double dly = std::clamp(delaySamples, 1.0, static_cast<double>(mCapacity - 2));
    const int whole = static_cast<int>(std::floor(dly));
    const double frac = dly - static_cast<double>(whole);

    for (int b = 0; b < numBuffers; b++)
    {
      iplug::sample* buf = buffers[b];
      if (!buf) continue;
      auto& ring = mBuffers[static_cast<size_t>(b)];
      int& w = mWritePos[static_cast<size_t>(b)];
      for (int i = 0; i < nFrames; i++)
      {
        // Read fractional delayed sample
        int read0 = w - whole;
        while (read0 < 0) read0 += mCapacity;
        int read1 = read0 - 1;
        if (read1 < 0) read1 += mCapacity;
        const double delayed = static_cast<double>(ring[static_cast<size_t>(read0)]) * (1.0 - frac) +
                               static_cast<double>(ring[static_cast<size_t>(read1)]) * frac;
        const double input = static_cast<double>(buf[i]);
        const double newVal = input + feedback * delayed;
        ring[static_cast<size_t>(w)] = static_cast<iplug::sample>(newVal);
        w++;
        if (w >= mCapacity) w = 0;
        buf[i] = static_cast<iplug::sample>(input * (1.0 - level) + delayed * level);
      }
    }
  }

  // Variant with a one-pole low-pass in the feedback path (analog/tape
  // voicing): each repeat gets darker instead of ringing forever.
  void ProcessToned(iplug::sample** buffers, int numBuffers, int nFrames, double delayMs,
                    double feedback, double level, double toneHz)
  {
    if (buffers == nullptr || numBuffers <= 0 || nFrames <= 0) return;
    EnsureBuffers(numBuffers);
    if (mCapacity < 2) return;

    delayMs = std::clamp(delayMs, 0.0, static_cast<double>(DelayDsp::kMaxDelayMs));
    feedback = std::clamp(feedback, 0.0, 0.98);
    level = std::clamp(level, 0.0, 1.0);
    const double lpCoeff = 1.0 - std::exp(-2.0 * 3.141592653589793 *
                                         std::clamp(toneHz, 40.0, mSampleRate * 0.45) / mSampleRate);

    const double delaySamples = delayMs * 0.001 * mSampleRate;
    const double dly = std::clamp(delaySamples, 1.0, static_cast<double>(mCapacity - 2));
    const int whole = static_cast<int>(std::floor(dly));
    const double frac = dly - static_cast<double>(whole);

    for (int b = 0; b < numBuffers; b++)
    {
      iplug::sample* buf = buffers[b];
      if (!buf) continue;
      auto& ring = mBuffers[static_cast<size_t>(b)];
      int& w = mWritePos[static_cast<size_t>(b)];
      double& lp = mFeedbackLp[static_cast<size_t>(b)];
      for (int i = 0; i < nFrames; i++)
      {
        int read0 = w - whole;
        while (read0 < 0) read0 += mCapacity;
        int read1 = read0 - 1;
        if (read1 < 0) read1 += mCapacity;
        const double delayed = static_cast<double>(ring[static_cast<size_t>(read0)]) * (1.0 - frac) +
                               static_cast<double>(ring[static_cast<size_t>(read1)]) * frac;
        const double input = static_cast<double>(buf[i]);
        lp += (delayed - lp) * lpCoeff;
        ring[static_cast<size_t>(w)] = static_cast<iplug::sample>(input + feedback * lp);
        w++;
        if (w >= mCapacity) w = 0;
        buf[i] = static_cast<iplug::sample>(input * (1.0 - level) + delayed * level);
      }
    }
  }

private:
  double mSampleRate = 48000.0;
  int mCapacity = 0;
  std::vector<std::vector<iplug::sample>> mBuffers;
  std::vector<int> mWritePos;
  std::vector<double> mFeedbackLp;
};

/** Digital Delay: MIX, FEEDBACK, TIME (ms). */
class DigitalDelayEffect final : public IEffect
{
public:
  static constexpr EffectCategory Category = EffectCategory::Delay;
  static constexpr const char* EffectName = "Digital Delay";
  static constexpr const char* DisplayName = "STD Digital Delay";

  explicit DigitalDelayEffect(const DigitalDelayParams& p) : mParams(p) {}

  EffectType Type() const override { return EffectType::DigitalDelay; }

  void Reset(double sampleRate, int /*maxBlockSize*/) override
  {
    mDelay.Reset(sampleRate);
    mDelay.Flush();
  }

  void Flush() override { mDelay.Flush(); }

  void SetParams(const DigitalDelayParams& p) { mParams = p; }
  const DigitalDelayParams& Params() const { return mParams; }

  void Process(iplug::sample** buffers, int numBuffers, int nFrames) override
  {
    mDelay.Process(buffers, numBuffers, nFrames, mParams.timeMs, mParams.feedback, mParams.level);
  }

private:
  DigitalDelayParams mParams;
  SimpleDelayLine mDelay;
};

/** Tempo Digital Delay: MIX, FEEDBACK, subdivision of BPM. */
class TempoDigitalDelayEffect final : public IEffect
{
public:
  static constexpr EffectCategory Category = EffectCategory::Delay;
  static constexpr const char* EffectName = "Tempo Digital Delay";
  static constexpr const char* DisplayName = "STD Tempo Digital Delay";

  explicit TempoDigitalDelayEffect(const TempoDigitalDelayParams& p) : mParams(p) {}

  EffectType Type() const override { return EffectType::TempoDigitalDelay; }

  void Reset(double sampleRate, int /*maxBlockSize*/) override
  {
    mDelay.Reset(sampleRate);
    mDelay.Flush();
  }

  void Flush() override { mDelay.Flush(); }

  void SetParams(const TempoDigitalDelayParams& p) { mParams = p; }
  const TempoDigitalDelayParams& Params() const { return mParams; }

  void SetTempo(double bpm) override
  {
    mBpm = bpm > 0.0 ? bpm : 120.0;
  }

  void Process(iplug::sample** buffers, int numBuffers, int nFrames) override
  {
    const double beats = DelaySubdivisionBeats(mParams.subdivision);
    const double timeMs = (60.0 / mBpm) * beats * 1000.0;
    mDelay.Process(buffers, numBuffers, nFrames, timeMs, mParams.feedback, mParams.level);
  }

private:
  TempoDigitalDelayParams mParams;
  double mBpm = 120.0;
  SimpleDelayLine mDelay;
};
