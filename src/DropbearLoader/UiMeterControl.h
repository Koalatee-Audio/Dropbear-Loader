#pragma once

// Gain meter control and its scale/colour constants.
// Split out of the former monolithic UiControls.h; UiControls.h includes
// every UI header as an umbrella.

#include "MeterMath.h"
#include "UiStyle.h"

// Gutter reserved beside a meter for its dB scale labels.
constexpr float kMeterScaleWidth = 30.f;

// Panel-neutral meter colors: the RMS body reuses the knob-ring grey-blue and
// the peak line reuses the knob-dot white, so the meters read as part of the
// same flat control family. Red is reserved for actual clipping.
const iplug::igraphics::IColor kMeterRmsFillColor(255, 116, 124, 140);
const iplug::igraphics::IColor kMeterPeakColor(255, 236, 238, 242);
const iplug::igraphics::IColor kMeterClipZoneColor(60, 186, 66, 66);
const iplug::igraphics::IColor kMeterClipColor(255, 186, 66, 66);
const iplug::igraphics::IColor kMeterIdealFillColor(217, 52, 72, 96);
const iplug::igraphics::IColor kMeterIdealEdgeColor(184, 150, 168, 190);
const iplug::igraphics::IColor kMeterTargetLineColor(191, 139, 168, 201);
const iplug::igraphics::IColor kMeterMarkerColor(150, 190, 198, 210);
const iplug::igraphics::IColor kMeterZeroMarkerColor(255, 201, 210, 223);
const iplug::igraphics::IColor kMeterChannelLabelColor(160, 178, 186, 198);

enum class MeterScaleSide
{
  Left,
  Right
};
class GainMeterControl final : public iplug::igraphics::IVPeakAvgMeterControl<2>
{
public:
  using Base = iplug::igraphics::IVPeakAvgMeterControl<2>;

  GainMeterControl(const iplug::igraphics::IRECT& bounds, const char* label, const iplug::igraphics::IVStyle& style,
                   MeterScaleSide scaleSide = MeterScaleSide::Left,
                   float lowRangeDb = static_cast<float>(MeterMath::kLowRangeDb),
                   float highRangeDb = static_cast<float>(MeterMath::kHighRangeDb),
                   float idealLowDb = static_cast<float>(MeterMath::kIdealLowDb),
                    float idealHighDb = static_cast<float>(MeterMath::kIdealHighDb))
  : Base(bounds, label, style.WithShowValue(false), iplug::igraphics::EDirection::Vertical, {}, 0, lowRangeDb, highRangeDb, {})
  , mIdealLowDb(idealLowDb)
  , mIdealHighDb(idealHighDb)
  , mScaleSide(scaleSide)
  , mLastMessageMs(NowMs())
  {
    mPeakSize = 3.f;
    mPeakValues.fill(0.f);
  }

  void Draw(iplug::igraphics::IGraphics& g) override
  {
    ClearStaleMeter();

    DrawBackground(g, mRECT);
    DrawClipZone(g);
    DrawIdealZone(g);
    DrawWidget(g);
    DrawScale(g);
    DrawPeakOverlay(g);
    DrawClipLabel(g);
    DrawLabel(g);

    if (mStyle.drawFrame)
      g.DrawRect(GetColor(iplug::igraphics::kFR), mWidgetBounds, &mBlend, mStyle.frameThickness);
  }

  // The control bounds include the scale gutter, so move the meter body to the
  // opposite side and keep the label centred over the body rather than the
  // whole control.
  void OnResize() override
  {
    Base::OnResize();

    if (mScaleSide == MeterScaleSide::Left)
    {
      // The gutter is carved out of this control, so only the left edge moves.
      mWidgetBounds.L += kMeterScaleWidth;
      mLabelBounds = mLabelBounds.GetTranslated(0.5f * kMeterScaleWidth, 0.f);
    }
    else
    {
      mWidgetBounds.R -= kMeterScaleWidth;
      mLabelBounds = mLabelBounds.GetTranslated(-0.5f * kMeterScaleWidth, 0.f);
    }

    MakeTrackRects(mWidgetBounds);
    MakeStepRects(mWidgetBounds, mNSteps);
    SetDirty(false);
  }

