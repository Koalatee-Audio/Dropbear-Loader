#pragma once

#include <algorithm>
#include <cmath>

#include "DspUtils.h"
#include "IPlugConstants.h"

/**
 * Feed-forward compressor for one band of the splitter.
 *
 * A short RMS detector feeds a dB-domain envelope follower with separate
 * attack and release times. A soft-knee static curve converts the detected
 * level into gain reduction; the result is applied as a wet/dry crossfade.
 *
 * The single "amount" control lowers the threshold and raises makeup gain
 * together. Makeup is the inverse of the static gain reduction measured at
 * kReferenceDb, so the level at that reference stays within roughly 0.7 dB
 * while the amount sweeps, while louder material is still turned down. Inactive bands are never
 * processed: the caller only runs this on bands in the active split topology.
 */
class BandCompressor
{
public:
  static constexpr double kDefaultAttackMs = 3.0;
  static constexpr double kDefaultReleaseMs = 600.0;
  static constexpr double kDefaultRatio = 4.0;
  static constexpr double kDefaultAmountPercent = 60.0;
  static constexpr double kDefaultMixPercent = 100.0;

  void Reset(double sampleRate)
  {
    mSampleRate = sampleRate > 0.0 ? sampleRate : 48000.0;
    mRmsCoeff = DspUtils::ExpCoeff(kRmsWindowMs, mSampleRate);
    mParamCoeff = DspUtils::ExpCoeff(kParamSmoothMs, mSampleRate);
    mAttackCoeff = DspUtils::ExpCoeff(kDefaultAttackMs, mSampleRate);
    mReleaseCoeff = DspUtils::ExpCoeff(kDefaultReleaseMs, mSampleRate);

    mTargetAttackMs = kDefaultAttackMs;
    mTargetReleaseMs = kDefaultReleaseMs;
    mTargetRatio = 1.0;
    mTargetAmount = 0.0;
    mTargetMix = 1.0;

    mSquared = 0.0;
    mDetectedDb = kReferenceDb;
    mAmount = 0.0;
    mRatio = 1.0;
    mMix = 1.0;
    mEnabled = false;
  }

  void SetEnabled(bool enabled) { mEnabled = enabled; }

  /** Clears the detector and smoothing state, e.g. when a band becomes inactive. */
  void Flush()
  {
    mSquared = 0.0;
    mDetectedDb = kReferenceDb;
    mAmount = 0.0;
    mRatio = 1.0;
    mMix = 1.0;
  }

  /** Values are in real units: ms, ratio, amount 0..1 and mix 0..1. */
  void SetParams(double attackMs, double releaseMs, double ratio, double amount, double mix)
  {
    mTargetAttackMs = std::clamp(attackMs, 0.1, 200.0);
    mTargetReleaseMs = std::clamp(releaseMs, 5.0, 4000.0);
    mTargetRatio = std::clamp(ratio, 1.0, 20.0);
    mTargetAmount = std::clamp(amount, 0.0, 1.0);
    mTargetMix = std::clamp(mix, 0.0, 1.0);

    mAttackCoeff = DspUtils::ExpCoeff(mTargetAttackMs, mSampleRate);
    mReleaseCoeff = DspUtils::ExpCoeff(mTargetReleaseMs, mSampleRate);
  }

  /** Processes \p nFrames samples in place. Bypass leaves the buffer untouched. */
  void Process(iplug::sample* buffer, int nFrames)
  {
    if (buffer == nullptr || nFrames <= 0)
      return;

    const double targetAmount = mEnabled ? mTargetAmount : 0.0;
    const double targetRatio = mEnabled ? mTargetRatio : 1.0;
    const double targetMix = mEnabled ? mTargetMix : 1.0;

    // Fully released: keep the detector cleared and do no work at all.
    if (targetAmount <= 0.0 && mAmount <= 1e-6)
    {
      mSquared = 0.0;
      mDetectedDb = kReferenceDb;
      mRatio = 1.0;
      mMix = 1.0;
      return;
    }

    for (int i = 0; i < nFrames; i++)
    {
      mAmount += (targetAmount - mAmount) * mParamCoeff;
      mRatio += (targetRatio - mRatio) * mParamCoeff;
      mMix += (targetMix - mMix) * mParamCoeff;

      if (std::abs(targetAmount - mAmount) < 1e-6)
        mAmount = targetAmount;

      if (std::abs(targetRatio - mRatio) < 1e-6)
        mRatio = targetRatio;

      if (std::abs(targetMix - mMix) < 1e-6)
        mMix = targetMix;

      const double x = static_cast<double>(buffer[i]);
      mSquared += (x * x - mSquared) * mRmsCoeff;

      const double rms = std::sqrt(std::max(0.0, mSquared));
      const double levelDb = std::max(kMinDb, 20.0 * std::log10(rms + kEpsilon));
      const double coeff = levelDb > mDetectedDb ? mAttackCoeff : mReleaseCoeff;
      mDetectedDb += (levelDb - mDetectedDb) * coeff;

      const double thresholdDb = kThresholdMaxDb + (kThresholdMinDb - kThresholdMaxDb) * mAmount;
      const double ratio = std::max(1.0, mRatio);
      const double grDb = GainReductionDb(mDetectedDb, thresholdDb, ratio);
      // GainReductionDb is positive when it reduces gain, so the matching
      // makeup is the same positive number at the reference level.
      const double makeupDb = std::clamp(GainReductionDb(kReferenceDb, thresholdDb, ratio), 0.0, kMaxMakeupDb);

      const double wetGain = DspUtils::DbToAmpClamped(makeupDb - grDb, kMinDb, kMaxWetGainDb);
      const double wet = x * wetGain;
      buffer[i] = static_cast<iplug::sample>((1.0 - mMix) * x + mMix * wet);
    }
  }

private:
  static double GainReductionDb(double levelDb, double thresholdDb, double ratio)
  {
    const double over = levelDb - thresholdDb;
    const double slope = 1.0 - 1.0 / ratio;
    const double halfKnee = 0.5 * kKneeDb;

    if (2.0 * over <= -kKneeDb)
      return 0.0;

    if (2.0 * over >= kKneeDb)
      return slope * over;

    const double x = over + halfKnee;
    return slope * x * x / (2.0 * kKneeDb);
  }

  // Detection and coupled-control constants. Default amount 60% puts the
  // threshold at -24 dB, which is a useful starting point for tightening the
  // low end of a five-string bass without flattening the note attacks.
  static constexpr double kRmsWindowMs = 10.0;
  static constexpr double kParamSmoothMs = 20.0;
  static constexpr double kKneeDb = 6.0;
  static constexpr double kThresholdMaxDb = -6.0;
  static constexpr double kThresholdMinDb = -36.0;
  static constexpr double kReferenceDb = -18.0;
  static constexpr double kMaxMakeupDb = 18.0;
  static constexpr double kMaxWetGainDb = 36.0;
  static constexpr double kMinDb = -120.0;
  static constexpr double kEpsilon = 1e-9;

  double mSampleRate = 48000.0;
  double mRmsCoeff = 0.0;
  double mParamCoeff = 0.0;
  double mAttackCoeff = 0.0;
  double mReleaseCoeff = 0.0;
  double mTargetAttackMs = kDefaultAttackMs;
  double mTargetReleaseMs = kDefaultReleaseMs;
  double mTargetRatio = 1.0;
  double mTargetAmount = 0.0;
  double mTargetMix = 1.0;
  double mSquared = 0.0;
  double mDetectedDb = kReferenceDb;
  double mAmount = 0.0;
  double mRatio = 1.0;
  double mMix = 1.0;
  bool mEnabled = false;
};
