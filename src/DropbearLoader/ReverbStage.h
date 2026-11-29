#pragma once

#include <algorithm>

#include "DspUtils.h"

/**
 * Gentle high-pass/low-pass pair for the final reverb IR.
 *
 * The filters sit after the reverb convolution and before the wet/dry mix.
 * At the default corners they are bypassed completely, so a loaded reverb is
 * normalised by the same sweep measurement with no extra colouration.
 */
class ReverbStage final
{
public:
  static constexpr double kMinHighPassHz = 20.0;
  static constexpr double kMaxHighPassHz = 5000.0;
  static constexpr double kDefaultHighPassHz = 20.0;

  static constexpr double kMinLowPassHz = 500.0;
  static constexpr double kMaxLowPassHz = 20000.0;
  static constexpr double kDefaultLowPassHz = 20000.0;

  static constexpr double kQ = 0.7071067811865476;

  void Reset(double sampleRate)
  {
    DspUtils::ConfigureSvf(mHighPass, iplug::SVF<double>::kHighPass, mHighPassHz, kQ, sampleRate);
    DspUtils::ConfigureSvf(mLowPass, iplug::SVF<double>::kLowPass, mLowPassHz, kQ, sampleRate);
    mHighPass.Reset();
    mLowPass.Reset();
  }

  void SetFrequencies(double highPassHz, double lowPassHz)
  {
    highPassHz = std::clamp(highPassHz, kMinHighPassHz, kMaxHighPassHz);
    lowPassHz = std::clamp(lowPassHz, kMinLowPassHz, kMaxLowPassHz);

    if (highPassHz == mHighPassHz && lowPassHz == mLowPassHz)
      return;

    const bool wasTransparent = IsTransparent();
    mHighPassHz = highPassHz;
    mLowPassHz = lowPassHz;
    mHighPass.SetFreqCPS(mHighPassHz);
    mLowPass.SetFreqCPS(mLowPassHz);

    // Returning to the bypass corners stops processing; clear the old filter
    // state so a later active setting starts from silence instead of a tail.
    if (!wasTransparent && IsTransparent())
    {
      mHighPass.Reset();
      mLowPass.Reset();
    }
  }

  void Process(iplug::sample* buffer, int nFrames)
  {
    if (IsTransparent() || buffer == nullptr || nFrames <= 0)
      return;

    DspUtils::ProcessMono(mHighPass, buffer, nFrames);
    DspUtils::ProcessMono(mLowPass, buffer, nFrames);
  }

private:
  bool IsTransparent() const
  {
    return mHighPassHz <= kDefaultHighPassHz && mLowPassHz >= kDefaultLowPassHz;
  }

  iplug::SVF<double> mHighPass;
  iplug::SVF<double> mLowPass;
  double mHighPassHz = kDefaultHighPassHz;
  double mLowPassHz = kDefaultLowPassHz;
};
