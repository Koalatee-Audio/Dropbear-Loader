#pragma once

/**
 * Control tags for the editor layout and its update methods.
 *
 * Kept outside the plugin shell so UI headers can reference tag identity
 * without including DropbearLoader.h. Values are append-only: never renumber
 * an existing tag, because attached controls and saved layout code rely on it.
 */
enum ECtrlTags
{
  kCtrlLowModelLabel = 100,
  kCtrlMidModelLabel,
  kCtrlHighModelLabel,
  kCtrlInputMeter,
  kCtrlOutputMeter,
  kCtrlSharedIRLabelA,
  kCtrlSharedIRLabelB,
  kCtrlLowHeader,
  kCtrlMidHeader,
  kCtrlHighHeader,
  kCtrlStatusReadout,
  kCtrlLowLoad,
  kCtrlMidLoad,
  kCtrlHighLoad,
  kCtrlLowPrev,
  kCtrlMidPrev,
  kCtrlHighPrev,
  kCtrlLowNext,
  kCtrlMidNext,
  kCtrlHighNext,
  kCtrlSharedIRLoadA,
  kCtrlSharedIRLoadB,
  kCtrlSharedIRPrevA,
  kCtrlSharedIRPrevB,
  kCtrlSharedIRNextA,
  kCtrlSharedIRNextB,
  // Settings cog beside each band's NAM file controls.
  kCtrlLowNamSettings,
  kCtrlMidNamSettings,
  kCtrlHighNamSettings,
  // Gate split button in the top row.
  kCtrlGateSettings,
  // Mono/stereo toggle under INPUT; OUTPUT mode + widening split button.
  kCtrlInputMode,
  kCtrlOutputMode,
  // Reserved: widening is now two segments of kCtrlOutputMode, but keeping
  // these values avoids shifting the tags that follow.
  kCtrlWidenEnable,
  kCtrlWidenValue,
  // Main-screen footer split controls.
  kCtrlFooterSplitMethod,
  kCtrlFooterMatch,
  // Icon button between a band's file strip and settings cog: unload its model.
  kCtrlLowUnload,
  kCtrlMidUnload,
  kCtrlHighUnload,
  // Icon buttons replacing the text CLEAR buttons on the shared IR slots.
  kCtrlSharedIRClearA,
  kCtrlSharedIRClearB,
  // Final reverb IR file strip in its own block below the shared IRs.
  kCtrlReverbLabel,
  kCtrlReverbPrev,
  kCtrlReverbLoad,
  kCtrlReverbNext,
  kCtrlReverbClear,
  // Top-centre preset header: the arrows and browser name are one grouped
  // control. The arrow tags stay reserved so later control tags do not shift.
  kCtrlPresetPrev,
  kCtrlPresetName,
  kCtrlPresetNext,
  kCtrlPresetSave,
  kCtrlPresetCopy,
  kCtrlPresetDelete,
  kCtrlPresetManager,
  kCtrlPresetSaveCopy,
  kCtrlPresetRename,
  kCtrlPresetCreateFolder,
  // Standalone-only header cog for audio settings.
  kCtrlAppSettings,
  // Auto-level icon buttons: three per-block OUT LEVELs, the shared IR OUT,
  // the reverb wet send and the main OUTPUT knob.
  kCtrlAutoLowLevel,
  kCtrlAutoMidLevel,
  kCtrlAutoHighLevel,
  kCtrlAutoIROut,
  kCtrlAutoReverbOut,
  kCtrlAutoOutput,
  // Header preset actions. Appended so the existing tag values stay put; the
  // kCtrlPresetRename is the rename dialog's tag, not this button's.
  kCtrlPresetNew,
  kCtrlPresetReset,
  kCtrlPresetRenameButton,
  // Library browser entry point and the popup layers themselves.
  kCtrlLibraryButton,
  kCtrlLibraryManager,
  kCtrlLibraryDetails
};
