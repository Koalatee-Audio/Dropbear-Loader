#pragma once

#include "IPlug_include_in_plug_hdr.h"
#include "ISender.h"

#include "BandCompressor.h"
#include "BandSplitter.h"
#include "AudioBuffers.h"
#include "DropbearConstants.h"
#include "DspUtils.h"
#include "EditorControls.h"
#include "EffectChain.h"
#include "FxHandoff.h"
#include "FxRuntimeState.h"
#include "NamProcessor.h"
#include "NamMatchState.h"
#include "NoiseGate.h"
#include "PresetList.h"
#include "PresetSessionState.h"
#include "ReverbStage.h"
#include "StateFormat.h"
#include "ToneEq.h"
#include "UiListingCache.h"

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

using namespace iplug;
using namespace igraphics;

// The modal layer relies on the namespaces above to keep its control types
// unqualified like the rest of the UI headers.
#include "UiModal.h"

class ActionButtonControl;
class BpmControl;
class FooterMatchControl;
class FxChainGainControl;
class FxEffectPickerPopupControl;
class FxPedalBoardControl;
struct FxBoardCallbacks;
class FooterSplitMethodControl;
class LibraryBrowserPopupControl;
class LibraryIndex;
class LibrarySession;
class OutputWidenSplitControl;
class PresetCreateFolderPopupControl;
class PresetManagerPopupControl;
class PresetNavControl;
class PresetRenamePopupControl;
class PresetSaveCopyPopupControl;
class SettingsPopupControl;
class SplitButtonControl;
class StatusIconsControl;

const int kNumPresets = 1;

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

static_assert(kNumParams == StateFormat::kNumParams,
              "StateFormat::kNumParams must match the EParams count");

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
  // Header preset actions. Appended so the existing tag values stay put;
  // kCtrlPresetRename is the rename dialog's tag, not this button's.
  kCtrlPresetNew,
  kCtrlPresetReset,
  kCtrlPresetRenameButton,
  // Library browser entry point and the popup layers themselves.
  kCtrlLibraryButton,
  kCtrlLibraryManager,
  kCtrlLibraryDetails
};

