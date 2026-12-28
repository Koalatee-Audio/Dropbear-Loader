#pragma once

// Low-frequency oscillator shared by the modulation effects.

#include <algorithm>
#include <cmath>

namespace DspUtils
{
/** Low-frequency oscillator shared by the modulation effects. */
class Lfo
{
public:
  enum class Shape
  {
    Sine,
    Triangle,
    Square
  };

  void Reset(double sampleRate, double rateHz = 1.0, double phase = 0.0)
  {
    mSampleRate = sampleRate > 0.0 ? sampleRate : 48000.0;
    mPhase = phase - std::floor(phase);
    SetRate(rateHz);
  }

  void SetRate(double rateHz)
  {
    mIncrement = std::clamp(rateHz, 0.01, 40.0) / mSampleRate;
  }

  /** Returns the -1..1 shape value at \p phase (0..1), without advancing. */
  static double Value(Shape shape, double phase)
  {
    const double p = phase - std::floor(phase);
    switch (shape)
    {
      case Shape::Sine: return std::sin(2.0 * 3.141592653589793 * p);
      case Shape::Triangle: return 1.0 - 4.0 * std::abs(p - 0.5);
      case Shape::Square: return p < 0.5 ? 1.0 : -1.0;
    }
    return 0.0;
  }

  /** Returns the current -1..1 value and advances one sample. */
  double Next(Shape shape)
  {
    const double value = Value(shape, mPhase);
    mPhase += mIncrement;
    if (mPhase >= 1.0)
      mPhase -= std::floor(mPhase);
    return value;
  }

private:
  double mPhase = 0.0;
  double mIncrement = 0.0;
  double mSampleRate = 48000.0;
};
} // namespace DspUtils
