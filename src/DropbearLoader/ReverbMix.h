#pragma once

#include "DspUtils.h"
#include "ReverbStage.h"

/**
 * Shared true-stereo reverb mixing used by both the audio stage and the offline
 * reverb measurements.
 *
 * A true-stereo 2x2 convolution produces four pass outputs: pass 0 is the left
 * input through the matrix, pass 1 is the right input. Each pass owns its own
 * HP/LP bank, and every filter runs exactly once before the four outputs are
 * summed into the final stereo pair.
 */
namespace ReverbMix
{
inline void MixTrueStereoPasses(ReverbStage filters[2][2],
                                iplug::sample* pass0L,
                                iplug::sample* pass0R,
                                iplug::sample* pass1L,
                                iplug::sample* pass1R,
                                iplug::sample* outL,
                                iplug::sample* outR,
                                int frames)
{
  if (frames <= 0 || pass0L == nullptr || pass0R == nullptr || pass1L == nullptr || pass1R == nullptr ||
      outL == nullptr || outR == nullptr)
    return;

  filters[0][0].Process(pass0L, frames);
  filters[0][1].Process(pass0R, frames);
  filters[1][0].Process(pass1L, frames);
  filters[1][1].Process(pass1R, frames);

  DspUtils::SumTrueStereoIR(outL, outR, pass0L, pass0R, pass1L, pass1R, frames);
}
} // namespace ReverbMix