class DropbearLoader final : public iplug::Plugin, private AudioBuffers, private EditorControls,
                             private FxRuntimeState, private NamMatchState, private PresetSessionState
{
public:
  DropbearLoader(const InstanceInfo& info);
  ~DropbearLoader() override;

#if IPLUG_DSP
  void ProcessBlock(iplug::sample** inputs, iplug::sample** outputs, int nFrames) override;
  // Host/window resize: deferred to OnIdle so the control tree can be rebuilt
  // for the new bounds (never while a control, e.g. the corner resizer, is
  // captured).
  void OnParentWindowResize(int width, int height) override;
  void ApplyPendingWindowResize();
  void OnReset() override;
#endif

  void OnIdle() override;
  void OnParamChange(int paramIdx) override;

  bool SerializeState(IByteChunk& chunk) const override;
  int UnserializeState(const IByteChunk& chunk, int startPos) override;

private:
  // Owns show/hide ordering for every popup: one visible modal at a time,
  // with the previous one restored when the top closes.
  ModalStack mModalStack;

  static constexpr int kNumBands = Dropbear::kNumBands;
  static constexpr int kNumIRSlots = Dropbear::kNumIRSlots;
  // The third IR path is the final reverb slot, kept in the same state array.
  static constexpr int kReverbIRSlot = Dropbear::kReverbIRSlot;
  static constexpr int kNumIRFiles = Dropbear::kNumIRFiles;

  // Standalone hooks live in DropbearLoaderApp.cpp; plugin builds get host
  // defaults or no-ops, so the core translation unit has no APP_API branches.
  std::chrono::steady_clock::time_point BeginCpuBlock();
  void EndCpuBlock(std::chrono::steady_clock::time_point blockStart);
  void ResetCpuBlockTiming();
  void UpdateStandaloneChrome();
  void DestroyStandaloneChrome();
  double BlockTempo() const;
  bool BpmIsEditable() const;
  void AttachStatusControl(IGraphics* pGraphics, StatusIconsControl* pStatus);
  void AttachStandaloneSettingsButton(IGraphics* pGraphics, const IRECT& buttonRect);
  bool IgnoreHostWindowResize() const;

#if defined(APP_API)
  // DSP load measurement. The audio thread accumulates block timings and
  // publishes a percentage; the UI thread only reads the atomic value.
  void RecordCpuBlock(std::chrono::steady_clock::time_point blockStart);
  void UpdateStatusReadout();
  double GetDeviceLatencyMs();
  // The device buffer size lives in settings.ini; re-read it at most every two
  // seconds instead of on every 250 ms readout tick.
  unsigned mCachedDeviceBuffer = 0;
  std::chrono::steady_clock::time_point mDeviceBufferReadTime{};

#if defined(OS_WIN)
  // Standalone-only host actions: the menu bar is gone, so the UI posts
  // ID_PREFERENCES to the root window itself, centres the dialog once and
  // applies dark chrome once.
  void OpenStandaloneAudioSettings();
  void ApplyStandaloneDarkMode();
  void ApplyStandaloneIcon();
  void CenterStandalonePreferences();
  bool mStandaloneDarkModeApplied = false;
  bool mStandaloneIconApplied = false;
  bool mPreferencesCentered = false;
  // FindWindowW is polled from OnIdle; throttle it instead of running it 60x/s.
  std::chrono::steady_clock::time_point mLastPreferencesPoll{};
  HICON mStandaloneIconBig = nullptr;
  HICON mStandaloneIconSmall = nullptr;
#endif

  double mCpuProcessSeconds = 0.0;
  double mCpuElapsedSeconds = 0.0;
  std::chrono::steady_clock::time_point mCpuLastBlockStart{};
  bool mCpuTimingStarted = false;
  std::atomic<double> mCpuLoadPercent{0.0};
  std::chrono::steady_clock::time_point mLastStatusUpdate{};
#endif


  // Auto-level slots: bands 0-2, shared IR, reverb, main output, FX chain out.
  static constexpr int kNumAutoLevelSlots = Dropbear::kNumAutoLevelSlots;
  static constexpr int kAutoSlotIROut = Dropbear::kAutoSlotIROut;
  static constexpr int kAutoSlotReverbOut = Dropbear::kAutoSlotReverbOut;
  static constexpr int kAutoSlotMasterOut = Dropbear::kAutoSlotMasterOut;
  static constexpr int kAutoSlotChainOut = Dropbear::kAutoSlotChainOut;

  void LoadFile(int band);
  void StepModel(int band, int direction);
  void LoadSharedIR(int slot);
  void StepIR(int slot, int direction);
  void StageFile(int band, const char* path, bool preservePrevious = false);
  void StageSharedIR(int slot, const char* path, bool preservePrevious = false);
  void ClearModel(int band);
  void ClearSharedIR(int slot);
  void LoadReverbIR();
  void StepReverbIR(int direction);
  void StageReverbIR(const char* path, bool preservePrevious = false);
  void ClearReverbIR();
  void ReportLoadError(const char* title, const std::string& message);
  void FlushPendingError();

  enum class FileTargetKind
  {
    Model,
    IR
  };

  struct FileLoadFailure
  {
    FileTargetKind kind = FileTargetKind::Model;
    int index = 0;
    std::string path;
  };

  /** Unified failure path for immediate and deferred file loads. */
  void HandleFileLoadFailure(FileTargetKind kind, int index, const std::string& path, const std::string& reason);
  /** Puts the previous path/counter back after a failed deferred load. */
  void RestoreFileTarget(FileTargetKind kind, int index, const std::string& path, int counter);
  /** Queues a missing-file recovery prompt for the UI thread. */
  void QueueFileLoadFailure(FileTargetKind kind, int index, const std::string& path);
  /** Shows at most one locate-file prompt per idle pass. */
  void FlushFileRecovery();


  PresetSnapshot CapturePresetSnapshot();
  void SetPresetBaseline();
  /** Refreshes the cached parameter values used for dirty comparisons. */
  void RefreshPresetParamCache();
  /** Called on the UI thread: clears a dirty flag when state returned to baseline. */
  void UpdatePresetDirtyState();
  void MarkPresetDirty();
  /** RAII guard so nested restores cannot clear dirty suppression too early. */
  struct PresetDirtySuppression
  {
    explicit PresetDirtySuppression(DropbearLoader& plugin);
    ~PresetDirtySuppression();
    DropbearLoader& plugin;
  };
  /** Writes a parameter and informs the host/UI without re-entrant routing loops. */
  void SetParameterValue(int paramIdx, double value);
  void RefreshPresetUi();
  void RequestPresetChange(std::function<void()> action);
  void StepPreset(int direction);
  void LoadPreset(const std::string& folder, const std::string& name);
  /** Writes the current settings under folder/name and makes that preset active. */
  void SavePreset(const std::string& folder, const std::string& name);
  /** Renames one preset file without changing its saved settings or folder. */
  void RenamePreset(const std::string& folder, const std::string& oldName, const std::string& requestedName);
  /** Renames a folder and rewrites each contained preset's stored folder. */
  void RenamePresetFolder(const std::string& oldFolder, const std::string& requestedFolder);
  void SaveCurrentPreset();
  /** Factory-fresh, unnamed preset; asks before discarding unsaved changes. */
  void StartNewPreset();
  /** Reloads the loaded preset's file, discarding unsaved edits after confirmation. */
  void ResetCurrentPreset();
  /** Opens the rename dialog for the loaded preset. */
  void RenameCurrentPreset();
  /** newPreset=true starts with an empty name; false is Save As with a suggested name. */
  void OpenSaveCopyPopup(bool newPreset);
  void OpenPresetRenamePopup(const std::string& folder, const std::string& name);
  void OpenFolderRenamePopup(const std::string& folder);
  void OpenCreateFolderPopup();
  void ConfirmDeletePreset(const std::string& folder, const std::string& name);
  void DeletePreset(const std::string& folder, const std::string& name);
  void DeleteCurrentPreset();
  void DeletePresetFolder(const std::string& folder);
  void CreatePresetFolder(const std::string& folder);
  void OpenPresetManager();
  void UpdatePresetManagerLists();
  // User library of imported NAM/IR files. The session owns the index and its
  // background worker; the popup is the manage-mode browser.
  void OpenLibrary();
  /** Opens the browser in pick mode; onSelected receives an absolute path. */
  void OpenLibraryPicker(bool allowModels,
                         bool allowIRs,
                         bool reverbIRsOnly,
                         const char* title,
                         std::function<void(const std::string&)> onSelected,
                         std::function<void()> onBrowse);
  /**
   * Opens the library picker and falls back to the native file dialog from
   * BROWSE FILES. onPath runs with an absolute path that is valid only for the
   * duration of the call.
   */
  void OpenLibraryOrBrowse(bool allowModels,
                           bool allowIRs,
                           bool reverbIRsOnly,
                           const char* title,
                           const WDL_String& initialDir,
                           std::function<void(const char*)> onPath);
  void PumpLibraryWorker();
  void PollLibrarySearchEntry();
  void RefreshLibraryUi();
  void RefreshLibraryItems();
  void RefreshLibraryProgress();
  void ImportLibraryFiles(bool reverbIr);
  void ImportLibraryFolder(bool reverbIr);
  void ImportLibraryFolderSources(const std::filesystem::path& folder, bool reverbIr);
  /** Holds chosen sources and opens the tag editor before importing. */
  void BeginLibraryImport(std::vector<std::filesystem::path> sources, bool reverbIr);
  void ApplyLibraryImport(const std::string& instrument,
                          const std::string& modelType,
                          const std::string& gearType,
                          const std::string& toneType,
                          bool reverbIr);
  void RescanLibrary();
  void CancelLibraryImport();
  void ChooseLibraryFolder();
  void ChooseLibraryFolderAt(const std::filesystem::path& root);
  void RenameLibraryItem(const std::string& hash, const std::string& displayName);
  void ToggleLibraryFavourite(const std::string& hash);
  void OpenLibraryDetails(const std::string& hash);
  void SaveLibraryDetails(const std::string& hash,
                          const std::string& instrument,
                          const std::string& modelType,
                          const std::string& gear,
                          const std::string& tone,
                          const std::string& role);
  void DeleteLibraryItem(const std::string& hash);
  /** Confirms and deletes library files whose content exists twice. */
  void RemoveLibraryDuplicates();
  /**
   * Content-hash resolution for preset save/restore. The snapshot is a copy of
   * the library index so restore can run off the UI thread without touching
   * the live session.
   */
  std::shared_ptr<const LibraryIndex> LibrarySnapshot() const;
  /** Records the snapshot's root and library.json stamp (caller holds the mutex). */
  void StampLibrarySnapshot(const std::filesystem::path& root) const;
  std::string ResolveLibraryPath(const std::string& path, const StateFormat::ContentHash& hash) const;
  /** Library display name for a loaded path, or its filename when not in the library. */
  std::string FileDisplayName(const char* path) const;
  /** Writes the v20 state chunk (no preset identity; the file path is authoritative). */
  bool WriteState(IByteChunk& chunk) const;
  bool SerializePresetState(IByteChunk& chunk, const std::string& folder, const std::string& name) const;
  void UpdateFileLabels();
  void ApplyBandEnabledState(IGraphics* pGraphics, int band, bool ampMode, int ampCount, int splitMode);
  DspUtils::RoutingLayout GetRoutingLayout() const;
  /** Longest resampler delay among the paths that are actually rendering. */
  void GetActiveDspLatencySamples(int& bandLatency, int& irLatency) const;
  void ApplyAmpMixDefaultsIfNeeded();
  void ResetGainSmoothers(double sampleRate);
  void ResetAudioStateNoAlloc(double sampleRate);
  void PrepareAudioState(double sampleRate);
  void ApplyReverbStage(iplug::sample* left, iplug::sample* right, int nFrames);
  // Named stages of ProcessBlock, in call order. Each one is a straight slice
  // of the original body, so behaviour is unchanged.
  void PublishBlockTempo();
  void ResetRoutingStateIfNeeded();
  void ApplyStagedEffectGains();
  void BuildInputPaths(iplug::sample** inputs, int offset, int nChansIn, int numFrames, bool inputStereo,
                       const DspUtils::RoutingLayout& layout);
  void FoldAndWriteOutputs(iplug::sample** outputs, int offset, int numFrames,
                           const DspUtils::RoutingLayout& layout, bool outputStereo, int nChansOut);
  void UpdateBandUi();
  void RefreshFxButtonStates();
  // Editor layout, split into per-section builders in DropbearLoaderUi.cpp.
  struct EditorRects
  {
    IRECT bounds;
    IRECT inner;
    IRECT presetHeader;
    IRECT globalHeaderArea;
    IRECT globalRow;
    IRECT ampsHeaderArea;
    IRECT bandsArea;
    IRECT cabRoomHeaderArea;
    IRECT cabRoomRow;
    IRECT cabPanel;
    IRECT roomPanel;
    IRECT footer;
    IRECT footerStatus;
    IRECT footerRight;
    IRECT footerBpm;
    int splitMode = 0;
    bool ampMode = false;
    int ampCount = 0;

    EditorRects(IGraphics& g, const IRECT& editorBounds, int initialSplitMode, bool initialAmpMode,
                int initialAmpCount);
  };
  void AttachEditorChrome(IGraphics* pGraphics);
  void BuildHeader(IGraphics* pGraphics, const EditorRects& rects);
  void BuildGlobalRow(IGraphics* pGraphics, const EditorRects& rects);
  void BuildBandPanels(IGraphics* pGraphics, const EditorRects& rects);
  void BuildCabRoom(IGraphics* pGraphics, const EditorRects& rects);
  void BuildFooter(IGraphics* pGraphics, const EditorRects& rects);
  void BuildPopupLayers(IGraphics* pGraphics, const EditorRects& rects);
  // Helpers shared with the UI updates that stay in the core TU.
  const char* BlockHeaderTitle(int block, bool ampMode, int ampCountIndex, int splitMode) const;
  WDL_String NamPopupTitle(int block, bool ampMode, int ampCountIndex, int splitMode) const;
  IRECT CenteredSmallKnobCell(const IRECT& area, int index, int visible, int slots) const;
  // Editor-wide key handling for modal popups: Escape dismisses, Return
  // activates the modal's default action. virtualKey is an IKeyPress VK code.
  bool HandleEditorKey(int virtualKey, bool isUp);
  void UpdateGateUi();
  void UpdateRoutingUi();
  void UpdatePopupAvailability();
  void OpenBlockPreFxPopup(int band);
  void OpenBlockPostFxPopup(int band);
  void OpenGlobalPreFxPopup();
  void OpenGlobalPostFxPopup();
  void OpenFxChainPopup(FxChainScope scope, int band);
  FxBoardCallbacks MakeFxBoardCallbacks(FxChainScope scope, int band);
  EffectChainDescription FxChainFor(FxChainScope scope, int band) const;
  void ApplyFxChainEdit(FxChainScope scope, int band, const EffectChainDescription& edited, bool structural);
  void SetFxChainOutputGain(FxChainScope scope, int band, double db);
  // Producer side (UI or host restore): hands a heap command to the audio
  // thread. Consumer side drains them at block start and pushes the retired
  // objects to the trash stack.
  void PushFxTrash(FxCommand* command);
  void FlushFxTrash();
  void ApplyFxCommands();
  void ApplyFxCommand(FxCommand& command);
  void DrainFxTrash();
  bool ToggleFxChainEnabled(FxChainScope scope, int band);
  EffectChain& FxRuntimeChain(FxChainScope scope, int band, int path);
  // Requires mFxDescriptionMutex to be held by the caller.
  EffectChainDescription& FxDescriptionLocked(FxChainScope scope, int band);
  // Producer side: stores the new UI description and hands the matching
  // command to the audio thread under one lock, so description and command
  // order always agree.
  void CommitFxCommand(FxChainScope scope, int band, const EffectChainDescription& description,
                       std::unique_ptr<FxCommand> command);
  // Builds a full runtime set from mFxDescriptions (with IRs) and stages it.
  void RebuildFxRuntimeFromDescriptions();
  // Pure builder: no plugin state is touched, so it can run without the lock.
  std::unique_ptr<FxRuntimeSet> BuildFxRuntime(const FxChainSet& descriptions) const;
  void ChooseConvolutionIR(FxChainScope scope, int band, int nodeIndex);
  void RefreshConvolutionIRs();
  double CurrentBpm() const;
  void OpenNamPopup(int band);
  void OpenGatePopup();
  void ApplySlimming();
  bool BandHasModel(int band) const;
  int ModelFileCount(int band) const;
  int SharedIRFileCount(int slot) const;
  int ReverbIRFileCount() const;
  // Directory listings with a short TTL, shared by every UI caller.
  std::vector<WDL_String> CachedFilesWithExt(const char* path, const char* extension) const;
  std::vector<std::string> CachedListPresets(const std::string& folder) const;
  std::vector<std::string> CachedListFolders() const;
  std::vector<PresetItem> CachedListAllPresets() const;
  double CurrentSampleRate() const;
  void UpdateHostLatency();

  void UpdateMatching();
  void RequestModelMatch(int band, const char* path, bool lite, bool applyOnComplete = false);
  void CancelModelMatch(int band);
  void RequestIRMatch(int slot, const char* path, bool stereoIR = false, bool applyOnComplete = false);
  void CancelIRMatch(int slot);
  bool StageMatchedModel(int band, const char* path, double sampleRate, double gain);
  bool StageMatchedIR(int slot, const char* path, double sampleRate, double gain);
  void MatchThreadFn();
  void RunModelMatch(const MatchJob& job);
  // Restore job: rebuild the FX runtime and reload the restored files on the
  // worker, skipping any target superseded by a newer user load.
  void RunRestore(const MatchJob& job);
  void RunIRMatch(const MatchJob& job);
  void RunReverbMatch(const MatchJob& job);

  // Per-section auto level: an offline render of that section on the match
  // thread, applied to the section's output dial from OnIdle().
  AutoLevelSnapshot CaptureAutoLevelSnapshot();
  void RequestAutoLevel(int slot);
  void RunAutoLevelMatch(const MatchJob& job);
  void FlushAutoLevelResults();
  void UpdateAutoLevelButtonStates();
  int AutoLevelParamForSlot(int slot) const;

  // The section renders. Each returns false and fills \p error on failure;
  // "interrupted" (superseded or shutting down) returns false with an empty
  // \p error so no dialog is shown.
  bool MeasureAutoLevelBand(const AutoLevelSnapshot& snapshot, int band, const std::function<bool()>& isCancelled,
                            double& levelDbOut, std::string& error);
  bool MeasureAutoLevelIR(const AutoLevelSnapshot& snapshot, const std::function<bool()>& isCancelled,
                          double& irOutDbOut, std::string& error);
  bool MeasureAutoLevelReverb(const AutoLevelSnapshot& snapshot, const std::function<bool()>& isCancelled,
                              double& reverbOutDbOut, std::string& error);
  bool MeasureAutoLevelMaster(const AutoLevelSnapshot& snapshot, const std::function<bool()>& isCancelled,
                              double& outputDbOut, std::string& error);
  bool MeasureAutoLevelChain(const AutoLevelSnapshot& snapshot, const std::function<bool()>& isCancelled,
                             double& gainDbOut, std::string& error);

  // Each path owns its DSP state. In the original both-mono mode only path 0
  // runs; its result is copied to every output, so that path is unchanged.
  // Three DSP paths are allocated so three-amp mode can run independent L/C/R
  // chains before the centre is folded into the stereo outputs. Legacy
  // split/stereo routing still runs at most two of them.
  static constexpr int kNumPaths = Dropbear::kNumPaths;

  NamChain mBands[kNumBands][kNumPaths];
  NamChain mSharedIRChains[kNumIRSlots][kNumPaths];
  NamChain mReverbIRChains[kNumPaths];
  ReverbStage mReverbFilters[kNumPaths];
  // True-stereo reverb runs the stereo IR once per final input, so it needs
  // four filter states: two passes, each with an L and R output.
  ReverbStage mReverbStereoFilters[2][2];
  BandSplitter mSplitters[kNumPaths];
  NoiseGate mGates[kNumPaths];
  // Effect chains
  EffectChain mGlobalPre[kNumPaths];
  EffectChain mGlobalPost[kNumPaths];
  EffectChain mBlockPre[kNumBands][kNumPaths];
  EffectChain mBlockPost[kNumBands][kNumPaths];

  ToneEq mModelEq[kNumBands][kNumPaths];
  bool mPostFilterEnabled = true;
  // Last block count seen by ProcessBlock; inactive blocks are flushed once on
  // the active -> inactive transition instead of every block.
  int mLastActiveBlocks = 0;
  DspUtils::ExpSmoother mNamMatchSmoother[kNumBands][kNumPaths];
  DspUtils::ExpSmoother mDriveSmoother[kNumBands][kNumPaths];
  DspUtils::ExpSmoother mIRMatchSmoother[kNumIRFiles][kNumPaths];
  // Per-block gain stages that used to be raw multiplications; smoothing them
  // removes zipper noise while their dials move.
  DspUtils::ExpSmoother mInputGainSmoother[kNumPaths];
  DspUtils::ExpSmoother mOutputGainSmoother[kNumPaths];
  DspUtils::ExpSmoother mBlockOutSmoother[kNumBands][kNumPaths];
  DspUtils::ExpSmoother mIRInSmoother[kNumPaths];
  DspUtils::ExpSmoother mIROutSmoother[kNumPaths];
  // A matched swap jumps the smoother to the measured gain instead of ramping
  // from the previous model/IR's correction.
  std::atomic<bool> mResetNamMatchSmoother[kNumBands];
  std::atomic<bool> mResetIRMatchSmoother[kNumIRFiles];
  DspUtils::ExpSmoother mReverbLevelSmoother[kNumPaths];
  DspUtils::ExpSmoother mReverbTrimSmoother[kNumPaths];
  DspUtils::ExpSmoother mBandFadeSmoother[kNumBands][kNumPaths];
  // Separate taps keep bypassed (dry) and IR-fed blocks aligned when widening.
  DspUtils::DelayLine mWidenDelayWet[kNumPaths];
  DspUtils::DelayLine mWidenDelayDry[kNumPaths];


  std::atomic<bool> mShuttingDown{false};




  // Selected preset identity is shared with host state serialization and the
  // UI thread. An empty name is the "New Preset" state shown on open.

  std::atomic<bool> mNeedsLabelUpdate{false};
  std::atomic<bool> mNeedsSlimUpdate{true};
  // Routing changes need fresh filter/detector state on the new side.
  std::atomic<bool> mNeedsRoutingReset{false};

  // Tracks when stereo output was auto-enabled by stereo input, so returning
  // input to mono can restore the previous mono-output choice.
  bool mOutputLockedByInputStereo = false;
  // Two/three-amp mode forces stereo output. Remember that override so leaving
  // AMP mode can restore the previous mono-output choice.
  bool mOutputLockedByAmpMode = false;
  // Guards the one-time IR mix defaults against recursive OnParamChange calls.
  bool mApplyingAmpMixDefaults = false;

  // GetSampleRate() is owned by the audio host; cache it so staging, matching
  // and UI code all read the same value without calling into the host.
  std::atomic<double> mSampleRate{48000.0};
  std::atomic<int> mPublishedLatencySamples{-1};

  std::atomic<bool> mPendingLoadError{false};
  std::mutex mLoadErrorMutex;
  std::string mPendingLoadErrorTitle;
  std::string mPendingLoadErrorMessage;

  // Missing files discovered on load are queued for a UI-thread locate prompt.
  std::mutex mFileRecoveryMutex;
  std::deque<FileLoadFailure> mFileRecoveryQueue;
  std::optional<FileLoadFailure> mActiveFileRecovery;

  // Lazily created on the first library open. Defined in
  // DropbearLoaderLibrary.cpp; the out-of-line destructor sees its full type.
  std::unique_ptr<LibrarySession> mLibrarySession;

  // Path resolution snapshot shared with preset serialization. Mutex-protected
  // because host state callbacks may not run on the editor thread.
  mutable std::mutex mLibrarySnapshotMutex;
  mutable std::shared_ptr<const LibraryIndex> mLibrarySnapshot;
  // Stamp of the library.json the snapshot was taken from, so external
  // changes invalidate it without polling the whole file.
  mutable std::filesystem::path mLibrarySnapshotRoot;
  mutable std::filesystem::file_time_type mLibrarySnapshotWriteTime{};
  mutable std::uintmax_t mLibrarySnapshotSize = 0;
  mutable bool mLibrarySnapshotStampValid = false;

};
