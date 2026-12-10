#pragma once

#include <cmath>

#include "DigitalDelayEffect.h"
#include "IEffect.h"

/** Serializable parameters for the Analog Delay pedal. */
struct AnalogDelayParams
{
  double timeMs = 350.0;  // 1..3000
  double feedback = 35.0; // %
  double mix = 35.0;      // %
  double tone = 45.0;     // %
};

/** BBD-style delay: repeats darken through a low-pass in the feedback path. */
class AnalogDelayEffect final : public IEffect
{
public:
  static constexpr EffectCategory Category = EffectCategory::Delay;
  static constexpr const char* EffectName = "Analog Delay";
  static constexpr const char* DisplayName = "STD Analog Delay";

  explicit AnalogDelayEffect(const AnalogDelayParams& p) : mParams(p) {}

  EffectType Type() const override { return EffectType::AnalogDelay; }

  void Reset(double sampleRate, int /*maxBlockSize*/) override
  {
    mSampleRate = sampleRate > 0.0 ? sampleRate : 48000.0;
    mDelay.Reset(mSampleRate);
    mDelay.Flush();
    mPhase = 0.0;
  }

  void Flush() override { mDelay.Flush(); }

  void SetParams(const AnalogDelayParams& p) { mParams = p; }
  const AnalogDelayParams& Params() const { return mParams; }

  void Process(iplug::sample** buffers, int numBuffers, int nFrames) override
  {
    const double toneHz = 300.0 * std::pow(30.0, std::clamp(mParams.tone / 100.0, 0.0, 1.0));
    // A tiny slow wobble on the read position gives the BBD its drifting pitch.
    const double wobbleMs = 0.25 * std::sin(2.0 * 3.141592653589793 * mPhase);
    mPhase += static_cast<double>(nFrames) * 0.4 / mSampleRate;
    mPhase -= std::floor(mPhase);

    mDelay.ProcessToned(buffers, numBuffers, nFrames, std::clamp(mParams.timeMs, 1.0, 3000.0) + wobbleMs,
                        mParams.feedback / 100.0, mParams.mix / 100.0, toneHz);
  }

private:
  AnalogDelayParams mParams;
  SimpleDelayLine mDelay;
  double mSampleRate = 48000.0;
  double mPhase = 0.0;
};
