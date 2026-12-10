#pragma once

#include <vector>

#include "DropbearConstants.h"
#include "IPlugConstants.h"
#include "ISender.h"

/**
 * Scratch buffers and meter senders owned by the audio thread. Grouped out of
 * the plugin shell so the class declaration stops mixing DSP plumbing with
 * parameters, presets and UI.
 */
struct AudioBuffers
{
  iplug::IPeakAvgSender<2> mInputMeterSender;
  iplug::IPeakAvgSender<2> mOutputMeterSender;

  std::vector<iplug::sample> mInput[Dropbear::kNumPaths];
  std::vector<iplug::sample> mBandBuffers[Dropbear::kNumBands][Dropbear::kNumPaths];
  std::vector<iplug::sample> mMix[Dropbear::kNumPaths];
  std::vector<iplug::sample> mDry[Dropbear::kNumPaths];
  std::vector<iplug::sample> mIRScratch[Dropbear::kNumIRSlots][Dropbear::kNumPaths];
  std::vector<iplug::sample> mReverbScratch[Dropbear::kNumPaths];
  // [pass][output]: pass 0 is driven by final L, pass 1 by final R.
  std::vector<iplug::sample> mReverbStereoWet[2][2];
  // Linked L/R/C detector input built from the raw paths before input gain.
  std::vector<iplug::sample> mGateSidechain;
  // Two contiguous channel blocks [L...][R...] for IPeakAvgSender<2>. In mono
  // routing the same signal is copied to both blocks.
  std::vector<iplug::sample> mInputMeterBuffer;
  std::vector<iplug::sample> mOutputMeterBuffer;
};