  void OnMsgFromDelegate(int msgTag, int dataSize, const void* pData) override
  {
    Base::OnMsgFromDelegate(msgTag, dataSize, pData);

    const double now = NowMs();
    mLastMessageMs = now;
    mStaleCleared = false;

    for (int ch = 0; ch < 2; ch++)
      mClipLatches[ch].Update(MeterMath::DbForPosition(static_cast<double>(mPeakValues[ch])), now);

    SetDirty(false);
  }

protected:
  // A calmer fill for the 5 ms RMS body; the base class uses the neutral kFG
  // color, which was hard to separate from the background.
  void DrawTrackHandle(iplug::igraphics::IGraphics& g, const iplug::igraphics::IRECT& r, int, bool) override
  {
    g.FillRect(kMeterRmsFillColor, r, &mBlend);
  }

  // The peak line is drawn after the scale so it stays legible; the base class
  // peak draw is suppressed for that reason.
  void DrawPeak(iplug::igraphics::IGraphics&, const iplug::igraphics::IRECT&, int, bool) override {}

private:
  static double NowMs()
  {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
  }

  float PosForDb(float db) const
  {
    const float low = mLowRangeDB;
    const float range = std::max(1.f, mHighRangeDB - low);
    return std::clamp((db - low) / range, 0.f, 1.f);
  }

  iplug::igraphics::IRECT RectForDbRange(float lowDb, float highDb) const
  {
    const float bottom = mWidgetBounds.B - mWidgetBounds.H() * PosForDb(lowDb);
    const float top = mWidgetBounds.B - mWidgetBounds.H() * PosForDb(highDb);
    return iplug::igraphics::IRECT(mWidgetBounds.L, top, mWidgetBounds.R, bottom);
  }

  void ClearStaleMeter()
  {
    if (mStaleCleared || NowMs() - mLastMessageMs <= MeterMath::kStaleClearMs)
      return;

    for (int ch = 0; ch < 2; ch++)
    {
      mPeakValues[ch] = 0.f;
      SetValue(0.0, ch);
    }

    mStaleCleared = true;
    SetDirty(false);
  }

  void DrawClipZone(iplug::igraphics::IGraphics& g) const
  {
    g.FillRect(kMeterClipZoneColor,
               RectForDbRange(static_cast<float>(MeterMath::kClipDb), static_cast<float>(MeterMath::kHighRangeDb)));
  }

  void DrawIdealZone(iplug::igraphics::IGraphics& g) const
  {
    // Muted accent blue, matching the active-button fill, so the moving meter
    // stays readable.
    g.FillRect(kMeterIdealFillColor, RectForDbRange(mIdealLowDb, mIdealHighDb));

    g.DrawRect(kMeterIdealEdgeColor, RectForDbRange(mIdealLowDb, mIdealLowDb), nullptr, 1.f);
    g.DrawRect(kMeterIdealEdgeColor, RectForDbRange(mIdealHighDb, mIdealHighDb), nullptr, 1.f);

    // Brighter line at the centre of the zone: the reference level to aim for.
    const float targetDb = 0.5f * (mIdealLowDb + mIdealHighDb);
    const float y = mWidgetBounds.B - mWidgetBounds.H() * PosForDb(targetDb);
    g.DrawLine(kMeterTargetLineColor, mWidgetBounds.L + 1.f, y, mWidgetBounds.R - 1.f, y, nullptr, 2.f);
  }

