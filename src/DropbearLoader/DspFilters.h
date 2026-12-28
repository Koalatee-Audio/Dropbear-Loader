#pragma once

// One-pole and SVF filter helpers.

#include <algorithm>
#include <cassert>
#include <cmath>

#include "IPlugConstants.h"
#include "IPlugUtilities.h"
#include "Extras/SVF.h"

namespace DspUtils
{
/** dB to linear gain using pow(), with an optional safety range. */
inline double DbToAmp(double db)
{
  return std::pow(10.0, db / 20.0);
}

/**
 * Flushes denormals and recovers from NaN/Inf in a feedback or envelope state.
 * A non-finite value would otherwise latch forever in a recursive path.
 */
inline double SanitizeState(double value)
{
  if (!std::isfinite(value) || std::abs(value) < 1e-30)
    return 0.0;
  return value;
}

/** One-pole low-pass state with a matching high-pass tap. */
struct OnePole
{
  double z = 0.0;

  void Reset() { z = 0.0; }

  double LowPass(double x, double coeff)
  {
    z = SanitizeState(z + (x - z) * coeff);
    return z;
  }

  double HighPass(double x, double coeff) { return x - LowPass(x, coeff); }
};

/** One-pole coefficient for a cutoff in Hz. */
inline double LowPassCoeff(double hz, double sampleRate)
{
  const double rate = sampleRate > 0.0 ? sampleRate : 48000.0;
  const double f = std::clamp(hz, 1.0, rate * 0.45);
  return 1.0 - std::exp(-2.0 * 3.141592653589793 * f / rate);
}

inline double DbToAmpClamped(double db, double minDb, double maxDb)
{
  return DbToAmp(std::clamp(db, minDb, maxDb));
}
/** Applies a complete SVF setting in one place. Coefficients update on ProcessBlock. */
inline void ConfigureSvf(iplug::SVF<double>& filter, iplug::SVF<double>::EMode mode, double freqCPS,
                         double q, double sampleRate, double gainDb = 0.0)
{
  filter.SetMode(mode);
  filter.SetFreqCPS(freqCPS);
  filter.SetQ(q);
  filter.SetGain(gainDb);
  filter.SetSampleRate(sampleRate);
}

/** Processes one mono in-place buffer through a single SVF. */
inline void ProcessMono(iplug::SVF<double>& filter, iplug::sample* buffer, int nFrames)
{
  iplug::sample* ptrs[1] = {buffer};
  filter.ProcessBlock(ptrs, ptrs, 1, nFrames);
}

/** Processes one mono buffer through a single SVF, writing to a separate output. */
inline void ProcessMono(iplug::SVF<double>& filter, const iplug::sample* input, iplug::sample* output, int nFrames)
{
  iplug::sample* inPtrs[1] = {const_cast<iplug::sample*>(input)};
  iplug::sample* outPtrs[1] = {output};
  filter.ProcessBlock(inPtrs, outPtrs, 1, nFrames);
}
} // namespace DspUtils
