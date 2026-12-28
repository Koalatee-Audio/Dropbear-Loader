#pragma once

// NAM/IR matching state: loaded-file identity, match jobs and their worker,
// and the per-section auto-level bookkeeping. Held by DropbearLoader as the mMatch member.

#include <array>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "DropbearConstants.h"
#include "DspUtils.h"
#include "FxChainController.h" // FxChainScope
#include "IPlugConstants.h"
#include "wdlstring.h"

  enum class MatchKind
  {
    Model,
    IR,
    AutoLevel,
    Restore // state restore: rebuild the FX runtime from the UI mirror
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
    bool lite[Dropbear::kNumBands] = {false, false, false};
    double driveDb[Dropbear::kNumBands] = {0.0, 0.0, 0.0};
    double levelDb[Dropbear::kNumBands] = {0.0, 0.0, 0.0};
    double eqDb[Dropbear::kNumBands][3] = {{0.0, 0.0, 0.0}, {0.0, 0.0, 0.0}, {0.0, 0.0, 0.0}};
    bool mute[Dropbear::kNumBands] = {false, false, false};
    bool solo[Dropbear::kNumBands] = {false, false, false};
    bool irBypass[Dropbear::kNumBands] = {false, false, false};
    double namGain[Dropbear::kNumBands] = {1.0, 1.0, 1.0};
    std::string modelPaths[Dropbear::kNumBands];

    bool irMatch = true;
    double irInDb = 0.0;
    double irOutDb = 0.0;
    double monoMixPercent = 50.0;
    double leftMixPercent = 0.0;
    double rightMixPercent = 100.0;
    double centerMixPercent = 50.0;
    double irSlotLevelDb[Dropbear::kNumIRSlots] = {0.0, 0.0};
    double irGain[Dropbear::kNumIRSlots] = {1.0, 1.0};
    std::string irPaths[Dropbear::kNumIRSlots];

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
    // Restore only: paths and load counters captured by UnserializeState().
    // The counters let the worker skip a target a newer user load replaced.
    std::array<std::string, Dropbear::kNumBands> restoreModelPaths;
    std::array<std::string, Dropbear::kNumIRFiles> restoreIRPaths;
    std::array<int, Dropbear::kNumBands> restoreModelCounters{};
    std::array<int, Dropbear::kNumIRFiles> restoreIRCounters{};
  };

/**
 * Shell services the match scheduling layer needs: sample rate, parameters,
 * label refresh and the DSP handoff it cannot own (staging, failure recovery,
 * job execution). Implemented by DropbearLoader so the controller never
 * includes the plugin header.
 */
struct MatchHost
{
  virtual ~MatchHost() = default;

  virtual bool ShuttingDown() const = 0;
  virtual double SampleRate() const = 0;
  virtual double ParamValue(int index) const = 0;
  virtual void MarkLabelsDirty() = 0;
  // Hands a measured model/IR to the audio thread. False means the file could
  // not be staged.
  virtual bool StageMatchedModel(int band, const char* path, double sampleRate, double gain) = 0;
  virtual bool StageMatchedIR(int slot, const char* path, double sampleRate, double gain) = 0;
  // Applies a measured gain to the already active DSP (no file swap).
  virtual void ApplyModelMatchGain(int band, double gain) = 0;
  virtual void ApplyIRMatchGain(int slot, double gain) = 0;
  virtual void ReportLoadFailure(bool isModel, int index, const std::string& path,
                                 const std::string& reason) = 0;
  // Executes one queued job; the DSP graph it renders through lives in the shell.
  virtual void RunMatchJob(const MatchJob& job) = 0;
};

struct MatchController
{
  // Wiring, done once by the shell constructor.
  void Init(MatchHost& host) { mHost = &host; }

  MatchHost* mHost = nullptr;

  std::atomic<double> mNamMatchedGain[Dropbear::kNumBands];
  // A load that is waiting for its measurement keeps the old DSP active. The
  // flag stays set through superseding match jobs until the new file is staged.
  std::atomic<bool> mPendingModelApply[Dropbear::kNumBands];
  std::atomic<bool> mMatchPending[Dropbear::kNumBands];
  std::atomic<bool> mMatchFailed[Dropbear::kNumBands];
  std::atomic<int> mMatchGeneration[Dropbear::kNumBands];

  WDL_String mMatchKeyPath[Dropbear::kNumBands];
  int mMatchKeyCounter[Dropbear::kNumBands] = {-1, -1, -1};
  double mMatchKeySampleRate[Dropbear::kNumBands] = {0.0, 0.0, 0.0};
  bool mMatchKeyLite[Dropbear::kNumBands] = {false, false, false};
  bool mNamMatchKeyEnabled[Dropbear::kNumBands] = {false, false, false};
  bool mMatchKeyValid[Dropbear::kNumBands] = {false, false, false};

