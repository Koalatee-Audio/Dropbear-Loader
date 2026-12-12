#include "DropbearLoader.h"
#include "DropbearLoaderInternal.h"
#include "LibrarySession.h"
#include "AutoLevel.h"
#include "DspUtils.h"
#include "EffectChain.h"
#include "GainRange.h"
#include "IPlug_include_in_plug_src.h"
#include "IControls.h"
#include "IconsFontaudio.h"
#include "IconsFontRemix.h"
#include "MeterMath.h"
#include "PresetManager.h"
#include "ReverbMix.h"
#include "ReverbNormalizer.h"
#include "StateFormat.h"
#include "BpmControl.h"
#include "ConvolutionIRLoader.h"
#include "FxChainGainControl.h"
#include "MatchConstants.h"
#include "FxPedalBoardControl.h"
#include "UiControls.h"
#include "dirscan.h"
#include "wav.h" // nam::detail::load_wav_ir for convolution reverb pedals

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <iterator>
#include <utility>
#include <vector>

namespace
{

// Case-insensitive comparison used to sort and match model filenames.
bool EqualsNoCase(const char* a, const char* b)
{
  while (*a != '\0' && *b != '\0')
  {
    if (std::tolower(static_cast<unsigned char>(*a)) != std::tolower(static_cast<unsigned char>(*b)))
      return false;

    ++a;
    ++b;
  }

  return *a == *b;
}

bool LessNoCase(const char* a, const char* b)
{
  while (*a != '\0' && *b != '\0')
  {
    const int ca = std::tolower(static_cast<unsigned char>(*a));
    const int cb = std::tolower(static_cast<unsigned char>(*b));

    if (ca != cb)
      return ca < cb;

    ++a;
    ++b;
  }

  return static_cast<unsigned char>(*a) < static_cast<unsigned char>(*b);
}

// Collects the files with the given extension that sit next to the given file,
// sorted by name, so the previous/next buttons can step through the folder.
void CollectFilesWithExt(const char* filePath, const char* extension, std::vector<WDL_String>& files)
{
  files.clear();

  if (filePath == nullptr || filePath[0] == '\0' || extension == nullptr)
    return;

  WDL_String dir(filePath);

  if (dir.remove_filepart() == 0)
    return;

  WDL_DirScan scan;

  if (scan.First(dir.Get()) != 0)
    return;

  do
  {
    if (scan.GetCurrentIsDirectory())
      continue;

    WDL_String name(scan.GetCurrentFN());

    if (!EqualsNoCase(name.get_fileext(), extension))
      continue;

    WDL_String full;
    scan.GetCurrentFullFN(&full);
    files.push_back(full);
  } while (scan.Next() == 0);

  std::sort(files.begin(), files.end(),
            [](const WDL_String& a, const WDL_String& b) { return LessNoCase(a.get_filepart(), b.get_filepart()); });
}

// Returns the index of the previous/next file in a sorted folder listing,
// wrapping around, or -1 when there is nothing to step through.
int NextFileIndex(const std::vector<WDL_String>& files, const WDL_String& currentPath, int direction)
{
  const int count = static_cast<int>(files.size());

  if (count < 2 || direction == 0)
    return -1;

  int index = -1;

  for (int i = 0; i < count; i++)
  {
    if (EqualsNoCase(files[static_cast<size_t>(i)].get_filepart(), currentPath.get_filepart()))
    {
      index = i;
      break;
    }
  }

  // If the loaded file is not part of the folder listing, start at the first
  // or last file so the buttons still do something useful.
  return index < 0 ? (direction > 0 ? 0 : count - 1)
                   : ((index + direction) % count + count) % count;
}

// Appends a status fragment with a readable separator.
void AppendStatus(WDL_String& text, const char* part)
{
  if (text.GetLength() > 0)
    text.Append(" | ");

  text.Append(part);
}





static_assert(std::size(kBandColors) == 3);
static_assert(std::size(kMuteParams) == 3);
static_assert(std::size(kSoloParams) == 3);
static_assert(std::size(kIRBypassParams) == 3);
static_assert(std::size(kEqParams) == 3);
static_assert(std::size(kEqParams[0]) == 3);
static_assert(std::size(kLevelParams) == 3);
static_assert(std::size(kDriveParams) == 3);
static_assert(std::size(kBandNames) == 3);
static_assert(std::size(kModelLabelTags) == 3);
static_assert(std::size(kLoadTags) == 3);
static_assert(std::size(kNamSettingsTags) == 3);
static_assert(std::size(kNamUnloadTags) == 3);
static_assert(std::size(kStepTags) == 3);
static_assert(std::size(kStepTags[0]) == 2);
static_assert(std::size(kBandHeaderTags) == 3);
static_assert(std::size(kSharedIRLabelTags) == 2);
static_assert(std::size(kSharedIRLoadTags) == 2);
static_assert(std::size(kSharedIRStepTags) == 2);
static_assert(std::size(kSharedIRClearTags) == 2);


// Dialog headings reuse the panel heading so a pop-up always names the same
// block the user clicked.
WDL_String CompPopupTitle(int block, bool ampMode, int ampCountIndex, int splitMode)
{
  WDL_String title;
  title.SetFormatted(64, "%s POST COMP", BlockTitle(block, ampMode, ampCountIndex, splitMode));
  return title;
}








// Applies the old smoothing sequence verbatim: snap once within 1e-9, ramp per
// sample, then settle within 1e-6. extraGain is folded into the same cast so
// IR mix weights do not add a second rounding step.
void ApplySmoothedGain(iplug::sample* buffer, int nFrames, DspUtils::ExpSmoother& smoother, double target,
                       double extraGain = 1.0)
{
  if (std::abs(smoother.Value() - target) <= 1e-9)
    smoother.SetValue(target);

  if (smoother.Value() == 1.0 && target == 1.0 && extraGain == 1.0)
    return;

  for (int i = 0; i < nFrames; i++)
    buffer[i] *= static_cast<iplug::sample>(extraGain * smoother.Step(target));

  smoother.SnapIfClose(target);
}

// State v3 uses shrunk param block; runtime param count remains kNumParams.





} // namespace

DropbearLoader::DropbearLoader(const InstanceInfo& info)
: Plugin(info, MakeConfig(kNumParams, kNumPresets))
{
  mPresetChangeAlive->owner = this;

  // Parameter initialization and the first layout are not user edits. The
  // editor opens as "New Preset" with a clean flag.
  mPresetDirtySuppression.store(1);

  for (int b = 0; b < kNumBands; b++)
  {
    mNamMatchedGain[b].store(1.0);
    mPendingModelApply[b].store(false);
    mResetNamMatchSmoother[b].store(false);
    mMatchPending[b].store(false);
    mMatchFailed[b].store(false);
    mMatchGeneration[b].store(0);
  }

  for (int slot = 0; slot < kNumIRFiles; slot++)
  {
    mIRMatchedGain[slot].store(1.0);
    mPendingIRApply[slot].store(false);
    mResetIRMatchSmoother[slot].store(false);
    mIRMatchPending[slot].store(false);
    mIRMatchFailed[slot].store(false);
    mIRMatchGeneration[slot].store(0);
  }

  for (int slot = 0; slot < kNumAutoLevelSlots; slot++)
  {
    mAutoLevelGeneration[slot].store(0);
    mAutoLevelPending[slot].store(false);
    mAutoLevelResultReady[slot].store(false);
    mAutoLevelResultDb[slot].store(0.0);
  }

  GetParam(kInputGain)->InitDouble("Input", 0.0, GainRange::kMinDb, GainRange::kMaxDb, GainRange::kStepDb, "dB");
  GetParam(kLowSplit)->InitDouble("Low Split", 250.0, 40.0, 2000.0, 1.0, "Hz");
  GetParam(kHighSplit)->InitDouble("High Split", 3000.0, 400.0, 16000.0, 1.0, "Hz");
  GetParam(kLowLevel)->InitDouble("Low Level", 0.0, -24.0, 24.0, 0.1, "dB");
  GetParam(kMidLevel)->InitDouble("Mid Level", 0.0, -24.0, 24.0, 0.1, "dB");
  GetParam(kHighLevel)->InitDouble("High Level", 0.0, -24.0, 24.0, 0.1, "dB");
  GetParam(kOutputGain)->InitDouble("Output", 0.0, GainRange::kMinDb, GainRange::kMaxDb, GainRange::kStepDb, "dB");

  GetParam(kGateEnable)->InitBool("Noise Gate", false);
  GetParam(kGateThreshold)->InitDouble("Gate Threshold", -60.0, -90.0, 0.0, 0.5, "dB");
  GetParam(kLowMute)->InitBool("Low Mute", false);
  GetParam(kMidMute)->InitBool("Mid Mute", false);
  GetParam(kHighMute)->InitBool("High Mute", false);
  GetParam(kLowSolo)->InitBool("Low Solo", false);
  GetParam(kMidSolo)->InitBool("Mid Solo", false);
  GetParam(kHighSolo)->InitBool("High Solo", false);
  GetParam(kNamLite)->InitBool("NAM Lite", false);

  GetParam(kNamGainMatch)->InitBool("NAM Gain Match", true);
  GetParam(kEqLow)->InitDouble("Low EQ Low", 0.0, -15.0, 15.0, 0.1, "dB");
  GetParam(kEqMid)->InitDouble("Low EQ Mid", 0.0, -15.0, 15.0, 0.1, "dB");
  GetParam(kEqHigh)->InitDouble("Low EQ High", 0.0, -15.0, 15.0, 0.1, "dB");

  GetParam(kSharedIRIn)->InitDouble("Shared IR In", 0.0, -24.0, 24.0, 0.1, "dB");
  GetParam(kSharedIROut)->InitDouble("Shared IR Out", 0.0, -24.0, 24.0, 0.1, "dB");
  GetParam(kSharedIRMix)->InitDouble("IR Mix", 50.0, 0.0, 100.0, 0.1, "%");
  GetParam(kIRGainMatch)->InitBool("CAB Gain Match", true);
  GetParam(kIRALevel)->InitDouble("IR A Level", 0.0, -24.0, 24.0, 0.1, "dB");
  GetParam(kIRBLevel)->InitDouble("IR B Level", 0.0, -24.0, 24.0, 0.1, "dB");
  GetParam(kLowIRBypass)->InitBool("Low IR Bypass", false);
  GetParam(kMidIRBypass)->InitBool("Mid IR Bypass", false);
  GetParam(kHighIRBypass)->InitBool("High IR Bypass", false);

  GetParam(kMidEqLow)->InitDouble("Mid EQ Low", 0.0, -15.0, 15.0, 0.1, "dB");
  GetParam(kMidEqMid)->InitDouble("Mid EQ Mid", 0.0, -15.0, 15.0, 0.1, "dB");
  GetParam(kMidEqHigh)->InitDouble("Mid EQ High", 0.0, -15.0, 15.0, 0.1, "dB");
  GetParam(kHighEqLow)->InitDouble("High EQ Low", 0.0, -15.0, 15.0, 0.1, "dB");
  GetParam(kHighEqMid)->InitDouble("High EQ Mid", 0.0, -15.0, 15.0, 0.1, "dB");
  GetParam(kHighEqHigh)->InitDouble("High EQ High", 0.0, -15.0, 15.0, 0.1, "dB");
  GetParam(kPostFilter)->InitBool("Band Limit", true);
  GetParam(kSplitMode)->InitEnum("Split Mode", 0, {"1 Band", "2 Bands", "3 Bands"});
  // LR4 remains the default so existing presets and renders keep their sound.
  GetParam(kCrossoverAlign)->InitEnum("Crossover Align", BandSplitter::kDefaultAlignment, {"BW2", "LR2", "LR4"});

  // New instances open in AMP mode with one centre/full-range block. SPLIT is
  // still available and keeps the legacy topology/render when selected.
  GetParam(kAmpModeEnabled)->InitBool("Amp Mode", true);
  GetParam(kAmpCount)->InitEnum("Amp Count", 0, {"1 AMP", "2 AMPS", "3 AMPS"});
  GetParam(kIRMixCenter)->InitDouble("IR Mix Center", 50.0, 0.0, 100.0, 0.1, "%");
  GetParam(kAmpMixInitialized)->InitBool("Amp Mix Initialized", false);

  // Off by default, so both legacy mono routing and stereo input are unchanged.
  // The editable tap is bounded to 5-15 ms and ignored while input is stereo.
  GetParam(kWidenEnable)->InitBool("Stereo Widening", false);
  GetParam(kWidenDelayMs)->InitDouble("Widen Delay", DspUtils::kWidenDefaultMs, DspUtils::kWidenMinMs,
                                      DspUtils::kWidenMaxMs, 0.1, "ms");

  // Final reverb IR. The send is calibrated so 0 dB places the matched wet
  // signal about 12 dB below the dry signal. Filter corners start fully open.
  GetParam(kReverbLevelDb)->InitDouble("Reverb Out", 0.0, -60.0, 12.0, 0.1, "dB");
  GetParam(kReverbIRLowPassHz)
    ->InitDouble("Reverb Low Pass", ReverbStage::kDefaultLowPassHz, ReverbStage::kMinLowPassHz,
                 ReverbStage::kMaxLowPassHz, 1.0, "Hz");
  GetParam(kReverbIRHighPassHz)
    ->InitDouble("Reverb High Pass", ReverbStage::kDefaultHighPassHz, ReverbStage::kMinHighPassHz,
                 ReverbStage::kMaxHighPassHz, 1.0, "Hz");
  GetParam(kReverbTrimDb)->InitDouble("Reverb Trim", 0.0, -24.0, 24.0, 0.1, "dB");
  GetParam(kReverbMatchEnable)->InitBool("Reverb Match", true);

  // Per-band gain into the model. NAM Gain Match measures at the reference input
  // level, so this deliberately changes how hard the capture is driven.
  GetParam(kLowDrive)->InitDouble("Low Drive", 0.0, -24.0, 24.0, 0.1, "dB");
  GetParam(kMidDrive)->InitDouble("Mid Drive", 0.0, -24.0, 24.0, 0.1, "dB");
  GetParam(kHighDrive)->InitDouble("High Drive", 0.0, -24.0, 24.0, 0.1, "dB");

  // Tempo. In standalone builds the footer lets you edit this; plugin builds
  // report the DAW tempo instead (see CurrentBpm()).
  GetParam(kBpm)->InitDouble("BPM", 120.0, 20.0, 300.0, 1.0, "BPM");

  GetParam(kGateAttack)
    ->InitDouble("Gate Attack", NoiseGate::kDefaultAttackMs, 0.01, 50.0, 0.01, "ms");
  GetParam(kGateCloseFade)
    ->InitDouble("Gate Close Fade", NoiseGate::kDefaultCloseFadeMs, 0.1, 1000.0, 0.1, "ms");
  GetParam(kGateDetectSmooth)
    ->InitDouble("Gate Detect Smooth", NoiseGate::kDefaultDetectSmoothMs, 0.1, 200.0, 0.1, "ms");
  GetParam(kGateHold)->InitDouble("Gate Hold", NoiseGate::kDefaultHoldMs, 0.0, 500.0, 1.0, "ms");
  GetParam(kGateHysteresis)
    ->InitDouble("Gate Hysteresis", NoiseGate::kDefaultHysteresisDb, 0.0, 24.0, 0.5, "dB");

  GetParam(kInputStereoMode)->InitBool("Stereo Input", false);
  GetParam(kOutputStereoMode)->InitBool("Stereo Output", false);
  GetParam(kIRMixLeft)->InitDouble("IR Mix Left", 0.0, 0.0, 100.0, 0.1, "%");
  GetParam(kIRMixRight)->InitDouble("IR Mix Right", 100.0, 0.0, 100.0, 0.1, "%");

  // Capture the factory-default state while every parameter still holds its
  // Init value and no model/IR file is loaded. StartNewPreset() restores this
  // chunk through the normal state-restore path, before any host restore.
  WriteState(mDefaultStateChunk);

  for (int side = 0; side < kNumPaths; side++)
  {
    mInput[side].assign(BandSplitter::kMaxBlockSize, 0.0);
    mMix[side].assign(BandSplitter::kMaxBlockSize, 0.0);
    mDry[side].assign(BandSplitter::kMaxBlockSize, 0.0);
    mReverbScratch[side].assign(BandSplitter::kMaxBlockSize, 0.0);

    for (int b = 0; b < kNumBands; b++)
      mBandBuffers[b][side].assign(BandSplitter::kMaxBlockSize, 0.0);

    for (auto& scratch : mIRScratch)
      scratch[side].assign(BandSplitter::kMaxBlockSize, 0.0);
  }

  for (int pass = 0; pass < 2; pass++)
  {
    for (int out = 0; out < 2; out++)
      mReverbStereoWet[pass][out].assign(BandSplitter::kMaxBlockSize, 0.0);
  }

  mGateSidechain.assign(BandSplitter::kMaxBlockSize, 0.0);
  mInputMeterBuffer.assign(BandSplitter::kMaxBlockSize * 2, 0.0);
  mOutputMeterBuffer.assign(BandSplitter::kMaxBlockSize * 2, 0.0);

#if IPLUG_EDITOR
  // The layout is fixed-pixel and designed for PLUG_WIDTH x PLUG_HEIGHT, so
  // that is the minimum: below it panels and popups overlap. It can still grow.
  SetSizeConstraints(PLUG_WIDTH, 3840, PLUG_HEIGHT, 2160);

  mMakeGraphicsFunc = [&]() {
    return MakeGraphics(*this, PLUG_WIDTH, PLUG_HEIGHT, PLUG_FPS, GetScaleForScreen(PLUG_WIDTH, PLUG_HEIGHT));
  };

  mLayoutFunc = [this](IGraphics* pGraphics) {
    // A window/host resize re-runs this layout for the new bounds. Drop the
    // previous control tree first (the deferred resize waits until nothing is
    // captured) so controls are rebuilt instead of duplicated.
    if (pGraphics->NControls() > 0)
      pGraphics->RemoveControls(0);

    AttachEditorChrome(pGraphics);


    const int initialSplitMode =
      std::clamp(static_cast<int>(std::lround(GetParam(kSplitMode)->Value())), 0, 2);
    const bool initialAmpMode = GetParam(kAmpModeEnabled)->Value() > 0.5;
    const int initialAmpCount =
      std::clamp(static_cast<int>(std::lround(GetParam(kAmpCount)->Value())), 0, 2);

    const EditorRects rects(*pGraphics, pGraphics->GetBounds(), initialSplitMode, initialAmpMode, initialAmpCount);

    BuildHeader(pGraphics, rects);
    BuildGlobalRow(pGraphics, rects);
    BuildBandPanels(pGraphics, rects);
    BuildCabRoom(pGraphics, rects);
    BuildFooter(pGraphics, rects);
    BuildPopupLayers(pGraphics, rects);

    UpdateFileLabels();
    UpdateBandUi();
    UpdateGateUi();
    UpdateRoutingUi();
    // The rebuild replaced the preset controls; restore their dynamic labels
    // and disabled states on the next idle pass.
    mNeedsPresetUiUpdate.store(true, std::memory_order_release);
  };
#endif

  // Offline matching runs on its own thread so loading a model and sweeping it
  // never blocks the audio callback.
  mMatchThread = std::thread(&DropbearLoader::MatchThreadFn, this);

  SetPresetBaseline();
  mPresetDirtySuppression.store(0);
}

