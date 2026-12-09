#pragma once

#include "DropbearLoader.h"

#include <array>

/**
 * Parameter-index tables and tiny DSP helpers shared by the plugin core and
 * the split translation units (matching, FX, presets). Keeping them inline in
 * one header is what lets those TUs stay separate without duplicating the
 * band/parameter mapping.
 */

inline const int kMuteParams[3] = {kLowMute, kMidMute, kHighMute};
inline const int kSoloParams[3] = {kLowSolo, kMidSolo, kHighSolo};
inline const int kIRBypassParams[3] = {kLowIRBypass, kMidIRBypass, kHighIRBypass};
inline const int kEqParams[3][3] = {
  {kEqLow, kEqMid, kEqHigh},
  {kMidEqLow, kMidEqMid, kMidEqHigh},
  {kHighEqLow, kHighEqMid, kHighEqHigh},
};
inline const int kLevelParams[3] = {kLowLevel, kMidLevel, kHighLevel};
inline const int kDriveParams[3] = {kLowDrive, kMidDrive, kHighDrive};

// Neutral button fill shared by the editor chrome and the offline match UI.
inline const IColor kButtonOffColor(255, 52, 57, 66);

// A block participates in the current topology when its index is at or below
// the active block count: the split mode in SPLIT, the amp count in AMP.
inline bool IsBlockActive(int block, bool ampMode, int ampCountIndex, int splitMode)
{
  const int active = DspUtils::ResolveRoutingLayout(ampMode, ampCountIndex, splitMode, false).activeBlocks - 1;
  return block >= 0 && block < BandSplitter::kNumBands && block <= active;
}

inline void ScaleBlock(iplug::sample* buffer, int nFrames, iplug::sample gain)
{
  if (gain == static_cast<iplug::sample>(1.0))
    return;

  for (int i = 0; i < nFrames; i++)
    buffer[i] *= gain;
}
