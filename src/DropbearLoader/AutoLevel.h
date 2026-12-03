#pragma once

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

#include "IPlugConstants.h"
#include "ModelSweep.h"
#include "ReverbNormalizer.h"

/**
 * Offline measurement scaffolding for the per-section auto-level buttons.
 *
 * OUTPUT MATCH measures one file at a time and stores a gain. Auto level
 * instead renders a section twice with the same test signal: once with the
 * current settings and once with the section's default settings, then moves
 * the section's output dial by the measured difference. Band and IR sections
 * use the training sweep (power ratio); the reverb section uses the pink-noise
 * reference with gated loudness, and the whole chain uses stereo pink noise
 * with total broadband power.
 *
 * Everything here runs on the matching thread, like the existing match jobs.
 */
namespace AutoLevel
{
/** Silence rendered after the sweep, matching DspUtils::MeasureSweepGain. */
constexpr double kSweepTailSeconds = 0.25;

enum class RenderStatus
{
  Ok,
  Interrupted,
  Invalid
};

/**
 * Runs the training sweep (plus a silent tail) through \p processFn in place
 * and accumulates the output power. \p isCancelled is polled once per block so
 * a superseded job never touches published state.
 */
template <typename ProcessFn, typename CancelledFn>
RenderStatus RenderSweepPower(double sampleRate, int blockSize, ProcessFn processFn, CancelledFn isCancelled,
                              double& outPower)
{
  outPower = 0.0;

  if (sampleRate <= 0.0 || blockSize <= 0)
    return RenderStatus::Invalid;

  ModelSweep sweep(sampleRate, blockSize);
  std::vector<iplug::sample> buffer(static_cast<size_t>(blockSize), iplug::sample(0));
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

    processFn(buffer.data(), frames);

    for (int i = 0; i < frames; i++)
      outPower += static_cast<double>(buffer[i]) * static_cast<double>(buffer[i]);
  }

  if (!interrupted)
  {
    const int tailBlocks = std::max(1, static_cast<int>(std::lround(kSweepTailSeconds * sampleRate / blockSize)));

    for (int block = 0; block < tailBlocks; block++)
    {
      if (isCancelled())
      {
        interrupted = true;
        break;
      }

      std::fill(buffer.begin(), buffer.end(), iplug::sample(0));
      processFn(buffer.data(), blockSize);

      for (int i = 0; i < blockSize; i++)
        outPower += static_cast<double>(buffer[i]) * static_cast<double>(buffer[i]);
    }
  }

  if (interrupted)
    return RenderStatus::Interrupted;

  if (!(outPower > 0.0))
    return RenderStatus::Invalid;

  return RenderStatus::Ok;
}

/**
 * Renders the sweep twice and returns 10*log10(reference power / current
 * power) in dB, clamped to \p maxDb. \p resetFn(isReference) puts the section's
 * private DSP into a clean state before each pass; \p processFn receives the
 * same flag per block so it can apply the matching configuration.
 */
template <typename ResetFn, typename ProcessFn, typename CancelledFn>
RenderStatus MeasureSweepRelativeDb(double sampleRate, int blockSize, double maxDb, ResetFn resetFn,
                                    ProcessFn processFn, CancelledFn isCancelled, double& relativeDbOut)
{
  double currentPower = 0.0;
  double referencePower = 0.0;

  resetFn(false);

  const RenderStatus currentStatus = RenderSweepPower(
    sampleRate, blockSize,
    [&processFn](iplug::sample* buffer, int frames) { processFn(buffer, frames, false); }, isCancelled, currentPower);

  if (currentStatus != RenderStatus::Ok)
    return currentStatus;

  resetFn(true);

  const RenderStatus referenceStatus = RenderSweepPower(
    sampleRate, blockSize,
    [&processFn](iplug::sample* buffer, int frames) { processFn(buffer, frames, true); }, isCancelled,
    referencePower);

  if (referenceStatus != RenderStatus::Ok)
    return referenceStatus;

  const double relativeDb = 10.0 * std::log10(referencePower / currentPower);

  if (!std::isfinite(relativeDb))
    return RenderStatus::Invalid;

  relativeDbOut = std::clamp(relativeDb, -maxDb, maxDb);
  return RenderStatus::Ok;
}

