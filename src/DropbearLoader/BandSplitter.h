#pragma once

#include <algorithm>
#include <array>
#include <cassert>
#include <vector>

#include "DspUtils.h"
#include "IPlugConstants.h"
#include "IPlugUtilities.h"
#include "Extras/SVF.h"

/**
 * Configurable band splitter with three crossover alignments.
 *
 * The topology is selected with SetSplitMode():
 *   mode 0 (no split):  low = input (full range), mid/high silent
 *   mode 1 (two-way):   low = LP(f1), mid = HP(f1), high silent
 *   mode 2 (three-way): low = LP(f1), mid = HP(f1) -> LP(f2),
 *                       high = HP(f1) -> HP(f2)
 *
 * The alignment is selected with SetAlignment():
 *   BW2: one 2nd order Butterworth SVF per edge (Q = 1/sqrt(2), -12 dB/oct).
 *   LR2: one SVF per edge at Q = 0.5, equivalent to two cascaded 1-pole
 *        sections (-12 dB/oct, flat sum when the high side is inverted).
 *   LR4: two cascaded Butterworth SVFs per edge (Q = 1/sqrt(2), -24 dB/oct).
 *
 * BW2 and LR2 invert the high-pass side at each crossover; LR4 does not. For
 * three-way splits this makes the band polarity alternate low +, mid -, high +.
 *
 * The class also owns a second, independent bank of the same filters
 * (ProcessPostFilter), so a band's own split response can be re-applied after
 * its NAM model. This steepens each band's edges, which suppresses harmonics a
 * nonlinear model generated outside the band. The post bank uses the same
 * polarity scheme so the bands reassemble with the chosen alignment's natural
 * summed response. Crossover bells then restore that response: +6.2 dB for
 * LR2/LR4, and +3 dB for BW2, which naturally sums with a +3 dB crossover lift.
 */
class BandSplitter
{
public:
  static constexpr int kMaxBlockSize = 512;
  static constexpr int kNumBands = 3;

  enum class EAlignment
  {
    BW2 = 0,
    LR2 = 1,
    LR4 = 2
  };

  static constexpr int kDefaultAlignment = static_cast<int>(EAlignment::LR4);

  // Compensation bell settings. LR2 and LR4 dip about 6 dB when the split
  // filters are applied twice; BW2 dips about 3 dB and naturally sums with a
  // +3 dB crossover lift when its high-pass side is inverted.
  static constexpr double kLRPostBellGainDB = 6.2;
  static constexpr double kBW2PostBellGainDB = 3.0;
  static constexpr double kPostBellQ = 2.0;
  // iPlug's SVF clips frequencies at 20 kHz; clamp here as well so a saved
  // crossover above the audible range cannot silently change on a host reload.
  static constexpr double kMaxCrossoverHz = 20000.0;

  BandSplitter()
  {
    mSplitFilterPtrs = {&mLowLP1, &mLowLP2, &mSplitHP1, &mSplitHP2,
                        &mMidLP1, &mMidLP2, &mHighHP1, &mHighHP2};
    mPostFilterPtrs = {&mPostLowLP1, &mPostLowLP2, &mPostMidHP1, &mPostMidHP2,
                       &mPostMidLP1, &mPostMidLP2, &mPostHighHP1, &mPostHighHP2};

    for (size_t i = 0; i < mSplitFilterPtrs.size(); i++)
    {
      mAllFilterPtrs[i] = mSplitFilterPtrs[i];
      mAllFilterPtrs[mSplitFilterPtrs.size() + i] = mPostFilterPtrs[i];
    }

    mBellPtrs = {&mPostBells[0][0], &mPostBells[0][1], &mPostBells[1][0],
                 &mPostBells[1][1], &mPostBells[2][0], &mPostBells[2][1]};

    mTmp.resize(kMaxBlockSize, 0.0);
  }

  void Reset(double sampleRate)
  {
    mSampleRate = sampleRate;

    for (auto* pFilter : mAllFilterPtrs)
    {
      pFilter->SetSampleRate(sampleRate);
      pFilter->Reset();
    }

    for (auto* pFilter : mBellPtrs)
    {
      pFilter->SetSampleRate(sampleRate);
      pFilter->Reset();
    }

    SetCrossovers(mLowFreq, mHighFreq, true);
  }

  /** Clears the band-limit filter state, e.g. after re-enabling Band Limit. */
  void ResetPostFilters()
  {
    for (auto* pFilter : mPostFilterPtrs)
      pFilter->Reset();

    for (auto* pFilter : mBellPtrs)
      pFilter->Reset();
  }