  void DrawScale(iplug::igraphics::IGraphics& g) const
  {
    static const int kMarkers[] = {0, -6, -12, -18, -24, -36, -48};

    for (int db : kMarkers)
    {
      if (db > mHighRangeDB || db < mLowRangeDB)
        continue;

      const float y = mWidgetBounds.B - mWidgetBounds.H() * PosForDb(static_cast<float>(db));
      const float x1 = mWidgetBounds.L + 1.f;
      const float x2 = mWidgetBounds.R - 1.f;
      const iplug::igraphics::IColor color = db == 0 ? kMeterZeroMarkerColor : kMeterMarkerColor;

      g.DrawLine(color, x1, y, x2, y, nullptr, db == 0 ? 2.f : 1.f);
    }

    // Numbers sit in the gutter beside the meter so the bars stay uncluttered.
    // Selected markers are labelled so the text does not crowd itself.
    static const int kLabels[] = {0, -12, -24, -36};
    const iplug::igraphics::IText scaleText(UiFont::kMicro, mScaleSide == MeterScaleSide::Left ? iplug::igraphics::EAlign::Far : iplug::igraphics::EAlign::Near,
                          iplug::igraphics::IColor(255, 190, 198, 210));

    for (int db : kLabels)
    {
      if (db > mHighRangeDB || db < mLowRangeDB)
        continue;

      const float y = mWidgetBounds.B - mWidgetBounds.H() * PosForDb(static_cast<float>(db));
      WDL_String str;
      str.SetFormatted(16, "%d", db);

      const iplug::igraphics::IRECT r = mScaleSide == MeterScaleSide::Left
                        ? iplug::igraphics::IRECT(mRECT.L, y - 7.f, mWidgetBounds.L - 3.f, y + 7.f)
                        : iplug::igraphics::IRECT(mWidgetBounds.R + 3.f, y - 7.f, mRECT.R, y + 7.f);

      g.DrawText(db == 0 ? scaleText.WithFGColor(kMeterZeroMarkerColor) : scaleText, str.Get(), r);
    }
  }

  void DrawChannelLabels(iplug::igraphics::IGraphics& g) const
  {
    // Small L/R hints so stereo meters read as two channels, not one wider bar.
    const iplug::igraphics::IText text(UiFont::kMicro, iplug::igraphics::EAlign::Center, kMeterChannelLabelColor);
    const iplug::igraphics::IRECT top(mWidgetBounds.L, mWidgetBounds.T - 14.f, mWidgetBounds.R, mWidgetBounds.T - 1.f);
    g.DrawText(text, "L", top.SubRectHorizontal(2, 0));
    g.DrawText(text, "R", top.SubRectHorizontal(2, 1));
  }

  void DrawPeakOverlay(iplug::igraphics::IGraphics& g) const
  {
    for (int ch = 0; ch < 2; ch++)
    {
      const float position = mPeakValues[ch];

      if (position <= 0.0001f)
        continue;

      iplug::igraphics::IRECT peakRect = mWidgetBounds.FracRect(iplug::igraphics::EDirection::Vertical, std::clamp(position, 0.f, 1.f));
      peakRect = peakRect.GetFromTop(mPeakSize);
      peakRect.L = mWidgetBounds.L;
      peakRect.R = mWidgetBounds.R;

      iplug::igraphics::IBlend blend = Base::GetBlend();
      g.FillRect(kMeterPeakColor, peakRect, &blend);
    }
  }

  bool IsClipActive() const
  {
    const double now = NowMs();
    return mClipLatches[0].IsActive(now) || mClipLatches[1].IsActive(now);
  }

  void DrawClipLabel(iplug::igraphics::IGraphics& g)
  {
    // Either channel clipping turns the whole IN/OUT label background solid
    // red. The latch times out on its own, so there is no click-to-clear.
    if (!IsClipActive() || mLabelBounds.Empty())
      return;

    g.FillRect(kMeterClipColor, mLabelBounds, &mBlend);

    // Keep repainting while latched so the background clears even if the meter
    // senders go quiet in silence after the clip.
    SetDirty(false);
  }

  float mIdealLowDb;
  float mIdealHighDb;
  MeterScaleSide mScaleSide;
  std::array<MeterMath::ClipLatch, 2> mClipLatches;
  double mLastMessageMs;
  bool mStaleCleared = false;
};
