#pragma once

#include <algorithm>
#include <array>
#include <cmath>

#include "DspUtils.h"
#include "IEffect.h"

/** Serializable parameters for the Parametric EQ pedal. */
struct ParametricEqParams
{
  double low = 50.0;  // % (50 = flat)
  double mid = 50.0;  // % (50 = flat)
  double high = 50.0; // % (50 = flat)
  double q = 1.0;    // choice index: 0.5 / 1 / 2 / 4
};

/** Maps the Q selector index onto a bell Q value. */
inline double ParametricQFor(double index)
{
  static constexpr double kQs[4] = {0.5, 1.0, 2.0, 4.0};
  return kQs[std::clamp(static_cast<int>(std::lround(index)), 0, 3)];
}

/** Low shelf, mid bell (Q selectable) and high shelf at fixed frequencies. */
class ParametricEqEffect final : public IEffect
{
public:
  static constexpr EffectCategory Category = EffectCategory::EQ;
  static constexpr const char* EffectName = "Parametric EQ";
  static constexpr const char* DisplayName = "STD Parametric EQ";

  explicit ParametricEqEffect(const ParametricEqParams& p) : mParams(p) {}

  EffectType Type() const override { return EffectType::ParametricEq; }

  void Reset(double sampleRate, int /*maxBlockSize*/) override
  {
    mSampleRate = sampleRate > 0.0 ? sampleRate : 48000.0;
    for (auto& filter : mLow)
      filter.SetSampleRate(mSampleRate);
    for (auto& filter : mMid)
      filter.SetSampleRate(mSampleRate);
    for (auto& filter : mHigh)
      filter.SetSampleRate(mSampleRate);
  }

  void Flush() override {}

  void SetParams(const ParametricEqParams& p) { mParams = p; }
  const ParametricEqParams& Params() const { return mParams; }

  void Process(iplug::sample** buffers, int numBuffers, int nFrames) override
  {
    if (buffers == nullptr || nFrames <= 0)
      return;

    const double lowDb = (std::clamp(mParams.low, 0.0, 100.0) - 50.0) * 0.3;
    const double midDb = (std::clamp(mParams.mid, 0.0, 100.0) - 50.0) * 0.3;
    const double highDb = (std::clamp(mParams.high, 0.0, 100.0) - 50.0) * 0.3;
    const double q = ParametricQFor(mParams.q);

    for (int b = 0; b < numBuffers; b++)
    {
      iplug::sample* buf = buffers[b];
      if (buf == nullptr)
        continue;

      const int slot = b % 2;
      iplug::sample* ptr = buf;
      DspUtils::ConfigureSvf(mLow[static_cast<size_t>(slot)], iplug::SVF<double>::kLowPassShelf, 120.0, 0.7,
                             mSampleRate, lowDb);
      DspUtils::ConfigureSvf(mMid[static_cast<size_t>(slot)], iplug::SVF<double>::kBell, 1000.0, q,
                             mSampleRate, midDb);
      DspUtils::ConfigureSvf(mHigh[static_cast<size_t>(slot)], iplug::SVF<double>::kHighPassShelf, 6000.0, 0.7,
                             mSampleRate, highDb);
      mLow[static_cast<size_t>(slot)].ProcessBlock(&ptr, &ptr, 1, nFrames);
      mMid[static_cast<size_t>(slot)].ProcessBlock(&ptr, &ptr, 1, nFrames);
      mHigh[static_cast<size_t>(slot)].ProcessBlock(&ptr, &ptr, 1, nFrames);
    }
  }

private:
  ParametricEqParams mParams;
  std::array<iplug::SVF<double>, 2> mLow;
  std::array<iplug::SVF<double>, 2> mMid;
  std::array<iplug::SVF<double>, 2> mHigh;
  double mSampleRate = 48000.0;
};
