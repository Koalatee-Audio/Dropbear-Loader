#pragma once

#include "DriveDsp.h"
#include "IEffect.h"

/** Serializable parameters for the Bass Overdrive pedal. */
struct BassOverdriveParams
{
  double drive = 30.0; // 0..100
  double tone = 50.0;  // 0..100
  double blend = 60.0; // 0..100 dry/wet
  double level = 50.0; // 0..100 (50 = unity)
};

/**
 * Low-end-preserving bass overdrive: the Overdrive clipper with a bass-focused
 * tone range and a dedicated dry blend, so the fundamental stays intact even at
 * high drive.
 */
class BassOverdriveEffect final : public IEffect
{
public:
  static constexpr EffectCategory Category = EffectCategory::Drive;
  static constexpr const char* EffectName = "Bass Overdrive";
  static constexpr const char* DisplayName = "STD Bass Overdrive";

  explicit BassOverdriveEffect(const BassOverdriveParams& p) : mParams(p) {}

  EffectType Type() const override { return EffectType::BassOverdrive; }

  void Reset(double sampleRate, int /*maxBlockSize*/) override
  {
    mSampleRate = sampleRate > 0.0 ? sampleRate : 48000.0;
    mStage.Reset();
  }

  void Flush() override { mStage.Reset(); }

  void SetParams(const BassOverdriveParams& p) { mParams = p; }
  const BassOverdriveParams& Params() const { return mParams; }

  void Process(iplug::sample** buffers, int numBuffers, int nFrames) override
  {
    const double driveGain = DriveDsp::MapPercent(mParams.drive, 1.0, 20.0);
    const double toneHz = DriveDsp::MapPercentLog(mParams.tone, 250.0, 5000.0);
    const double makeup = 1.0 + mParams.drive / 100.0 * 1.2;
    mStage.Process(buffers, numBuffers, nFrames, mSampleRate, driveGain, toneHz, makeup, mParams.blend,
                   mParams.level, [](double x) { return DriveDsp::SoftClip(x); });
  }

private:
  BassOverdriveParams mParams;
  DriveDsp::DriveStage mStage;
  double mSampleRate = 48000.0;
};