DropbearLoader::~DropbearLoader()
{
  {
    std::lock_guard<std::mutex> lock(mPresetChangeAlive->mutex);
    mPresetChangeAlive->alive = false;
    mPresetChangeAlive->owner = nullptr;
  }
  mShuttingDown.store(true);

  {
    std::lock_guard<std::mutex> lock(mMatchThreadMutex);
    mMatchThreadStop.store(true);
    mMatchThreadQueue.clear();
  }

  mMatchThreadCv.notify_all();

  if (mMatchThread.joinable())
    mMatchThread.join();

  // Reclaim commands the audio thread never consumed and anything it retired.
  {
    std::unique_ptr<FxCommand> command;
    while (mFxCommands.Pop(command))
    {
    }
  }
  while (mFxTrashPending != nullptr)
  {
    FxCommand* next = mFxTrashPending->next;
    delete mFxTrashPending;
    mFxTrashPending = next;
  }
  DrainFxTrash();

  DestroyStandaloneChrome();
}

#if IPLUG_DSP
void DropbearLoader::OnReset()
{
  const double sampleRate = GetSampleRate() > 0.0 ? GetSampleRate() : 48000.0;
  mSampleRate.store(sampleRate, std::memory_order_release);

  ResetCpuBlockTiming();

  PrepareAudioState(sampleRate);
}

DspUtils::RoutingLayout DropbearLoader::GetRoutingLayout() const
{
  const bool ampMode = GetParam(kAmpModeEnabled)->Value() > 0.5;
  const int ampCount = std::clamp(static_cast<int>(std::lround(GetParam(kAmpCount)->Value())), 0, 2);
  const int splitMode = std::clamp(static_cast<int>(std::lround(GetParam(kSplitMode)->Value())), 0, 2);
  const bool inputStereo = GetParam(kInputStereoMode)->Value() > 0.5;
  bool outputStereo = GetParam(kOutputStereoMode)->Value() > 0.5;

  // State and UI force this already; keep the audio thread defensive in case
  // host automation changes parameters without going through OnParamChange().
  DspUtils::EnforceAmpModeRoutingInvariant(ampMode, ampCount, outputStereo);

  return DspUtils::ResolveRoutingLayout(ampMode, ampCount, splitMode, inputStereo || outputStereo);
}

void DropbearLoader::ApplyAmpMixDefaultsIfNeeded()
{
  if (mApplyingAmpMixDefaults || GetParam(kAmpMixInitialized)->Value() > 0.5)
    return;

  const bool ampMode = GetParam(kAmpModeEnabled)->Value() > 0.5;
  const int ampCount = std::clamp(static_cast<int>(std::lround(GetParam(kAmpCount)->Value())), 0, 2);

  if (!ampMode || !DspUtils::AmpModeForcesStereo(ampCount))
    return;

  mApplyingAmpMixDefaults = true;

  const DspUtils::AmpIRMixDefaults defaults = DspUtils::DefaultAmpIRMix(ampCount + 1);

  SetParameterValue(kIRMixLeft, defaults.left);
  SetParameterValue(kIRMixRight, defaults.right);
  SetParameterValue(kIRMixCenter, defaults.center);
  SetParameterValue(kAmpMixInitialized, 1.0);

  mApplyingAmpMixDefaults = false;
  mNeedsLabelUpdate.store(true);
}

void DropbearLoader::ResetGainSmoothers(double sampleRate)
{
  // 10 ms ramp: short enough to feel immediate, long enough to remove zipper.
  const double coeff = DspUtils::ExpCoeffSeconds(0.01, sampleRate);
  const double bandOut[kNumBands] = {
    DBToAmp(GetParam(kLowLevel)->Value()),
    DBToAmp(GetParam(kMidLevel)->Value()),
    DBToAmp(GetParam(kHighLevel)->Value()),
  };

  for (int path = 0; path < kNumPaths; path++)
  {
    mInputGainSmoother[path].Reset(DBToAmp(GetParam(kInputGain)->Value()));
    mInputGainSmoother[path].SetCoeff(coeff);
    mOutputGainSmoother[path].Reset(DBToAmp(GetParam(kOutputGain)->Value()));
    mOutputGainSmoother[path].SetCoeff(coeff);
    mIRInSmoother[path].Reset(DBToAmp(GetParam(kSharedIRIn)->Value()));
    mIRInSmoother[path].SetCoeff(coeff);
    mIROutSmoother[path].Reset(DBToAmp(GetParam(kSharedIROut)->Value()));
    mIROutSmoother[path].SetCoeff(coeff);

    for (int b = 0; b < kNumBands; b++)
    {
      mBlockOutSmoother[b][path].Reset(bandOut[b]);
      mBlockOutSmoother[b][path].SetCoeff(coeff);
    }
  }
}

void DropbearLoader::PrepareAudioState(double sampleRate)
{
  // Runs on setup (OnReset) or off-thread: this is the only audio-state reset
  // allowed to allocate, prewarm models or resize scratch buffers. Routing
  // changes use ResetAudioStateNoAlloc() instead.
  // Both sides are reset even when only one is active, so a routing switch can
  // start from clean filter/detector/convolution state without another reset.
  for (int side = 0; side < kNumPaths; side++)
  {
    mSplitters[side].Reset(sampleRate);
    mSplitters[side].SetAlignment(
      std::clamp(static_cast<int>(std::lround(GetParam(kCrossoverAlign)->Value())), 0, 2));
    mSplitters[side].SetCrossovers(GetParam(kLowSplit)->Value(), GetParam(kHighSplit)->Value(), true);
    mGates[side].Reset(sampleRate);
    mGlobalPre[side].Reset(sampleRate);
    mGlobalPost[side].Reset(sampleRate);

    for (int b = 0; b < kNumBands; b++)
    {
      mBlockPre[b][side].Reset(sampleRate);
      mBlockPost[b][side].Reset(sampleRate);
    }
  }

  for (int b = 0; b < kNumBands; b++)
  {
    for (int side = 0; side < kNumPaths; side++)
      mBands[b][side].Reset(sampleRate, BandSplitter::kMaxBlockSize);
  }

  for (int slot = 0; slot < kNumIRSlots; slot++)
  {
    for (int side = 0; side < kNumPaths; side++)
      mSharedIRChains[slot][side].Reset(sampleRate, BandSplitter::kMaxBlockSize);
  }

  const double reverbHighPassHz = GetParam(kReverbIRHighPassHz)->Value();
  const double reverbLowPassHz = GetParam(kReverbIRLowPassHz)->Value();

  for (int side = 0; side < kNumPaths; side++)
  {
    mReverbIRChains[side].Reset(sampleRate, BandSplitter::kMaxBlockSize);
    mReverbFilters[side].SetFrequencies(reverbHighPassHz, reverbLowPassHz);
    mReverbFilters[side].Reset(sampleRate);
  }

  for (int pass = 0; pass < 2; pass++)
  {
    for (int out = 0; out < 2; out++)
    {
      mReverbStereoFilters[pass][out].SetFrequencies(reverbHighPassHz, reverbLowPassHz);
      mReverbStereoFilters[pass][out].Reset(sampleRate);
    }
  }

  const double matchCoeff = DspUtils::ExpCoeffSeconds(kMatchSmoothSeconds, sampleRate);
  // ~8 ms fade for mute/solo transitions.
  const double fadeCoeff = DspUtils::ExpCoeffSeconds(0.008, sampleRate);

  for (int b = 0; b < kNumBands; b++)
  {
    for (int side = 0; side < kNumPaths; side++)
    {
      mModelEq[b][side].Reset(sampleRate);
      mModelEq[b][side].SetGains(GetParam(kEqParams[b][0])->Value(), GetParam(kEqParams[b][1])->Value(),
                                 GetParam(kEqParams[b][2])->Value(), true);

      // Offline matching already produced a fixed gain, so start settled on it.
      mNamMatchSmoother[b][side].Reset(mNamMatchedGain[b].load());
      mNamMatchSmoother[b][side].SetCoeff(matchCoeff);

      // Start settled on the drive gain too, so a preset recall or sample-rate
      // change does not ramp from the previous value.
      mDriveSmoother[b][side].Reset(DBToAmp(GetParam(kDriveParams[b])->Value()));
      mDriveSmoother[b][side].SetCoeff(matchCoeff);

      mBandFadeSmoother[b][side].Reset(1.0);
      mBandFadeSmoother[b][side].SetCoeff(fadeCoeff);
    }
  }

  for (int slot = 0; slot < kNumIRFiles; slot++)
  {
    for (int side = 0; side < kNumPaths; side++)
    {
      mIRMatchSmoother[slot][side].Reset(mIRMatchedGain[slot].load());
      mIRMatchSmoother[slot][side].SetCoeff(matchCoeff);
    }
  }

  const bool reverbMatch = GetParam(kReverbMatchEnable)->Value() > 0.5;
  const double reverbMatchGain = reverbMatch ? mIRMatchedGain[kReverbIRSlot].load() : 1.0;
  const double reverbLevel = DBToAmp(GetParam(kReverbLevelDb)->Value());
  const double reverbTrim = DBToAmp(GetParam(kReverbTrimDb)->Value());

  for (int side = 0; side < kNumPaths; side++)
  {
    mIRMatchSmoother[kReverbIRSlot][side].Reset(reverbMatchGain);
    mIRMatchSmoother[kReverbIRSlot][side].SetCoeff(matchCoeff);
    mReverbLevelSmoother[side].Reset(reverbLevel);
    mReverbLevelSmoother[side].SetCoeff(matchCoeff);
    mReverbTrimSmoother[side].Reset(reverbTrim);
    mReverbTrimSmoother[side].SetCoeff(matchCoeff);
  }

  mPostFilterEnabled = GetParam(kPostFilter)->Value() > 0.5;
  // Reset() rebuilt the runtime effects from node descriptions, so any
  // Convolution Reverb IRs have to be re-decoded on the UI thread.
  mNeedsConvolutionIRRefresh.store(true, std::memory_order_release);

  for (int side = 0; side < kNumPaths; side++)
  {
    mInput[side].assign(BandSplitter::kMaxBlockSize, 0.0);
    mMix[side].assign(BandSplitter::kMaxBlockSize, 0.0);
    mDry[side].assign(BandSplitter::kMaxBlockSize, 0.0);
    mReverbScratch[side].assign(BandSplitter::kMaxBlockSize, 0.0);
    mWidenDelayWet[side].Reset(sampleRate);
    mWidenDelayDry[side].Reset(sampleRate);

    for (int b = 0; b < kNumBands; b++)
      mBandBuffers[b][side].assign(BandSplitter::kMaxBlockSize, 0.0);

    for (int slot = 0; slot < kNumIRSlots; slot++)
      mIRScratch[slot][side].assign(BandSplitter::kMaxBlockSize, 0.0);
  }

  for (int pass = 0; pass < 2; pass++)
  {
    for (int out = 0; out < 2; out++)
      mReverbStereoWet[pass][out].assign(BandSplitter::kMaxBlockSize, 0.0);
  }

  mGateSidechain.assign(BandSplitter::kMaxBlockSize, 0.0);
  mInputMeterBuffer.assign(BandSplitter::kMaxBlockSize * 2, 0.0);
  mOutputMeterBuffer.assign(BandSplitter::kMaxBlockSize * 2, 0.0);

  mInputMeterSender.Reset(sampleRate);
  mOutputMeterSender.Reset(sampleRate);
  // Keep iPlug's 5 ms RMS / 1 ms attack / 100 ms decay defaults, but hold peaks
  // long enough to read them without editing framework code.
  mInputMeterSender.SetPeakHoldTimeMs(MeterMath::kPeakHoldMs, sampleRate);
  mOutputMeterSender.SetPeakHoldTimeMs(MeterMath::kPeakHoldMs, sampleRate);

  ResetGainSmoothers(sampleRate);
  mNeedsSlimUpdate.store(true);
}