  /**
   * Selects the split topology:
   *   0 = no split, 1 = low / mid+high, 2 = low / mid / high.
   *
   * Changing the mode flushes the filter state so the new topology does not
   * inherit stale samples from the old one.
   */
  void SetSplitMode(int mode)
  {
    mode = std::clamp(mode, 0, 2);

    if (mode == mSplitMode)
      return;

    mSplitMode = mode;
    ResetSplitFilters();
    ResetPostFilters();
  }

  int GetSplitMode() const { return mSplitMode; }

  /** Selects the crossover alignment: 0 = BW2, 1 = LR2, 2 = LR4. */
  void SetAlignment(int alignment)
  {
    const int clamped = std::clamp(alignment, 0, 2);
    const EAlignment next = static_cast<EAlignment>(clamped);

    if (next == mAlignment)
      return;

    mAlignment = next;
    ResetSplitFilters();
    ResetPostFilters();
    SetCrossovers(mLowFreq, mHighFreq, true);
  }

  int GetAlignment() const { return static_cast<int>(mAlignment); }

  void SetCrossovers(double lowFreq, double highFreq, bool force = false)
  {
    // Keep the two crossovers separated and inside a usable range. iPlug's SVF
    // silently clips at 20 kHz, so apply the same limit here; otherwise a saved
    // value above it would report one frequency while filtering at another.
    const double maxCrossover = std::min(kMaxCrossoverHz, mSampleRate * 0.45);
    lowFreq = std::clamp(lowFreq, 20.0, maxCrossover);
    highFreq = std::clamp(highFreq, 20.0, maxCrossover);

    // Invariant: highFreq >= lowFreq * 1.25 whenever the [20, maxCrossover]
    // range is wide enough. Raising highFreq alone cannot keep that separation
    // when lowFreq is near maxCrossover, so pull lowFreq down first and then
    // derive highFreq from the separated pair.
    constexpr double kMinCrossoverRatio = 1.25;
    const double maxLowFreq = std::max(20.0, maxCrossover / kMinCrossoverRatio);
    lowFreq = std::min(lowFreq, maxLowFreq);
    highFreq = std::clamp(std::max(highFreq, lowFreq * kMinCrossoverRatio), 20.0, maxCrossover);

    if (!force && lowFreq == mLowFreq && highFreq == mHighFreq)
      return;

    mLowFreq = lowFreq;
    mHighFreq = highFreq;

    for (auto* pFilter : {&mLowLP1, &mLowLP2, &mPostLowLP1, &mPostLowLP2})
    {
      pFilter->SetMode(iplug::SVF<double>::kLowPass);
      pFilter->SetFreqCPS(mLowFreq);
    }

    for (auto* pFilter : {&mSplitHP1, &mSplitHP2, &mPostMidHP1, &mPostMidHP2})
    {
      pFilter->SetMode(iplug::SVF<double>::kHighPass);
      pFilter->SetFreqCPS(mLowFreq);
    }

    for (auto* pFilter : {&mMidLP1, &mMidLP2, &mPostMidLP1, &mPostMidLP2})
    {
      pFilter->SetMode(iplug::SVF<double>::kLowPass);
      pFilter->SetFreqCPS(mHighFreq);
    }

    for (auto* pFilter : {&mHighHP1, &mHighHP2, &mPostHighHP1, &mPostHighHP2})
    {
      pFilter->SetMode(iplug::SVF<double>::kHighPass);
      pFilter->SetFreqCPS(mHighFreq);
    }

    // LR2 uses Q = 0.5, which is two cascaded 1-pole sections in one SVF. BW2
    // and LR4 use Butterworth Q = 0.707. Unused second stages keep the same
    // settings so switching alignments never leaves a stale coefficient behind.
    const double q = mAlignment == EAlignment::LR2 ? 0.5 : 0.7071067811865476;

    for (auto* pFilter : mAllFilterPtrs)
    {
      pFilter->SetQ(q);
      pFilter->SetSampleRate(mSampleRate);
    }

    // The bells restore the natural summed response of the chosen alignment
    // after the split filters are applied twice. LR2 and LR4 need about +6 dB;
    // BW2 needs about +3 dB because its inverted high-pass sum is already flat
    // when doubled but its unfiltered sum has a +3 dB crossover lift.
    const double bellGain = mAlignment == EAlignment::BW2 ? kBW2PostBellGainDB : kLRPostBellGainDB;

    for (int b = 0; b < kNumBands; b++)
    {
      auto& lowBell = mPostBells[b][0];
      lowBell.SetMode(iplug::SVF<double>::kBell);
      lowBell.SetFreqCPS(mLowFreq);
      lowBell.SetQ(kPostBellQ);
      lowBell.SetGain(bellGain);
      lowBell.SetSampleRate(mSampleRate);

      auto& highBell = mPostBells[b][1];
      highBell.SetMode(iplug::SVF<double>::kBell);
      highBell.SetFreqCPS(mHighFreq);
      highBell.SetQ(kPostBellQ);
      highBell.SetGain(bellGain);
      highBell.SetSampleRate(mSampleRate);
    }
  }