/**
 * Runs the training sweep (plus a silent tail) through a stereo \p processFn
 * and accumulates the total L/R output power. \p processFn reads the sweep
 * from \p input and writes \p frames samples to the two output buffers.
 */
template <typename ProcessFn, typename CancelledFn>
RenderStatus RenderSweepStereoPower(double sampleRate, int blockSize, ProcessFn processFn, CancelledFn isCancelled,
                                    double& outPower)
{
  outPower = 0.0;

  if (sampleRate <= 0.0 || blockSize <= 0)
    return RenderStatus::Invalid;

  ModelSweep sweep(sampleRate, blockSize);
  std::vector<iplug::sample> input(static_cast<size_t>(blockSize), iplug::sample(0));
  std::vector<iplug::sample> left(static_cast<size_t>(blockSize), iplug::sample(0));
  std::vector<iplug::sample> right(static_cast<size_t>(blockSize), iplug::sample(0));
  bool interrupted = false;

  const auto consumeFrames = [&](int frames) {
    for (int i = 0; i < frames; i++)
    {
      outPower += static_cast<double>(left[static_cast<size_t>(i)]) * static_cast<double>(left[static_cast<size_t>(i)]);
      outPower += static_cast<double>(right[static_cast<size_t>(i)]) * static_cast<double>(right[static_cast<size_t>(i)]);
    }
  };

  for (;;)
  {
    if (isCancelled())
    {
      interrupted = true;
      break;
    }

    const int frames = sweep.Next(input.data(), blockSize);

    if (frames <= 0)
      break;

    processFn(input.data(), frames, left.data(), right.data());
    consumeFrames(frames);
  }

  if (!interrupted)
  {
    const int tailBlocks = std::max(1, static_cast<int>(std::lround(kSweepTailSeconds * sampleRate / blockSize)));

    for (int block = 0; block < tailBlocks; block++)
    {
      if (isCancelled())
      {
        interrupted = true;
        break;
      }

      std::fill(input.begin(), input.end(), iplug::sample(0));
      processFn(input.data(), blockSize, left.data(), right.data());
      consumeFrames(blockSize);
    }
  }

  if (interrupted)
    return RenderStatus::Interrupted;

  if (!(outPower > 0.0))
    return RenderStatus::Invalid;

  return RenderStatus::Ok;
}

/**
 * Stereo version of MeasureSweepRelativeDb: renders the sweep twice through
 * \p processFn (a \p reference flag selects the configuration) and returns
 * 10*log10(reference power / current power) in dB, clamped to \p maxDb.
 */
template <typename ResetFn, typename ProcessFn, typename CancelledFn>
RenderStatus MeasureSweepStereoRelativeDb(double sampleRate, int blockSize, double maxDb, ResetFn resetFn,
                                          ProcessFn processFn, CancelledFn isCancelled, double& relativeDbOut)
{
  double currentPower = 0.0;
  double referencePower = 0.0;

  resetFn(false);

  const RenderStatus currentStatus = RenderSweepStereoPower(
    sampleRate, blockSize,
    [&processFn](const iplug::sample* input, int frames, iplug::sample* outL, iplug::sample* outR) {
      processFn(input, frames, outL, outR, false);
    },
    isCancelled, currentPower);

  if (currentStatus != RenderStatus::Ok)
    return currentStatus;

  resetFn(true);

  const RenderStatus referenceStatus = RenderSweepStereoPower(
    sampleRate, blockSize,
    [&processFn](const iplug::sample* input, int frames, iplug::sample* outL, iplug::sample* outR) {
      processFn(input, frames, outL, outR, true);
    },
    isCancelled, referencePower);

  if (referenceStatus != RenderStatus::Ok)
    return referenceStatus;

  const double relativeDb = 10.0 * std::log10(referencePower / currentPower);

  if (!std::isfinite(relativeDb))
    return RenderStatus::Invalid;

  relativeDbOut = std::clamp(relativeDb, -maxDb, maxDb);
  return RenderStatus::Ok;
}

/**
 * Deterministic stereo pink reference at the requested RMS. The default is the
 * mono reference duplicated to L/R; \p decorrelated uses independent channels
 * so stereo decorrelation and L/R imbalance can be measured.
 */