void DropbearLoader::ResetAudioStateNoAlloc(double sampleRate)
{
  // A routing change reuses the existing runtime graph, scratch buffers and
  // meters; only filter/detector/convolution state is cleared. Everything here
  // must stay allocation-free because it runs in the audio callback.
  const double reverbHighPassHz = GetParam(kReverbIRHighPassHz)->Value();
  const double reverbLowPassHz = GetParam(kReverbIRLowPassHz)->Value();
  const double matchCoeff = DspUtils::ExpCoeffSeconds(kMatchSmoothSeconds, sampleRate);
  const double fadeCoeff = DspUtils::ExpCoeffSeconds(0.008, sampleRate); // ~8 ms mute/solo fade

  for (int side = 0; side < kNumPaths; side++)
  {
    mSplitters[side].Reset(sampleRate);
    mSplitters[side].SetAlignment(
      std::clamp(static_cast<int>(std::lround(GetParam(kCrossoverAlign)->Value())), 0, 2));
    mSplitters[side].SetCrossovers(GetParam(kLowSplit)->Value(), GetParam(kHighSplit)->Value(), true);
    mGates[side].Reset(sampleRate);

    mGlobalPre[side].Flush();
    mGlobalPost[side].Flush();

    for (int b = 0; b < kNumBands; b++)
    {
      mBlockPre[b][side].Flush();
      mBlockPost[b][side].Flush();
    }

    mReverbFilters[side].SetFrequencies(reverbHighPassHz, reverbLowPassHz);
    mReverbFilters[side].Reset(sampleRate);
  }

  // NAM model/IR state is left untouched: resetting a model re-runs its
  // (allocating) setup and prewarm, which belongs to PrepareAudioState().
  for (int pass = 0; pass < 2; pass++)
  {
    for (int out = 0; out < 2; out++)
    {
      mReverbStereoFilters[pass][out].SetFrequencies(reverbHighPassHz, reverbLowPassHz);
      mReverbStereoFilters[pass][out].Reset(sampleRate);
    }
  }

  for (int b = 0; b < kNumBands; b++)
  {
    for (int side = 0; side < kNumPaths; side++)
    {
      mModelEq[b][side].Reset(sampleRate);
      mModelEq[b][side].SetGains(GetParam(kEqParams[b][0])->Value(), GetParam(kEqParams[b][1])->Value(),
                                GetParam(kEqParams[b][2])->Value(), true);

      mNamMatchSmoother[b][side].Reset(mNamMatchedGain[b].load());
      mNamMatchSmoother[b][side].SetCoeff(matchCoeff);
      mDriveSmoother[b][side].Reset(DBToAmp(GetParam(kDriveParams[b])->Value()));
      mDriveSmoother[b][side].SetCoeff(matchCoeff);
      mBandFadeSmoother[b][side].Reset(1.0);
      mBandFadeSmoother[b][side].SetCoeff(fadeCoeff);
    }
  }

  for (int slot = 0; slot < kNumIRFiles; slot++)
  {
    for (int side = 0; side < kNumPaths; side++)
    {
      mIRMatchSmoother[slot][side].Reset(mIRMatchedGain[slot].load());
      mIRMatchSmoother[slot][side].SetCoeff(matchCoeff);
    }
  }

  const bool reverbMatch = GetParam(kReverbMatchEnable)->Value() > 0.5;
  const double reverbMatchGain = reverbMatch ? mIRMatchedGain[kReverbIRSlot].load() : 1.0;

  for (int side = 0; side < kNumPaths; side++)
  {
    mIRMatchSmoother[kReverbIRSlot][side].Reset(reverbMatchGain);
    mIRMatchSmoother[kReverbIRSlot][side].SetCoeff(matchCoeff);
    mReverbLevelSmoother[side].Reset(DBToAmp(GetParam(kReverbLevelDb)->Value()));
    mReverbLevelSmoother[side].SetCoeff(matchCoeff);
    mReverbTrimSmoother[side].Reset(DBToAmp(GetParam(kReverbTrimDb)->Value()));
    mReverbTrimSmoother[side].SetCoeff(matchCoeff);
  }

  mPostFilterEnabled = GetParam(kPostFilter)->Value() > 0.5;
  ResetGainSmoothers(sampleRate);
}

/**
 * Final reverb stage.
 *
 * A mono IR runs independently on each final output channel, preserving the
 * input's stereo placement. A stereo IR is a true 2x2 matrix: each final input
 * feeds both IR outputs through its own convolution state, and the matching
 * outputs are summed. The wet signal keeps running while the level is at zero,
 * which keeps convolution state continuous as the user moves the control.
 */
void DropbearLoader::ApplyReverbStage(sample* left, sample* right, int nFrames)
{
  if (left == nullptr || right == nullptr || nFrames <= 0)
    return;

  const double highPassHz = GetParam(kReverbIRHighPassHz)->Value();
  const double lowPassHz = GetParam(kReverbIRLowPassHz)->Value();

  for (int ch = 0; ch < 2; ch++)
    mReverbFilters[ch].SetFrequencies(highPassHz, lowPassHz);

  for (int pass = 0; pass < 2; pass++)
  {
    for (int out = 0; out < 2; out++)
      mReverbStereoFilters[pass][out].SetFrequencies(highPassHz, lowPassHz);
  }

  const auto statusL = mReverbIRChains[0].GetStatus();
  const auto statusR = mReverbIRChains[1].GetStatus();

  if (!statusL.hasIR || !statusR.hasIR)
  {
    // Do not leave a half-finished fade behind when the IR is unloaded.
    for (int ch = 0; ch < 2; ch++)
      mReverbLevelSmoother[ch].SetValue(0.0);

    return;
  }

  if (static_cast<size_t>(nFrames) > mReverbScratch[0].size() ||
      static_cast<size_t>(nFrames) > mReverbScratch[1].size())
    return;

  sample* dry[2] = {mReverbScratch[0].data(), mReverbScratch[1].data()};
  sample* wet[2] = {left, right};
  const bool stereoReverb = statusL.irChannels == 2;

  if (stereoReverb)
  {
    for (int pass = 0; pass < 2; pass++)
    {
      for (int out = 0; out < 2; out++)
      {
        if (static_cast<size_t>(nFrames) > mReverbStereoWet[pass][out].size())
          return;
      }
    }

    for (int pass = 0; pass < 2; pass++)
    {
      std::copy(wet[pass], wet[pass] + nFrames, dry[pass]);
      mReverbIRChains[pass].ProcessIRToStereo(dry[pass], mReverbStereoWet[pass][0].data(),
                                              mReverbStereoWet[pass][1].data(), nFrames);
    }

    ReverbMix::MixTrueStereoPasses(mReverbStereoFilters, mReverbStereoWet[0][0].data(),
                                   mReverbStereoWet[0][1].data(), mReverbStereoWet[1][0].data(),
                                   mReverbStereoWet[1][1].data(), wet[0], wet[1], nFrames);

    const double matchedGain = GetParam(kReverbMatchEnable)->Value() > 0.5
                                 ? mIRMatchedGain[kReverbIRSlot].load(std::memory_order_acquire)
                                 : 1.0;

    for (int ch = 0; ch < 2; ch++)
      ApplySmoothedGain(wet[ch], nFrames, mIRMatchSmoother[kReverbIRSlot][ch], matchedGain);
  }
  else
  {
    for (int ch = 0; ch < 2; ch++)
    {
      std::copy(wet[ch], wet[ch] + nFrames, dry[ch]);
      mReverbIRChains[ch].ProcessIR(wet[ch], nFrames);
      mReverbFilters[ch].Process(wet[ch], nFrames);

      const double matchedGain = GetParam(kReverbMatchEnable)->Value() > 0.5
                                   ? mIRMatchedGain[kReverbIRSlot].load(std::memory_order_acquire)
                                   : 1.0;
      ApplySmoothedGain(wet[ch], nFrames, mIRMatchSmoother[kReverbIRSlot][ch], matchedGain);
    }
  }

  const double trimTarget = DBToAmp(GetParam(kReverbTrimDb)->Value());

  for (int ch = 0; ch < 2; ch++)
    ApplySmoothedGain(wet[ch], nFrames, mReverbTrimSmoother[ch], trimTarget);

  const double levelTarget = DBToAmp(GetParam(kReverbLevelDb)->Value());

  for (int ch = 0; ch < 2; ch++)
  {
    auto& smoother = mReverbLevelSmoother[ch];

    if (std::abs(smoother.Value() - levelTarget) <= 1e-9)
      smoother.SetValue(levelTarget);

    const bool settled = smoother.Value() == levelTarget;

    if (settled)
    {
      DspUtils::AddWetToDry(wet[ch], dry[ch], wet[ch], static_cast<sample>(levelTarget), nFrames);
    }
    else
    {
      for (int i = 0; i < nFrames; i++)
      {
        const sample level = static_cast<sample>(smoother.Step(levelTarget));
        wet[ch][i] = static_cast<sample>(dry[ch][i] + wet[ch][i] * level);
      }

      smoother.SnapIfClose(levelTarget);
    }
  }
}

void DropbearLoader::PublishBlockTempo()
{
  // Publish the tempo once per block so time-based effects can read a stable
  // value. Plugin builds follow the DAW; standalone uses the editable kBpm.
  const double blockBpm = BlockTempo();
  mCurrentBpm.store(blockBpm, std::memory_order_release);

  // Push tempo into all chains (for tempo-synced delays)
  for (int p = 0; p < kNumPaths; p++)
  {
    mGlobalPre[p].SetTempo(blockBpm);
    mGlobalPost[p].SetTempo(blockBpm);
    for (int b = 0; b < kNumBands; b++)
    {
      mBlockPre[b][p].SetTempo(blockBpm);
      mBlockPost[b][p].SetTempo(blockBpm);
    }
  }
}

void DropbearLoader::ResetRoutingStateIfNeeded()
{
  // A routing switch changes which stateful chains are running. Reset them on
  // the audio thread before applying any queued model/IR mutations. This is a
  // safe reset (avoids stale filter/detector/convolution state) but may be
  // audible as a brief drop; routing toggles are not expected to be automated.
  if (mNeedsRoutingReset.exchange(false, std::memory_order_acq_rel))
    ResetAudioStateNoAlloc(CurrentSampleRate());
}

void DropbearLoader::ApplyStagedEffectGains()
{
  // Gain commands are applied with their DSP swap in ApplyStaging(). Publishing
  // the gain here keeps the atomic target and the new model/IR in the same
  // audio block, so the first sample of a newly loaded file is normalized.
  const auto consumeNamGain = [this](int band, NamChain& chain) {
    double gain = 1.0;
    bool resetSmoother = false;

    if (chain.ConsumeAppliedGain(gain, resetSmoother))
    {
      mNamMatchedGain[band].store(gain, std::memory_order_release);

      if (resetSmoother)
        mResetNamMatchSmoother[band].store(true, std::memory_order_release);
    }
  };

  const auto consumeIRGain = [this](int slot, NamChain& chain) {
    double gain = 1.0;
    bool resetSmoother = false;

    if (chain.ConsumeAppliedGain(gain, resetSmoother))
    {
      mIRMatchedGain[slot].store(gain, std::memory_order_release);

      if (resetSmoother)
        mResetIRMatchSmoother[slot].store(true, std::memory_order_release);
    }
  };

  for (int b = 0; b < kNumBands; b++)
  {
    for (int path = 0; path < kNumPaths; path++)
    {
      mBands[b][path].ApplyStaging();
      consumeNamGain(b, mBands[b][path]);
    }
  }

  for (int slot = 0; slot < kNumIRSlots; slot++)
  {
    for (int path = 0; path < kNumPaths; path++)
    {
      mSharedIRChains[slot][path].ApplyStaging();
      consumeIRGain(slot, mSharedIRChains[slot][path]);
    }
  }

  for (int path = 0; path < kNumPaths; path++)
  {
    mReverbIRChains[path].ApplyStaging();
    consumeIRGain(kReverbIRSlot, mReverbIRChains[path]);
  }

  for (int b = 0; b < kNumBands; b++)
  {
    if (!mResetNamMatchSmoother[b].exchange(false, std::memory_order_acq_rel))
      continue;

    const double gain = mNamMatchedGain[b].load(std::memory_order_acquire);

    for (int path = 0; path < kNumPaths; path++)
      mNamMatchSmoother[b][path].Reset(gain);
  }

  for (int slot = 0; slot < kNumIRFiles; slot++)
  {
    if (!mResetIRMatchSmoother[slot].exchange(false, std::memory_order_acq_rel))
      continue;

    const double gain = mIRMatchedGain[slot].load(std::memory_order_acquire);

    for (int path = 0; path < kNumPaths; path++)
      mIRMatchSmoother[slot][path].Reset(gain);
  }
}

void DropbearLoader::BuildInputPaths(iplug::sample** inputs, int offset, int nChansIn, int numFrames,
                                     bool inputStereo, const DspUtils::RoutingLayout& layout)
{
  // Build raw input paths first. Legacy routing averages connected inputs to
  // mono and optionally duplicates it; stereo input keeps L/R separate.
  // Three-amp stereo uses L / centre-sum / R so the centre amp sits between
  // the outer two. Mono sources are duplicated to every amp.
  const int activePaths = layout.activePaths;

  if (!inputStereo)
  {
    sample sum = 0.0;

    for (int i = 0; i < numFrames; i++)
    {
      sum = 0.0;

      for (int c = 0; c < nChansIn; c++)
        sum += inputs[c][offset + i];

      const sample value = nChansIn > 0 ? sum / static_cast<sample>(nChansIn) : static_cast<sample>(0.0);

      for (int path = 0; path < activePaths; path++)
        mInput[path][i] = value;
    }
  }
  else if (layout.ampMode && layout.ampCount >= 3)
  {
    for (int i = 0; i < numFrames; i++)
    {
      const sample left = nChansIn > 0 ? inputs[0][offset + i] : static_cast<sample>(0.0);
      const sample right = nChansIn > 1 ? inputs[1][offset + i] : left;
      mInput[0][i] = left;
      mInput[1][i] = (left + right) * static_cast<sample>(0.5);
      mInput[2][i] = right;
    }
  }
  else
  {
    for (int i = 0; i < numFrames; i++)
    {
      const sample left = nChansIn > 0 ? inputs[0][offset + i] : static_cast<sample>(0.0);
      const sample right = nChansIn > 1 ? inputs[1][offset + i] : left;
      mInput[0][i] = left;
      mInput[1][i] = right;
    }
  }
}

void DropbearLoader::FoldAndWriteOutputs(iplug::sample** outputs, int offset, int numFrames,
                                         const DspUtils::RoutingLayout& layout, bool outputStereo,
                                         int nChansOut)
{
  const int activePaths = layout.activePaths;

  // OUTPUT gain is ramped per path instead of multiplying each block raw.
  for (int path = 0; path < activePaths; path++)
    ApplySmoothedGain(mMix[path].data(), numFrames, mOutputGainSmoother[path],
                      DBToAmp(GetParam(kOutputGain)->Value()));

  iplug::sample* outL = mOutputMeterBuffer.data();
  iplug::sample* outR = outL + BandSplitter::kMaxBlockSize;

  if (!layout.ampMode || layout.ampCount == 1)
  {
    if (activePaths == 1)
    {
      for (int i = 0; i < numFrames; i++)
      {
        const sample out = mMix[0][i];
        mMix[0][i] = out;
        outL[i] = outR[i] = out;
      }
    }
    else if (outputStereo)
    {
      for (int i = 0; i < numFrames; i++)
      {
        const sample left = mMix[0][i];
        const sample right = mMix[1][i];

        mMix[0][i] = left;
        mMix[1][i] = right;
        outL[i] = left;
        outR[i] = right;
      }
    }
    else
    {
      // Stereo input with a mono output: average the two processed sides so
      // a centred signal keeps its level.
      for (int i = 0; i < numFrames; i++)
      {
        const sample out = (mMix[0][i] + mMix[1][i]) * static_cast<sample>(0.5);

        outL[i] = outR[i] = out;
      }
    }
  }
  else if (layout.ampCount == 2)
  {
    // Two amps are always stereo: amp 1 to output 1, amp 2 to output 2.
    for (int i = 0; i < numFrames; i++)
    {
      const sample left = mMix[0][i];
      const sample right = mMix[1][i];

      mMix[0][i] = left;
      mMix[1][i] = right;
      outL[i] = left;
      outR[i] = right;
    }
  }
  else
  {
    // Three amps keep three internal paths, but the host is stereo at most:
    // fold the centre into L/R at -6 dB so its coherent sum matches one
    // physical centre amp instead of both outer amps combined.
    const sample centerGain = static_cast<sample>(DspUtils::CenterDownmixGain());

    for (int i = 0; i < numFrames; i++)
    {
      const sample left = mMix[0][i];
      const sample center = mMix[1][i];
      const sample right = mMix[2][i];
      const sample foldedLeft = left + center * centerGain;
      const sample foldedRight = right + center * centerGain;

      mMix[0][i] = left;
      mMix[1][i] = center;
      mMix[2][i] = right;
      outL[i] = foldedLeft;
      outR[i] = foldedRight;
    }
  }

  // The reverb is the last DSP stage: it sees the final folded stereo pair,
  // after output gain and the three-amp centre fold, and feeds both the host
  // outputs and the output meter.
  ApplyReverbStage(outL, outR, numFrames);

  for (int i = 0; i < numFrames; i++)
  {
    const sample average = (outL[i] + outR[i]) * static_cast<sample>(0.5);

    if (nChansOut == 1)
      outputs[0][offset + i] = average;
    else
    {
      outputs[0][offset + i] = outL[i];
      outputs[1][offset + i] = outR[i];

      for (int c = 2; c < nChansOut; c++)
        outputs[c][offset + i] = average;
    }
  }

  iplug::sample* outPtrs[2] = {outL, outR};
  mOutputMeterSender.ProcessBlock(outPtrs, numFrames, kCtrlOutputMeter, 2, 0);
}