  double GetLowFrequency() const { return mLowFreq; }
  double GetHighFrequency() const { return mHighFreq; }

  /** Splits \p nFrames samples of \p input into the active band buffers. */
  void Process(const iplug::sample* input, iplug::sample* low, iplug::sample* mid, iplug::sample* high, int nFrames)
  {
    nFrames = std::min(nFrames, kMaxBlockSize);

    if (mSplitMode == 0)
    {
      // No split: the whole signal runs through the first (low) band.
      std::copy(input, input + nFrames, low);
      std::fill(mid, mid + nFrames, static_cast<iplug::sample>(0.0));
      std::fill(high, high + nFrames, static_cast<iplug::sample>(0.0));
      return;
    }

    iplug::sample* tmp = mTmp.data();
    const bool twoStages = UsesTwoStages();
    const bool invertHP = InvertsHighPass();

    // low = LP(f1). LR4 cascades two Butterworth stages; BW2 and LR2 use one.
    DspUtils::ProcessMono(mLowLP1, input, low, nFrames);

    if (twoStages)
      DspUtils::ProcessMono(mLowLP2, low, nFrames);

    if (mSplitMode == 1)
    {
      // Two-way: the mid band carries everything above the low crossover.
      DspUtils::ProcessMono(mSplitHP1, input, mid, nFrames);

      if (twoStages)
        DspUtils::ProcessMono(mSplitHP2, mid, nFrames);

      // BW2/LR2 need the high side inverted for their natural summed response.
      if (invertHP)
        Invert(mid, nFrames);

      std::fill(high, high + nFrames, static_cast<iplug::sample>(0.0));
      return;
    }

    // Shared HP(f1) for the mid and high bands.
    DspUtils::ProcessMono(mSplitHP1, input, tmp, nFrames);

    if (twoStages)
      DspUtils::ProcessMono(mSplitHP2, tmp, nFrames);

    if (invertHP)
      Invert(tmp, nFrames);

    // mid = HP(f1) -> LP(f2)
    DspUtils::ProcessMono(mMidLP1, tmp, mid, nFrames);

    if (twoStages)
      DspUtils::ProcessMono(mMidLP2, mid, nFrames);

    // high = HP(f1) -> HP(f2). Invert once more after the shared HP inversion
    // so only the mid band carries the negative polarity in three-way mode.
    DspUtils::ProcessMono(mHighHP1, tmp, high, nFrames);

    if (twoStages)
      DspUtils::ProcessMono(mHighHP2, high, nFrames);

    if (invertHP)
      Invert(high, nFrames);
  }

