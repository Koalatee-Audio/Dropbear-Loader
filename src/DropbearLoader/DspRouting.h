#pragma once

// Routing layout, IR mix weights and widen-delay helpers.

#include <algorithm>
#include <array>
#include <cmath>

#include "IPlugConstants.h"

namespace DspUtils
{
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
} // namespace DspUtils
