#pragma once

#include <cmath>

#include "DriveDsp.h"
#include "IEffect.h"

/** Serializable parameters for the Bass Saturation pedal. */
struct BassSaturationParams
{
  double drive = 30.0; // 0..100
  double tone = 50.0;  // 0..100
  double blend = 50.0; // 0..100 dry/wet
  double level = 50.0; // 0..100 (50 = unity)
};

/**
 * Always-on style bass saturation: the TAPE curve driven through a high-passed
 * wet path, with a dedicated dry blend so the fundamental stays intact.
 */
class BassSaturationEffect final : public IEffect
{
public:
  static constexpr EffectCategory Category = EffectCategory::Drive;
  static constexpr const char* EffectName = "Bass Saturation";
  static constexpr const char* DisplayName = "STD Bass Saturation";

  explicit BassSaturationEffect(const BassSaturationParams& p) : mParams(p) {}

  EffectType Type() const override { return EffectType::BassSaturation; }

  void Reset(double sampleRate, int /*maxBlockSize*/) override
  {
    mSampleRate = sampleRate > 0.0 ? sampleRate : 48000.0;
    mStage.Reset();
  }

  void Flush() override { mStage.Reset(); }

  void SetParams(const BassSaturationParams& p) { mParams = p; }
  const BassSaturationParams& Params() const { return mParams; }

  void Process(iplug::sample** buffers, int numBuffers, int nFrames) override
  {
    const double driveGain = DriveDsp::MapPercent(mParams.drive, 1.0, 8.0);
    const double toneHz = DriveDsp::MapPercentLog(mParams.tone, 200.0, 6000.0);
    const double makeup = 1.0 + mParams.drive / 100.0 * 0.8;
    mStage.Process(buffers, numBuffers, nFrames, mSampleRate, driveGain, toneHz, makeup, mParams.blend,
                   mParams.level, 120.0, [](double x) { return std::tanh(x * 0.9); });
  }

private:
  BassSaturationParams mParams;
  DriveDsp::DriveStage mStage;
  double mSampleRate = 48000.0;
};
