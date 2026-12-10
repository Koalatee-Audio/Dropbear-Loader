#pragma once

#include <algorithm>
#include <cmath>

#include "DspUtils.h"
#include "IPlugConstants.h"

/**
 * Downward expander used as a noise gate.
 *
 * The detector is split: a peak follower opens the gate quickly, while a short
 * RMS follower decides when it is safe to close. The open threshold is not
 * refreshed by every noise spike, so palm-muted passages cannot hold the gate
 * open indefinitely. Closing uses a finite fade instead of a long exponential
 * tail, so the configured release is the actual time to silence.
 *
 * The detector can read a sidechain separate from the attenuated output. The
 * plugin feeds it a linked L/R/C signal before input gain is applied.
 */
class NoiseGate
{
public:
  static constexpr double kDefaultHysteresisDb = 6.0;
  static constexpr double kDefaultDetectSmoothMs = 2.0;
  static constexpr double kDefaultAttackMs = 1.5;
  static constexpr double kDefaultCloseFadeMs = 50.0;
  static constexpr double kDefaultHoldMs = 10.0;

  NoiseGate() = default;

  void Reset(double sampleRate)
  {
    mSampleRate = sampleRate > 0.0 ? sampleRate : 48000.0;
    UpdateCoefficients();

    mPeakEnvelope = 0.0;
    mRmsEnvelope = 0.0;
    mGain = mEnabled ? 0.0 : 1.0;
    mHoldCounter = 0;
    mOpen = false;
    mClosing = false;
    mFadeStep = 0;
    mFadeStartGain = 0.0;
  }

  void SetEnabled(bool enabled)
  {
    if (mEnabled == enabled)
      return;

    if (!enabled)
    {
      // Disabled mode must be bit-transparent, so there is no fade-out on the
      // transition. Process() copies the sidechain to the output in this case.
      mGain = 1.0;
    }
    else
    {
      // Re-enable silently and let the attack open it on the next transient.
      mGain = 0.0;
    }

    mPeakEnvelope = 0.0;
    mRmsEnvelope = 0.0;
    mOpen = false;
    mClosing = false;
    mHoldCounter = 0;
    mFadeStep = 0;
    mEnabled = enabled;
  }

  void SetThresholdDb(double thresholdDb) { mThresholdDb = thresholdDb; }

  /** Updates the exposed timing controls without clearing detector state. */
  void SetTiming(double attackMs, double closeFadeMs, double detectSmoothMs, double holdMs, double hysteresisDb)
  {
    mAttackMs = std::max(0.01, attackMs);
    mCloseFadeMs = std::max(0.01, closeFadeMs);
    mDetectSmoothMs = std::max(0.01, detectSmoothMs);
    mHoldMs = std::max(0.0, holdMs);
    mHysteresisDb = std::max(0.0, hysteresisDb);
    UpdateCoefficients();
  }

  bool IsEnabled() const { return mEnabled; }
  double GetThresholdDb() const { return mThresholdDb; }

  /** Detector and applied gain exposed for deterministic tests. */
  double GetEnvelope() const { return mPeakEnvelope; }
  double GetRmsEnvelope() const { return std::sqrt(std::max(0.0, mRmsEnvelope)); }
  double GetGain() const { return mGain; }

  /** Processes \p nFrames samples in place. */
  void Process(iplug::sample* buffer, int nFrames)
  {
    Process(buffer, buffer, buffer, nFrames);
  }

  /** Detects on \p input and applies the resulting gain to \p output. */
  void Process(const iplug::sample* input, iplug::sample* output, int nFrames)
  {
    Process(input, input, output, nFrames);
  }

