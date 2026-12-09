#pragma once

#include "DriveDsp.h"
#include "IEffect.h"

/** Serializable parameters for the Overdrive pedal. */
struct OverdriveParams
{
  double drive = 35.0; // 0..100
  double tone = 50.0;  // 0..100
  double level = 50.0; // 0..100 (50 = unity)
  double blend = 100.0; // 0..100 dry/wet
};

/** Soft-clipping op-amp style overdrive with a mid-forward voicing. */
class OverdriveEffect final : public IEffect
{
public:
  static constexpr EffectCategory Category = EffectCategory::Drive;
  static constexpr const char* EffectName = "Overdrive";
  static constexpr const char* DisplayName = "STD Overdrive";

  explicit OverdriveEffect(const OverdriveParams& p) : mParams(p) {}

  EffectType Type() const override { return EffectType::Overdrive; }

  void Reset(double sampleRate, int /*maxBlockSize*/) override
  {
    mSampleRate = sampleRate > 0.0 ? sampleRate : 48000.0;
    mStage.Reset();
  }

  void Flush() override { mStage.Reset(); }

  void SetParams(const OverdriveParams& p) { mParams = p; }
  const OverdriveParams& Params() const { return mParams; }

  void Process(iplug::sample** buffers, int numBuffers, int nFrames) override
  {
    const double driveGain = DriveDsp::MapPercent(mParams.drive, 1.0, 28.0);
    const double toneHz = DriveDsp::MapPercentLog(mParams.tone, 600.0, 12000.0);
    const double makeup = 1.0 + mParams.drive / 100.0 * 1.4;
    mStage.Process(buffers, numBuffers, nFrames, mSampleRate, driveGain, toneHz, makeup, mParams.blend,
                   mParams.level, [](double x) { return DriveDsp::SoftClip(x); });
  }

private:
  OverdriveParams mParams;
  DriveDsp::DriveStage mStage;
  double mSampleRate = 48000.0;
};