void DropbearLoader::ProcessBlock(sample** inputs, sample** outputs, int nFrames)
{
  // FX commands first: they may swap runtime chains, and tempo should reach
  // the chain that will actually run this block.
  ApplyFxCommands();
  PublishBlockTempo();

  const int nChansIn = std::max(NInChansConnected(), 0);
  const int nChansOut = std::max(NOutChansConnected(), 0);

  if (nChansOut == 0)
    return;

  const auto cpuBlockStart = BeginCpuBlock();

  ResetRoutingStateIfNeeded();
  ApplyStagedEffectGains();

  const DspUtils::RoutingLayout layout = GetRoutingLayout();
  const int activeBlocks = layout.activeBlocks;
  const int activePaths = layout.activePaths;
  const bool inputStereo = GetParam(kInputStereoMode)->Value() > 0.5;
  const bool outputStereo = GetParam(kOutputStereoMode)->Value() > 0.5;

  // Widening is a mono-input feature. The delay is applied to the path signal
  // after the blocks are summed and before the shared IR stage; keeping the
  // delay lines fed while off avoids stale taps when the toggle is re-enabled.
  const bool widenEnabled = !inputStereo && GetParam(kWidenEnable)->Value() > 0.5;
  const double widenMs = DspUtils::ClampWidenMs(GetParam(kWidenDelayMs)->Value());
  const double widenSampleRate = mSampleRate.load(std::memory_order_acquire);
  double widenSamples[kNumPaths] = {0.0, 0.0, 0.0};

  for (int path = 0; path < activePaths; path++)
  {
    widenSamples[path] = DspUtils::WidenDelaySamplesForPath(layout, inputStereo, widenEnabled, path, widenMs,
                                                            widenSampleRate);
  }

  const sample blockGain[kNumBands] = {
    static_cast<sample>(DBToAmp(GetParam(kLowLevel)->Value())),
    static_cast<sample>(DBToAmp(GetParam(kMidLevel)->Value())),
    static_cast<sample>(DBToAmp(GetParam(kHighLevel)->Value())),
  };

  const NamChain::Status irStatusA = mSharedIRChains[0][0].GetStatus();
  const NamChain::Status irStatusB = mSharedIRChains[1][0].GetStatus();
  const bool irA = irStatusA.hasIR;
  const bool irB = irStatusB.hasIR;
  const bool anyIR = irA || irB;
  const bool namGainMatch = GetParam(kNamGainMatch)->Value() > 0.5;
  const bool irGainMatch = GetParam(kIRGainMatch)->Value() > 0.5;
  const bool postFilter = GetParam(kPostFilter)->Value() > 0.5 && layout.useCrossover;

  if (postFilter != mPostFilterEnabled)
  {
    // Filters are not run while the option is off (or in AMP mode), so flush
    // their stale state before re-enabling to avoid a click.
    if (postFilter)
    {
      for (int path = 0; path < activePaths; path++)
        mSplitters[path].ResetPostFilters();
    }

    mPostFilterEnabled = postFilter;
  }

  const bool irBypass[kNumBands] = {
    GetParam(kLowIRBypass)->Value() > 0.5,
    GetParam(kMidIRBypass)->Value() > 0.5,
    GetParam(kHighIRBypass)->Value() > 0.5,
  };

  const double irSlotLevel[kNumIRSlots] = {DBToAmp(GetParam(kIRALevel)->Value()),
                                           DBToAmp(GetParam(kIRBLevel)->Value())};

  // Resolve the A/B weights once per output path. Single-path routing uses the
  // global MIX knob; stereo and multi-amp routing use per-path knobs.
  const double monoMix = GetParam(kSharedIRMix)->Value();
  const double leftMix = GetParam(kIRMixLeft)->Value();
  const double rightMix = GetParam(kIRMixRight)->Value();
  const double centerMix = GetParam(kIRMixCenter)->Value();

  std::array<std::array<double, 2>, kNumPaths> irWeights{};
  for (int path = 0; path < kNumPaths; path++)
  {
    irWeights[static_cast<size_t>(path)] =
      DspUtils::IRMixWeightsForPath(layout, path, irA, irB, monoMix, leftMix, rightMix, centerMix);
  }

  const bool anySolo =
    (activeBlocks > 0 && GetParam(kLowSolo)->Value() > 0.5) ||
    (activeBlocks > 1 && GetParam(kMidSolo)->Value() > 0.5) ||
    (activeBlocks > 2 && GetParam(kHighSolo)->Value() > 0.5);

  double blockTarget[kNumBands] = {0.0, 0.0, 0.0};

  for (int b = 0; b < activeBlocks; b++)
  {
    const bool muted = GetParam(kMuteParams[b])->Value() > 0.5;
    const bool soloed = GetParam(kSoloParams[b])->Value() > 0.5;
    blockTarget[b] = (!muted && (!anySolo || soloed)) ? 1.0 : 0.0;
  }

  // Inactive blocks receive no detector input. Flush them once when the
  // topology shrinks (not every block) so switching back to a wider topology
  // cannot resume from a stale envelope.
  if (activeBlocks < mLastActiveBlocks)
  {
    for (int path = 0; path < kNumPaths; path++)
      for (int b = activeBlocks; b < mLastActiveBlocks; b++)
        mBlockPost[b][path].Flush();
  }
  mLastActiveBlocks = activeBlocks;

  // Gate, splitter and EQ settings are block constant; their state is
  // per path so parallel chains cannot share a detector or filter memory.
  for (int path = 0; path < kNumPaths; path++)
  {
    const bool pathActive = path < activePaths;

    if (pathActive)
    {
      mGates[path].SetEnabled(GetParam(kGateEnable)->Value() > 0.5);
      mGates[path].SetThresholdDb(GetParam(kGateThreshold)->Value());
      mGates[path].SetTiming(GetParam(kGateAttack)->Value(), GetParam(kGateCloseFade)->Value(),
                             GetParam(kGateDetectSmooth)->Value(), GetParam(kGateHold)->Value(),
                             GetParam(kGateHysteresis)->Value());
    }

    if (layout.useCrossover && pathActive)
    {
      mSplitters[path].SetAlignment(
        std::clamp(static_cast<int>(std::lround(GetParam(kCrossoverAlign)->Value())), 0, 2));
      mSplitters[path].SetCrossovers(GetParam(kLowSplit)->Value(), GetParam(kHighSplit)->Value());
      mSplitters[path].SetSplitMode(std::clamp(static_cast<int>(std::lround(GetParam(kSplitMode)->Value())), 0, 2));
    }

    for (int b = 0; b < activeBlocks; b++)
    {
      const bool blockPathActive = (layout.ampMode && layout.ampCount >= 2) ? b == path : pathActive;

      if (!blockPathActive)
        continue;

      // Effect chains are the sole source of truth; there is no legacy
      // compressor-parameter bridge anymore. Per-block params are applied by
      // the editor via SyncParamsToRuntime()/SyncNodesToRuntime().

      // The EQ stage is always active: 0 dB on all three bands is transparent.
      mModelEq[b][path].SetGains(GetParam(kEqParams[b][0])->Value(), GetParam(kEqParams[b][1])->Value(),
                                 GetParam(kEqParams[b][2])->Value());
    }
  }

  // Each active block is processed once. In split mode every path owns all its
  // bands; in multi-amp mode block N owns output path N.
  const auto processBlock = [&](int block, int path, int numFrames) {
    iplug::sample* blockBuffer = mBandBuffers[block][path].data();
    const NamChain::Status status = mBands[block][path].GetStatus();
    const bool hasModel = status.hasModel;

    // Per-block Pre FX
    mBlockPre[block][path].Process(blockBuffer, numFrames);

    // Per-block drive into the model, smoothed so knob changes do not zipper.
    ApplySmoothedGain(blockBuffer, numFrames, mDriveSmoother[block][path],
                      DBToAmp(GetParam(kDriveParams[block])->Value()));

    const double targetNamGain = (hasModel && namGainMatch) ? mNamMatchedGain[block].load() : 1.0;
    ProcessBandModelStage(
      blockBuffer, numFrames, mBands[block][path], mModelEq[block][path],
      postFilter ? &mSplitters[path] : nullptr, block, hasModel, postFilter,
      [&]() { ApplySmoothedGain(blockBuffer, numFrames, mNamMatchSmoother[block][path], targetNamGain); },
      GetParam(kEqParams[block][0])->Value(), GetParam(kEqParams[block][1])->Value(),
      GetParam(kEqParams[block][2])->Value(), false);

    // Per-block Post FX (contains the Compressor effect)
    mBlockPost[block][path].Process(blockBuffer, numFrames);

    ApplySmoothedGain(blockBuffer, numFrames, mBlockOutSmoother[block][path], blockGain[block]);

    for (int i = 0; i < numFrames; i++)
      blockBuffer[i] *= static_cast<sample>(mBandFadeSmoother[block][path].Step(blockTarget[block]));
  };

  for (int offset = 0; offset < nFrames; offset += BandSplitter::kMaxBlockSize)
  {
    const int numFrames = std::min(BandSplitter::kMaxBlockSize, nFrames - offset);

    BuildInputPaths(inputs, offset, nChansIn, numFrames, inputStereo, layout);

    // The gate's threshold means raw input dBFS. All active paths share one
    // linked detector so noise in one side cannot hold the other side's gate
    // open, while each path still applies its own gain multiplier.
    {
      const iplug::sample* rawPaths[kNumPaths] = {nullptr, nullptr, nullptr};

      for (int path = 0; path < activePaths; path++)
        rawPaths[path] = mInput[path].data();

      NoiseGateUtil::CombineSidechain(rawPaths, activePaths, mGateSidechain.data(), numFrames);

      for (int path = 0; path < activePaths; path++)
        mGates[path].Process(mGateSidechain.data(), mInput[path].data(), mInput[path].data(), numFrames);
    }

    // Input gain follows the gate, so raising it cannot change when the gate
    // opens and the IN meter shows the same level the models receive.
    for (int path = 0; path < activePaths; path++)
    {
      ApplySmoothedGain(mInput[path].data(), numFrames, mInputGainSmoother[path],
                        DBToAmp(GetParam(kInputGain)->Value()));
    }

    // Meter the post-gain, post-gate model input (before Global Pre). Three-amp mode meters the
    // outer L/R paths.
    {
      iplug::sample* inL = mInputMeterBuffer.data();
      iplug::sample* inR = inL + BandSplitter::kMaxBlockSize;

      for (int i = 0; i < numFrames; i++)
      {
        if (activePaths == 1)
          inL[i] = inR[i] = mInput[0][i];
        else if (layout.ampMode && layout.ampCount >= 3)
        {
          inL[i] = mInput[0][i];
          inR[i] = mInput[2][i];
        }
        else
        {
          inL[i] = mInput[0][i];
          inR[i] = mInput[1][i];
        }
      }

      iplug::sample* inPtrs[2] = {inL, inR};
      mInputMeterSender.ProcessBlock(inPtrs, numFrames, kCtrlInputMeter, 2, 0);
    }

    // Global Pre FX (per path)
    for (int path = 0; path < activePaths; path++)
    {
      mGlobalPre[path].Process(mInput[path].data(), numFrames);
    }

    if (layout.useCrossover)
    {
      for (int path = 0; path < activePaths; path++)
      {
        mSplitters[path].Process(mInput[path].data(), mBandBuffers[0][path].data(), mBandBuffers[1][path].data(),
                                 mBandBuffers[2][path].data(), numFrames);
      }
    }
    else
    {
      // Full-range routing replaces the splitter's mode-0 copy. Multi-amp mode
      // gives each amp its own input path; legacy single-band/single-amp routing
      // copies each active path into the same full-range block.
      if (layout.ampMode && layout.ampCount >= 2)
      {
        for (int block = 0; block < activeBlocks; block++)
        {
          std::copy(mInput[block].begin(), mInput[block].begin() + numFrames, mBandBuffers[block][block].begin());
        }
      }
      else
      {
        for (int path = 0; path < activePaths; path++)
        {
          for (int block = 0; block < activeBlocks; block++)
          {
            std::copy(mInput[path].begin(), mInput[path].begin() + numFrames, mBandBuffers[block][path].begin());
          }
        }
      }
    }

    auto runBlocks = [&]() {
      if (layout.ampMode && layout.ampCount >= 2)
      {
        for (int block = 0; block < activeBlocks; block++)
          processBlock(block, block, numFrames);
      }
      else
      {
        for (int path = 0; path < activePaths; path++)
        {
          for (int block = 0; block < activeBlocks; block++)
            processBlock(block, path, numFrames);
        }
      }
    };
    runBlocks();

    // Blocks that bypass the IR go straight to the output; the rest are summed
    // and sent through the shared IR stage below.
    for (int path = 0; path < activePaths; path++)
    {
      std::fill(mMix[path].begin(), mMix[path].begin() + numFrames, 0.0);
      std::fill(mDry[path].begin(), mDry[path].begin() + numFrames, 0.0);
    }

    for (int path = 0; path < activePaths; path++)
    {
      for (int block = 0; block < activeBlocks; block++)
      {
        if (layout.ampMode && layout.ampCount >= 2 && block != path)
          continue;

        auto& destination = irBypass[block] ? mDry[path] : mMix[path];

        for (int i = 0; i < numFrames; i++)
          destination[i] += mBandBuffers[block][path][i];
      }
    }

    // Apply the widening tap here, immediately before the IRs. Dry blocks get
    // the same tap so a bypassed block stays time-aligned with the wet mix.
    for (int path = 0; path < activePaths; path++)
    {
      if (widenSamples[path] > 0.0)
      {
        mWidenDelayWet[path].Process(mMix[path].data(), numFrames, widenSamples[path]);
        mWidenDelayDry[path].Process(mDry[path].data(), numFrames, widenSamples[path]);
      }
      else
      {
        mWidenDelayWet[path].Write(mMix[path].data(), numFrames);
        mWidenDelayDry[path].Write(mDry[path].data(), numFrames);
      }
    }

    // Global Post FX (wet-only, before IR)
    for (int path = 0; path < activePaths; path++)
    {
      mGlobalPost[path].Process(mMix[path].data(), numFrames);
    }

    for (int path = 0; path < activePaths; path++)
    {
      if (!anyIR)
        continue;

      ApplySmoothedGain(mMix[path].data(), numFrames, mIRInSmoother[path],
                        DBToAmp(GetParam(kSharedIRIn)->Value()));

      bool processed[kNumIRSlots] = {false, false};

      for (int slot = 0; slot < kNumIRSlots; slot++)
      {
        const bool loaded = slot == 0 ? irA : irB;

        if (!loaded)
          continue;

        auto& scratch = mIRScratch[slot][path];
        std::copy(mMix[path].begin(), mMix[path].begin() + numFrames, scratch.begin());

        mSharedIRChains[slot][path].ProcessIR(scratch.data(), numFrames);

        // The offline gain match is fixed; ramp it in so a freshly measured IR
        // does not jump in level. The per-slot level knob is a manual trim on
        // top of that match. Both loaded IRs keep running even at zero weight
        // so their convolution state stays continuous while a MIX knob moves.
        const double targetIRGain = (irGainMatch ? mIRMatchedGain[slot].load() : 1.0) * irSlotLevel[slot];
        const double weight = irWeights[static_cast<size_t>(path)][static_cast<size_t>(slot)];

        ApplySmoothedGain(scratch.data(), numFrames, mIRMatchSmoother[slot][path], targetIRGain, weight);
        processed[slot] = true;
      }

      for (int i = 0; i < numFrames; i++)
      {
        sample sum = 0.0;

        for (int slot = 0; slot < kNumIRSlots; slot++)
        {
          if (processed[slot])
            sum += mIRScratch[slot][path][i];
        }

        mMix[path][i] = sum;
      }

      ApplySmoothedGain(mMix[path].data(), numFrames, mIROutSmoother[path],
                        DBToAmp(GetParam(kSharedIROut)->Value()));
    }

    // Bypassed blocks join the IR-processed mix here, after the IR trims.
    for (int path = 0; path < activePaths; path++)
    {
      for (int i = 0; i < numFrames; i++)
        mMix[path][i] += mDry[path][i];
    }

    FoldAndWriteOutputs(outputs, offset, numFrames, layout, outputStereo, nChansOut);
  }

  EndCpuBlock(cpuBlockStart);
}

