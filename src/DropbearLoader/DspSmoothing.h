#pragma once

// Smoothing and one-pole time constants.

#include <algorithm>
#include <cmath>

namespace DspUtils
{
/** One-pole coefficient for \p timeMs at \p sampleRate, matching the old Coeff(). */
inline double ExpCoeff(double timeMs, double sampleRate)
{
  const double samples = std::max(1.0, timeMs * 0.001 * sampleRate);
  return 1.0 - std::exp(-1.0 / samples);
}

/** Same one-pole coefficient for a time expressed in seconds. */
inline double ExpCoeffSeconds(double timeSeconds, double sampleRate)
{
  const double samples = std::max(1.0, timeSeconds * sampleRate);
  return 1.0 - std::exp(-1.0 / samples);
}

/** Exponential follower/smoothing state; Step() returns the new value. */
class ExpSmoother
{
public:
  void Reset(double value) { mValue = value; }
  void SetValue(double value) { mValue = value; }
  void SetCoeff(double coeff) { mCoeff = coeff; }

  double Value() const { return mValue; }

  double Step(double target)
  {
    mValue += (target - mValue) * mCoeff;
    return mValue;
  }

  /** Snaps to the target once the remaining difference is inaudible. */
  void SnapIfClose(double target, double epsilon = 1e-6)
  {
    if (std::abs(target - mValue) < epsilon)
      mValue = target;
  }

private:
  double mValue = 0.0;
  double mCoeff = 0.0;
};
} // namespace DspUtils