  /**
   * Re-applies band \p band's own split filter to a band buffer, in place.
   * The filters depend on the selected split topology:
   *   no split:  no filter (nothing to re-apply)
   *   two-way:   band 0 = LP(f1), band 1 = HP(f1)
   *   three-way: band 0 = LP(f1), band 1 = HP(f1) -> LP(f2),
   *              band 2 = HP(f2)
   *
   * For BW2/LR2 the post HP(f1) is inverted like the split side, while the
   * post HP(f2) is not; this is the polarity that makes the doubled filters
   * reassemble correctly. Alignment-specific compensation bells then restore
   * the natural summed response of the chosen crossover.
   */
  void ProcessPostFilter(int band, const iplug::sample* input, iplug::sample* output, int nFrames)
  {
    nFrames = std::min(nFrames, kMaxBlockSize);
    band = std::clamp(band, 0, kNumBands - 1);

    if (mSplitMode == 0)
    {
      if (input != output)
        std::copy(input, input + nFrames, output);

      return;
    }

    iplug::sample* tmp = mTmp.data();
    const bool twoStages = UsesTwoStages();
    const bool invertHP1 = InvertsHighPass();

    if (mSplitMode == 1)
    {
      if (band == 0)
      {
        DspUtils::ProcessMono(mPostLowLP1, input, output, nFrames);

        if (twoStages)
          DspUtils::ProcessMono(mPostLowLP2, output, nFrames);
      }
      else
      {
        DspUtils::ProcessMono(mPostMidHP1, input, output, nFrames);

        if (twoStages)
          DspUtils::ProcessMono(mPostMidHP2, output, nFrames);

        if (invertHP1)
          Invert(output, nFrames);
      }

      // Only the low crossover exists in two-way mode.
      DspUtils::ProcessMono(mPostBells[band][0], output, nFrames);
      return;
    }

    if (band == 0)
    {
      DspUtils::ProcessMono(mPostLowLP1, input, output, nFrames);

      if (twoStages)
        DspUtils::ProcessMono(mPostLowLP2, output, nFrames);
    }
    else if (band == 1)
    {
      // Post HP(f1) follows the split polarity; post HP(f2) does not.
      DspUtils::ProcessMono(mPostMidHP1, input, tmp, nFrames);

      if (twoStages)
        DspUtils::ProcessMono(mPostMidHP2, tmp, nFrames);

      if (invertHP1)
        Invert(tmp, nFrames);

      DspUtils::ProcessMono(mPostMidLP1, tmp, output, nFrames);

      if (twoStages)
        DspUtils::ProcessMono(mPostMidLP2, output, nFrames);
    }
    else
    {
      // The high band's split polarity already includes the shared HP(f1)
      // inversion, so only its own HP(f2) is re-applied here without inversion.
      DspUtils::ProcessMono(mPostHighHP1, input, output, nFrames);

      if (twoStages)
        DspUtils::ProcessMono(mPostHighHP2, output, nFrames);
    }

    DspUtils::ProcessMono(mPostBells[band][0], output, nFrames);
    DspUtils::ProcessMono(mPostBells[band][1], output, nFrames);
  }

private:
  static void Invert(iplug::sample* buffer, int nFrames)
  {
    for (int i = 0; i < nFrames; i++)
      buffer[i] = -buffer[i];
  }

  bool UsesTwoStages() const { return mAlignment == EAlignment::LR4; }
  bool InvertsHighPass() const { return mAlignment != EAlignment::LR4; }

  void ResetSplitFilters()
  {
    for (auto* pFilter : mSplitFilterPtrs)
      pFilter->Reset();
  }

  double mSampleRate = 44100.0;
  double mLowFreq = 250.0;
  double mHighFreq = 2500.0;
  int mSplitMode = 2; // Default: low / mid / high
  EAlignment mAlignment = EAlignment::LR4; // Default keeps the original sound

  // Low-pass at the low crossover (second stage only used by LR4)
  iplug::SVF<double> mLowLP1;
  iplug::SVF<double> mLowLP2;

  // High-pass at the low crossover (shared by the mid/high bands)
  iplug::SVF<double> mSplitHP1;
  iplug::SVF<double> mSplitHP2;

  // Low-pass at the high crossover (mid band)
  iplug::SVF<double> mMidLP1;
  iplug::SVF<double> mMidLP2;

  // High-pass at the high crossover (high band)
  iplug::SVF<double> mHighHP1;
  iplug::SVF<double> mHighHP2;

  // Independent copies of the same filters, applied after each model.
  iplug::SVF<double> mPostLowLP1;
  iplug::SVF<double> mPostLowLP2;
  iplug::SVF<double> mPostMidHP1;
  iplug::SVF<double> mPostMidHP2;
  iplug::SVF<double> mPostMidLP1;
  iplug::SVF<double> mPostMidLP2;
  iplug::SVF<double> mPostHighHP1;
  iplug::SVF<double> mPostHighHP2;

  // One compensation bell per crossover and band, applied after the post
  // filters so the doubled crossover slopes still sum to a flat response.
  iplug::SVF<double> mPostBells[kNumBands][2];

  // Cached views of the filters above; Reset()/SetCrossovers() walk these
  // instead of rebuilding temporary pointer arrays on every parameter change.
  std::array<iplug::SVF<double>*, 8> mSplitFilterPtrs;
  std::array<iplug::SVF<double>*, 8> mPostFilterPtrs;
  std::array<iplug::SVF<double>*, 16> mAllFilterPtrs;
  std::array<iplug::SVF<double>*, 6> mBellPtrs;

  std::vector<iplug::sample> mTmp;
};