  /** Detects on \p sidechain, gates \p input and writes \p output. */
  void Process(const iplug::sample* sidechain, const iplug::sample* input, iplug::sample* output, int nFrames)
  {
    if (sidechain == nullptr || input == nullptr || output == nullptr || nFrames <= 0)
      return;

    if (!mEnabled)
    {
      // Bypass is bit-transparent. SetEnabled(false) already forced unity gain.
      mGain = 1.0;
      mPeakEnvelope = 0.0;
      mRmsEnvelope = 0.0;
      mOpen = false;
      mClosing = false;
      mHoldCounter = 0;

      if (input != output)
      {
        for (int i = 0; i < nFrames; i++)
          output[i] = input[i];
      }

      return;
    }

    const double openThreshold = DspUtils::DbToAmpClamped(mThresholdDb, -120.0, 36.0);
    const double closeThreshold = DspUtils::DbToAmpClamped(mThresholdDb - mHysteresisDb, -120.0, 36.0);

    for (int i = 0; i < nFrames; i++)
    {
      const double x = std::abs(static_cast<double>(sidechain[i]));

      // Peak follower: instant attack, exponential smoothing on the decay. It
      // only opens the gate, so a transient cannot extend the hold once open.
      if (x > mPeakEnvelope)
        mPeakEnvelope = x;
      else
        mPeakEnvelope = (1.0 - mDetectSmoothCoeff) * mPeakEnvelope + mDetectSmoothCoeff * x;

      // Squared one-pole envelope used for the close decision. Hiss with a low
      // RMS level no longer keeps a muted note's gate open.
      mRmsEnvelope = (1.0 - mDetectSmoothCoeff) * mRmsEnvelope + mDetectSmoothCoeff * x * x;

      if (mPeakEnvelope >= openThreshold)
      {
        if (!mOpen)
        {
          mOpen = true;
          mClosing = false;
          mHoldCounter = mHoldSamples;
        }
      }
      else if (mOpen)
      {
        if (mHoldCounter > 0)
          mHoldCounter--;
        else if (mRmsEnvelope < closeThreshold * closeThreshold && mPeakEnvelope < closeThreshold)
        {
          mOpen = false;
          mClosing = true;
          mFadeStep = 0;
          mFadeStartGain = mGain;
        }
      }

      if (mOpen)
      {
        mClosing = false;
        mGain += (1.0 - mGain) * mAttack;
      }
      else if (mClosing)
      {
        mFadeStep++;
        const double progress = std::min(1.0, static_cast<double>(mFadeStep) / static_cast<double>(mFadeSteps));
        mGain = mFadeStartGain * (1.0 - progress);

        if (progress >= 1.0)
        {
          mGain = 0.0;
          mClosing = false;
        }
      }
      else
      {
        mGain = 0.0;
      }

      // A NaN/Inf or denormal must not latch in the detector or the gain.
      mPeakEnvelope = DspUtils::SanitizeState(mPeakEnvelope);
      mRmsEnvelope = DspUtils::SanitizeState(mRmsEnvelope);
      mGain = DspUtils::SanitizeState(mGain);

      output[i] = static_cast<iplug::sample>(static_cast<double>(input[i]) * mGain);
    }
  }

private:
  void UpdateCoefficients()
  {
    mDetectSmoothCoeff = DspUtils::ExpCoeff(mDetectSmoothMs, mSampleRate);
    mAttack = DspUtils::ExpCoeff(mAttackMs, mSampleRate);
    mHoldSamples = static_cast<int>(mHoldMs * 0.001 * mSampleRate);
    mFadeSteps = std::max(1, static_cast<int>(mCloseFadeMs * 0.001 * mSampleRate));
  }

  double mSampleRate = 48000.0;
  double mThresholdDb = -60.0;
  double mAttackMs = kDefaultAttackMs;
  double mCloseFadeMs = kDefaultCloseFadeMs;
  double mDetectSmoothMs = kDefaultDetectSmoothMs;
  double mHoldMs = kDefaultHoldMs;
  double mHysteresisDb = kDefaultHysteresisDb;

  double mDetectSmoothCoeff = 0.0;
  double mAttack = 0.0;
  int mHoldSamples = 0;
  int mFadeSteps = 1;

  double mPeakEnvelope = 0.0;
  double mRmsEnvelope = 0.0;
  double mGain = 0.0;
  int mHoldCounter = 0;
  bool mOpen = false;
  bool mClosing = false;
  int mFadeStep = 0;
  double mFadeStartGain = 0.0;
  bool mEnabled = false;
};

namespace NoiseGateUtil
{
/** Builds one linked detector input from up to three raw paths. */
inline void CombineSidechain(const iplug::sample* const* inputs, int numPaths, iplug::sample* output, int nFrames)
{
  if (inputs == nullptr || output == nullptr || numPaths <= 0)
    return;

  for (int i = 0; i < nFrames; i++)
  {
    iplug::sample best = inputs[0] != nullptr ? inputs[0][i] : static_cast<iplug::sample>(0.0);
    double bestAbs = std::abs(static_cast<double>(best));

    for (int path = 1; path < numPaths; path++)
    {
      if (inputs[path] == nullptr)
        continue;

      const iplug::sample value = inputs[path][i];
      const double magnitude = std::abs(static_cast<double>(value));

      if (magnitude > bestAbs)
      {
        best = value;
        bestAbs = magnitude;
      }
    }

    output[i] = best;
  }
}
} // namespace NoiseGateUtil
