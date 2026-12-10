#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>
#include <vector>

#include "IPlugConstants.h"

/**
 * Offline loudness measurement for the final reverb IR.
 *
 * Cabinet IR matching restores unity output with an exponential sweep. That is
 * the wrong target for a room IR: a reverb should sit well below the dry signal
 * and stay consistent across different decay times and spectra. This helper
 * uses a calibrated pink-noise reference and BS.1770-style K-weighted gated
 * loudness, then applies a true-peak-style ceiling.
 *
 * All processing here runs on the matching thread. Nothing in this file is
 * called from the audio callback.
 */
namespace ReverbNormalizer
{
constexpr double kDefaultReferenceDb = -12.0;
constexpr double kDefaultLevelOffsetDb = -12.0;
constexpr double kDefaultMaxGainDb = 24.0;
constexpr double kDefaultPeakCeilingDb = -1.0;
constexpr double kReferenceSeconds = 3.0;
constexpr double kMaxTailSeconds = 8.0;
// Used by the auto-level pink render; the reverb match itself always runs the
// full kMaxTailSeconds so late decays are not cut short.
constexpr double kMinTailSeconds = 0.25;

// Independent seeds give the stereo reference decorrelated left and right
// channels while keeping the measurement deterministic.
constexpr uint32_t kReferenceSeedLeft = 0x12345678u;
constexpr uint32_t kReferenceSeedRight = 0x9E3779B9u;

struct Result
{
  bool valid = false;
  bool gainClamped = false;
  double gainDb = 0.0;
  double referenceLufs = 0.0;
  double measuredLufs = 0.0;
  double peakDb = 0.0;
};

/** Simple RBJ biquad in transposed direct form II. */
class Biquad final
{
public:
  void SetHighShelf(double sampleRate, double frequency, double gainDb)
  {
    const double a = std::pow(10.0, gainDb / 40.0);
    const double w0 = 2.0 * kPi * frequency / sampleRate;
    const double cosw = std::cos(w0);
    const double sinw = std::sin(w0);
    const double alpha = sinw * 0.5 * std::sqrt(2.0); // RBJ S = 1
    const double sqrtA = std::sqrt(a);
    const double a0 = (a + 1.0) - (a - 1.0) * cosw + 2.0 * sqrtA * alpha;

    mB0 = a * ((a + 1.0) + (a - 1.0) * cosw + 2.0 * sqrtA * alpha) / a0;
    mB1 = -2.0 * a * ((a - 1.0) + (a + 1.0) * cosw) / a0;
    mB2 = a * ((a + 1.0) + (a - 1.0) * cosw - 2.0 * sqrtA * alpha) / a0;
    mA1 = 2.0 * ((a - 1.0) - (a + 1.0) * cosw) / a0;
    mA2 = ((a + 1.0) - (a - 1.0) * cosw - 2.0 * sqrtA * alpha) / a0;
  }

  void SetHighPass(double sampleRate, double frequency, double q)
  {
    const double w0 = 2.0 * kPi * frequency / sampleRate;
    const double cosw = std::cos(w0);
    const double alpha = std::sin(w0) / (2.0 * q);
    const double a0 = 1.0 + alpha;

    mB0 = (1.0 + cosw) * 0.5 / a0;
    mB1 = -(1.0 + cosw) / a0;
    mB2 = (1.0 + cosw) * 0.5 / a0;
    mA1 = -2.0 * cosw / a0;
    mA2 = (1.0 - alpha) / a0;
  }

  void Reset() { mZ1 = mZ2 = 0.0; }

  double Process(double input)
  {
    const double output = mB0 * input + mZ1;
    mZ1 = mB1 * input - mA1 * output + mZ2;
    mZ2 = mB2 * input - mA2 * output;
    return output;
  }

private:
  static constexpr double kPi = 3.14159265358979323846;

  double mB0 = 1.0;
  double mB1 = 0.0;
  double mB2 = 0.0;
  double mA1 = 0.0;
  double mA2 = 0.0;
  double mZ1 = 0.0;
  double mZ2 = 0.0;
};

/** K-weighting pair used by BS.1770-style integrated loudness. */
class KWeighting final
{
public:
  void Reset(double sampleRate)
  {
    mShelf.SetHighShelf(sampleRate, kShelfHz, kShelfGainDb);
    mHighPass.SetHighPass(sampleRate, kHighPassHz, kHighPassQ);
    mShelf.Reset();
    mHighPass.Reset();
  }

