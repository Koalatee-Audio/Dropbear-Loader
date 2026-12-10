#pragma once

// Shared building blocks for the drive pedals: one-pole tone/DC filters and the
// common input-gain -> shaper -> tone -> mix -> level stage.

#include <algorithm>
#include <array>
#include <cmath>

#include "DspUtils.h"

namespace DriveDsp
{
constexpr double kPi = 3.14159265358979323846;

using DspUtils::LowPassCoeff;
using DspUtils::OnePole;

/** 0..100 knob mapped linearly onto a range. */
inline double MapPercent(double percent, double minValue, double maxValue)
{
  const double t = std::clamp(percent / 100.0, 0.0, 1.0);
  return minValue + (maxValue - minValue) * t;
}

/** Logarithmic frequency knob, used by the tone controls. */
inline double MapPercentLog(double percent, double minHz, double maxHz)
{
  const double t = std::clamp(percent / 100.0, 0.0, 1.0);
  return minHz * std::pow(maxHz / minHz, t);
}

/** Output trim: 50% is unity, the range spans +/-20 dB. */
inline double LevelGain(double percent)
{
  return std::pow(10.0, (std::clamp(percent, 0.0, 100.0) - 50.0) * 0.4 / 20.0);
}

inline double SoftClip(double x) { return std::tanh(x); }

/** Odd-order soft clip with a slightly harder knee than tanh, unity at 1.5. */
inline double CubicClip(double x)
{
  const double clamped = std::clamp(x, -1.5, 1.5);
  return clamped - (clamped * clamped * clamped) / 6.75;
}

/**
 * Shared drive stage. One filter pair per audio buffer (the plugin runs at most
 * two), so stereo chains keep independent tone/DC state without allocating on
 * the audio thread.
 */
class DriveStage
{
public:
  void Reset()
  {
    for (auto& f : mTone) f.Reset();
    for (auto& f : mDc) f.Reset();
    for (auto& f : mPre) f.Reset();
  }

  template <typename Shaper>
  void Process(iplug::sample** buffers, int numBuffers, int nFrames, double sampleRate,
               double driveGain, double toneHz, double makeup, double mixPercent, double levelPercent,
               Shaper shaper)
  {
    Process(buffers, numBuffers, nFrames, sampleRate, driveGain, toneHz, makeup, mixPercent, levelPercent,
            0.0, shaper);
  }

  /**
   * As above, with an optional high-pass on the driven signal before the shaper
   * (\p preHighPassHz 0 disables it). Bass variants use it to keep the
   * fundamental out of the clipper while the dry blend restores it.
   */
  template <typename Shaper>
  void Process(iplug::sample** buffers, int numBuffers, int nFrames, double sampleRate,
               double driveGain, double toneHz, double makeup, double mixPercent, double levelPercent,
               double preHighPassHz, Shaper shaper)
  {
    if (buffers == nullptr || nFrames <= 0)
      return;

    const double toneCoeff = LowPassCoeff(toneHz, sampleRate);
    const double dcCoeff = LowPassCoeff(20.0, sampleRate);
    const double preCoeff = preHighPassHz > 0.0 ? LowPassCoeff(preHighPassHz, sampleRate) : 0.0;
    const double mix = std::clamp(mixPercent / 100.0, 0.0, 1.0);
    const double dry = 1.0 - mix;
    const double level = LevelGain(levelPercent);

    for (int b = 0; b < numBuffers; b++)
    {
      iplug::sample* buf = buffers[b];
      if (buf == nullptr)
        continue;

      OnePole& tone = mTone[static_cast<size_t>(b % 2)];
      OnePole& dc = mDc[static_cast<size_t>(b % 2)];
      OnePole& pre = mPre[static_cast<size_t>(b % 2)];

      for (int i = 0; i < nFrames; i++)
      {
        const double input = static_cast<double>(buf[i]);
        double driven = input * driveGain;
        if (preHighPassHz > 0.0)
          driven = pre.HighPass(driven, preCoeff);
        double wet = shaper(driven);
        wet = tone.LowPass(wet, toneCoeff);
        wet = dc.HighPass(wet, dcCoeff);
        wet *= makeup;
        buf[i] = static_cast<iplug::sample>((input * dry + wet * mix) * level);
      }
    }
  }

private:
  std::array<OnePole, 2> mTone;
  std::array<OnePole, 2> mDc;
  std::array<OnePole, 2> mPre;
};
} // namespace DriveDsp
