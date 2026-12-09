#pragma once

#include "DriveDsp.h"
#include "IEffect.h"

/** Serializable parameters for the Distortion pedal. */
struct DistortionParams
{
  double dist = 40.0;   // 0..100
  double filter = 50.0; // 0..100
  double level = 45.0;  // 0..100 (50 = unity)
};

/** Tight, higher-gain hard-knee distortion, RAT-like. */
class DistortionEffect final : public IEffect
{
public:
  static constexpr EffectCategory Category = EffectCategory::Drive;
  static constexpr const char* EffectName = "Distortion";
  static constexpr const char* DisplayName = "STD Distortion";

  explicit DistortionEffect(const DistortionParams& p) : mParams(p) {}

  EffectType Type() const override { return EffectType::Distortion; }

  void Reset(double sampleRate, int /*maxBlockSize*/) override
  {
    mSampleRate = sampleRate > 0.0 ? sampleRate : 48000.0;
    mStage.Reset();
  }

  void Flush() override { mStage.Reset(); }

  void SetParams(const DistortionParams& p) { mParams = p; }
  const DistortionParams& Params() const { return mParams; }

  void Process(iplug::sample** buffers, int numBuffers, int nFrames) override
  {
    const double driveGain = DriveDsp::MapPercent(mParams.dist, 2.0, 42.0);
    const double filterHz = DriveDsp::MapPercentLog(mParams.filter, 900.0, 9000.0);
    const double makeup = 1.0 + mParams.dist / 100.0 * 1.1;
    mStage.Process(buffers, numBuffers, nFrames, mSampleRate, driveGain, filterHz, makeup, 100.0,
                   mParams.level, [](double x) { return DriveDsp::CubicClip(x * 1.6); });
  }

private:
  DistortionParams mParams;
  DriveDsp::DriveStage mStage;
  double mSampleRate = 48000.0;
};
