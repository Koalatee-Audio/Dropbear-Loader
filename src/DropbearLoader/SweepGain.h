#pragma once

// Offline sweep-based gain measurement for model/IR matching. Kept on the
// matching side so the generic DSP utilities do not depend on the sweep.

#include <algorithm>
#include <cmath>
#include <vector>

#include "IPlugConstants.h"
#include "ModelSweep.h"

namespace SweepGain
{
enum class Status
{
  Ok,
  Interrupted,
  Invalid
};

/**
 * Runs a model/IR over the training sweep (plus a silent tail) and computes the
 * linear gain that restores the sweep's RMS level. \p isCancelled is polled at
 * the same points as before so an interrupted match never touches published
 * state.
 */
template <typename ProcessFn, typename CancelledFn>
Status Measure(double sampleRate, int blockSize, double maxGainDb, ProcessFn processBlock, CancelledFn isCancelled,
               double& gainOut)
{
  ModelSweep sweep(sampleRate, blockSize);
  std::vector<iplug::sample> buffer(static_cast<size_t>(blockSize), 0.0);

  double inSum = 0.0;
  double outSum = 0.0;
  bool interrupted = false;

  for (;;)
  {
    if (isCancelled())
    {
      interrupted = true;
      break;
    }

    const int frames = sweep.Next(buffer.data(), blockSize);

    if (frames <= 0)
      break;

    for (int i = 0; i < frames; i++)
      inSum += static_cast<double>(buffer[i]) * static_cast<double>(buffer[i]);

    processBlock(buffer.data(), frames);

    for (int i = 0; i < frames; i++)
      outSum += static_cast<double>(buffer[i]) * static_cast<double>(buffer[i]);
  }

  // Include latency/tail energy in the measurement. ProcessBlock() is in place,
  // so clear every block to avoid feeding the previous output back as input.
  if (!interrupted)
  {
    const int tailBlocks = std::max(1, static_cast<int>(std::lround(0.25 * sampleRate / blockSize)));

    for (int block = 0; block < tailBlocks; block++)
    {
      if (isCancelled())
      {
        interrupted = true;
        break;
      }

      std::fill(buffer.begin(), buffer.end(), 0.0);
      processBlock(buffer.data(), blockSize);

      for (int i = 0; i < blockSize; i++)
        outSum += static_cast<double>(buffer[i]) * static_cast<double>(buffer[i]);
    }
  }

  if (interrupted)
    return Status::Interrupted;

  if (!(inSum > 0.0) || !(outSum > 0.0))
    return Status::Invalid;

  const double gain = std::sqrt(inSum / outSum);

  if (!std::isfinite(gain) || gain <= 0.0)
    return Status::Invalid;

  const double gainDb = std::clamp(20.0 * std::log10(gain), -maxGainDb, maxGainDb);
  gainOut = std::pow(10.0, gainDb / 20.0);
  return Status::Ok;
}
} // namespace SweepGain