inline std::pair<std::vector<iplug::sample>, std::vector<iplug::sample>> MakeStereoReference(
  double sampleRate, double referenceRmsDb = ReverbNormalizer::kDefaultReferenceDb,
  bool decorrelated = false)
{
  const double targetRms = std::pow(10.0, referenceRmsDb / 20.0);
  return ReverbNormalizer::MakeStereoReference(sampleRate, targetRms, decorrelated);
}

/**
 * Reference seen by the IN meter, before any chain processing or INPUT gain.
 * Mono-input routing averages the host inputs and duplicates that average to
 * both meter bars; stereo routing keeps the two channels separate. Using the
 * same routing for the power target prevents a decorrelated measurement source
 * from making a transparent mono chain appear 3 dB quiet.
 */
inline std::pair<std::vector<iplug::sample>, std::vector<iplug::sample>> MakeInputMeterReference(
  const std::pair<std::vector<iplug::sample>, std::vector<iplug::sample>>& reference, bool inputStereo)
{
  if (inputStereo || reference.first.size() != reference.second.size())
    return reference;

  std::vector<iplug::sample> mono(reference.first.size());

  for (size_t i = 0; i < mono.size(); i++)
  {
    mono[i] = static_cast<iplug::sample>(
      (static_cast<double>(reference.first[i]) + static_cast<double>(reference.second[i])) * 0.5);
  }

  return {mono, mono};
}

/**
 * RMS level at which the pink reference's sample peak reaches \p peakDb. The
 * reference generator is deterministic, so this maps a peak target (the IN
 * meter's reference) onto the render's drive level without sampling live
 * input. \p decorrelated must match the reference used by the render so the
 * peak is measured across both independent channels. \p inputStereo applies
 * the same mono averaging as the IN meter before measuring that peak.
 */
inline double ReferenceRmsForPeakDb(double sampleRate, double peakDb, bool decorrelated = false,
                                    bool inputStereo = true)
{
  const auto reference = MakeStereoReference(sampleRate, ReverbNormalizer::kDefaultReferenceDb, decorrelated);
  const auto meterReference = MakeInputMeterReference(reference, inputStereo);
  double peak = 0.0;

  for (iplug::sample value : meterReference.first)
    peak = std::max(peak, std::abs(static_cast<double>(value)));

  for (iplug::sample value : meterReference.second)
    peak = std::max(peak, std::abs(static_cast<double>(value)));

  if (!(peak > 1e-12))
    return ReverbNormalizer::kDefaultReferenceDb;

  return ReverbNormalizer::kDefaultReferenceDb + peakDb - 20.0 * std::log10(peak);
}

/**
 * Renders a stereo pink reference (plus a silent tail of \p tailSeconds, at
 * least the reverb matcher's minimum) through \p processFn into full L/R
 * waveforms. \p referenceRmsDb selects each channel's RMS level, so a
 * non-linear chain can be measured at its actual operating level instead of the
 * fixed match reference. \p decorrelated selects independent L/R noise; false
 * duplicates the mono reference.
 *
 * \p processFn receives one stereo input block and writes \p frames samples at
 * the two output offsets.
 */
template <typename ProcessFn, typename CancelledFn>
RenderStatus RenderPinkStereoInputs(double sampleRate, int blockSize, double tailSeconds, double referenceRmsDb,
                                    bool decorrelated, ProcessFn processFn, CancelledFn isCancelled,
                                    std::vector<iplug::sample>& outL, std::vector<iplug::sample>& outR)
{
  outL.clear();
  outR.clear();

  if (sampleRate <= 0.0 || blockSize <= 0)
    return RenderStatus::Invalid;

  auto reference = MakeStereoReference(sampleRate, referenceRmsDb, decorrelated);
  const int refFrames = static_cast<int>(reference.first.size());

  const int minTailFrames = static_cast<int>(std::lround(ReverbNormalizer::kMinTailSeconds * sampleRate));
  const int tailFrames = std::max(minTailFrames, static_cast<int>(std::lround(std::max(tailSeconds, 0.0) * sampleRate)));
  const int totalFrames = refFrames + tailFrames;

  outL.assign(static_cast<size_t>(totalFrames), iplug::sample(0));
  outR.assign(static_cast<size_t>(totalFrames), iplug::sample(0));

  std::vector<iplug::sample> inputL(static_cast<size_t>(blockSize), iplug::sample(0));
  std::vector<iplug::sample> inputR(static_cast<size_t>(blockSize), iplug::sample(0));

  int offset = 0;

  while (offset < totalFrames)
  {
    if (isCancelled())
    {
      outL.clear();
      outR.clear();
      return RenderStatus::Interrupted;
    }

    const int frames = std::min(blockSize, totalFrames - offset);
    std::fill(inputL.begin(), inputL.begin() + frames, iplug::sample(0));
    std::fill(inputR.begin(), inputR.begin() + frames, iplug::sample(0));

    if (offset < refFrames)
    {
      const int count = std::min(refFrames - offset, frames);
      std::copy(reference.first.begin() + offset, reference.first.begin() + offset + count, inputL.begin());
      std::copy(reference.second.begin() + offset, reference.second.begin() + offset + count, inputR.begin());
    }

    processFn(inputL.data(), inputR.data(), outL.data() + offset, outR.data() + offset, frames);
    offset += frames;
  }

  return RenderStatus::Ok;
}

