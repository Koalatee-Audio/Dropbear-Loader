#pragma once

#include <algorithm>
#include <array>
#include <cmath>

#include "DspUtils.h"
#include "IEffect.h"

/** Serializable parameters for the Bass Chorus pedal. */
struct BassChorusParams
{
  double rate = 0.6;  // Hz
  double depth = 40.0; // %
  double mix = 40.0;  // %
  double cross = 50.0; // % crossover, low end stays dry
};

/** Chorus on the high band only, so the bass fundamental stays solid. */
class BassChorusEffect final : public IEffect
{
public:
  static constexpr EffectCategory Category = EffectCategory::Modulation;
  static constexpr const char* EffectName = "Bass Chorus";
  static constexpr const char* DisplayName = "STD Bass Chorus";

  explicit BassChorusEffect(const BassChorusParams& p) : mParams(p) {}

  EffectType Type() const override { return EffectType::BassChorus; }

  void Reset(double sampleRate, int /*maxBlockSize*/) override
  {
    mSampleRate = sampleRate > 0.0 ? sampleRate : 48000.0;
    for (auto& line : mLines)
      line.Reset(mSampleRate, 40.0);
    for (int i = 0; i < 2; i++)
    {
      mLfo[static_cast<size_t>(i)].Reset(mSampleRate, mParams.rate, i == 0 ? 0.0 : 0.5);
      mCrossover[static_cast<size_t>(i)].Reset();
    }
  }

  void Flush() override
  {
    for (auto& line : mLines)
      line.Flush();
    for (auto& crossover : mCrossover)
      crossover.Reset();
  }

  void SetParams(const BassChorusParams& p) { mParams = p; }
  const BassChorusParams& Params() const { return mParams; }

  void Process(iplug::sample** buffers, int numBuffers, int nFrames) override
  {
    if (buffers == nullptr || nFrames <= 0)
      return;

    const double mix = std::clamp(mParams.mix / 100.0, 0.0, 1.0);
    const double depthMs = 10.0 * std::clamp(mParams.depth / 100.0, 0.0, 1.0);
    const double crossHz = 80.0 * std::pow(7.5, std::clamp(mParams.cross / 100.0, 0.0, 1.0)); // 80..600 Hz
    const double crossCoeff = DspUtils::LowPassCoeff(crossHz, mSampleRate);

    for (int b = 0; b < numBuffers; b++)
    {
      iplug::sample* buf = buffers[b];
      if (buf == nullptr)
        continue;

      const int slot = b % 2;
      DspUtils::ModDelayLine& line = mLines[static_cast<size_t>(slot)];
      DspUtils::Lfo& lfo = mLfo[static_cast<size_t>(slot)];
      DspUtils::OnePole& crossover = mCrossover[static_cast<size_t>(slot)];
      lfo.SetRate(mParams.rate);

      for (int i = 0; i < nFrames; i++)
      {
        const double dry = static_cast<double>(buf[i]);
        const double low = crossover.LowPass(dry, crossCoeff);
        const double high = dry - low;

        const double mod = lfo.Next(DspUtils::Lfo::Shape::Sine);
        const double delaySamples = (15.0 + depthMs * mod) * 0.001 * mSampleRate;
        const double wetHigh = line.Process(high, delaySamples);

        buf[i] = static_cast<iplug::sample>(low + high * (1.0 - mix) + wetHigh * mix);
      }
    }
  }

private:
  BassChorusParams mParams;
  std::array<DspUtils::ModDelayLine, 2> mLines;
  std::array<DspUtils::Lfo, 2> mLfo;
  std::array<DspUtils::OnePole, 2> mCrossover;
  double mSampleRate = 48000.0;
};