#endif // IPLUG_DSP

void DropbearLoader::OnParentWindowResize(int width, int height)
{
  if (width <= 0 || height <= 0)
    return;

  // Defer to OnIdle: the layout rebuild must not run while a control (the
  // corner resizer during a drag) is captured, and it must not run from inside
  // the platform resize callback.
  mPendingWindowWidth = width;
  mPendingWindowHeight = height;
  mPendingWindowResize = true;
}

void DropbearLoader::ApplyPendingWindowResize()
{
  if (!mPendingWindowResize)
    return;

  IGraphics* pGraphics = GetUI();

  if (pGraphics == nullptr || pGraphics->ControlIsCaptured())
    return;

  mPendingWindowResize = false;

  if (IgnoreHostWindowResize())
    return;

  // Must match the scale iPlug2's platform resize uses (GetScreenScale);
  // dividing by a different scale multiplies the window size on every cycle.
  const float windowScale = pGraphics->GetScreenScale();
  const int logicalW = std::max(1, static_cast<int>(std::lround(static_cast<float>(mPendingWindowWidth) / windowScale)));
  const int logicalH = std::max(1, static_cast<int>(std::lround(static_cast<float>(mPendingWindowHeight) / windowScale)));

  pGraphics->Resize(logicalW, logicalH, 1.f, false);

  // Draw at 1:1 logical pixels and rebuild the layout for the new bounds so
  // the editor reflows to fill the host window.
  LayoutUI(pGraphics);
}


void DropbearLoader::GetActiveDspLatencySamples(int& bandLatency, int& irLatency) const
{
  const DspUtils::RoutingLayout layout = GetRoutingLayout();
  const int activeBlocks = layout.activeBlocks;
  const int activePaths = layout.activePaths;

  bandLatency = 0;
  irLatency = 0;

  // Only chains that ProcessBlock() actually runs may contribute latency. A
  // stale chain left over from a previous routing mode must not inflate PDC.
  for (int b = 0; b < activeBlocks; b++)
  {
    for (int side = 0; side < activePaths; side++)
    {
      const NamChain::Status status = mBands[b][side].GetStatus();

      if (status.hasModel)
        bandLatency = std::max(bandLatency, status.modelLatency);
    }
  }

  for (int slot = 0; slot < kNumIRFiles; slot++)
  {
    for (int side = 0; side < activePaths; side++)
    {
      const NamChain::Status status =
        slot < kNumIRSlots ? mSharedIRChains[slot][side].GetStatus() : mReverbIRChains[side].GetStatus();

      if (status.hasIR)
        irLatency = std::max(irLatency, status.irLatency);
    }
  }
}

void DropbearLoader::UpdateHostLatency()
{
  int bandLatency = 0;
  int irLatency = 0;
  GetActiveDspLatencySamples(bandLatency, irLatency);

  const int latency = bandLatency + irLatency;
  int expected = mPublishedLatencySamples.load(std::memory_order_acquire);

  if (expected != latency && mPublishedLatencySamples.compare_exchange_strong(expected, latency))
    SetLatency(latency);
}

double DropbearLoader::CurrentSampleRate() const
{
  const double sampleRate = mSampleRate.load(std::memory_order_acquire);
  return sampleRate > 0.0 ? sampleRate : 48000.0;
}

void DropbearLoader::ReportLoadError(const char* title, const std::string& message)
{
  if (mShuttingDown.load(std::memory_order_acquire))
    return;

  {
    std::lock_guard<std::mutex> lock(mLoadErrorMutex);
    mPendingLoadErrorTitle = title != nullptr ? title : "Load error";
    mPendingLoadErrorMessage = message;
  }

  mPendingLoadError.store(true, std::memory_order_release);
}

void DropbearLoader::FlushPendingError()
{
  std::string title;
  std::string message;

  {
    std::lock_guard<std::mutex> lock(mLoadErrorMutex);

    if (!mPendingLoadError.exchange(false, std::memory_order_acquire))
      return;

    title = mPendingLoadErrorTitle;
    message = mPendingLoadErrorMessage;
  }

  if (IGraphics* pGraphics = GetUI())
    pGraphics->ShowMessageBox(message.c_str(), title.c_str(), kMB_OK);
}

void DropbearLoader::HandleFileLoadFailure(FileTargetKind kind, int index, const std::string& path,
                                        const std::string& reason)
{
  if (mShuttingDown.load(std::memory_order_acquire))
    return;

  const auto title = [kind, index]() -> const char* {
    if (kind == FileTargetKind::Model)
      return "Could not load NAM model";
    return index == kReverbIRSlot ? "Could not load reverb IR" : (index == 0 ? "Could not load IR A" : "Could not load IR B");
  }();

  std::error_code error;
  const bool missing = path.empty() ||
                       !std::filesystem::exists(std::filesystem::u8path(path), error) || error;

  if (missing)
    QueueFileLoadFailure(kind, index, path);
  else
    ReportLoadError(title, reason.empty() ? "The file could not be loaded." : reason);
}

void DropbearLoader::RestoreFileTarget(FileTargetKind kind, int index, const std::string& path, int counter)
{
  std::lock_guard<std::mutex> lock(mPathMutex);

  if (kind == FileTargetKind::Model)
  {
    if (index < 0 || index >= kNumBands)
      return;

    mModelPaths[index].Set(path.c_str());
    mModelLoadCounter[index] = counter;
  }
  else
  {
    if (index < 0 || index >= kNumIRFiles)
      return;

    mSharedIRPaths[index].Set(path.c_str());
    mIRLoadCounter[index] = counter;
  }

  mNeedsLabelUpdate.store(true);
}

void DropbearLoader::QueueFileLoadFailure(FileTargetKind kind, int index, const std::string& path)
{
  std::lock_guard<std::mutex> lock(mFileRecoveryMutex);

  const auto sameTarget = [kind, index, &path](const FileLoadFailure& failure) {
    return failure.kind == kind && failure.index == index && failure.path == path;
  };

  if (mActiveFileRecovery && sameTarget(*mActiveFileRecovery))
    return;

  for (const auto& failure : mFileRecoveryQueue)
  {
    if (sameTarget(failure))
      return;
  }

  mFileRecoveryQueue.push_back({kind, index, path});
}

void DropbearLoader::FlushFileRecovery()
{
  FileLoadFailure failure;

  {
    std::lock_guard<std::mutex> lock(mFileRecoveryMutex);

    if (mActiveFileRecovery || mFileRecoveryQueue.empty())
      return;

    failure = mFileRecoveryQueue.front();
    mFileRecoveryQueue.pop_front();
    mActiveFileRecovery = failure;
  }

  IGraphics* pGraphics = GetUI();

  if (pGraphics == nullptr || mShuttingDown.load(std::memory_order_acquire))
  {
    std::lock_guard<std::mutex> lock(mFileRecoveryMutex);
    mActiveFileRecovery.reset();
    return;
  }

  const auto guard = mPresetChangeAlive;
  const bool isModel = failure.kind == FileTargetKind::Model;
  const std::string title = isModel ? "Model file not found" : "IR file not found";
  const std::string message = "The file could not be loaded because it is no longer at:\n" + failure.path +
                              "\n\nLocate it now?";

  pGraphics->ShowMessageBox(message.c_str(), title.c_str(), kMB_YESNO,
                            [this, guard, pGraphics, failure](EMsgBoxResult result) {
                              guard->Invoke([this, pGraphics, failure, result]() {
                                {
                                  std::lock_guard<std::mutex> lock(mFileRecoveryMutex);
                                  mActiveFileRecovery.reset();
                                }

                                if (result != kYES)
                                {
                                  if (failure.kind == FileTargetKind::Model)
                                    ClearModel(failure.index);
                                  else if (failure.index == kReverbIRSlot)
                                    ClearReverbIR();
                                  else
                                    ClearSharedIR(failure.index);
                                  return;
                                }

                                WDL_String initialDir;
                                initialDir.Set(failure.path.c_str());

                                if (initialDir.GetLength() > 0)
                                  initialDir.remove_filepart();

                                const bool isModel = failure.kind == FileTargetKind::Model;
                                WDL_String chosenPath;
                                pGraphics->PromptForFile(
                                  chosenPath, initialDir, EFileAction::Open, isModel ? "nam" : "wav",
                                  [this, failure, isModel](const WDL_String& chosenFile, const WDL_String&) {
                                    if (mShuttingDown.load(std::memory_order_acquire) || chosenFile.GetLength() == 0)
                                      return;

                                    if (isModel)
                                      StageFile(failure.index, chosenFile.Get());
                                    else if (failure.index == kReverbIRSlot)
                                      StageReverbIR(chosenFile.Get());
                                    else
                                      StageSharedIR(failure.index, chosenFile.Get());
                                  });
                              });
                            });
}

void DropbearLoader::RefreshFxButtonStates()
{
  bool blockPre[kNumBands] = {};
  bool blockPost[kNumBands] = {};
  bool globalPre = false;
  bool globalPost = false;

  {
    std::lock_guard<std::mutex> lock(mFxDescriptionMutex);
    globalPre = mFxDescriptions.globalPre[0].enabled;
    globalPost = mFxDescriptions.globalPost[0].enabled;

    for (int b = 0; b < kNumBands; b++)
    {
      blockPre[b] = mFxDescriptions.blockPre[b][0].enabled;
      blockPost[b] = mFxDescriptions.blockPost[b][0].enabled;
    }
  }

  for (int b = 0; b < kNumBands; b++)
  {
    if (mBlockPreFxButtons[b])
      mBlockPreFxButtons[b]->SetOn(blockPre[b]);
    if (mBlockPostFxButtons[b])
      mBlockPostFxButtons[b]->SetOn(blockPost[b]);
  }
  if (mGlobalPreFxButton) mGlobalPreFxButton->SetOn(globalPre);
  if (mGlobalPostFxButton) mGlobalPostFxButton->SetOn(globalPost);
}

bool DropbearLoader::HandleEditorKey(int virtualKey, bool isUp)
{
  if (isUp)
    return false;

  // Topmost modal first, matching the order the popups are stacked in.
  const auto tryPopup = [virtualKey](ModalPopupControl* popup) {
    return popup != nullptr && !popup->IsHidden() && popup->HandleKey(IKeyPress("", virtualKey));
  };

  if (tryPopup(mFxAddPopup)) return true;
  if (tryPopup(mFxChainPopup)) return true;

  for (int b = 0; b < kNumBands; b++)
    if (tryPopup(mNamPopups[b])) return true;

  if (tryPopup(mGatePopup)) return true;
  if (tryPopup(mRenamePopup)) return true;
  if (tryPopup(mCreateFolderPopup)) return true;
  if (tryPopup(mSaveCopyPopup)) return true;
  if (tryPopup(mPresetPopup)) return true;

  return false;
}

void DropbearLoader::UpdatePopupAvailability()
{
  for (int b = 0; b < kNumBands; b++)
  {
    if (mNamPopups[b] && !mNamPopups[b]->IsHidden() && !BandHasModel(b))
      mNamPopups[b]->Hide(true);
  }

  if (mGatePopup && !mGatePopup->IsHidden() && GetParam(kGateEnable)->Value() <= 0.5)
    mGatePopup->Hide(true);
}

void DropbearLoader::OnIdle()
{
  if (mShuttingDown.load(std::memory_order_acquire))
    return;

  // Retired DSP is destroyed here, on the message thread, never in the audio
  // callback. Commands that could not fit in the ring are retried too.
  DrainFxTrash();
  mFxCommands.FlushOverflow();

  for (int b = 0; b < kNumBands; b++)
    for (int p = 0; p < kNumPaths; p++)
      mBands[b][p].DrainRetired();

  for (int slot = 0; slot < kNumIRSlots; slot++)
    for (int p = 0; p < kNumPaths; p++)
      mSharedIRChains[slot][p].DrainRetired();

  for (int p = 0; p < kNumPaths; p++)
    mReverbIRChains[p].DrainRetired();

  // Rebuild the editor for a pending window/host resize once nothing is
  // captured (e.g. after the corner-resizer drag ends).
  ApplyPendingWindowResize();

  // Detect model/IR, lite and gain-match switch changes and queue offline
  // matching.
  UpdateMatching();

  // Apply finished auto-level measurements before the label refresh below
  // restores their buttons in the same idle pass.
  FlushAutoLevelResults();

  // Missing files are reported on the UI thread, one prompt per idle pass.
  FlushFileRecovery();

  // Library imports/rescans finish off-thread; commit and refresh here.
  PumpLibraryWorker();
  PollLibrarySearchEntry();

  // Slimming and label updates touch the DSP/UI only from the UI thread.
  if (mNeedsSlimUpdate.exchange(false))
    ApplySlimming();

  if (mNeedsLabelUpdate.exchange(false))
    UpdateFileLabels();

  if (mNeedsPresetUiUpdate.exchange(false))
    RefreshPresetUi();

  const int splitMode = std::clamp(static_cast<int>(std::lround(GetParam(kSplitMode)->Value())), 0, 2);
  const int ampMode = GetParam(kAmpModeEnabled)->Value() > 0.5 ? 1 : 0;
  const int ampCount = std::clamp(static_cast<int>(std::lround(GetParam(kAmpCount)->Value())), 0, 2);
  const bool topologyChanged = splitMode != mLastSplitMode || ampMode != mLastAmpMode || ampCount != mLastAmpCount;

  if (topologyChanged)
    UpdateBandUi();

  const int gateEnabled = GetParam(kGateEnable)->Value() > 0.5 ? 1 : 0;

  if (gateEnabled != mLastGateEnabled)
    UpdateGateUi();

  const int inputMode = GetParam(kInputStereoMode)->Value() > 0.5 ? 1 : 0;
  const int outputMode = GetParam(kOutputStereoMode)->Value() > 0.5 ? 1 : 0;

  const bool routingUiRequested = mNeedsRoutingUiUpdate.exchange(false, std::memory_order_acq_rel);

  if (routingUiRequested || topologyChanged || inputMode != mLastInputMode || outputMode != mLastOutputMode)
    UpdateRoutingUi();

  RefreshFxButtonStates();

  // A restore replaced the chain descriptions; rebind an open board so its
  // next edit cannot commit the pre-restore copy over the restored chain.
  if (mNeedsFxBoardRebind.exchange(false, std::memory_order_acq_rel) && mFxBoard && mFxChainPopup &&
      !mFxChainPopup->IsHidden())
    OpenFxChainPopup(mFxChainScope, mFxChainBand);

  if (mBpmControl) mBpmControl->Tick();
  if (mNeedsConvolutionIRRefresh.exchange(false, std::memory_order_acq_rel))
    RefreshConvolutionIRs();
  UpdatePopupAvailability();
  UpdateHostLatency();

  mInputMeterSender.TransmitData(*this);
  mOutputMeterSender.TransmitData(*this);

  UpdateStandaloneChrome();

  FlushPendingError();
}

