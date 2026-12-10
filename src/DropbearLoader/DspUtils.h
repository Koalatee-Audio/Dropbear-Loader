#pragma once

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <utility>
#include <vector>

#include "IPlugConstants.h"
#include "IPlugUtilities.h"
#include "Extras/SVF.h"
#include "ModelSweep.h"

/**
 * Small helpers shared by the DSP classes and the offline gain-matching code.
 *
 * The math is deliberately identical to the original in-line code: these are
 * extractions, not new processing. In particular DbToAmp() uses pow() (like the
 * gate/compressor) rather than iPlug's exp() approximation, so replacing those
 * call sites does not change a single output sample.
 */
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

/**
 * Crossfade weights for IR slots A/B. With both slots loaded, \p mixPercent is
 * the amount of B; with only one loaded, that slot carries the whole signal.
 * Used once in mono mode and once per side in stereo mode.
 */
inline std::array<double, 2> IRMixWeights(bool hasA, bool hasB, double mixPercent)
{
  const double mix = std::clamp(mixPercent / 100.0, 0.0, 1.0);
  return {hasA && hasB ? 1.0 - mix : (hasA ? 1.0 : 0.0), hasA && hasB ? mix : (hasB ? 1.0 : 0.0)};
}

/**
 * Stereo input requires stereo output routing in the current UI. Returns true
 * when the invariant changes \p outputStereo.
 */
inline bool EnforceStereoRoutingInvariant(bool inputStereo, bool& outputStereo)
{
  if (inputStereo && !outputStereo)
  {
    outputStereo = true;
    return true;
  }

  return false;
}

/** Two or three parallel amps always use independent internal output paths. */
inline bool AmpModeForcesStereo(int ampCountIndex)
{
  return ampCountIndex >= 1;
}

/**
 * Forces stereo output for multi-amp routing. \p ampCountIndex is 0 for one amp.
 * Returns true when the invariant changes \p outputStereo.
 */
inline bool EnforceAmpModeRoutingInvariant(bool ampMode, int ampCountIndex, bool& outputStereo)
{
  if (ampMode && AmpModeForcesStereo(ampCountIndex) && !outputStereo)
  {
    outputStereo = true;
    return true;
  }

  return false;
}

/**
 * Resolves how many model blocks and IR/output paths a block should run.
 *
 * Band-split mode keeps the legacy topology: \p splitMode selects 1-3 bands and
 * \p stereoRouting decides whether those bands are duplicated per side. Multi-amp
 * mode ignores the crossovers: one amp keeps the existing routing, while two and
 * three amps use one independent full-range internal path per amp.
 */
struct RoutingLayout
{
  bool ampMode = false;
  int ampCount = 1;
  int activeBlocks = 1;
  int activePaths = 1;
  bool useCrossover = false;
};

inline RoutingLayout ResolveRoutingLayout(bool ampMode, int ampCountIndex, int splitMode, bool stereoRouting)
{
  ampCountIndex = std::clamp(ampCountIndex, 0, 2);
  splitMode = std::clamp(splitMode, 0, 2);

  RoutingLayout layout;
  layout.ampMode = ampMode;

  if (!ampMode)
  {
    layout.ampCount = 1;
    layout.activeBlocks = splitMode + 1;
    layout.activePaths = stereoRouting ? 2 : 1;
    layout.useCrossover = splitMode > 0;
    return layout;
  }

  layout.ampCount = ampCountIndex + 1;
  layout.activeBlocks = layout.ampCount;
  layout.activePaths = AmpModeForcesStereo(ampCountIndex) ? layout.ampCount : (stereoRouting ? 2 : 1);
  layout.useCrossover = false;
  return layout;
}

/** Mono-input widening is deliberately bounded so it stays a subtle Haas-style shift. */
constexpr double kWidenMinMs = 5.0;
constexpr double kWidenMaxMs = 15.0;
constexpr double kWidenDefaultMs = 5.0;

inline double ClampWidenMs(double ms)
{
  if (!std::isfinite(ms))
    return kWidenDefaultMs;

  return std::clamp(ms, kWidenMinMs, kWidenMaxMs);
}

/**
 * Returns the fraction of the selected widening delay applied to one path.
 * Legacy mono routing and stereo input never delay a path. SPLIT and one/two-amp
 * mode shift only the right side; three amps centre the undelayed amp between a
 * half-delayed left amp and a fully delayed right amp.
 */
inline double WidenDelayWeightForPath(const RoutingLayout& layout, bool inputStereo, bool enabled, int path)
{
  if (!enabled || inputStereo || path < 0 || path >= 3 || path >= layout.activePaths)
    return 0.0;

  if (layout.ampMode && layout.ampCount >= 3)
  {
    if (path == 0)
      return 0.5;

    return path == 2 ? 1.0 : 0.0;
  }

  return path == 1 ? 1.0 : 0.0;
}

inline double WidenDelaySamplesForPath(const RoutingLayout& layout, bool inputStereo, bool enabled, int path,
                                       double selectedMs, double sampleRate)
{
  const double weight = WidenDelayWeightForPath(layout, inputStereo, enabled, path);

  if (weight == 0.0 || !std::isfinite(sampleRate) || sampleRate <= 0.0)
    return 0.0;

  return weight * ClampWidenMs(selectedMs) * 0.001 * sampleRate;
}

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

