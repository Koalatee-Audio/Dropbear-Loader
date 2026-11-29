#pragma once

#include <algorithm>
#include <cmath>

#include "IPlugConstants.h"

/**
 * Exponential sine sweep used to match a model's output level after it is
 * loaded.
 *
 * The signal follows the sweep used to train NAM models (T3K-sweep-v3): a
 * 20 Hz to 20 kHz logarithmic sweep. It runs at the plugin's -12 dBFS RMS
 * gain-match reference so the measured correction lands models on the same
 * level highlighted by the meters. Sweeping at full scale would push amp
 * models into saturation and produce a much too large correction. A short fade
 * avoids clicks at either end. The sweep is generated on the fly, so no WAV
 * resource is needed and it works at any host sample rate.
 */
class ModelSweep
{
public:
  ModelSweep(double sampleRate, int blockSize)
  : mSampleRate(sampleRate > 0.0 ? sampleRate : 48000.0)
  , mBlockSize(std::max(1, blockSize))
  {
    // Keep the top of the sweep below Nyquist at low sample rates.
    mEndFrequency = std::max(kStartFrequency * 1.1, std::min(kEndFrequency, 0.45 * mSampleRate));
    mFrameCount = static_cast<int>(std::lround(mSampleRate * kDurationSeconds));
    mLogRatio = std::log(mEndFrequency / kStartFrequency);
    mPhaseScale = 2.0 * kPi * kStartFrequency * kDurationSeconds / mLogRatio;
    mFadeFrames = static_cast<int>(std::lround(kFadeSeconds * mSampleRate));
  }

  /** Writes the next block. Returns the number of frames written, or 0 at the end. */
  int Next(double* buffer, int maxFrames)
  {
    if (buffer == nullptr || maxFrames <= 0)
      return 0;

    const int frames = std::min(std::min(maxFrames, mBlockSize), mFrameCount - mPosition);

    if (frames <= 0)
      return 0;

    for (int i = 0; i < frames; i++)
    {
      const int frame = mPosition + i;
      const double time = static_cast<double>(frame) / mSampleRate;
      const double phase = mPhaseScale * (std::exp(mLogRatio * time / kDurationSeconds) - 1.0);
      double value = kPeakAmplitude * std::sin(phase);

      if (mFadeFrames > 0)
      {
        const int remaining = mFrameCount - 1 - frame;
        const double fadeIn = std::min(1.0, static_cast<double>(frame) / mFadeFrames);
        const double fadeOut = std::min(1.0, static_cast<double>(remaining) / mFadeFrames);
        value *= std::min(fadeIn, fadeOut);
      }

      buffer[i] = value;
    }

    mPosition += frames;
    return frames;
  }

  int GetFrameCount() const { return mFrameCount; }
  double GetEndFrequency() const { return mEndFrequency; }

private:
  static constexpr double kPi = 3.14159265358979323846;
  static constexpr double kStartFrequency = 20.0;
  static constexpr double kEndFrequency = 20000.0;
  static constexpr double kDurationSeconds = 3.0;
  // 10^(-12/20): the -12 dBFS RMS gain-match reference. The peak stays below
  // 0 dBFS for this constant-amplitude sine.
  static constexpr double kRmsAmplitude = 0.2511886431509580;
  static constexpr double kPeakAmplitude = kRmsAmplitude * 1.4142135623730951;
  static constexpr double kFadeSeconds = 0.01;

  double mSampleRate;
  int mBlockSize;
  int mFrameCount = 0;
  int mPosition = 0;
  int mFadeFrames = 0;
  double mEndFrequency = kEndFrequency;
  double mLogRatio = 0.0;
  double mPhaseScale = 0.0;
};