  std::atomic<double> mIRMatchedGain[Dropbear::kNumIRFiles];
  // Same deferred handoff as mPendingModelApply, for IR A/B and the reverb IR.
  std::atomic<bool> mPendingIRApply[Dropbear::kNumIRFiles];
  std::atomic<bool> mIRMatchPending[Dropbear::kNumIRFiles];
  std::atomic<bool> mIRMatchFailed[Dropbear::kNumIRFiles];
  std::atomic<int> mIRMatchGeneration[Dropbear::kNumIRFiles];

  WDL_String mIRMatchKeyPath[Dropbear::kNumIRFiles];
  int mIRMatchKeyCounter[Dropbear::kNumIRFiles] = {-1, -1, -1};
  double mIRMatchKeySampleRate[Dropbear::kNumIRFiles] = {0.0, 0.0, 0.0};
  bool mIRMatchKeyEnabled[Dropbear::kNumIRFiles] = {false, false, false};
  bool mIRMatchKeyStereo[Dropbear::kNumIRFiles] = {false, false, false};
  bool mIRMatchKeyValid[Dropbear::kNumIRFiles] = {false, false, false};
  std::thread mMatchThread;
  std::mutex mMatchThreadMutex;
  std::condition_variable mMatchThreadCv;
  std::deque<MatchJob> mMatchThreadQueue;
  std::atomic<bool> mMatchThreadStop{false};

  // Auto-level state, one slot per button: bands 0-2, IR OUT, REVERB OUT and
  // the main OUTPUT. The generation supersedes a running measurement; the
  // result is applied on the UI thread from OnIdle().
  std::atomic<int> mAutoLevelGeneration[Dropbear::kNumAutoLevelSlots];
  std::atomic<bool> mAutoLevelPending[Dropbear::kNumAutoLevelSlots];
  std::atomic<bool> mAutoLevelResultReady[Dropbear::kNumAutoLevelSlots];
  std::atomic<double> mAutoLevelResultDb[Dropbear::kNumAutoLevelSlots];
  // Scope/band captured when the FX-chain auto-level button is clicked, so the
  // result lands on that chain even if the popup is reopened elsewhere.
  FxChainScope mAutoLevelChainScope = FxChainScope::BlockPost;
  int mAutoLevelChainBand = 0;
  WDL_String mModelPaths[Dropbear::kNumBands];
  // Indexes 0/1 are shared IR A/B; index 2 is the final reverb IR.
  WDL_String mSharedIRPaths[Dropbear::kNumIRFiles];
  // Published by the loader so the offline match knows whether the reverb IR
  // is mono or stereo before the audio thread applies the staged change.
  std::atomic<bool> mReverbIRStereo{false};
  int mModelLoadCounter[Dropbear::kNumBands] = {0, 0, 0};
  int mIRLoadCounter[Dropbear::kNumIRFiles] = {0, 0, 0};
  // Path/counter of the DSP that was active before a deferred load replaced the
  // stored path. A failed deferred load restores it so labels, arrows and the
  // next matching pass agree with the audio that is still playing.
  WDL_String mPreviousModelPath[Dropbear::kNumBands];
  WDL_String mPreviousIRPath[Dropbear::kNumIRFiles];
  int mPreviousModelCounter[Dropbear::kNumBands] = {0, 0, 0};
  int mPreviousIRCounter[Dropbear::kNumIRFiles] = {0, 0, 0};

  // Guards the path strings: they are written by loads (which can happen on
  // a state-restore thread) and read by the UI and state serialization.
  mutable std::mutex mPathMutex;

  // --- scheduling layer ---------------------------------------------------
  // Everything here runs on the UI thread except MatchThreadFn, the worker
  // loop. Rendering and applying the measured DSP stays with the shell, which
  // owns the audio graph.

  /** Detects model/IR, lite and gain-match changes and queues the right jobs. */
  void UpdateMatching();
  /** Queues a match, keeping the current gain until the measurement completes. */
  void RequestModelMatch(int band, const char* path, bool lite, bool applyOnComplete);
  void CancelModelMatch(int band);
  /** Queues an IR gain-match measurement without resetting the active IR's gain. */
  void RequestIRMatch(int slot, const char* path, bool stereoIR, bool applyOnComplete);
  void CancelIRMatch(int slot);
  void MatchThreadFn();

  /** Puts the previous path/counter back after a failed deferred load. */
  void RestoreFileTarget(bool isModel, int index, const std::string& path, int counter);

  // --- measured renders ---------------------------------------------------
  // These use private chains and only reach the shell to stage a file or apply
  // a gain, so they live with the job queue. Auto-level and restore still run
  // in the shell because they render through the whole audio graph.
  void RunModelMatch(const MatchJob& job);
  void RunIRMatch(const MatchJob& job);
  void RunReverbMatch(const MatchJob& job);
};
