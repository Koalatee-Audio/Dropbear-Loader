#pragma once

#include <algorithm>
#include <cmath>

#include "DigitalDelayEffect.h"
#include "IEffect.h"

/** Serializable parameters for the Tape Delay pedal. */
struct TapeDelayParams
{
  double timeMs = 400.0;  // 1..3000
  double feedback = 35.0; // %
  double mix = 30.0;      // %
  double wow = 20.0;      // %
};

/**
 * Tape echo: band-limited repeats plus wow (slow pitch drift). The delay core
 * runs in short chunks so the read position can follow the wow LFO without a
 * dedicated modulated delay line.
 */
class TapeDelayEffect final : public IEffect
{
public:
  static constexpr EffectCategory Category = EffectCategory::Delay;
  static constexpr const char* EffectName = "Tape Delay";
  static constexpr const char* DisplayName = "STD Tape Delay";

  explicit TapeDelayEffect(const TapeDelayParams& p) : mParams(p) {}

  EffectType Type() const override { return EffectType::TapeDelay; }

  void Reset(double sampleRate, int /*maxBlockSize*/) override
  {
    mSampleRate = sampleRate > 0.0 ? sampleRate : 48000.0;
    mDelay.Reset(mSampleRate);
    mDelay.Flush();
    mPhase = 0.0;
  }

  void Flush() override { mDelay.Flush(); }

  void SetParams(const TapeDelayParams& p) { mParams = p; }
  const TapeDelayParams& Params() const { return mParams; }

  void Process(iplug::sample** buffers, int numBuffers, int nFrames) override
  {
    if (buffers == nullptr || nFrames <= 0)
      return;

    constexpr int kChunk = 32;
    constexpr double kWowRateHz = 0.6;
    const double baseMs = std::clamp(mParams.timeMs, 1.0, 3000.0);
    const double wowDepthMs = 2.5 * std::clamp(mParams.wow / 100.0, 0.0, 1.0);
    const double feedback = std::clamp(mParams.feedback / 100.0, 0.0, 0.95);
    const double mix = std::clamp(mParams.mix / 100.0, 0.0, 1.0);

    for (int b = 0; b < numBuffers; b++)
    {
      iplug::sample* buf = buffers[b];
      if (buf == nullptr)
        continue;

      double phase = mPhase;
      for (int start = 0; start < nFrames; start += kChunk)
      {
        const int frames = std::min(kChunk, nFrames - start);
        const double lfo = std::sin(2.0 * 3.141592653589793 * phase);
        phase += static_cast<double>(frames) * kWowRateHz / mSampleRate;
        iplug::sample* chunk = buf + start;
        mDelay.ProcessToned(&chunk, 1, frames, baseMs + wowDepthMs * lfo, feedback, mix, 4500.0);
      }
    }

    mPhase += static_cast<double>(nFrames) * kWowRateHz / mSampleRate;
    mPhase -= std::floor(mPhase);
  }

private:
  TapeDelayParams mParams;
  SimpleDelayLine mDelay;
  double mSampleRate = 48000.0;
  double mPhase = 0.0;
};
