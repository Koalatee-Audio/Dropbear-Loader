#pragma once

#include "DropbearLoader.h"

#include <algorithm>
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

// Block names used by panel headers and dialog titles. Inactive panels are
// handled separately by BlockHeaderTitle() so they read simply "DISABLED".
inline const char* BandTitle(int band, int splitMode)
{
  static const char* const titles[3][3] = {
    {"FULL RANGE", "MID", "HIGH"},
    {"LOW", "MID + HIGH", "HIGH"},
    {"LOW", "MID", "HIGH"},
  };

  if (band < 0 || band >= 3 || splitMode < 0 || splitMode > 2)
    return "";

  return titles[splitMode][band];
}

inline const char* BlockTitle(int block, bool ampMode, int ampCountIndex, int splitMode)
{
  if (ampMode)
  {
    // AMP count 0 -> one centre/full-range block; 1 -> L/R pair; 2 -> L/C/R.
    static const char* const ampTitles[3][3] = {
      {"CENTER", "AMP 2", "AMP 3"},
      {"LEFT", "RIGHT", "AMP 3"},
      {"LEFT", "CENTER", "RIGHT"},
    };

    if (block < 0 || block >= 3)
      return "";

    return ampTitles[std::clamp(ampCountIndex, 0, 2)][block];
  }

  return BandTitle(block, splitMode);
}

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

/**
 * Model -> gain -> NAM EQ -> optional post filter, in the exact order the live
 * path uses. Both ProcessBlock and the offline auto-level render call this so
 * the stages cannot drift apart. Drive and output level stay with the caller.
 *
 * \p applyNamGain runs between the model and the EQ (a smoothed gain live, a
 * plain scale offline). \p setEqGains is false when the caller already updated
 * the EQ coefficients for this block.
 */
template <typename ApplyNamGain>
inline void ProcessBandModelStage(iplug::sample* buffer, int nFrames, NamChain& model, ToneEq& eq,
                                  BandSplitter* pSplitter, int block, bool hasModel, bool postFilter,
                                  ApplyNamGain&& applyNamGain, double eqLowDb, double eqMidDb, double eqHighDb,
                                  bool setEqGains)
{
  if (hasModel)
    model.ProcessModel(buffer, nFrames);

  applyNamGain();

  if (hasModel)
  {
    if (setEqGains)
      eq.SetGains(eqLowDb, eqMidDb, eqHighDb);

    eq.Process(buffer, nFrames);
  }

  if (postFilter && pSplitter != nullptr)
    pSplitter->ProcessPostFilter(block, buffer, buffer, nFrames);
}
