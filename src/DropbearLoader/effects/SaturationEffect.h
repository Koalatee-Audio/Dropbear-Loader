#pragma once

#include <cmath>

#include "DriveDsp.h"
#include "IEffect.h"

/** Transfer-curve models for the Saturation pedal. */
enum class SaturationModel : int
{
  Tape = 0,
  Tube = 1,
  Diode = 2,
  Console = 3,
};

inline const char* SaturationModelLabel(SaturationModel model)
{
  switch (model)
  {
    case SaturationModel::Tape: return "TAPE";
    case SaturationModel::Tube: return "TUBE";
    case SaturationModel::Diode: return "DIODE";
    case SaturationModel::Console: return "CONSOLE";
  }
  return "TAPE";
}

/** Serializable parameters for the Saturation pedal. */
struct SaturationParams
{
  double drive = 30.0; // 0..100
  double tone = 50.0;  // 0..100
  double mix = 100.0;  // 0..100 dry/wet
  double level = 50.0; // 0..100 (50 = unity)
  SaturationModel model = SaturationModel::Tape;
};

/** One pedal with a model selector; each model is a different transfer curve. */
class SaturationEffect final : public IEffect
{
public:
  static constexpr EffectCategory Category = EffectCategory::Drive;
  static constexpr const char* EffectName = "Saturation";
  static constexpr const char* DisplayName = "STD Saturation";

  explicit SaturationEffect(const SaturationParams& p) : mParams(p) {}

  EffectType Type() const override { return EffectType::Saturation; }

  void Reset(double sampleRate, int /*maxBlockSize*/) override
  {
    mSampleRate = sampleRate > 0.0 ? sampleRate : 48000.0;
    mStage.Reset();
  }

  void Flush() override { mStage.Reset(); }

  void SetParams(const SaturationParams& p) { mParams = p; }
  const SaturationParams& Params() const { return mParams; }

  void Process(iplug::sample** buffers, int numBuffers, int nFrames) override
  {
    const double driveGain = DriveDsp::MapPercent(mParams.drive, 1.0, 6.0);
    const double toneHz = DriveDsp::MapPercentLog(mParams.tone, 500.0, 12000.0);
    const double makeup = 1.15 + mParams.drive / 100.0 * 0.5;

    switch (mParams.model)
    {
      case SaturationModel::Tube:
        mStage.Process(buffers, numBuffers, nFrames, mSampleRate, driveGain, toneHz, makeup, mParams.mix,
                       mParams.level, [](double x) {
                         // Asymmetric: the negative half clips earlier, adding
                         // even harmonics (the stage's DC blocker removes the
                         // offset this creates).
                         return x >= 0.0 ? std::tanh(x) : std::tanh(x * 1.4) * 0.75;
                       });
        break;
      case SaturationModel::Diode:
        mStage.Process(buffers, numBuffers, nFrames, mSampleRate, driveGain, toneHz, makeup, mParams.mix,
                       mParams.level, [](double x) { return x / (1.0 + std::fabs(x)); });
        break;
      case SaturationModel::Console:
        mStage.Process(buffers, numBuffers, nFrames, mSampleRate, driveGain, toneHz, makeup, mParams.mix,
                       mParams.level, [](double x) { return DriveDsp::CubicClip(x); });
        break;
      case SaturationModel::Tape:
      default:
        mStage.Process(buffers, numBuffers, nFrames, mSampleRate, driveGain, toneHz, makeup, mParams.mix,
                       mParams.level, [](double x) {
                         // Gentle tanh with a touch of head-bump asymmetry.
                         return std::tanh(x * 0.9) + 0.05 * std::tanh(x);
                       });
        break;
    }
  }

private:
  SaturationParams mParams;
  DriveDsp::DriveStage mStage;
  double mSampleRate = 48000.0;
};