/**
 * Legacy mono-input pink render: the mono reference is duplicated to L/R and
 * \p processFn receives only the left input block.
 */
template <typename ProcessFn, typename CancelledFn>
RenderStatus RenderPinkStereo(double sampleRate, int blockSize, double tailSeconds, double referenceRmsDb,
                              ProcessFn processFn, CancelledFn isCancelled, std::vector<iplug::sample>& outL,
                              std::vector<iplug::sample>& outR)
{
  return RenderPinkStereoInputs(
    sampleRate, blockSize, tailSeconds, referenceRmsDb, false,
    [&](const iplug::sample* inputL, const iplug::sample* /*inputR*/, iplug::sample* renderL,
        iplug::sample* renderR, int frames) { processFn(inputL, renderL, renderR, frames); },
    isCancelled, outL, outR);
}

/** Total L/R sample energy; mismatched or empty channels have no power. */
inline double StereoPower(const std::vector<iplug::sample>& left, const std::vector<iplug::sample>& right)
{
  if (left.empty() || left.size() != right.size())
    return 0.0;

  double power = 0.0;

  for (size_t i = 0; i < left.size(); i++)
  {
    const double l = static_cast<double>(left[i]);
    const double r = static_cast<double>(right[i]);
    power += l * l + r * r;
  }

  return power;
}

/**
 * Broadband correction that restores the reference's total L/R energy. The
 * rendered channels may include a decay tail: every rendered sample counts,
 * while the finite reference remains the normalization target.
 */
inline bool PowerCorrectionDb(const std::vector<iplug::sample>& currentL,
                              const std::vector<iplug::sample>& currentR,
                              const std::vector<iplug::sample>& referenceL,
                              const std::vector<iplug::sample>& referenceR,
                              double& correctionDbOut)
{
  const double referencePower = StereoPower(referenceL, referenceR);
  const double currentPower = StereoPower(currentL, currentR);

  if (!(referencePower > 0.0) || !(currentPower > 0.0))
    return false;

  const double correctionDb = 10.0 * std::log10(referencePower / currentPower);

  if (!std::isfinite(correctionDb))
    return false;

  correctionDbOut = correctionDb;
  return true;
}

/**
 * Gated-loudness difference between two renders: reference minus current, in
 * dB. False when either render is ungated (too quiet or empty).
 */
inline bool LufsDeltaDb(const std::vector<iplug::sample>& currentL,
                        const std::vector<iplug::sample>& currentR,
                        const std::vector<iplug::sample>& referenceL,
                        const std::vector<iplug::sample>& referenceR,
                        double sampleRate,
                        double& deltaDbOut)
{
  double currentLufs = 0.0;
  double referenceLufs = 0.0;

  if (!ReverbNormalizer::IntegratedLoudness(currentL, currentR, sampleRate, currentLufs) ||
      !ReverbNormalizer::IntegratedLoudness(referenceL, referenceR, sampleRate, referenceLufs))
    return false;

  const double deltaDb = referenceLufs - currentLufs;

  if (!std::isfinite(deltaDb))
    return false;

  deltaDbOut = deltaDb;
  return true;
}
} // namespace AutoLevel
