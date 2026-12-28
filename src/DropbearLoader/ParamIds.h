#pragma once

/**
 * Parameter IDs for the plugin's exposed parameters.
 *
 * Kept outside the plugin shell so detail headers and state code can name a
 * parameter without including DropbearLoader.h. Append-only: the IDs are fixed
 * by the current state format, so inserting or reordering an entry requires a
 * kStateVersion bump in StateFormat.h.
 */
enum EParams
{
  kInputGain = 0,
  kLowSplit,
  kHighSplit,
  kLowLevel,
  kMidLevel,
  kHighLevel,
  kOutputGain,
  // Parameter IDs are fixed by the current state format; changing this enum
  // requires a kStateVersion bump.
  kGateEnable,
  kGateThreshold,
  kLowMute,
  kMidMute,
  kHighMute,
  kLowSolo,
  kMidSolo,
  kHighSolo,
  // One global model-size switch for all three NAM blocks. LITE uses NAM
  // slimming on models that support it; there is no per-block variant, so a
  // preset can never carry a mixed FULL/LITE state.
  kNamLite,
  // NAM gain matching. The model EQ is always active and transparent at 0 dB.
  kNamGainMatch,
  // Original EQ parameters. These now control the low band only.
  kEqLow,
  kEqMid,
  kEqHigh,
  // Shared cabinet IR stage: input/output trim, A/B blend and automatic gain
  // matching. The reverb has its own independent match flag below.
  kSharedIRIn,
  kSharedIROut,
  kSharedIRMix,
  kIRGainMatch,
  // Per-band bypass of the shared IR stage.
  kLowIRBypass,
  kMidIRBypass,
  kHighIRBypass,
  // EQ for the mid and high bands, appended to keep the original IDs stable.
  kMidEqLow,
  kMidEqMid,
  kMidEqHigh,
  kHighEqLow,
  kHighEqMid,
  kHighEqHigh,
  // Re-applies each band's split filter after its model.
  kPostFilter,
  // Split topology: 0 = no split (1 NAM block), 1 = low / mid+high (2 NAM
  // blocks), 2 = low / mid / high (3 NAM blocks). Appended last.
  kSplitMode,
  // Gain into each band's NAM model, so one capture can be driven harder
  // without changing the other bands. Appended after the split mode.
  kLowDrive,
  kMidDrive,
  kHighDrive,
  // Global noise-gate timing.
  kGateAttack,
  kGateCloseFade,
  kGateDetectSmooth,
  kGateHold,
  kGateHysteresis,
  // Routing and per-side IR blending. Both routing switches default to mono,
  // so the original render is unchanged until the user opts in.
  kInputStereoMode,
  kOutputStereoMode,
  kIRMixLeft,
  kIRMixRight,
  // Manual per-slot cabinet IR trims, applied after CAB MATCH.
  kIRALevel,
  kIRBLevel,
  // Crossover alignment: 0 = BW2, 1 = LR2, 2 = LR4 (default).
  kCrossoverAlign,
  // Routing mode. In SPLIT mode kSplitMode still selects 1-3 frequency bands;
  // in AMP mode kAmpCount selects 1-3 full-range parallel amp blocks.
  kAmpModeEnabled,
  kAmpCount,
  // IR A/B mix for the centre amp in three-amp mode.
  kIRMixCenter,
  // Set once the first-entry per-amp IR mixes have been applied, so later mode
  // switches never overwrite user edits.
  kAmpMixInitialized,
  // Mono-input stereo widening. The delay runs just before the shared IR stage;
  // 0 ms is not a valid selection, so the separate enable flag controls bypass.
  kWidenEnable,
  kWidenDelayMs,
  // Final reverb IR: dB wet send and a simple post-convolution tone shelf pair.
  kReverbLevelDb,
  kReverbIRLowPassHz,
  kReverbIRHighPassHz,
  // Manual trim after automatic reverb matching, plus the match enable flag.
  kReverbTrimDb,
  kReverbMatchEnable,
  // Tempo. In plugin builds the DAW BPM is used; in standalone the value is
  // editable in the footer. Future time-based effects read CurrentBpm().
  kBpm,
  kNumParams
};
