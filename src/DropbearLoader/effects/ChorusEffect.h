#pragma once

#include <algorithm>
#include <array>
#include <cmath>

#include "DspUtils.h"
#include "IEffect.h"

/** Serializable parameters for the Chorus pedal. */
struct ChorusParams
{
  double rate = 0.8;   // Hz
  double depth = 40.0; // %
  double mix = 35.0;   // %
  double tone = 60.0;  // %
};

/** Two short modulated delay taps with an LFO phase offset for stereo spread. */
class ChorusEffect final : public IEffect
{
public:
  static constexpr EffectCategory Category = EffectCategory::Modulation;
  static constexpr const char* EffectName = "Chorus";
  static constexpr const char* DisplayName = "STD Chorus";

  explicit ChorusEffect(const ChorusParams& p) : mParams(p) {}

  EffectType Type() const override { return EffectType::Chorus; }

  void Reset(double sampleRate, int /*maxBlockSize*/) override
  {
    mSampleRate = sampleRate > 0.0 ? sampleRate : 48000.0;
    for (auto& line : mLines)
      line.Reset(mSampleRate, 40.0);
    for (int i = 0; i < 2; i++)
    {
      mLfo[static_cast<size_t>(i)].Reset(mSampleRate, mParams.rate, i == 0 ? 0.0 : 0.5);
      mTone[static_cast<size_t>(i)].Reset();
    }
  }

  void Flush() override
  {
    for (auto& line : mLines)
      line.Flush();
    for (auto& tone : mTone)
      tone.Reset();
  }

  void SetParams(const ChorusParams& p) { mParams = p; }
  const ChorusParams& Params() const { return mParams; }

  void Process(iplug::sample** buffers, int numBuffers, int nFrames) override
  {
    if (buffers == nullptr || nFrames <= 0)
      return;

    const double mix = std::clamp(mParams.mix / 100.0, 0.0, 1.0);
    const double depthMs = 10.0 * std::clamp(mParams.depth / 100.0, 0.0, 1.0);
    const double toneHz = 400.0 * std::pow(30.0, std::clamp(mParams.tone / 100.0, 0.0, 1.0));
    const double toneCoeff = DspUtils::LowPassCoeff(toneHz, mSampleRate);

    for (int b = 0; b < numBuffers; b++)
    {
      iplug::sample* buf = buffers[b];
      if (buf == nullptr)
        continue;

      const int slot = b % 2;
      DspUtils::ModDelayLine& line = mLines[static_cast<size_t>(slot)];
      DspUtils::Lfo& lfo = mLfo[static_cast<size_t>(slot)];
      DspUtils::OnePole& tone = mTone[static_cast<size_t>(slot)];
      lfo.SetRate(mParams.rate);

      for (int i = 0; i < nFrames; i++)
      {
        const double dry = static_cast<double>(buf[i]);
        const double mod = lfo.Next(DspUtils::Lfo::Shape::Sine);
        const double delaySamples = (15.0 + depthMs * mod) * 0.001 * mSampleRate;
        double wet = line.Process(dry, delaySamples);
        wet = tone.LowPass(wet, toneCoeff);
        buf[i] = static_cast<iplug::sample>(dry * (1.0 - mix) + wet * mix);
      }
    }
  }

private:
  ChorusParams mParams;
  std::array<DspUtils::ModDelayLine, 2> mLines;
  std::array<DspUtils::Lfo, 2> mLfo;
  std::array<DspUtils::OnePole, 2> mTone;
  double mSampleRate = 48000.0;
};
