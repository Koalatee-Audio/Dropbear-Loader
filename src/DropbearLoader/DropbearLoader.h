#pragma once

#include "IPlug_include_in_plug_hdr.h"
#include "ISender.h"

#include "BandCompressor.h"
#include "BandSplitter.h"
#include "DspUtils.h"
#include "EffectChain.h"
#include "FxHandoff.h"
#include "NamProcessor.h"
#include "NoiseGate.h"
#include "PresetList.h"
#include "ReverbStage.h"
#include "StateFormat.h"
#include "ToneEq.h"
#include "UiListingCache.h"

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

using namespace iplug;
using namespace igraphics;

// Identifies which chain group the FX pedal editor is showing.
enum class FxChainScope
{
  GlobalPre,
  GlobalPost,
  BlockPre,
  BlockPost
};

class ActionButtonControl;
class BpmControl;
class FooterMatchControl;
class FxChainGainControl;
class FxEffectPickerPopupControl;
class FxPedalBoardControl;
struct FxBoardCallbacks;
class FooterSplitMethodControl;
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
  kCtrlPresetRenameButton
};

class DropbearLoader final : public iplug::Plugin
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
  static constexpr int kNumBands = 3;
  static constexpr int kNumIRSlots = 2;
  // The third IR path is the final reverb slot, kept in the same state array.
  static constexpr int kReverbIRSlot = 2;
  static constexpr int kNumIRFiles = 3;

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

  enum class MatchKind
  {
    Model,
    IR,
    AutoLevel
  };

  /** Which dial an auto-level job recomputes. */
  enum class AutoLevelTarget
  {
    BandOut,
    IROut,
    ReverbOut,
    MasterOut,
    ChainOut
  };

  // Auto-level slots: bands 0-2, shared IR, reverb, main output, FX chain out.
  static constexpr int kNumAutoLevelSlots = 7;
  static constexpr int kAutoSlotIROut = 3;
  static constexpr int kAutoSlotReverbOut = 4;
  static constexpr int kAutoSlotMasterOut = 5;
  static constexpr int kAutoSlotChainOut = 6;

  /**
   * Frozen copy of every setting an auto-level render needs. Captured on the
   * UI thread when the button is clicked, so a running measurement is immune
   * to later knob moves; a newer click supersedes it via the generation.
   */
  struct AutoLevelSnapshot
  {
    DspUtils::RoutingLayout layout;
    double sampleRate = 48000.0;
    bool inputStereo = false;
    bool outputStereo = false;
    int splitMode = 0;
    int crossoverAlign = 2;
    double lowSplitHz = 250.0;
    double highSplitHz = 3000.0;
    bool postFilter = true;
    bool widenEnable = false;
    double widenMs = 5.0;

    bool namMatch = true;
    bool lite[kNumBands] = {false, false, false};
    double driveDb[kNumBands] = {0.0, 0.0, 0.0};
    double levelDb[kNumBands] = {0.0, 0.0, 0.0};
    double eqDb[kNumBands][3] = {{0.0, 0.0, 0.0}, {0.0, 0.0, 0.0}, {0.0, 0.0, 0.0}};
    bool mute[kNumBands] = {false, false, false};
    bool solo[kNumBands] = {false, false, false};
    bool irBypass[kNumBands] = {false, false, false};
    double namGain[kNumBands] = {1.0, 1.0, 1.0};
    std::string modelPaths[kNumBands];

    bool irMatch = true;
    double irInDb = 0.0;
    double irOutDb = 0.0;
    double monoMixPercent = 50.0;
    double leftMixPercent = 0.0;
    double rightMixPercent = 100.0;
    double centerMixPercent = 50.0;
    double irSlotLevelDb[kNumIRSlots] = {0.0, 0.0};
    double irGain[kNumIRSlots] = {1.0, 1.0};
    std::string irPaths[kNumIRSlots];

    bool reverbMatch = true;
    bool reverbStereo = false;
    double reverbLevelDb = 0.0;
    double reverbTrimDb = 0.0;
    double reverbHighPassHz = 20.0;
    double reverbLowPassHz = 20000.0;
    double reverbGain = 1.0;
    std::string reverbPath;

    // FX-chain auto level: a frozen copy of the pedal board's description. The
    // output gain itself is excluded; the measurement produces its new value.
    FxChainScope fxChainScope = FxChainScope::BlockPost;
    int fxChainBand = 0;
    bool fxChainEnabled = false;
    std::vector<EffectNode> fxChainNodes;
  };

  struct MatchJob
  {
    MatchKind kind = MatchKind::Model;
    int band = 0;
    int irSlot = 0;
    int generation = 0;
    std::string path;
    double sampleRate = 48000.0;
    bool lite = false;
    bool stereoIR = false;
    // A load with gain matching enabled keeps the old DSP active until this
    // job finishes. The measured file and gain are then staged together.
    bool applyOnComplete = false;
    // Path/counter to restore if this deferred load fails. The previous DSP
    // keeps playing, so its label and arrow position must stay in sync.
    std::string previousPath;
    int previousCounter = 0;
    // Auto-level only: which dial to recompute and the frozen settings.
    AutoLevelTarget autoTarget = AutoLevelTarget::BandOut;
    int autoSlot = 0;
    int autoBand = 0;
    std::unique_ptr<AutoLevelSnapshot> autoSnapshot;
  };

  void LoadFile(int band);
  void StepModel(int band, int direction);
  void LoadSharedIR(int slot);
  void StepIR(int slot, int direction);
  void StageFile(int band, const char* path);
  void StageSharedIR(int slot, const char* path);
  void ClearModel(int band);
  void ClearSharedIR(int slot);
  void LoadReverbIR();
  void StepReverbIR(int direction);
  void StageReverbIR(const char* path);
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

  /**
   * Lifetime gate for deferred message-box callbacks. The destructor takes the
   * same mutex it uses for Invoke(), so even a callback delivered on another
   * thread cannot call into a destroyed plugin after the check.
   */
  struct PresetCallbackGuard
  {
    std::mutex mutex;
    DropbearLoader* owner = nullptr;
    bool alive = true;

    template <typename Fn>
    bool Invoke(Fn fn)
    {
      std::lock_guard<std::mutex> lock(mutex);

      if (!alive || owner == nullptr)
        return false;

      fn();
      return true;
    }
  };

  /** Dirty state is a comparison against the last saved/restored snapshot, not just an edit callback. */
  struct PresetSnapshot
  {
    std::array<double, kNumParams> params{};
    std::array<std::string, StateFormat::kNumModelPaths> models;
    std::array<std::string, StateFormat::kNumIRPaths> irs;
    // Serialized EffectChain descriptions, in a fixed order. FX-chain edits
    // are not parameters, so without them the idle reconciliation would clear
    // the dirty flag right after a chain edit set it.
    std::vector<std::string> chains;
    std::string folder;
    std::string name;

    bool operator==(const PresetSnapshot& other) const;
  };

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
  struct FxCommand;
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
  void CloseSettingsPopups();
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
  static constexpr int kNumPaths = 3;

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

  std::atomic<double> mNamMatchedGain[kNumBands];
  // A load that is waiting for its measurement keeps the old DSP active. The
  // flag stays set through superseding match jobs until the new file is staged.
  std::atomic<bool> mPendingModelApply[kNumBands];
  std::atomic<bool> mMatchPending[kNumBands];
  std::atomic<bool> mMatchFailed[kNumBands];
  std::atomic<int> mMatchGeneration[kNumBands];

  WDL_String mMatchKeyPath[kNumBands];
  int mMatchKeyCounter[kNumBands] = {-1, -1, -1};
  double mMatchKeySampleRate[kNumBands] = {0.0, 0.0, 0.0};
  bool mMatchKeyLite[kNumBands] = {false, false, false};
  bool mNamMatchKeyEnabled[kNumBands] = {false, false, false};
  bool mMatchKeyValid[kNumBands] = {false, false, false};

  std::atomic<double> mIRMatchedGain[kNumIRFiles];
  // Same deferred handoff as mPendingModelApply, for IR A/B and the reverb IR.
  std::atomic<bool> mPendingIRApply[kNumIRFiles];
  std::atomic<bool> mIRMatchPending[kNumIRFiles];
  std::atomic<bool> mIRMatchFailed[kNumIRFiles];
  std::atomic<int> mIRMatchGeneration[kNumIRFiles];

  WDL_String mIRMatchKeyPath[kNumIRFiles];
  int mIRMatchKeyCounter[kNumIRFiles] = {-1, -1, -1};
  double mIRMatchKeySampleRate[kNumIRFiles] = {0.0, 0.0, 0.0};
  bool mIRMatchKeyEnabled[kNumIRFiles] = {false, false, false};
  bool mIRMatchKeyStereo[kNumIRFiles] = {false, false, false};
  bool mIRMatchKeyValid[kNumIRFiles] = {false, false, false};

  std::thread mMatchThread;
  std::mutex mMatchThreadMutex;
  std::condition_variable mMatchThreadCv;
  std::deque<MatchJob> mMatchThreadQueue;
  std::atomic<bool> mMatchThreadStop{false};
  std::atomic<bool> mShuttingDown{false};

  // Auto-level state, one slot per button: bands 0-2, IR OUT, REVERB OUT and
  // the main OUTPUT. The generation supersedes a running measurement; the
  // result is applied on the UI thread from OnIdle().
  std::atomic<int> mAutoLevelGeneration[kNumAutoLevelSlots];
  std::atomic<bool> mAutoLevelPending[kNumAutoLevelSlots];
  std::atomic<bool> mAutoLevelResultReady[kNumAutoLevelSlots];
  std::atomic<double> mAutoLevelResultDb[kNumAutoLevelSlots];
  ActionButtonControl* mAutoLevelButtons[kNumAutoLevelSlots] = {nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr};
  // Scope/band captured when the FX-chain auto-level button is clicked, so the
  // result lands on that chain even if the popup is reopened elsewhere.
  FxChainScope mAutoLevelChainScope = FxChainScope::BlockPost;
  int mAutoLevelChainBand = 0;

  WDL_String mModelPaths[kNumBands];
  // Indexes 0/1 are shared IR A/B; index 2 is the final reverb IR.
  WDL_String mSharedIRPaths[kNumIRFiles];
  // Published by the loader so the offline match knows whether the reverb IR
  // is mono or stereo before the audio thread applies the staged change.
  std::atomic<bool> mReverbIRStereo{false};
  int mModelLoadCounter[kNumBands] = {0, 0, 0};
  int mIRLoadCounter[kNumIRFiles] = {0, 0, 0};
  // Path/counter of the DSP that was active before a deferred load replaced the
  // stored path. A failed deferred load restores it so labels, arrows and the
  // next matching pass agree with the audio that is still playing.
  WDL_String mPreviousModelPath[kNumBands];
  WDL_String mPreviousIRPath[kNumIRFiles];
  int mPreviousModelCounter[kNumBands] = {0, 0, 0};
  int mPreviousIRCounter[kNumIRFiles] = {0, 0, 0};

  // Guards the path strings: they are written by loads (which can happen on
  // a state-restore thread) and read by the UI and state serialization.
  mutable std::mutex mPathMutex;

  // Short-lived directory listings shared by the label refresh, the prev/next
  // steppers and the preset browser. UI thread only; logically const.
  mutable ListingCache<WDL_String> mFileListCache;
  mutable ListingCache<std::string> mPresetListCache;
  mutable ListingCache<std::string> mPresetFolderCache;
  mutable ListingCache<PresetItem> mAllPresetCache;

  // Selected preset identity is shared with host state serialization and the
  // UI thread. An empty name is the "New Preset" state shown on open.
  mutable std::mutex mPresetStateMutex;
  std::string mPresetFolder;
  std::string mPresetName;
  // Folder currently shown by the manager. It can differ from the loaded
  // preset's folder while the user browses; arrows always use mPresetFolder.
  std::string mPresetBrowserFolder;
  std::atomic<bool> mPresetDirty{false};
  // Last saved/restored state. Dirty is "current != baseline", so a programmatic
  // restore cannot mark a preset as changed just by touching every parameter.
  mutable std::mutex mPresetSnapshotMutex;
  PresetSnapshot mSavedPresetSnapshot;
  // Factory-default state captured in the constructor, before any host restore.
  // StartNewPreset() feeds it back through UnserializeState().
  IByteChunk mDefaultStateChunk;
  // Parameter values are updated from OnParamChange(), which can run on the
  // audio thread. Per-value atomics keep that write lock-free; the UI-thread
  // dirty comparison reads a coherent value for each parameter.
  std::array<std::atomic<double>, kNumParams> mPresetParamCache{};
  // Nested restores increment the depth instead of clearing a shared flag.
  std::atomic<int> mPresetDirtySuppression{0};
  // Guards forced parameter writes against re-entrant OnParamChange logic.
  std::atomic<bool> mApplyingForcedParam{false};
  std::atomic<bool> mNeedsPresetUiUpdate{true};
  // Captured by message-box callbacks so a late "yes" cannot call back into a
  // plugin instance that has already been destroyed.
  std::shared_ptr<PresetCallbackGuard> mPresetChangeAlive = std::make_shared<PresetCallbackGuard>();

  std::atomic<bool> mNeedsLabelUpdate{false};
  std::atomic<bool> mNeedsSlimUpdate{true};
  // Routing changes need fresh filter/detector state on the new side.
  std::atomic<bool> mNeedsRoutingReset{false};
  // OnParamChange() may run on the audio thread; UI availability changes are
  // applied later from OnIdle().
  std::atomic<bool> mNeedsRoutingUiUpdate{false};
  // Pending editor resize (window/host pixels), applied from OnIdle once no
  // control is captured.
  bool mPendingWindowResize = false;
  int mPendingWindowWidth = 0;
  int mPendingWindowHeight = 0;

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

  // FX thread handoff. The UI (and host state restore) build plain
  // descriptions or fully prepared runtime chains and push them here; the
  // audio thread consumes them at block start and never allocates, locks or
  // destroys DSP. Retired objects go to the trash stack, drained on the UI
  // thread in OnIdle().
  struct FxCommand
  {
    enum class Kind
    {
      EnabledEdit,    // flip a chain on/off, no rebuild
      ParamEdit,      // knob/footswitch tweak, parameter refresh only
      StructuralEdit, // add/remove/reorder/IR: replacement runtime chains
      ReplaceAll,     // preset/host restore: whole runtime set
    };

    Kind kind = Kind::EnabledEdit;
    FxChainScope scope = FxChainScope::BlockPost;
    int band = 0;
    bool enabled = false;
    double outputGainDb = 0.0;
    // ParamEdit: one description per path (the swap hands the old nodes back).
    std::vector<EffectNode> nodes[kNumPaths];
    // StructuralEdit: prepared runtime chains, already reset and IR-loaded.
    EffectChain chains[kNumPaths];
    // ReplaceAll: prepared runtime set for all 24 chains.
    std::unique_ptr<FxRuntimeSet> all;

    FxCommand* next = nullptr; // intrusive stack link
  };

  StagedQueue<std::unique_ptr<FxCommand>, 256> mFxCommands;
  // Retired DSP crosses back to the UI through a SPSC ring; the audio thread
  // keeps anything that does not fit on its private pending list.
  SpscRing<FxCommand*, 256> mFxTrashRing;
  FxCommand* mFxTrashPending = nullptr; // audio thread only

  // UI-owned chain descriptions. The audio thread never reads these; it owns
  // the runtime graph in mGlobalPre/mGlobalPost/mBlockPre/mBlockPost instead.
  mutable std::mutex mFxDescriptionMutex;
  FxChainSet mFxDescriptions;
  // Bumped on every description change under mFxDescriptionMutex, so a slow
  // runtime rebuild can detect that it raced a newer edit.
  std::uint64_t mFxDescriptionGeneration = 0;
  // Set from the audio thread / state load; serviced on the UI thread in OnIdle
  // because decoding WAV IRs is not realtime-safe.
  std::atomic<bool> mNeedsConvolutionIRRefresh{false};
  // A preset/host restore replaced the chain descriptions; the pedal board (if
  // open) must be rebound on the UI thread instead of committing its old copy.
  std::atomic<bool> mNeedsFxBoardRebind{false};

  SplitButtonControl* mBlockPreFxButtons[kNumBands] = {nullptr, nullptr, nullptr};
  SplitButtonControl* mBlockPostFxButtons[kNumBands] = {nullptr, nullptr, nullptr};
  SplitButtonControl* mGlobalPreFxButton = nullptr;
  SplitButtonControl* mGlobalPostFxButton = nullptr;
  SettingsPopupControl* mNamPopups[kNumBands] = {nullptr, nullptr, nullptr};
  SettingsPopupControl* mGatePopup = nullptr;
  // Mix dial span inside the CAB panel, shared by the layout and
  // UpdateRoutingUi() so every routing mode lines up.
  IRECT mIRMixSpan;
  // Children of popup layers: IGraphics::DisableControl() only walks top-level
  // controls, so keep pointers for direct dimming/hiding.
  IControl* mGlobalIRMixControl = nullptr;
  IControl* mIRMixLeftControl = nullptr;
  IControl* mIRMixRightControl = nullptr;
  IControl* mIRMixCenterControl = nullptr;
  IControl* mSplitModeControl = nullptr;
  IControl* mAmpCountControl = nullptr;
  IControl* mAmpModeControl = nullptr;
  IControl* mIRLevelControls[kNumIRSlots] = {nullptr, nullptr};
  IControl* mReverbLevelControl = nullptr;
  IControl* mReverbTrimControl = nullptr;
  IControl* mReverbLowPassControl = nullptr;
  IControl* mReverbHighPassControl = nullptr;
  OutputWidenSplitControl* mOutputWidenControl = nullptr;
  PresetNavControl* mPresetNavControl = nullptr;
  PresetManagerPopupControl* mPresetPopup = nullptr;
  PresetSaveCopyPopupControl* mSaveCopyPopup = nullptr;
  PresetRenamePopupControl* mRenamePopup = nullptr;
  PresetCreateFolderPopupControl* mCreateFolderPopup = nullptr;

  iplug::IPeakAvgSender<2> mInputMeterSender;
  iplug::IPeakAvgSender<2> mOutputMeterSender;

  std::vector<iplug::sample> mInput[kNumPaths];
  std::vector<iplug::sample> mBandBuffers[kNumBands][kNumPaths];
  std::vector<iplug::sample> mMix[kNumPaths];
  std::vector<iplug::sample> mDry[kNumPaths];
  std::vector<iplug::sample> mIRScratch[kNumIRSlots][kNumPaths];
  std::vector<iplug::sample> mReverbScratch[kNumPaths];
  // [pass][output]: pass 0 is driven by final L, pass 1 by final R.
  std::vector<iplug::sample> mReverbStereoWet[2][2];
  // Linked L/R/C detector input built from the raw paths before input gain.
  std::vector<iplug::sample> mGateSidechain;
  // Two contiguous channel blocks [L...][R...] for IPeakAvgSender<2>. In mono
  // routing the same signal is copied to both blocks.
  std::vector<iplug::sample> mInputMeterBuffer;
  std::vector<iplug::sample> mOutputMeterBuffer;
};