void DropbearLoader::OnParamChange(int paramIdx)
{
  // Host automation and UI edits both land here. OnParamChange() can run on the
  // audio thread, so this cache write stays lock-free. iPlug also calls it for
  // every parameter via OnParamReset(kReset) at startup, without any value
  // having changed; remember that so those no-ops cannot look like edits.
  bool valueChanged = false;

  if (paramIdx >= 0 && paramIdx < kNumParams)
  {
    const double value = GetParam(paramIdx)->Value();
    const double previous = mPresetParamCache[static_cast<size_t>(paramIdx)].load(std::memory_order_acquire);
    valueChanged = std::fabs(value - previous) > 1e-9;
    mPresetParamCache[static_cast<size_t>(paramIdx)].store(value, std::memory_order_release);
  }

  // SetParameterValue() already published the value and notified the host;
  // re-running routing decisions here would recurse.
  if (mApplyingForcedParam.load(std::memory_order_acquire))
    return;

  // The preset load path raises mPresetDirtySuppression so restoring all
  // parameters is not treated as an edit. A startup reset changes no values,
  // so it must not raise the optimistic dirty flag either.
  if (valueChanged)
    MarkPresetDirty();

  const bool ampMode = GetParam(kAmpModeEnabled)->Value() > 0.5;
  const int ampCount = std::clamp(static_cast<int>(std::lround(GetParam(kAmpCount)->Value())), 0, 2);
  const bool ampForcedStereo = ampMode && DspUtils::AmpModeForcesStereo(ampCount);
  const bool inputStereo = GetParam(kInputStereoMode)->Value() > 0.5;

  if (paramIdx == kNamLite)
  {
    mNeedsSlimUpdate.store(true);
    mNeedsLabelUpdate.store(true);
  }
  else if (paramIdx == kLowIRBypass || paramIdx == kMidIRBypass || paramIdx == kHighIRBypass)
  {
    mNeedsLabelUpdate.store(true);
  }
  else if (paramIdx == kNamGainMatch || paramIdx == kIRGainMatch)
  {
    // UpdateMatching() notices the change and re-runs or clears matching.
    mNeedsLabelUpdate.store(true);
  }
  else if (paramIdx == kAmpModeEnabled || paramIdx == kAmpCount)
  {
    ApplyAmpMixDefaultsIfNeeded();

    bool outputStereo = GetParam(kOutputStereoMode)->Value() > 0.5;

    if (ampForcedStereo)
    {
      // Remember only when we forced it, so leaving multi-amp mode can restore
      // the user's prior mono-output choice.
      if (!outputStereo)
      {
        mOutputLockedByAmpMode = true;
        SetParameterValue(kOutputStereoMode, 1.0);
      }
    }
    else if (mOutputLockedByAmpMode)
    {
      mOutputLockedByAmpMode = false;

      if (!inputStereo && outputStereo)
        SetParameterValue(kOutputStereoMode, 0.0);
    }

    mNeedsRoutingReset.store(true, std::memory_order_release);
    mNeedsLabelUpdate.store(true);
  }
  else if (paramIdx == kSplitMode)
  {
    mNeedsRoutingReset.store(true, std::memory_order_release);
    mNeedsLabelUpdate.store(true);
  }
  else if (paramIdx == kIRMixLeft || paramIdx == kIRMixRight || paramIdx == kIRMixCenter)
  {
    // Once the user touches an amp mix, later mode switches must not reset it.
    // OnParamReset(kReset) walks every parameter without changing them; letting
    // that touch flip kAmpMixInitialized would make a fresh "New Preset" look
    // modified and trigger the discard prompt on the first preset selection.
    if (valueChanged && ampMode && !mApplyingAmpMixDefaults)
      SetParameterValue(kAmpMixInitialized, 1.0);
  }
  else if (paramIdx == kInputStereoMode)
  {
    const bool outputStereo = GetParam(kOutputStereoMode)->Value() > 0.5;

    if (inputStereo)
    {
      // Stereo input requires stereo output. Remember only when we forced it so
      // returning input to mono can restore the user's prior mono-output choice.
      if (!outputStereo)
      {
        if (!ampForcedStereo)
          mOutputLockedByInputStereo = true;

        SetParameterValue(kOutputStereoMode, 1.0);
      }
    }
    else if (mOutputLockedByInputStereo)
    {
      mOutputLockedByInputStereo = false;

      if (outputStereo && !ampForcedStereo)
        SetParameterValue(kOutputStereoMode, 0.0);
    }

    mNeedsRoutingReset.store(true, std::memory_order_release);
  }
  else if (paramIdx == kOutputStereoMode)
  {
    const bool outputStereo = GetParam(kOutputStereoMode)->Value() > 0.5;

    if ((ampForcedStereo || inputStereo) && !outputStereo)
    {
      SetParameterValue(kOutputStereoMode, 1.0);
      return;
    }

    // Manual output toggles while input is mono are explicit user choices.
    if (!inputStereo && !ampForcedStereo)
      mOutputLockedByInputStereo = false;

    mNeedsRoutingReset.store(true, std::memory_order_release);
  }
  else if (paramIdx == kWidenEnable || paramIdx == kWidenDelayMs)
  {
    // Only the UI availability depends on these values. OnParamChange() may be
    // called on the audio thread, so apply the control visibility from OnIdle().
    mNeedsRoutingUiUpdate.store(true, std::memory_order_release);
  }
}

void DropbearLoader::ApplySlimming()
{
  const bool lite = GetParam(kNamLite)->Value() > 0.5;

  for (int b = 0; b < kNumBands; b++)
  {
    for (int side = 0; side < kNumPaths; side++)
      mBands[b][side].SetSlimmableSize(lite ? 0.0 : 1.0);
  }
}

void DropbearLoader::LoadFile(int band)
{
  IGraphics* pGraphics = GetUI();

  if (pGraphics == nullptr || band < 0 || band >= kNumBands)
    return;

  WDL_String initialDir;

  {
    std::lock_guard<std::mutex> lock(mPathMutex);
    initialDir.Set(mModelPaths[band].Get());
  }

  if (initialDir.GetLength() > 0)
    initialDir.remove_filepart();

  OpenLibraryPicker(
    true, false, false, "SELECT NAM MODEL",
    [this, band](const std::string& path) {
      if (!mShuttingDown.load(std::memory_order_acquire))
        StageFile(band, path.c_str());
    },
    [this, band, pGraphics, initialDir]() {
      WDL_String fileName;
      WDL_String dir;
      dir.Set(initialDir.Get());
      pGraphics->PromptForFile(fileName, dir, EFileAction::Open, "nam",
                               [this, band](const WDL_String& chosenFile, const WDL_String&) {
                                 if (!mShuttingDown.load(std::memory_order_acquire) &&
                                     chosenFile.GetLength() > 0)
                                 {
                                   if (mLibraryPopup)
                                     mLibraryPopup->Hide(true);
                                   StageFile(band, chosenFile.Get());
                                 }
                               });
    });
}

void DropbearLoader::LoadSharedIR(int slot)
{
  IGraphics* pGraphics = GetUI();

  if (pGraphics == nullptr || slot < 0 || slot >= kNumIRSlots)
    return;

  WDL_String initialDir;

  {
    std::lock_guard<std::mutex> lock(mPathMutex);
    initialDir.Set(mSharedIRPaths[slot].Get());
  }

  if (initialDir.GetLength() > 0)
    initialDir.remove_filepart();

  OpenLibraryPicker(
    false, true, false, "SELECT IR",
    [this, slot](const std::string& path) {
      if (!mShuttingDown.load(std::memory_order_acquire))
        StageSharedIR(slot, path.c_str());
    },
    [this, slot, pGraphics, initialDir]() {
      WDL_String fileName;
      WDL_String dir;
      dir.Set(initialDir.Get());
      pGraphics->PromptForFile(fileName, dir, EFileAction::Open, "wav",
                               [this, slot](const WDL_String& chosenFile, const WDL_String&) {
                                 if (!mShuttingDown.load(std::memory_order_acquire) &&
                                     chosenFile.GetLength() > 0)
                                 {
                                   if (mLibraryPopup)
                                     mLibraryPopup->Hide(true);
                                   StageSharedIR(slot, chosenFile.Get());
                                 }
                               });
    });
}

void DropbearLoader::StageFile(int band, const char* path, bool preservePrevious)
{
  if (band < 0 || band >= kNumBands || path == nullptr)
    return;

  MarkPresetDirty();

  // Stop any measurement still running for the previous file. Its result is no
  // longer valid and must not swap that file back in after this load.
  CancelModelMatch(band);

  // A deferred load keeps the previous DSP audible. Remember its path/counter
  // so a failure can put them back instead of advertising the failed file.
  // A restore already captured them before advertising the new path.
  if (!preservePrevious && !mPendingModelApply[band].load(std::memory_order_acquire))
  {
    std::lock_guard<std::mutex> lock(mPathMutex);
    mPreviousModelPath[band].Set(mModelPaths[band].Get());
    mPreviousModelCounter[band] = mModelLoadCounter[band];
  }

  const double sampleRate = CurrentSampleRate();
  const bool deferForMatch = GetParam(kNamGainMatch)->Value() > 0.5;

  if (deferForMatch)
  {
    // Keep the old model audible until the new one has been measured. MatchJob
    // carries applyOnComplete, so the new DSP and its gain are staged together.
    {
      std::lock_guard<std::mutex> lock(mPathMutex);
      mModelPaths[band].Set(path);
      ++mModelLoadCounter[band];
    }

    mPendingModelApply[band].store(true, std::memory_order_release);
    mNeedsLabelUpdate.store(true);
    return;
  }

  mPendingModelApply[band].store(false, std::memory_order_release);

  std::string error;
  // Parse the model once, then give every path its own instance so either
  // routing mode is ready immediately. A failure clears all paths rather than
  // leaving them unequal.
  const bool loaded = NamChain::StageIntoChains(mBands[band], kNumPaths, path, sampleRate,
                                                BandSplitter::kMaxBlockSize, error, true, false, nullptr, true, 1.0);

  if (loaded)
  {
    {
      std::lock_guard<std::mutex> lock(mPathMutex);
      mModelPaths[band].Set(path);
      // A fresh load invalidates any previous match, even for the same file.
      ++mModelLoadCounter[band];
    }

    mNeedsSlimUpdate.store(true);
    mNeedsLabelUpdate.store(true);
  }
  else
  {
    // A failed load must not leave the previous model or its path behind. If
    // the file is simply gone, offer to locate it instead of only reporting.
    ClearModel(band);
    HandleFileLoadFailure(FileTargetKind::Model, band, path, error);
  }
}

bool DropbearLoader::BandHasModel(int band) const
{
  if (band < 0 || band >= kNumBands)
    return false;

  std::lock_guard<std::mutex> lock(mPathMutex);
  return mModelPaths[band].GetLength() > 0;
}

std::vector<WDL_String> DropbearLoader::CachedFilesWithExt(const char* path, const char* extension) const
{
  const std::string pathCopy(path != nullptr ? path : "");
  const std::string extensionCopy(extension != nullptr ? extension : "");
  const std::string key = pathCopy + "|" + extensionCopy;

  return mFileListCache.Get(key, [pathCopy, extensionCopy](const std::string&) {
    std::vector<WDL_String> files;
    CollectFilesWithExt(pathCopy.c_str(), extensionCopy.c_str(), files);
    return files;
  });
}

int DropbearLoader::ModelFileCount(int band) const
{
  if (band < 0 || band >= kNumBands)
    return 0;

  WDL_String path;

  {
    std::lock_guard<std::mutex> lock(mPathMutex);
    path.Set(mModelPaths[band].Get());
  }

  return static_cast<int>(CachedFilesWithExt(path.Get(), ".nam").size());
}

int DropbearLoader::SharedIRFileCount(int slot) const
{
  if (slot < 0 || slot >= kNumIRSlots)
    return 0;

  WDL_String path;

  {
    std::lock_guard<std::mutex> lock(mPathMutex);
    path.Set(mSharedIRPaths[slot].Get());
  }

  return static_cast<int>(CachedFilesWithExt(path.Get(), ".wav").size());
}

void DropbearLoader::StepModel(int band, int direction)
{
  if (band < 0 || band >= kNumBands || direction == 0)
    return;

  WDL_String currentPath;

  {
    std::lock_guard<std::mutex> lock(mPathMutex);
    currentPath.Set(mModelPaths[band].Get());
  }

  const std::vector<WDL_String> files = CachedFilesWithExt(currentPath.Get(), ".nam");

  const int index = NextFileIndex(files, currentPath, direction);

  if (index >= 0)
    StageFile(band, files[static_cast<size_t>(index)].Get());
}

void DropbearLoader::StepIR(int slot, int direction)
{
  if (slot < 0 || slot >= kNumIRSlots || direction == 0)
    return;

  WDL_String currentPath;

  {
    std::lock_guard<std::mutex> lock(mPathMutex);
    currentPath.Set(mSharedIRPaths[slot].Get());
  }

  const std::vector<WDL_String> files = CachedFilesWithExt(currentPath.Get(), ".wav");

  const int index = NextFileIndex(files, currentPath, direction);

  if (index >= 0)
    StageSharedIR(slot, files[static_cast<size_t>(index)].Get());
}

void DropbearLoader::StageSharedIR(int slot, const char* path, bool preservePrevious)
{
  if (slot < 0 || slot >= kNumIRSlots || path == nullptr)
    return;

  MarkPresetDirty();

  CancelIRMatch(slot);

  // As with models, a deferred IR load leaves the old IR playing until the
  // measurement finishes, so keep its identity for failure recovery.
  if (!preservePrevious && !mPendingIRApply[slot].load(std::memory_order_acquire))
  {
    std::lock_guard<std::mutex> lock(mPathMutex);
    mPreviousIRPath[slot].Set(mSharedIRPaths[slot].Get());
    mPreviousIRCounter[slot] = mIRLoadCounter[slot];
  }

  const double sampleRate = CurrentSampleRate();
  const bool deferForMatch = GetParam(kIRGainMatch)->Value() > 0.5;

  if (deferForMatch)
  {
    {
      std::lock_guard<std::mutex> lock(mPathMutex);
      mSharedIRPaths[slot].Set(path);
      ++mIRLoadCounter[slot];
    }

    mPendingIRApply[slot].store(true, std::memory_order_release);
    mNeedsLabelUpdate.store(true);
    return;
  }

  mPendingIRApply[slot].store(false, std::memory_order_release);

  std::string error;
  // All paths use the same IR file; decode it once and stage an independent
  // convolution instance per path. Per-path MIX knobs choose the balance.
  const bool loaded = NamChain::StageIntoChains(mSharedIRChains[slot], kNumPaths, path, sampleRate,
                                                BandSplitter::kMaxBlockSize, error, false, false, nullptr, true, 1.0);

  if (loaded)
  {
    {
      std::lock_guard<std::mutex> lock(mPathMutex);
      mSharedIRPaths[slot].Set(path);
      // A fresh load invalidates any previous gain match, even for the same file.
      ++mIRLoadCounter[slot];
    }

    mNeedsLabelUpdate.store(true);
  }
  else
  {
    // A failed load must not leave the previous IR or its path behind.
    ClearSharedIR(slot);
    HandleFileLoadFailure(FileTargetKind::IR, slot, path, error);
  }
}

