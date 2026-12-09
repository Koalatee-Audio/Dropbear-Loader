#pragma once

#include <algorithm>
#include <array>
#include <cmath>

#include "DriveDsp.h"
#include "IEffect.h"

/** Serializable parameters for the Fuzz pedal. */
struct FuzzParams
{
  double fuzz = 60.0;  // 0..100
  double tone = 50.0;  // 0..100
  double level = 40.0; // 0..100 (50 = unity)
  double gate = 0.0;   // 0..100 (0 = classic, high = sputtery gated fuzz)
};

/**
 * Saggy, saturated fuzz with an optional sputter gate. The asymmetric transfer
 * curve adds even harmonics; the envelope gate chokes the tail as GATE rises.
 */
class FuzzEffect final : public IEffect
{
public:
  static constexpr EffectCategory Category = EffectCategory::Drive;
  static constexpr const char* EffectName = "Fuzz";
  static constexpr const char* DisplayName = "STD Fuzz";

  explicit FuzzEffect(const FuzzParams& p) : mParams(p) {}

  EffectType Type() const override { return EffectType::Fuzz; }

  void Reset(double sampleRate, int /*maxBlockSize*/) override
  {
    mSampleRate = sampleRate > 0.0 ? sampleRate : 48000.0;
    for (auto& f : mTone) f.Reset();
    for (auto& f : mDc) f.Reset();
    for (auto& f : mInputHp) f.Reset();
    mEnv = {0.0, 0.0};
  }

  void Flush() override { Reset(mSampleRate, 0); }

  void SetParams(const FuzzParams& p) { mParams = p; }
  const FuzzParams& Params() const { return mParams; }

  void Process(iplug::sample** buffers, int numBuffers, int nFrames) override
  {
    if (buffers == nullptr || nFrames <= 0)
      return;

    const double driveGain = DriveDsp::MapPercent(mParams.fuzz, 2.0, 40.0);
    const double toneCoeff = DriveDsp::LowPassCoeff(DriveDsp::MapPercentLog(mParams.tone, 400.0, 8000.0),
                                                    mSampleRate);
    const double dcCoeff = DriveDsp::LowPassCoeff(20.0, mSampleRate);
    const double hpCoeff = DriveDsp::LowPassCoeff(120.0, mSampleRate);
    const double envCoeff = DriveDsp::LowPassCoeff(30.0, mSampleRate);
    const double gateAmount = std::clamp(mParams.gate / 100.0, 0.0, 1.0);
    const double makeup = 1.0 + mParams.fuzz / 100.0 * 1.2;
    const double level = DriveDsp::LevelGain(mParams.level);

    for (int b = 0; b < numBuffers; b++)
    {
      iplug::sample* buf = buffers[b];
      if (buf == nullptr)
        continue;

      DriveDsp::OnePole& tone = mTone[static_cast<size_t>(b % 2)];
      DriveDsp::OnePole& dc = mDc[static_cast<size_t>(b % 2)];
      DriveDsp::OnePole& hp = mInputHp[static_cast<size_t>(b % 2)];
      double& env = mEnv[static_cast<size_t>(b % 2)];

      for (int i = 0; i < nFrames; i++)
      {
        const double input = static_cast<double>(buf[i]);
        const double pre = hp.HighPass(input * driveGain, hpCoeff);

        // Asymmetric soft clip: the negative half saturates earlier, which is
        // the classic fuzz asymmetry (the DC blocker removes the offset this
        // creates). No constant bias, so silence stays exactly silent.
        double wet = std::tanh(pre);
        if (pre < 0.0)
          wet *= 0.7;

        env += (std::fabs(wet) - env) * envCoeff;

        if (gateAmount > 0.0001)
        {
          const double threshold = 0.02 + 0.18 * gateAmount;
          const double open = std::clamp((env - threshold * 0.5) / (threshold + 1e-6), 0.0, 1.0);
          wet *= 1.0 - gateAmount * (1.0 - open);
        }

        wet = tone.LowPass(wet, toneCoeff);
        wet = dc.HighPass(wet, dcCoeff);
        buf[i] = static_cast<iplug::sample>(wet * makeup * level);
      }
    }
  }

private:
  FuzzParams mParams;
  std::array<DriveDsp::OnePole, 2> mTone;
  std::array<DriveDsp::OnePole, 2> mDc;
  std::array<DriveDsp::OnePole, 2> mInputHp;  std::array<double, 2> mEnv = {0.0, 0.0};
  double mSampleRate = 48000.0;
};
