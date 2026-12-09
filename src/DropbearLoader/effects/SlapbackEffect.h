#pragma once

#include <algorithm>
#include <cmath>

#include "DigitalDelayEffect.h"
#include "IEffect.h"

/** Serializable parameters for the Slapback pedal. */
struct SlapbackParams
{
  double timeMs = 110.0; // 60..160
  double mix = 30.0;     // %
  double tone = 60.0;    // %
};

/** Single short tap with low feedback and a strong low-pass: cheap and useful. */
class SlapbackEffect final : public IEffect
{
public:
  static constexpr EffectCategory Category = EffectCategory::Delay;
  static constexpr const char* EffectName = "Slapback";
  static constexpr const char* DisplayName = "STD Slapback";

  explicit SlapbackEffect(const SlapbackParams& p) : mParams(p) {}

  EffectType Type() const override { return EffectType::Slapback; }

  void Reset(double sampleRate, int /*maxBlockSize*/) override
  {
    mDelay.Reset(sampleRate);
    mDelay.Flush();
  }

  void Flush() override { mDelay.Flush(); }

  void SetParams(const SlapbackParams& p) { mParams = p; }
  const SlapbackParams& Params() const { return mParams; }

  void Process(iplug::sample** buffers, int numBuffers, int nFrames) override
  {
    const double toneHz = 300.0 * std::pow(30.0, std::clamp(mParams.tone / 100.0, 0.0, 1.0));
    mDelay.ProcessToned(buffers, numBuffers, nFrames, std::clamp(mParams.timeMs, 60.0, 160.0), 0.05,
                        mParams.mix / 100.0, toneHz);
  }

private:
  SlapbackParams mParams;
  SimpleDelayLine mDelay;
};
