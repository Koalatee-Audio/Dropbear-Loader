#pragma once

#include <algorithm>

namespace MeterMath
{
constexpr double kLowRangeDb = -48.0;
// Only 6 dB above 0 dBFS is shown, so the muted clip strip stays compact and
// most of the meter height is devoted to the usable range below 0 dBFS.
constexpr double kHighRangeDb = 6.0;
// Gain-match reference used by the meters and the model/IR sweep. The ideal
// band stays +/-4 dB around it.
constexpr double kTargetDb = -12.0;
constexpr double kIdealLowDb = kTargetDb - 4.0;
constexpr double kIdealHighDb = kTargetDb + 4.0;
constexpr double kClipDb = 0.0;
constexpr double kClipHoldMs = 1500.0;
// iPlug's default 500 ms peak hold was hard to read; this is set explicitly on
// the project's own senders rather than by changing framework code.
constexpr double kPeakHoldMs = 1000.0;
// If a sender stops pushing data in silence, clear the drawn bars locally so a
// stale peak line cannot linger.
constexpr double kStaleClearMs = 350.0;

inline double PositionForDb(double db)
{
  const double range = kHighRangeDb - kLowRangeDb;
  return std::clamp((db - kLowRangeDb) / range, 0.0, 1.0);
}

inline double DbForPosition(double position)
{
  return kLowRangeDb + std::clamp(position, 0.0, 1.0) * (kHighRangeDb - kLowRangeDb);
}

inline bool IsClipDb(double peakDb)
{
  return peakDb >= kClipDb;
}

/** UI-thread clip latch with an automatic timeout and manual clear. */
class ClipLatch
{
public:
  void Update(double peakDb, double nowMs)
  {
    if (IsClipDb(peakDb))
    {
      mActive = true;
      mUntilMs = nowMs + kClipHoldMs;
    }
    else if (mActive && nowMs >= mUntilMs)
    {
      Clear();
    }
  }

  void Clear()
  {
    mActive = false;
    mUntilMs = 0.0;
  }

  bool IsActive(double nowMs) const { return mActive && nowMs < mUntilMs; }

private:
  bool mActive = false;
  double mUntilMs = 0.0;
};
} // namespace MeterMath
