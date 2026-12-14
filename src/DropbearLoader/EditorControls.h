#pragma once

// Editor-owned controls and UI-only state. Inherited by DropbearLoader so the
// plugin class stays a shell instead of mixing parameters, DSP, presets and UI.

#include <atomic>
#include <chrono>
#include <filesystem>
#include <string>
#include <vector>

#include "DropbearConstants.h"
#include "FxChainController.h" // FxChainScope
#include "IGraphicsStructs.h"
#include "PresetList.h"
#include "UiListingCache.h"
#include "wdlstring.h"

namespace iplug
{
namespace igraphics
{
class IControl;
} // namespace igraphics
} // namespace iplug

class ActionButtonControl;
class BpmControl;
class FxChainGainControl;
class FxEffectPickerPopupControl;
class FxPedalBoardControl;
class LibraryBrowserPopupControl;
class LibraryDetailsPopupControl;
class OutputWidenSplitControl;
class PresetCreateFolderPopupControl;
class PresetManagerPopupControl;
class PresetNavControl;
class PresetRenamePopupControl;
class PresetSaveCopyPopupControl;
class SettingsPopupControl;
class SplitButtonControl;

struct EditorControls
{
  ActionButtonControl* mAutoLevelButtons[Dropbear::kNumAutoLevelSlots] = {nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr};

  // Short-lived directory listings shared by the label refresh, the prev/next
  // steppers and the preset browser. UI thread only; logically const.
  mutable ListingCache<WDL_String> mFileListCache;
  mutable ListingCache<std::string> mPresetListCache;
  mutable ListingCache<std::string> mPresetFolderCache;
  mutable ListingCache<PresetItem> mAllPresetCache;

  // OnParamChange() may run on the audio thread; UI availability changes are
  // applied later from OnIdle().
  std::atomic<bool> mNeedsRoutingUiUpdate{false};
  // Pending editor resize (window/host pixels), applied from OnIdle once no
  // control is captured.
  bool mPendingWindowResize = false;
  int mPendingWindowWidth = 0;
  int mPendingWindowHeight = 0;

  // Tracks the last routing/gate state reflected in the UI (UI thread).
  int mLastSplitMode = -1;
  int mLastAmpMode = -1;
  int mLastAmpCount = -1;
  int mLastGateEnabled = -1;
  int mLastInputMode = -1;
  int mLastOutputMode = -1;

  // A single FX pedal-board popup is shared by all chain targets; opening a
  // cog rebinds its callbacks to that chain group.
  SettingsPopupControl* mFxChainPopup = nullptr;
  FxPedalBoardControl* mFxBoard = nullptr;
  FxChainGainControl* mFxChainGainControl = nullptr;
  // Chain group currently shown by the shared pedal-board popup.
  FxChainScope mFxChainScope = FxChainScope::BlockPost;
  int mFxChainBand = 0;
  // Extra modal opened by the board's + slots; attached last so it draws above
  // the pedal board (and its backdrop covers the editor).
  FxEffectPickerPopupControl* mFxAddPopup = nullptr;
  BpmControl* mBpmControl = nullptr;
  std::atomic<double> mCurrentBpm{120.0};

  SplitButtonControl* mBlockPreFxButtons[Dropbear::kNumBands] = {nullptr, nullptr, nullptr};
  SplitButtonControl* mBlockPostFxButtons[Dropbear::kNumBands] = {nullptr, nullptr, nullptr};
  SplitButtonControl* mGlobalPreFxButton = nullptr;
  SplitButtonControl* mGlobalPostFxButton = nullptr;
  SettingsPopupControl* mNamPopups[Dropbear::kNumBands] = {nullptr, nullptr, nullptr};
  SettingsPopupControl* mGatePopup = nullptr;
  // Mix dial span inside the CAB panel, shared by the layout and
  // UpdateRoutingUi() so every routing mode lines up.
  iplug::igraphics::IRECT mIRMixSpan;
  // Children of popup layers: IGraphics::DisableControl() only walks top-level
  // controls, so keep pointers for direct dimming/hiding.
  iplug::igraphics::IControl* mGlobalIRMixControl = nullptr;
  iplug::igraphics::IControl* mIRMixLeftControl = nullptr;
  iplug::igraphics::IControl* mIRMixRightControl = nullptr;
  iplug::igraphics::IControl* mIRMixCenterControl = nullptr;
  iplug::igraphics::IControl* mSplitModeControl = nullptr;
  iplug::igraphics::IControl* mAmpCountControl = nullptr;
  iplug::igraphics::IControl* mAmpModeControl = nullptr;
  iplug::igraphics::IControl* mIRLevelControls[Dropbear::kNumIRSlots] = {nullptr, nullptr};
  iplug::igraphics::IControl* mReverbLevelControl = nullptr;
  iplug::igraphics::IControl* mReverbTrimControl = nullptr;
  iplug::igraphics::IControl* mReverbLowPassControl = nullptr;
  iplug::igraphics::IControl* mReverbHighPassControl = nullptr;
  OutputWidenSplitControl* mOutputWidenControl = nullptr;
  PresetNavControl* mPresetNavControl = nullptr;
  PresetManagerPopupControl* mPresetPopup = nullptr;
  PresetSaveCopyPopupControl* mSaveCopyPopup = nullptr;
  PresetRenamePopupControl* mRenamePopup = nullptr;
  PresetCreateFolderPopupControl* mCreateFolderPopup = nullptr;
  LibraryBrowserPopupControl* mLibraryPopup = nullptr;
  LibraryDetailsPopupControl* mLibraryDetailsPopup = nullptr;
  // Sources chosen in the file dialog while the import-tags popup is open.
  std::vector<std::filesystem::path> mPendingLibraryImport;
  // UI-only: the library popup shows live progress only across a busy edge.
  bool mLibraryWasBusy = false;
  // Throttles progress-only refreshes while an import/rescan runs.
  std::chrono::steady_clock::time_point mLibraryProgressStamp{};
};

