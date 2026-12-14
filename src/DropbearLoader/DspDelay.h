#pragma once

// Allocation-free fractional delay lines.

#include <algorithm>
#include <cmath>
#include <vector>

#include "IPlugConstants.h"
#include "DspRouting.h"

namespace DspUtils
{
/**
 * Fractional mono delay line used for the pre-IR widening tap. The buffer is
 * sized once for the widest supported delay, so Process() never allocates.
 */
class DelayLine
{
public:
  void Reset(double sampleRate)
  {
    const double rate = std::isfinite(sampleRate) && sampleRate > 0.0 ? sampleRate : 48000.0;
    const int capacity = static_cast<int>(std::ceil(kWidenMaxMs * 0.001 * rate)) + 2;
    mBuffer.assign(static_cast<size_t>(capacity), iplug::sample(0));
    mWrite = 0;
  }

  /** Advances the tap without changing \p input; keeps history current while off. */
  void Write(const iplug::sample* input, int nFrames)
  {
    const int capacity = static_cast<int>(mBuffer.size());

    if (capacity < 1)
      return;

    for (int i = 0; i < nFrames; i++)
    {
      mBuffer[static_cast<size_t>(mWrite)] = input[i];
      mWrite = (mWrite + 1) % capacity;
    }
  }

  void Process(iplug::sample* buffer, int nFrames, double delaySamples)
  {
    const int capacity = static_cast<int>(mBuffer.size());

    if (capacity < 2 || nFrames <= 0)
      return;

    if (!(delaySamples > 0.0))
    {
      Write(buffer, nFrames);
      return;
    }

    const double delay = std::min(delaySamples, static_cast<double>(capacity - 2));
    const int whole = static_cast<int>(std::floor(delay));
    const iplug::sample fraction = static_cast<iplug::sample>(delay - static_cast<double>(whole));

    for (int i = 0; i < nFrames; i++)
    {
      mBuffer[static_cast<size_t>(mWrite)] = buffer[i];

      const int read0 = (mWrite - whole + capacity) % capacity;
      const int read1 = (read0 - 1 + capacity) % capacity;
      buffer[i] = mBuffer[static_cast<size_t>(read0)] * (iplug::sample(1) - fraction) +
                  mBuffer[static_cast<size_t>(read1)] * fraction;
      mWrite = (mWrite + 1) % capacity;
    }
  }

private:
  std::vector<iplug::sample> mBuffer;
  int mWrite = 0;
};
/**
 * Fractional ring buffer for modulated delays (chorus). Sized once in Reset()
 * so processing never allocates.
 */
class ModDelayLine
{
public:
  void Reset(double sampleRate, double maxDelayMs)
  {
    const double rate = sampleRate > 0.0 ? sampleRate : 48000.0;
    const int capacity = static_cast<int>(std::ceil(maxDelayMs * 0.001 * rate)) + 4;
    mBuffer.assign(static_cast<size_t>(std::max(4, capacity)), iplug::sample(0));
    mWrite = 0;
  }

  void Flush() { std::fill(mBuffer.begin(), mBuffer.end(), iplug::sample(0)); mWrite = 0; }

  /** Writes \p input and returns the delayed sample (delay in samples). */
  double Process(double input, double delaySamples)
  {
    const int capacity = static_cast<int>(mBuffer.size());
    if (capacity < 4)
      return input;

    mBuffer[static_cast<size_t>(mWrite)] = static_cast<iplug::sample>(input);
    const double delay = std::clamp(delaySamples, 1.0, static_cast<double>(capacity - 3));
    const int whole = static_cast<int>(std::floor(delay));
    const double frac = delay - static_cast<double>(whole);

    int read0 = mWrite - whole;
    while (read0 < 0) read0 += capacity;
    int read1 = read0 - 1;
    if (read1 < 0) read1 += capacity;

    mWrite = (mWrite + 1) % capacity;
    return static_cast<double>(mBuffer[static_cast<size_t>(read0)]) * (1.0 - frac) +
           static_cast<double>(mBuffer[static_cast<size_t>(read1)]) * frac;
  }

private:
  std::vector<iplug::sample> mBuffer;
  int mWrite = 0;
};
} // namespace DspUtils
