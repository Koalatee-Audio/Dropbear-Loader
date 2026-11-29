#pragma once

#include <algorithm>

namespace GainRange
{
// Both global gain controls are symmetric so 0 dB sits at the dial midpoint.
constexpr double kMinDb = -48.0;
constexpr double kMaxDb = 48.0;
constexpr double kStepDb = 0.1;

inline double ClampDb(double db)
{
  return std::clamp(db, kMinDb, kMaxDb);
}

inline double DbForNormalized(double normalized)
{
  return kMinDb + std::clamp(normalized, 0.0, 1.0) * (kMaxDb - kMinDb);
}

inline double NormalizedForDb(double db)
{
  return std::clamp((ClampDb(db) - kMinDb) / (kMaxDb - kMinDb), 0.0, 1.0);
}
} // namespace GainRange