  double Process(double input) { return mHighPass.Process(mShelf.Process(input)); }

private:
  static constexpr double kShelfHz = 1681.97;
  static constexpr double kShelfGainDb = 4.0;
  static constexpr double kHighPassHz = 38.0;
  static constexpr double kHighPassQ = 0.5;

  Biquad mShelf;
  Biquad mHighPass;
};

/** Deterministic pink-ish noise with a fixed seed, scaled to a target RMS. */
inline std::vector<iplug::sample> MakeReference(double sampleRate, double targetRms,
                                                uint32_t seed = kReferenceSeedLeft)
{
  const int frames = std::max(1, static_cast<int>(std::lround(sampleRate * kReferenceSeconds)));
  std::vector<iplug::sample> noise(static_cast<size_t>(frames));

  uint32_t state = seed;
  double b0 = 0.0;
  double b1 = 0.0;
  double b2 = 0.0;
  double b3 = 0.0;
  double b4 = 0.0;
  double b5 = 0.0;
  double b6 = 0.0;
  double sum = 0.0;

  for (iplug::sample& value : noise)
  {
    state = state * 1664525u + 1013904223u;
    const double white = static_cast<double>(state >> 8) / 8388608.0 - 1.0;

    b0 = 0.99886 * b0 + white * 0.0555179;
    b1 = 0.99332 * b1 + white * 0.0750759;
    b2 = 0.96900 * b2 + white * 0.1538520;
    b3 = 0.86650 * b3 + white * 0.3104856;
    b4 = 0.55000 * b4 + white * 0.5329522;
    b5 = -0.7616 * b5 - white * 0.0168980;

    const double pink = (b0 + b1 + b2 + b3 + b4 + b5 + b6 + white * 0.5362) * 0.11;
    b6 = white * 0.115926;
    value = static_cast<iplug::sample>(pink);
    sum += pink * pink;
  }

  const double rms = std::sqrt(sum / static_cast<double>(frames));
  const double scale = rms > 1e-12 ? targetRms / rms : 0.0;

  for (iplug::sample& value : noise)
    value = static_cast<iplug::sample>(static_cast<double>(value) * scale);

  return noise;
}

/**
 * Deterministic stereo reference at \p targetRms per channel. When
 * \p decorrelated is false the mono reference is duplicated (the legacy mono
 * measurement); when true the two channels use independent pink sequences.
 */
inline std::pair<std::vector<iplug::sample>, std::vector<iplug::sample>> MakeStereoReference(
  double sampleRate, double targetRms, bool decorrelated = false)
{
  if (!decorrelated)
  {
    std::vector<iplug::sample> mono = MakeReference(sampleRate, targetRms);
    return {mono, mono};
  }

  return {MakeReference(sampleRate, targetRms, kReferenceSeedLeft),
          MakeReference(sampleRate, targetRms, kReferenceSeedRight)};
}

/** Gated integrated loudness of an L/R pair. Returns false when ungated. */
inline bool IntegratedLoudness(const std::vector<iplug::sample>& left,
                               const std::vector<iplug::sample>& right,
                               double sampleRate,
                               double& lufsOut)
{
  if (left.empty() || left.size() != right.size() || sampleRate <= 0.0)
    return false;

  KWeighting leftWeight;
  KWeighting rightWeight;
  leftWeight.Reset(sampleRate);
  rightWeight.Reset(sampleRate);

  // Filter the signal once. Running the K-weighting inside the sliding window
  // loop would filter overlapping samples repeatedly and advance the filter
  // state by a block per hop, biasing the integrated loudness.
  std::vector<double> weightedLeft(left.size());
  std::vector<double> weightedRight(right.size());

  for (size_t i = 0; i < left.size(); i++)
  {
    weightedLeft[i] = leftWeight.Process(static_cast<double>(left[i]));
    weightedRight[i] = rightWeight.Process(static_cast<double>(right[i]));
  }

  const int blockFrames = std::max(1, static_cast<int>(std::lround(sampleRate * 0.4)));
  const int hopFrames = std::max(1, static_cast<int>(std::lround(sampleRate * 0.1)));
  const int frameCount = static_cast<int>(left.size());

  std::vector<double> energies;
  std::vector<double> loudness;

  for (int start = 0; start + blockFrames <= frameCount; start += hopFrames)
  {
    double sum = 0.0;

    for (int i = start; i < start + blockFrames; i++)
    {
      const double l = weightedLeft[static_cast<size_t>(i)];
      const double r = weightedRight[static_cast<size_t>(i)];
      sum += l * l + r * r;
    }

    const double mean = sum / static_cast<double>(blockFrames);
    energies.push_back(mean);
    loudness.push_back(-0.691 + 10.0 * std::log10(std::max(mean, 1e-20)));
  }

  double absoluteSum = 0.0;
  int absoluteCount = 0;

  for (size_t i = 0; i < loudness.size(); i++)
  {
    if (loudness[i] > -70.0)
    {
      absoluteSum += energies[i];
      absoluteCount++;
    }
  }

  if (absoluteCount == 0 || absoluteSum <= 0.0)
    return false;

  const double ungated = -0.691 + 10.0 * std::log10(absoluteSum / static_cast<double>(absoluteCount));
  const double relativeGate = ungated - 10.0;

  double gatedSum = 0.0;
  int gatedCount = 0;

  for (size_t i = 0; i < loudness.size(); i++)
  {
    if (loudness[i] > -70.0 && loudness[i] > relativeGate)
    {
      gatedSum += energies[i];
      gatedCount++;
    }
  }

  if (gatedCount == 0 || gatedSum <= 0.0)
    return false;

  lufsOut = -0.691 + 10.0 * std::log10(gatedSum / static_cast<double>(gatedCount));
  return true;
}

/** 4x interpolated sample peak, in dBFS. */
inline double OversampledPeakDb(const std::vector<iplug::sample>& left,
                                const std::vector<iplug::sample>& right)
{
  double peak = 0.0;

  const auto consume = [&peak](iplug::sample a, iplug::sample b) {
    const double da = static_cast<double>(a);
    const double db = static_cast<double>(b);
    peak = std::max(peak, std::abs(da));

    for (int phase = 1; phase < 4; phase++)
    {
      const double t = static_cast<double>(phase) / 4.0;
      peak = std::max(peak, std::abs(da + (db - da) * t));
    }
  };

  for (size_t i = 0; i + 1 < left.size(); i++)
  {
    consume(left[i], left[i + 1]);
    consume(right[i], right[i + 1]);
  }

  if (!left.empty())
  {
    peak = std::max(peak, std::abs(static_cast<double>(left.back())));
    peak = std::max(peak, std::abs(static_cast<double>(right.back())));
  }

  return peak > 1e-12 ? 20.0 * std::log10(peak) : -300.0;
}

namespace detail
{
/**
 * Shared reverb-match render. \p processBlock receives one stereo input block
 * and writes the two wet outputs. The render is always 3 s of reference plus
 * the full fixed tail; the reference's two channels are either duplicated
 * (legacy mono) or independent (decorrelated stereo).
 */
template <typename ProcessFn, typename CancelledFn>
Result MeasureMatchGainImpl(double sampleRate, int blockSize, bool decorrelatedReference, ProcessFn processBlock,
                            CancelledFn isCancelled, double levelOffsetDb, double maxGainDb,
                            double peakCeilingDb)
{
  Result result;

  if (sampleRate <= 0.0 || blockSize <= 0)
    return result;

  const double targetRms = std::pow(10.0, kDefaultReferenceDb / 20.0);
  const auto referencePair = MakeStereoReference(sampleRate, targetRms, decorrelatedReference);
  const auto& referenceL = referencePair.first;
  const auto& referenceR = referencePair.second;
  const int refFrames = static_cast<int>(referenceL.size());
  // The tail is intentionally fixed: long reverb decays are always included.
  const int tailFrames = static_cast<int>(std::lround(sampleRate * kMaxTailSeconds));
  const int totalFrames = refFrames + tailFrames;

  std::vector<iplug::sample> wetL(static_cast<size_t>(totalFrames), iplug::sample(0));
  std::vector<iplug::sample> wetR(static_cast<size_t>(totalFrames), iplug::sample(0));
  std::vector<iplug::sample> inputL(static_cast<size_t>(blockSize), iplug::sample(0));
  std::vector<iplug::sample> inputR(static_cast<size_t>(blockSize), iplug::sample(0));

  int offset = 0;

  while (offset < totalFrames)
  {
    if (isCancelled())
      return result;

    const int frames = std::min(blockSize, totalFrames - offset);
    std::fill(inputL.begin(), inputL.begin() + frames, iplug::sample(0));
    std::fill(inputR.begin(), inputR.begin() + frames, iplug::sample(0));

    if (offset < refFrames)
    {
      const int count = std::min(refFrames - offset, frames);
      std::copy(referenceL.begin() + offset, referenceL.begin() + offset + count, inputL.begin());
      std::copy(referenceR.begin() + offset, referenceR.begin() + offset + count, inputR.begin());
    }

    processBlock(inputL.data(), inputR.data(), wetL.data() + offset, wetR.data() + offset, frames);
    offset += frames;
  }

  double referenceLufs = 0.0;
  double measuredLufs = 0.0;

  if (!IntegratedLoudness(referenceL, referenceR, sampleRate, referenceLufs) ||
      !IntegratedLoudness(wetL, wetR, sampleRate, measuredLufs))
  {
    return result;
  }

  double gainDb = referenceLufs + levelOffsetDb - measuredLufs;
  result.gainClamped = gainDb > maxGainDb || gainDb < -maxGainDb;
  gainDb = std::clamp(gainDb, -maxGainDb, maxGainDb);

  const double peakDb = OversampledPeakDb(wetL, wetR);
  const double headroom = peakDb + gainDb - peakCeilingDb;

  if (headroom > 0.0)
    gainDb -= headroom;

  result.valid = true;
  result.gainDb = gainDb;
  result.referenceLufs = referenceLufs;
  result.measuredLufs = measuredLufs;
  result.peakDb = peakDb + gainDb;
  return result;
}
} // namespace detail

/**
 * Measures the gain that places the convolved reverb at \p levelOffsetDb
 * relative to a mono reference duplicated to L/R.
 *
 * \p processBlock receives a mono reference block and writes the two outputs.
 * It must not write more than \p frames samples. \p isCancelled is polled at
 * each block so a stale load can stop early.
 */
template <typename ProcessFn, typename CancelledFn>
Result MeasureMatchGain(double sampleRate,
                        int blockSize,
                        ProcessFn processBlock,
                        CancelledFn isCancelled,
                        double levelOffsetDb = kDefaultLevelOffsetDb,
                        double maxGainDb = kDefaultMaxGainDb,
                        double peakCeilingDb = kDefaultPeakCeilingDb)
{
  std::vector<iplug::sample> monoInput(static_cast<size_t>(std::max(blockSize, 0)));

  const auto stereoProcess = [&](const iplug::sample* inputL, const iplug::sample* /*inputR*/,
                                 iplug::sample* outL, iplug::sample* outR, int frames) {
    std::copy(inputL, inputL + frames, monoInput.begin());
    processBlock(monoInput.data(), outL, outR, frames);
  };

  return detail::MeasureMatchGainImpl(sampleRate, blockSize, false, stereoProcess, isCancelled, levelOffsetDb,
                                      maxGainDb, peakCeilingDb);
}

/**
 * Stereo-input variant of MeasureMatchGain. \p processBlock receives
 * independent L/R reference blocks, so a true-stereo reverb matrix and L/R
 * imbalance are measured without assuming the channels are duplicates.
 *
 * \p decorrelatedReference chooses independent L/R noise. Pass false to keep
 * the legacy duplicated-mono reference while still using the stereo process
 * callback.
 */
template <typename ProcessFn, typename CancelledFn>
Result MeasureMatchGainStereo(double sampleRate,
                              int blockSize,
                              ProcessFn processBlock,
                              CancelledFn isCancelled,
                              bool decorrelatedReference = true,
                              double levelOffsetDb = kDefaultLevelOffsetDb,
                              double maxGainDb = kDefaultMaxGainDb,
                              double peakCeilingDb = kDefaultPeakCeilingDb)
{
  return detail::MeasureMatchGainImpl(sampleRate, blockSize, decorrelatedReference, processBlock, isCancelled,
                                      levelOffsetDb, maxGainDb, peakCeilingDb);
}
} // namespace ReverbNormalizer