/**
 * First-entry IR mix for an amp: left A, centre A/B, right B. A single amp keeps
 * the legacy global MIX default instead.
 */
inline double DefaultAmpIRMixPercent(int ampIndex, int ampCount)
{
  if (ampCount >= 3)
    return ampIndex == 0 ? 0.0 : (ampIndex == 1 ? 50.0 : 100.0);

  if (ampCount == 2)
    return ampIndex == 0 ? 0.0 : 100.0;

  return 50.0;
}

struct AmpIRMixDefaults
{
  double left = 50.0;
  double right = 50.0;
  double center = 50.0;
};

/**
 * Maps the per-amp mix defaults onto the three mix parameters. \p right is the
 * last amp (R in two-amp mode, amp 3 in three-amp mode). The centre knob is hidden
 * below three amps, so it stays at its neutral 50% default until then; that also
 * makes a later switch from two to three amps pick up the intended A/B blend.
 */
inline AmpIRMixDefaults DefaultAmpIRMix(int ampCount)
{
  if (ampCount <= 1)
    return {};

  AmpIRMixDefaults defaults;
  defaults.left = DefaultAmpIRMixPercent(0, ampCount);
  defaults.right = DefaultAmpIRMixPercent(ampCount - 1, ampCount);

  if (ampCount >= 3)
    defaults.center = DefaultAmpIRMixPercent(1, ampCount);

  return defaults;
}

/** Sums the four outputs of a true-stereo 2x2 reverb matrix into L/R. */
inline void SumTrueStereoIR(iplug::sample* left,
                            iplug::sample* right,
                            const iplug::sample* leftToLeft,
                            const iplug::sample* leftToRight,
                            const iplug::sample* rightToLeft,
                            const iplug::sample* rightToRight,
                            int nFrames)
{
  if (left == nullptr || right == nullptr || leftToLeft == nullptr || leftToRight == nullptr ||
      rightToLeft == nullptr || rightToRight == nullptr || nFrames <= 0)
    return;

  for (int i = 0; i < nFrames; i++)
  {
    left[i] = static_cast<iplug::sample>(leftToLeft[i] + rightToLeft[i]);
    right[i] = static_cast<iplug::sample>(leftToRight[i] + rightToRight[i]);
  }
}

/** Adds a scaled wet signal on top of a dry signal without attenuating the dry. */
inline void AddWetToDry(iplug::sample* output,
                        const iplug::sample* dry,
                        const iplug::sample* wet,
                        iplug::sample level,
                        int nFrames)
{
  if (output == nullptr || dry == nullptr || wet == nullptr || nFrames <= 0)
    return;

  for (int i = 0; i < nFrames; i++)
    output[i] = static_cast<iplug::sample>(dry[i] + wet[i] * level);
}

/**
 * Resolves the A/B IR weights for one output path. A single path uses the global
 * MIX knob. Stereo split/single-amp routing uses L/R; multi-amp routing gives
 * each amp its own crossfade, with the centre amp between the outer two.
 */
inline std::array<double, 2> IRMixWeightsForPath(const RoutingLayout& layout,
                                                 int path,
                                                 bool hasA,
                                                 bool hasB,
                                                 double monoMixPercent,
                                                 double leftMixPercent,
                                                 double rightMixPercent,
                                                 double centerMixPercent)
{
  const bool perPath = layout.activePaths > 1 || (layout.ampMode && layout.ampCount >= 2);

  if (!perPath)
    return IRMixWeights(hasA, hasB, monoMixPercent);

  if (layout.ampMode && layout.ampCount >= 3)
  {
    if (path == 1)
      return IRMixWeights(hasA, hasB, centerMixPercent);

    if (path == 2)
      return IRMixWeights(hasA, hasB, rightMixPercent);

    return IRMixWeights(hasA, hasB, leftMixPercent);
  }

  return IRMixWeights(hasA, hasB, path == 0 ? leftMixPercent : rightMixPercent);
}

/**
 * Gain used when the centre amp is folded into two outputs. -6 dB (0.5) makes
 * the coherent sum at the listening point match a single physical centre amp,
 * rather than two outer amps summed together as an equal-power fold would.
 */
inline double CenterDownmixGain()
{
  return 0.5;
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

enum class SweepGainStatus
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
SweepGainStatus MeasureSweepGain(double sampleRate, int blockSize, double maxGainDb,
                                 ProcessFn processBlock, CancelledFn isCancelled, double& gainOut)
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
    return SweepGainStatus::Interrupted;

  if (!(inSum > 0.0) || !(outSum > 0.0))
    return SweepGainStatus::Invalid;

  const double gain = std::sqrt(inSum / outSum);

  if (!std::isfinite(gain) || gain <= 0.0)
    return SweepGainStatus::Invalid;

  const double gainDb = std::clamp(20.0 * std::log10(gain), -maxGainDb, maxGainDb);
  gainOut = std::pow(10.0, gainDb / 20.0);
  return SweepGainStatus::Ok;
}
} // namespace DspUtils