void DropbearLoader::ClearModel(int band)
{
  if (band < 0 || band >= kNumBands)
    return;

  MarkPresetDirty();

  CancelModelMatch(band);

  for (int side = 0; side < kNumPaths; side++)
    mBands[band][side].ClearModel();

  {
    std::lock_guard<std::mutex> lock(mPathMutex);
    mModelPaths[band].Set("");
    // Force the next UpdateMatching() pass to cancel any queued match.
    ++mModelLoadCounter[band];
    // Clearing is now the "previous" state for any later deferred load.
    mPreviousModelPath[band].Set("");
    mPreviousModelCounter[band] = mModelLoadCounter[band];
  }

  mNeedsLabelUpdate.store(true);
}

void DropbearLoader::ClearSharedIR(int slot)
{
  if (slot < 0 || slot >= kNumIRSlots)
    return;

  MarkPresetDirty();

  CancelIRMatch(slot);

  for (int side = 0; side < kNumPaths; side++)
    mSharedIRChains[slot][side].ClearIR();

  {
    std::lock_guard<std::mutex> lock(mPathMutex);
    mSharedIRPaths[slot].Set("");
    // Force the next UpdateMatching() pass to cancel any queued match.
    ++mIRLoadCounter[slot];
    mPreviousIRPath[slot].Set("");
    mPreviousIRCounter[slot] = mIRLoadCounter[slot];
  }

  mNeedsLabelUpdate.store(true);
}

void DropbearLoader::LoadReverbIR()
{
  IGraphics* pGraphics = GetUI();

  if (pGraphics == nullptr)
    return;

  WDL_String initialDir;

  {
    std::lock_guard<std::mutex> lock(mPathMutex);
    initialDir.Set(mSharedIRPaths[kReverbIRSlot].Get());
  }

  if (initialDir.GetLength() > 0)
    initialDir.remove_filepart();

  OpenLibraryPicker(
    false, true, true, "SELECT REVERB IR",
    [this](const std::string& path) {
      if (!mShuttingDown.load(std::memory_order_acquire))
        StageReverbIR(path.c_str());
    },
    [this, pGraphics, initialDir]() {
      WDL_String fileName;
      WDL_String dir;
      dir.Set(initialDir.Get());
      pGraphics->PromptForFile(fileName, dir, EFileAction::Open, "wav",
                               [this](const WDL_String& chosenFile, const WDL_String&) {
                                 if (!mShuttingDown.load(std::memory_order_acquire) &&
                                     chosenFile.GetLength() > 0)
                                 {
                                   if (mLibraryPopup)
                                     mLibraryPopup->Hide(true);
                                   StageReverbIR(chosenFile.Get());
                                 }
                               });
    });
}

int DropbearLoader::ReverbIRFileCount() const
{
  WDL_String path;

  {
    std::lock_guard<std::mutex> lock(mPathMutex);
    path.Set(mSharedIRPaths[kReverbIRSlot].Get());
  }

  return static_cast<int>(CachedFilesWithExt(path.Get(), ".wav").size());
}

void DropbearLoader::StepReverbIR(int direction)
{
  if (direction == 0)
    return;

  WDL_String currentPath;

  {
    std::lock_guard<std::mutex> lock(mPathMutex);
    currentPath.Set(mSharedIRPaths[kReverbIRSlot].Get());
  }

  const std::vector<WDL_String> files = CachedFilesWithExt(currentPath.Get(), ".wav");

  const int index = NextFileIndex(files, currentPath, direction);

  if (index >= 0)
    StageReverbIR(files[static_cast<size_t>(index)].Get());
}

void DropbearLoader::StageReverbIR(const char* path, bool preservePrevious)
{
  if (path == nullptr)
    return;

  MarkPresetDirty();

  CancelIRMatch(kReverbIRSlot);

  if (!preservePrevious && !mPendingIRApply[kReverbIRSlot].load(std::memory_order_acquire))
  {
    std::lock_guard<std::mutex> lock(mPathMutex);
    mPreviousIRPath[kReverbIRSlot].Set(mSharedIRPaths[kReverbIRSlot].Get());
    mPreviousIRCounter[kReverbIRSlot] = mIRLoadCounter[kReverbIRSlot];
  }

  std::string error;
  int irChannels = 1;

  // Probe only: the active reverb stays untouched until its measurement is
  // finished. REVERB MATCH can be off, but the IR is still measured so toggling
  // the flag back on has a calibrated gain ready.
  if (!NamChain::ProbeIR(path, true, irChannels, error))
  {
    ClearReverbIR();
    HandleFileLoadFailure(FileTargetKind::IR, kReverbIRSlot, path, error);
    return;
  }

  {
    std::lock_guard<std::mutex> lock(mPathMutex);
    mSharedIRPaths[kReverbIRSlot].Set(path);
    ++mIRLoadCounter[kReverbIRSlot];
  }

  mReverbIRStereo.store(irChannels == 2, std::memory_order_release);
  mPendingIRApply[kReverbIRSlot].store(true, std::memory_order_release);
  mNeedsLabelUpdate.store(true);
}

void DropbearLoader::ClearReverbIR()
{
  MarkPresetDirty();

  CancelIRMatch(kReverbIRSlot);

  for (int side = 0; side < kNumPaths; side++)
    mReverbIRChains[side].ClearIR();

  {
    std::lock_guard<std::mutex> lock(mPathMutex);
    mSharedIRPaths[kReverbIRSlot].Set("");
    ++mIRLoadCounter[kReverbIRSlot];
    mPreviousIRPath[kReverbIRSlot].Set("");
    mPreviousIRCounter[kReverbIRSlot] = mIRLoadCounter[kReverbIRSlot];
  }

  mReverbIRStereo.store(false, std::memory_order_release);

  // The audio thread settles the mix smoother to zero once the staged clear
  // lands; do not touch that state from the UI thread.
  mNeedsLabelUpdate.store(true);
}

void DropbearLoader::RunRestore(const MatchJob& job)
{
  // Build the restored FX runtime off the host's state-restore thread and hand
  // it to the audio thread. Retries internally if the description mirror moved.
  RebuildFxRuntimeFromDescriptions();

  // The restore's own loads must not mark the freshly restored preset dirty.
  const PresetDirtySuppression suppress(*this);

  for (int b = 0; b < kNumBands; b++)
  {
    {
      std::lock_guard<std::mutex> lock(mPathMutex);
      // A user load after the restore request wins.
      if (mModelLoadCounter[b] != job.restoreModelCounters[static_cast<size_t>(b)])
        continue;
    }

    const std::string& path = job.restoreModelPaths[static_cast<size_t>(b)];

    if (path.empty())
      ClearModel(b);
    else
      StageFile(b, path.c_str(), /*preservePrevious=*/true);
  }

  for (int f = 0; f < kNumIRFiles; f++)
  {
    {
      std::lock_guard<std::mutex> lock(mPathMutex);
      if (mIRLoadCounter[f] != job.restoreIRCounters[static_cast<size_t>(f)])
        continue;
    }

    const std::string& path = job.restoreIRPaths[static_cast<size_t>(f)];

    if (f < kNumIRSlots)
    {
      if (path.empty())
        ClearSharedIR(f);
      else
        StageSharedIR(f, path.c_str(), /*preservePrevious=*/true);
    }
    else
    {
      if (path.empty())
        ClearReverbIR();
      else
        StageReverbIR(path.c_str(), /*preservePrevious=*/true);
    }
  }
}


double DropbearLoader::CurrentBpm() const
{
  return mCurrentBpm.load(std::memory_order_acquire);
}

void DropbearLoader::OpenFxChainPopup(FxChainScope scope, int band)
{
  CloseSettingsPopups();
  if (mFxChainPopup == nullptr || mFxBoard == nullptr)
    return;

  // Block scopes name the block the user clicked (LOW / MID / HIGH, or the amp
  // name in AMP mode) instead of a generic "BLOCK".
  const bool ampMode = GetParam(kAmpModeEnabled)->Value() > 0.5;
  const int ampCount = std::clamp(static_cast<int>(std::lround(GetParam(kAmpCount)->Value())), 0, 2);
  const int splitMode = std::clamp(static_cast<int>(std::lround(GetParam(kSplitMode)->Value())), 0, 2);
  const int b = std::clamp(band, 0, kNumBands - 1);
  const char* blockName = BlockTitle(b, ampMode, ampCount, splitMode);

  WDL_String title;
  switch (scope)
  {
    case FxChainScope::GlobalPre: title.Set("GLOBAL PRE FX  |  PEDAL BOARD"); break;
    case FxChainScope::GlobalPost: title.Set("GLOBAL POST FX  |  PEDAL BOARD"); break;
    case FxChainScope::BlockPre: title.SetFormatted(64, "%s PRE FX  |  PEDAL BOARD", blockName); break;
    case FxChainScope::BlockPost: title.SetFormatted(64, "%s POST FX  |  PEDAL BOARD", blockName); break;
  }
  mFxChainPopup->SetTitle(title.Get());
  mFxChainPopup->SetTitleAlign(EAlign::Near); // left-aligned heading for the FX board
  // Align the heading with the pedal board content (and mirror the close
  // button's 12 px margin on the right).
  mFxChainPopup->SetTitleLeftInset(12.f);
  mFxChainScope = scope;
  mFxChainBand = std::clamp(band, 0, kNumBands - 1);
  const EffectChainDescription chain = FxChainFor(scope, band);
  mFxBoard->SetContext(
    chain,
    MakeFxBoardCallbacks(scope, band));
  if (mFxChainGainControl)
    mFxChainGainControl->SetDb(chain.outputGainDb);
  mFxChainPopup->Hide(false);
  mFxBoard->SetDirty(false);
  UpdateAutoLevelButtonStates();
}

void DropbearLoader::OpenBlockPreFxPopup(int band)
{
  if (band < 0 || band >= kNumBands) return;
  OpenFxChainPopup(FxChainScope::BlockPre, band);
}

void DropbearLoader::OpenBlockPostFxPopup(int band)
{
  if (band < 0 || band >= kNumBands) return;
  OpenFxChainPopup(FxChainScope::BlockPost, band);
}

void DropbearLoader::OpenGlobalPreFxPopup()
{
  OpenFxChainPopup(FxChainScope::GlobalPre, 0);
}

void DropbearLoader::OpenGlobalPostFxPopup()
{
  OpenFxChainPopup(FxChainScope::GlobalPost, 0);
}

void DropbearLoader::OpenNamPopup(int band)
{
  if (band < 0 || band >= kNumBands)
    return;

  // Nothing to configure until a model has been loaded.
  if (!BandHasModel(band))
    return;

  for (int i = 0; i < kNumBands; i++)
  {
    if (mNamPopups[i] && i != band)
      mNamPopups[i]->Hide(true);
  }

  if (mFxChainPopup)
    mFxChainPopup->Hide(true);

  if (mFxAddPopup)
    mFxAddPopup->Hide(true);

  if (mGatePopup)
    mGatePopup->Hide(true);

  if (mPresetPopup)
    mPresetPopup->Hide(true);

  if (mNamPopups[band])
    mNamPopups[band]->Hide(!mNamPopups[band]->IsHidden());
}

void DropbearLoader::OpenGatePopup()
{
  // The cog is inert while the gate is off; keep the guard here too so host
  // automation cannot open settings for an inactive stage.
  if (GetParam(kGateEnable)->Value() <= 0.5)
    return;

  for (int i = 0; i < kNumBands; i++)
  {
    if (mNamPopups[i]) mNamPopups[i]->Hide(true);
  }

  if (mFxChainPopup)
    mFxChainPopup->Hide(true);

  if (mFxAddPopup)
    mFxAddPopup->Hide(true);

  if (mPresetPopup)
    mPresetPopup->Hide(true);

  if (mGatePopup)
    mGatePopup->Hide(!mGatePopup->IsHidden());
}

void DropbearLoader::CloseSettingsPopups()
{
  for (int i = 0; i < kNumBands; i++)
  {
    if (mNamPopups[i]) mNamPopups[i]->Hide(true);
  }
  if (mFxChainPopup) mFxChainPopup->Hide(true);
  if (mFxAddPopup) mFxAddPopup->Hide(true);
  if (mGatePopup) mGatePopup->Hide(true);
  if (mPresetPopup) mPresetPopup->Hide(true);
  if (mSaveCopyPopup) mSaveCopyPopup->Hide(true);
  if (mRenamePopup) mRenamePopup->Hide(true);
  if (mCreateFolderPopup) mCreateFolderPopup->Hide(true);
  if (mLibraryPopup) mLibraryPopup->Hide(true);
  if (mLibraryDetailsPopup) mLibraryDetailsPopup->Hide(true);
}

// Shared by the topology refresh and the file-label refresh: both need the
// same "part of the active split + has a model" rules for every band control.
void DropbearLoader::ApplyBandEnabledState(IGraphics* pGraphics, int band, bool ampMode, int ampCount, int splitMode)
{
  if (pGraphics == nullptr || band < 0 || band >= kNumBands)
    return;

  const bool active = IsBlockActive(band, ampMode, ampCount, splitMode);

  // Gray out and lock every control of a band that is not part of the current
  // topology, since it has no effect on the signal.
  pGraphics->DisableControl(kDriveParams[band], !active);
  pGraphics->DisableControl(kLevelParams[band], !active);
  pGraphics->DisableControl(kMuteParams[band], !active);
  pGraphics->DisableControl(kSoloParams[band], !active);
  pGraphics->DisableControl(kIRBypassParams[band], !active);

  if (auto* pLoad = pGraphics->GetControlWithTag(kLoadTags[band]))
    pLoad->SetDisabled(!active);

  // The match/status line belongs to the band too, so fade it with the rest.
  if (auto* pLabel = pGraphics->GetControlWithTag(kModelLabelTags[band]))
    pLabel->SetDisabled(!active);

  // Settings/unload need a loaded model; stepping needs more than one file in
  // its folder as well.
  const bool hasModel = active && BandHasModel(band);
  const bool canStep = hasModel && ModelFileCount(band) > 1;

  for (int d = 0; d < 2; d++)
  {
    if (auto* pStep = pGraphics->GetControlWithTag(kStepTags[band][d]))
      pStep->SetDisabled(!canStep);
  }

  if (auto* pSettings = pGraphics->GetControlWithTag(kNamSettingsTags[band]))
    pSettings->SetDisabled(!hasModel);

  if (auto* pUnload = pGraphics->GetControlWithTag(kNamUnloadTags[band]))
    pUnload->SetDisabled(!hasModel);

  for (int e = 0; e < 3; e++)
    pGraphics->DisableControl(kEqParams[band][e], !active);
}

void DropbearLoader::UpdateBandUi()
{
  const int splitMode = std::clamp(static_cast<int>(std::lround(GetParam(kSplitMode)->Value())), 0, 2);
  const bool ampMode = GetParam(kAmpModeEnabled)->Value() > 0.5;
  const int ampCount = std::clamp(static_cast<int>(std::lround(GetParam(kAmpCount)->Value())), 0, 2);

  mLastSplitMode = splitMode;
  mLastAmpMode = ampMode ? 1 : 0;
  mLastAmpCount = ampCount;

  IGraphics* pGraphics = GetUI();

  if (pGraphics == nullptr)
    return;

  // A topology change can disable a block whose settings layer is open.
  CloseSettingsPopups();

  // Active blocks read LOW/MID/HIGH in SPLIT mode, or CENTER/LEFT/RIGHT in AMP
  // mode. Inactive blocks read DISABLED with a neutral grey header fill.
  for (int b = 0; b < kNumBands; b++)
  {
    const bool active = IsBlockActive(b, ampMode, ampCount, splitMode);
    const char* title = BlockHeaderTitle(b, ampMode, ampCount, splitMode);

    if (auto* pText = dynamic_cast<BandHeaderControl*>(pGraphics->GetControlWithTag(kBandHeaderTags[b])))
    {
      pText->SetStr(title);
      pText->SetText(active ? kHeaderText : kHeaderText.WithFGColor(kDisabledHeaderColor));
      pText->SetBackgroundColor(active ? kBandColors[b] : kDisabledHeaderBackgroundColor);
      pText->SetDirty(true);
    }

    if (mNamPopups[b])
    {
      const WDL_String popupTitle = NamPopupTitle(b, ampMode, ampCount, splitMode);
      mNamPopups[b]->SetTitle(popupTitle.Get());
    }

    ApplyBandEnabledState(pGraphics, b, ampMode, ampCount, splitMode);
  }

  // Show only the block-count control for the active global mode.
  if (mSplitModeControl != nullptr)
  {
    mSplitModeControl->Hide(ampMode);
    mSplitModeControl->SetDirty(true);
  }

  if (mAmpCountControl != nullptr)
  {
    mAmpCountControl->Hide(!ampMode);
    mAmpCountControl->SetDirty(true);
  }

  // Crossovers and band limiting have no meaning when routing full range.
  pGraphics->DisableControl(kLowSplit, ampMode || splitMode < 1);
  pGraphics->DisableControl(kHighSplit, ampMode || splitMode < 2);
  pGraphics->DisableControl(kCrossoverAlign, ampMode);
  pGraphics->DisableControl(kPostFilter, ampMode);

  // Topology changes re-activate or grey out the per-block auto-level buttons.
  UpdateAutoLevelButtonStates();
}

