#pragma once

#include <algorithm>
#include <array>
#include <cmath>

#include "DspUtils.h"
#include "IEffect.h"

/** Serializable parameters for the Bass Preamp pedal. */
struct BassPreampParams
{
  double gain = 35.0;  // %
  double bass = 50.0;  // %
  double mid = 50.0;   // %
  double treble = 50.0; // %
  double level = 50.0; // % (50 = unity)
};

/**
 * Bass DI/preamp: three-band tone stack, soft clip and output trim. The mid
 * band is a bell; the outer bands are shelves. Settings are applied once per
 * block, so the filters run as whole-buffer SVF passes.
 */
class BassPreampEffect final : public IEffect
{
public:
  static constexpr EffectCategory Category = EffectCategory::EQ;
  static constexpr const char* EffectName = "Bass Preamp";
  static constexpr const char* DisplayName = "STD Bass Preamp";

  explicit BassPreampEffect(const BassPreampParams& p) : mParams(p) {}

  EffectType Type() const override { return EffectType::BassPreamp; }

  void Reset(double sampleRate, int /*maxBlockSize*/) override
  {
    mSampleRate = sampleRate > 0.0 ? sampleRate : 48000.0;
    for (auto& filter : mBass)
      filter.SetSampleRate(mSampleRate);
    for (auto& filter : mMid)
      filter.SetSampleRate(mSampleRate);
    for (auto& filter : mTreble)
      filter.SetSampleRate(mSampleRate);
  }

  void Flush() override
  {
    for (auto& filter : mBass) filter.Reset();
    for (auto& filter : mMid) filter.Reset();
    for (auto& filter : mTreble) filter.Reset();
  }

  void SetParams(const BassPreampParams& p) { mParams = p; }
  const BassPreampParams& Params() const { return mParams; }

  void Process(iplug::sample** buffers, int numBuffers, int nFrames) override
  {
    if (buffers == nullptr || nFrames <= 0)
      return;

    const double gainDb = -12.0 + 36.0 * std::clamp(mParams.gain / 100.0, 0.0, 1.0);
    const double gain = DspUtils::DbToAmp(gainDb);
    const double bassDb = (std::clamp(mParams.bass, 0.0, 100.0) - 50.0) * 0.3;
    const double midDb = (std::clamp(mParams.mid, 0.0, 100.0) - 50.0) * 0.3;
    const double trebleDb = (std::clamp(mParams.treble, 0.0, 100.0) - 50.0) * 0.3;
    const double level = std::pow(10.0, (std::clamp(mParams.level, 0.0, 100.0) - 50.0) * 0.4 / 20.0);

    for (int b = 0; b < numBuffers; b++)
    {
      iplug::sample* buf = buffers[b];
      if (buf == nullptr)
        continue;

      const int slot = b % 2;

      for (int i = 0; i < nFrames; i++)
      {
        double x = static_cast<double>(buf[i]) * gain;
        x = std::tanh(x);
        buf[i] = static_cast<iplug::sample>(x);
      }

      iplug::sample* ptr = buf;
      DspUtils::ConfigureSvf(mBass[static_cast<size_t>(slot)], iplug::SVF<double>::kLowPassShelf, 90.0, 0.7,
                             mSampleRate, bassDb);
      DspUtils::ConfigureSvf(mMid[static_cast<size_t>(slot)], iplug::SVF<double>::kBell, 700.0, 1.0,
                             mSampleRate, midDb);
      DspUtils::ConfigureSvf(mTreble[static_cast<size_t>(slot)], iplug::SVF<double>::kHighPassShelf, 4000.0, 0.7,
                             mSampleRate, trebleDb);
      mBass[static_cast<size_t>(slot)].ProcessBlock(&ptr, &ptr, 1, nFrames);
      mMid[static_cast<size_t>(slot)].ProcessBlock(&ptr, &ptr, 1, nFrames);
      mTreble[static_cast<size_t>(slot)].ProcessBlock(&ptr, &ptr, 1, nFrames);

      for (int i = 0; i < nFrames; i++)
        buf[i] = static_cast<iplug::sample>(static_cast<double>(buf[i]) * level);
    }
  }

private:
  BassPreampParams mParams;
  std::array<iplug::SVF<double>, 2> mBass;
  std::array<iplug::SVF<double>, 2> mMid;
  std::array<iplug::SVF<double>, 2> mTreble;
  double mSampleRate = 48000.0;
};
