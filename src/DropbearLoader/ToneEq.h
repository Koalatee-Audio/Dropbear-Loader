#pragma once

#include <algorithm>
#include <cassert>

#include "DspUtils.h"
#include "IPlugConstants.h"
#include "IPlugUtilities.h"
#include "Extras/SVF.h"

/**
 * Fixed-frequency three-band tone EQ used on the output of each NAM model.
 *
 * Every band (model) owns its own instance and its own gain settings, so the
 * three models can be shaped independently. With all gains at 0 dB the three
 * filters are mathematically transparent.
 *
 *   low  : low shelf at 120 Hz
 *   mid  : bell at 1.2 kHz
 *   high : high shelf at 5 kHz
 */
class ToneEq
{
public:
  void Reset(double sampleRate)
  {
    mSampleRate = sampleRate > 0.0 ? sampleRate : 48000.0;

    DspUtils::ConfigureSvf(mLow, iplug::SVF<double>::kLowPassShelf, kLowFreq, kShelfQ, mSampleRate, mLowGainDb);
    DspUtils::ConfigureSvf(mMid, iplug::SVF<double>::kBell, kMidFreq, kMidQ, mSampleRate, mMidGainDb);
    DspUtils::ConfigureSvf(mHigh, iplug::SVF<double>::kHighPassShelf, kHighFreq, kShelfQ, mSampleRate, mHighGainDb);

    SetGains(mLowGainDb, mMidGainDb, mHighGainDb, true);

    mLow.Reset();
    mMid.Reset();
    mHigh.Reset();
  }

  /** Sets this band's low/mid/high gains. */
  void SetGains(double lowDb, double midDb, double highDb, bool force = false)
  {
    lowDb = std::clamp(lowDb, -kMaxGainDb, kMaxGainDb);
    midDb = std::clamp(midDb, -kMaxGainDb, kMaxGainDb);
    highDb = std::clamp(highDb, -kMaxGainDb, kMaxGainDb);

    if (!force && lowDb == mLowGainDb && midDb == mMidGainDb && highDb == mHighGainDb)
      return;

    mLowGainDb = lowDb;
    mMidGainDb = midDb;
    mHighGainDb = highDb;

    // Once EQ has been used, keep running the filters even at 0 dB so their
    // state stays warm for the next gain change. Before that, skip the work:
    // a 0 dB SVF is bit-transparent regardless of its state.
    if (lowDb != 0.0 || midDb != 0.0 || highDb != 0.0)
      mFiltersActive = true;

    mLow.SetGain(lowDb);
    mMid.SetGain(midDb);
    mHigh.SetGain(highDb);
  }

  void Process(iplug::sample* buffer, int nFrames)
  {
    if (!mFiltersActive || buffer == nullptr || nFrames <= 0)
      return;

    DspUtils::ProcessMono(mLow, buffer, nFrames);
    DspUtils::ProcessMono(mMid, buffer, nFrames);
    DspUtils::ProcessMono(mHigh, buffer, nFrames);
  }

private:
  static constexpr double kLowFreq = 120.0;
  static constexpr double kMidFreq = 1200.0;
  static constexpr double kHighFreq = 5000.0;
  static constexpr double kShelfQ = 0.7071067811865476;
  static constexpr double kMidQ = 0.9;
  static constexpr double kMaxGainDb = 15.0;

  iplug::SVF<double> mLow;
  iplug::SVF<double> mMid;
  iplug::SVF<double> mHigh;

  double mSampleRate = 48000.0;
  double mLowGainDb = 0.0;
  double mMidGainDb = 0.0;
  double mHighGainDb = 0.0;
  bool mFiltersActive = false;
};