void DropbearLoader::UpdateGateUi()
{
  IGraphics* pGraphics = GetUI();

  if (pGraphics == nullptr)
    return;

  const bool enabled = GetParam(kGateEnable)->Value() > 0.5;
  pGraphics->DisableControl(kGateThreshold, !enabled);
  mLastGateEnabled = enabled ? 1 : 0;
}

void DropbearLoader::UpdateRoutingUi()
{
  const int inputMode = GetParam(kInputStereoMode)->Value() > 0.5 ? 1 : 0;
  const int outputMode = GetParam(kOutputStereoMode)->Value() > 0.5 ? 1 : 0;
  const DspUtils::RoutingLayout layout = GetRoutingLayout();
  const bool ampForced = layout.ampMode && DspUtils::AmpModeForcesStereo(layout.ampCount - 1);
  const bool outputLocked = inputMode != 0 || ampForced;
  const bool perPathMix = layout.activePaths > 1;
  const bool showCenterMix = layout.ampMode && layout.ampCount >= 3;

  // Widening needs a mono source and two independent processed paths. Stereo
  // input and single-output routing both disable it; the value stays editable
  // only while the feature is enabled.
  const bool widenEnabled = GetParam(kWidenEnable)->Value() > 0.5;
  const bool canWiden = inputMode == 0 && layout.activePaths >= 2;
  const bool canEditWidenValue = canWiden && widenEnabled;

  if (mOutputWidenControl != nullptr)
  {
    // Internal invariant changes (multi-amp or stereo input) set the parameters
    // directly, so re-sync all three segments or the split button keeps drawing
    // stale MONO/off values.
    mOutputWidenControl->SetValueFromDelegate(static_cast<double>(outputMode), 0);
    mOutputWidenControl->SetValueFromDelegate(widenEnabled ? 1.0 : 0.0, 1);
    mOutputWidenControl->SetValueFromDelegate(GetParam(kWidenDelayMs)->GetNormalized(), 2);
    mOutputWidenControl->SetRoutingState(!outputLocked, canWiden, canEditWidenValue);

    if (ampForced)
      mOutputWidenControl->SetTooltip(
        "Two amps force stereo output: amp 1 to output 1 and amp 2 to output 2. Three amps fold the centre into both "
        "stereo outputs; there is no output 3. Widening needs MONO input and two processed paths.");
    else if (inputMode != 0)
      mOutputWidenControl->SetTooltip("Stereo input locks OUTPUT to STEREO and disables widening; the left and right "
                                      "sources already carry their own timing.");
    else if (!canWiden)
      mOutputWidenControl->SetTooltip("Set OUTPUT to STEREO (or use two/three amps) before enabling widening.");
    else if (!widenEnabled)
      mOutputWidenControl->SetTooltip("Middle: enable mono-input widening before the shared IRs. Right: once enabled, "
                                      "click to type a 5-15 ms delay.");
    else
      mOutputWidenControl->SetTooltip(
        "Left: MONO downmixes to one signal copied to every output; STEREO sends processed L/R to outputs 1 and 2. "
        "Middle: widening is on. Right: click to type a 5-15 ms delay; it uses the blue accent while active. In SPLIT "
        "and 1/2-amp only the right path is delayed; with 3 amps the left is half-delayed and the centre undelayed.");

    mOutputWidenControl->SetDirty(false);
  }

  bool hasA = false;
  bool hasB = false;

  {
    std::lock_guard<std::mutex> lock(mPathMutex);
    hasA = mSharedIRPaths[0].GetLength() > 0;
    hasB = mSharedIRPaths[1].GetLength() > 0;
  }

  // Crossfading only makes sense when both IR slots are loaded; a single loaded
  // IR already runs at full level by itself.
  const bool canMix = hasA && hasB;

  const double globalMix = GetParam(kSharedIRMix)->GetNormalized();
  const double leftMix = GetParam(kIRMixLeft)->GetNormalized();
  const double rightMix = GetParam(kIRMixRight)->GetNormalized();
  const double centerMix = GetParam(kIRMixCenter)->GetNormalized();

  if (mGlobalIRMixControl != nullptr)
  {
    mGlobalIRMixControl->SetValueFromDelegate(globalMix);
    mGlobalIRMixControl->Hide(perPathMix);
    mGlobalIRMixControl->SetDisabled(!canMix);
    mGlobalIRMixControl->SetDirty(true);
  }

  // The global MIX knob stays in the same three-slot span. Per-path knobs are
  // laid out inside that span: L/C/R for three amps, or a centred L/R pair for
  // stereo/two-amp routing.
  if (perPathMix && mGlobalIRMixControl != nullptr)
  {
    const IRECT mixSpan = mIRMixSpan;

    if (showCenterMix)
    {
      if (mIRMixLeftControl != nullptr)
        mIRMixLeftControl->SetRECT(CenteredSmallKnobCell(mixSpan, 0, 3, 3));
      if (mIRMixCenterControl != nullptr)
        mIRMixCenterControl->SetRECT(CenteredSmallKnobCell(mixSpan, 1, 3, 3));
      if (mIRMixRightControl != nullptr)
        mIRMixRightControl->SetRECT(CenteredSmallKnobCell(mixSpan, 2, 3, 3));
    }
    else
    {
      if (mIRMixLeftControl != nullptr)
        mIRMixLeftControl->SetRECT(CenteredSmallKnobCell(mixSpan, 0, 2, 3));
      if (mIRMixRightControl != nullptr)
        mIRMixRightControl->SetRECT(CenteredSmallKnobCell(mixSpan, 1, 2, 3));
    }
  }

  if (mIRMixLeftControl != nullptr)
  {
    mIRMixLeftControl->SetValueFromDelegate(leftMix);
    mIRMixLeftControl->Hide(!perPathMix);
    mIRMixLeftControl->SetDisabled(!canMix);
    mIRMixLeftControl->SetDirty(true);
  }

  if (mIRMixRightControl != nullptr)
  {
    mIRMixRightControl->SetValueFromDelegate(rightMix);
    mIRMixRightControl->Hide(!perPathMix);
    mIRMixRightControl->SetDisabled(!canMix);
    mIRMixRightControl->SetDirty(true);
  }

  if (mIRMixCenterControl != nullptr)
  {
    mIRMixCenterControl->SetValueFromDelegate(centerMix);
    mIRMixCenterControl->Hide(!showCenterMix);
    mIRMixCenterControl->SetDisabled(!canMix);
    mIRMixCenterControl->SetDirty(true);
  }

  mLastInputMode = inputMode;
  mLastOutputMode = outputMode;
}

void DropbearLoader::UpdateFileLabels()
{
  WDL_String modelPaths[kNumBands];
  WDL_String irPaths[kNumIRFiles];

  {
    std::lock_guard<std::mutex> lock(mPathMutex);

    for (int b = 0; b < kNumBands; b++)
      modelPaths[b].Set(mModelPaths[b].Get());

    for (int slot = 0; slot < kNumIRFiles; slot++)
      irPaths[slot].Set(mSharedIRPaths[slot].Get());
  }

  const bool irGainMatch = GetParam(kIRGainMatch)->Value() > 0.5;
  const bool reverbMatch = GetParam(kReverbMatchEnable)->Value() > 0.5;
  const bool ampMode = GetParam(kAmpModeEnabled)->Value() > 0.5;
  const int ampCount = std::clamp(static_cast<int>(std::lround(GetParam(kAmpCount)->Value())), 0, 2);
  const int splitMode = std::clamp(static_cast<int>(std::lround(GetParam(kSplitMode)->Value())), 0, 2);

  if (auto* pGraphics = GetUI())
  {
    for (int b = 0; b < kNumBands; b++)
    {
      const bool hasModel = modelPaths[b].GetLength() > 0;

      // The loaded model's filename replaces the prompt inside the button.
      if (auto* pButton = dynamic_cast<ActionButtonControl*>(pGraphics->GetControlWithTag(kLoadTags[b])))
      {
        const std::string display = hasModel ? FileDisplayName(modelPaths[b].Get()) : std::string("LOAD NAM MODEL");
        pButton->SetLabel(display.c_str());
        pButton->SetColor(hasModel ? kPrimaryAccentColor : kButtonOffColor);
      }

      ApplyBandEnabledState(pGraphics, b, ampMode, ampCount, splitMode);

      if (auto* pText = dynamic_cast<ITextControl*>(pGraphics->GetControlWithTag(kModelLabelTags[b])))
      {
        WDL_String label;

        if (hasModel)
        {
          if (GetParam(kNamLite)->Value() > 0.5)
            AppendStatus(label, "LITE");

          if (GetParam(kIRBypassParams[b])->Value() > 0.5)
            AppendStatus(label, "NO IR");

          if (GetParam(kNamGainMatch)->Value() > 0.5)
          {
            if (mMatchPending[b].load())
              AppendStatus(label, "gain matching...");
            else if (mMatchFailed[b].load())
              AppendStatus(label, "gain match failed");
            else
            {
              const double gain = mNamMatchedGain[b].load();
              const double gainDb = gain > 0.0 ? 20.0 * std::log10(gain) : 0.0;
              WDL_String match;
              match.SetFormatted(32, "match %+.1f dB", gainDb);
              AppendStatus(label, match.Get());
            }
          }

          if (label.GetLength() == 0)
            label.Set("READY");
        }
        else
        {
          label.Set("No model loaded");
        }

        pText->SetStr(label.Get());
        // SetStr() does not dirty the control.
        pText->SetDirty(true);
      }
    }

    for (int slot = 0; slot < kNumIRSlots; slot++)
    {
      const bool hasIR = irPaths[slot].GetLength() > 0;

      // The loaded IR's filename replaces the prompt inside the button.
      if (auto* pButton = dynamic_cast<ActionButtonControl*>(pGraphics->GetControlWithTag(kSharedIRLoadTags[slot])))
      {
        if (hasIR)
        {
          const std::string display = FileDisplayName(irPaths[slot].Get());
          pButton->SetLabel(display.c_str());
        }
        else
        {
          WDL_String buttonText;
          buttonText.SetFormatted(32, "LOAD IR %c", slot == 0 ? 'A' : 'B');
          pButton->SetLabel(buttonText.Get());
        }

        pButton->SetColor(hasIR ? kPrimaryAccentColor : kButtonOffColor);
      }

      const bool canStep = hasIR && SharedIRFileCount(slot) > 1;

      for (int d = 0; d < 2; d++)
      {
        if (auto* pStep = pGraphics->GetControlWithTag(kSharedIRStepTags[slot][d]))
          pStep->SetDisabled(!canStep);
      }

      if (auto* pClear = pGraphics->GetControlWithTag(kSharedIRClearTags[slot]))
        pClear->SetDisabled(!hasIR);

      if (mIRLevelControls[slot] != nullptr)
        mIRLevelControls[slot]->SetDisabled(!hasIR);

      if (auto* pText = dynamic_cast<ITextControl*>(pGraphics->GetControlWithTag(kSharedIRLabelTags[slot])))
      {
        WDL_String label;

        if (hasIR)
        {
          if (irGainMatch)
          {
            if (mIRMatchPending[slot].load())
              AppendStatus(label, "gain matching...");
            else if (mIRMatchFailed[slot].load())
              AppendStatus(label, "gain match failed");
            else
            {
              const double gain = mIRMatchedGain[slot].load();
              const double gainDb = gain > 0.0 ? 20.0 * std::log10(gain) : 0.0;
              WDL_String match;
              match.SetFormatted(32, "match %+.1f dB", gainDb);
              AppendStatus(label, match.Get());
            }
          }

          if (label.GetLength() == 0)
            label.Set("READY");
        }
        else
        {
          label.SetFormatted(32, "No IR %c loaded", slot == 0 ? 'A' : 'B');
        }

        pText->SetStr(label.Get());
        pText->SetDirty(true);
      }
    }

    const bool hasReverb = irPaths[kReverbIRSlot].GetLength() > 0;

    if (auto* pButton = dynamic_cast<ActionButtonControl*>(pGraphics->GetControlWithTag(kCtrlReverbLoad)))
    {
      const std::string display = hasReverb ? FileDisplayName(irPaths[kReverbIRSlot].Get()) : std::string("ROOM REVERB IR");
      pButton->SetLabel(display.c_str());
      pButton->SetColor(hasReverb ? kPrimaryAccentColor : kButtonOffColor);
    }

    const bool reverbCanStep = hasReverb && ReverbIRFileCount() > 1;

    for (int d = 0; d < 2; d++)
    {
      if (auto* pStep = pGraphics->GetControlWithTag(d == 0 ? kCtrlReverbPrev : kCtrlReverbNext))
        pStep->SetDisabled(!reverbCanStep);
    }

    if (auto* pClear = pGraphics->GetControlWithTag(kCtrlReverbClear))
      pClear->SetDisabled(!hasReverb);

    for (IControl* pKnob :
         {mReverbLevelControl, mReverbTrimControl, mReverbHighPassControl, mReverbLowPassControl})
    {
      if (pKnob != nullptr)
        pKnob->SetDisabled(!hasReverb);
    }

    if (auto* pText = dynamic_cast<ITextControl*>(pGraphics->GetControlWithTag(kCtrlReverbLabel)))
    {
      WDL_String label;

      if (hasReverb)
      {
        if (mReverbIRStereo.load(std::memory_order_acquire))
          AppendStatus(label, "STEREO");

        const int slot = kReverbIRSlot;

        if (!reverbMatch)
        {
          AppendStatus(label, "MATCH OFF");
        }
        else if (mIRMatchPending[slot].load())
        {
          AppendStatus(label, "matching...");
        }
        else if (mIRMatchFailed[slot].load())
        {
          AppendStatus(label, "match failed");
        }
        else
        {
          const double gain = mIRMatchedGain[slot].load();
          const double gainDb = gain > 0.0 ? 20.0 * std::log10(gain) : 0.0;
          WDL_String match;
          match.SetFormatted(32, "match %+.1f dB", gainDb);
          AppendStatus(label, match.Get());
        }

        if (hasReverb)
        {
          const double trimDb = GetParam(kReverbTrimDb)->Value();
          WDL_String trim;
          trim.SetFormatted(32, "trim %+.1f dB", trimDb);
          AppendStatus(label, trim.Get());
        }

        if (label.GetLength() == 0)
          label.Set("READY");
      }
      else
      {
        label.Set("No reverb IR loaded");
      }

      pText->SetStr(label.Get());
      pText->SetDirty(true);
    }
  }

  // Label refreshes run whenever a match or auto-level measurement settles, so
  // they are also the natural place to reconcile the auto-level buttons.
  UpdateAutoLevelButtonStates();

  UpdateRoutingUi();
}
