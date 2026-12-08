#pragma once

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "DspUtils.h"
#include "IControls.h"
#include "MeterMath.h"
#include "IconsFontaudio.h"
#include "IconsFontRemix.h"
#include "PresetList.h"
#include "PresetManager.h"

// Shared typography scale. Keeping one set of sizes makes the editor and every
// pop-up read at the same weight instead of each control guessing a font size.
// The default UI font is IBM Plex Sans Medium (see LoadFont in
// DropbearLoader.cpp): open counters, clear letterforms and a medium stem
// weight keep these sizes readable at a normal viewing distance.
namespace UiFont
{
constexpr float kMicro = 11.f;      // meter ticks and channel letters
constexpr float kCaption = 12.f;    // status/caption lines under file rows
constexpr float kFlag = 14.f;       // button and segment labels
constexpr float kValue = 15.f;      // knob value readouts
constexpr float kLabel = 16.f;      // knob labels, preset name
constexpr float kButton = 13.f;     // file-row buttons
constexpr float kPopupTitle = 19.f;
constexpr float kHeader = 23.f;
constexpr float kBrand = 17.f;
constexpr float kIcon = 16.f;
constexpr float kArrow = 27.f;
constexpr float kSmallLabel = 13.f;
constexpr float kSmallValue = 13.f;
} // namespace UiFont

// Primary accent: the same blue as the centre NAM block header. Shared by the
// gate button and every other action or mode button that used purple.
const IColor kPrimaryAccentColor(255, 52, 72, 96);
const IColor kGateColor = kPrimaryAccentColor;
// Local copies for the preset controls: the main editor's identically named
// constants live in an anonymous namespace in DropbearLoader.cpp.
const IColor kPresetButtonOffColor(255, 52, 57, 66);
// Exactly the same fill as the disabled POST COMP settings segment, used for
// the All Presets and new-folder rows so they read as quiet list items.
const IColor kPresetQuietRowFillColor = kPresetButtonOffColor;
const IColor kPresetPanelBorderColor(190, 12, 14, 18);
// Blue is used only as a fill/border here. Text on the dark panel stays bright
// neutral, including on selected rows, so it never has to fight a low-contrast
// blue-on-dark foreground.
const IColor kPresetSelectedFillColor(255, 52, 72, 96);
const IColor kPresetDangerFillColor(255, 104, 56, 60);
const IColor kPresetPrimaryTextColor(255, 242, 244, 248);
const IColor kPresetSecondaryTextColor(255, 178, 186, 198);
const IText kPresetCloseIconText(UiFont::kIcon, kPresetPrimaryTextColor, "RemixIcon", EAlign::Center, EVAlign::Middle);

// Shared text-entry look for iPlug's drawn text-entry control: a dark
// panel-like surface with light text, matching the rest of the plugin.
const IColor kTextEntryFillColor(255, 38, 41, 48);
const IColor kTextEntryTextColor(255, 225, 228, 234);

// Footer label/segment spacing. Segment strips stay content-sized so their
// labels never float in extra horizontal space.
constexpr float kFooterLabelPadding = 6.f;
constexpr float kFooterSegmentTextPadding = 6.f;

// A 1 px stroke is centred on its path, so drawing a frame on the full control
// rect spills 0.5 px outside on every side. iPlug2's vector tab switches avoid
// this by insetting their handle by half the frame thickness
// (IVectorBase::GetAdjustedHandleBounds). Our custom controls are independent
// IControl subclasses, so they all use this helper instead: the frame's outer
// edge lands exactly on the nominal rect and every button family shares the
// same visual height.
inline IRECT FramedButtonRect(const IRECT& r, float thickness = 1.f)
{
  return r.GetPadded(-0.5f * thickness);
}

inline float FooterSegmentWidth(IGraphics& g, const IText& text, const char* const* labels, int count)
{
  float maxLabelWidth = 0.f;

  for (int i = 0; i < count; i++)
  {
    IRECT measured;
    g.MeasureText(text, labels[i], measured);
    maxLabelWidth = std::max(maxLabelWidth, measured.W());
  }

  return maxLabelWidth + kFooterSegmentTextPadding * 2.f;
}

inline float FooterLabelWidth(IGraphics& g, const IText& text, const char* label)
{
  IRECT measured;
  g.MeasureText(text, label, measured);
  return measured.W() + kFooterLabelPadding;
}

inline IText WithTextEntryColors(const IText& text, const IColor& background = kTextEntryFillColor,
                                 const IColor& foreground = kTextEntryTextColor)
{
  return text.WithTEColors(background, foreground);
}

/** Contracts an entry rect so the edit field stays inside its button/item. */
inline IRECT InsetTextEntryRect(const IRECT& bounds, float xInset = 2.f, float yInset = 2.f)
{
  const float x = std::min(xInset, bounds.W() * 0.25f);
  const float y = std::min(yInset, bounds.H() * 0.25f);
  return bounds.GetPadded(-x, -y, -x, -y);
}

/**
 * Largest UTF-8-safe prefix no longer than \p maxBytes. If the byte limit
 * splits a code point, back up to its leading byte rather than emitting invalid
 * UTF-8. The caller supplies a limit within the string's existing length.
 */
inline int Utf8PrefixBytes(const char* text, int maxBytes)
{
  if (text == nullptr)
    return 0;

  int length = std::max(0, maxBytes);

  while (length > 0 && (static_cast<unsigned char>(text[length]) & 0xC0u) == 0x80u)
    length--;

  return length;
}

/** Ellipsizes a list label so long folder/preset names stay inside their column. */
inline WDL_String FitPresetText(IGraphics& g, const char* value, const IText& text, float maxWidth)
{
  WDL_String fitted(value != nullptr ? value : "");
  IRECT measure(0.f, 0.f, 0.f, 0.f);

  if (maxWidth <= 0.f || g.MeasureText(text, fitted.Get(), measure) <= maxWidth)
    return fitted;

  int low = 0;
  int high = fitted.GetLength();
  WDL_String best("...");

  while (low <= high)
  {
    const int mid = (low + high) / 2;
    WDL_String trial;
    trial.Set(fitted.Get());
    trial.SetLen(Utf8PrefixBytes(fitted.Get(), mid));
    trial.Append("...");

    measure = IRECT(0.f, 0.f, 0.f, 0.f);

    if (g.MeasureText(text, trial.Get(), measure) <= maxWidth)
    {
      best.Set(trial.Get());
      low = mid + 1;
    }
    else
    {
      high = mid - 1;
    }
  }

  return best;
}

/** Tiny offsets add weight without adding a separate bold font asset. */
inline void DrawBoldPresetText(IGraphics& g, const IText& text, const char* str, const IRECT& bounds)
{
  constexpr float kOffset = 0.45f;
  g.DrawText(text, str, bounds.GetTranslated(-kOffset, 0.f));
  g.DrawText(text, str, bounds.GetTranslated(kOffset, 0.f));
  g.DrawText(text, str, bounds.GetTranslated(0.f, -kOffset));
  g.DrawText(text, str, bounds.GetTranslated(0.f, kOffset));
}

/**
 * Thin scrollbar on the right edge of a fixed-height preset list. Rows reserve
 * this gutter, so the thumb never sits on top of a label or trash icon.
 */
inline IRECT PresetScrollbarRect(const IRECT& list)
{
  return IRECT(list.R - 10.f, list.T + 3.f, list.R - 3.f, list.B - 3.f);
}

inline IRECT PresetScrollbarThumbRect(const IRECT& list, int first, int rows, std::size_t count)
{
  const IRECT track = PresetScrollbarRect(list);
  const float height = PresetList::ThumbHeight(track.H(), rows, count);
  const float top = PresetList::ThumbTop(track.T, track.H(), first, rows, count);
  return IRECT(track.L, top, track.R, top + height);
}

inline void DrawPresetScrollbar(IGraphics& g, const IRECT& list, int first, int rows, std::size_t count)
{
  const IRECT track = PresetScrollbarRect(list);
  g.FillRoundRect(kPresetButtonOffColor, track, 2.f);

  // Keep the full-height thumb visible even when everything fits. It reads as
  // a stable scroll area instead of a control that appears only sometimes.
  g.FillRoundRect(kPresetSecondaryTextColor, PresetScrollbarThumbRect(list, first, rows, count), 2.f);
}

/** Maps a track click to the first item with the thumb centred on the pointer. */
inline int FirstForScrollbarY(float y, const IRECT& list, int rows, std::size_t count)
{
  const IRECT track = PresetScrollbarRect(list);
  const float thumbHeight = PresetList::ThumbHeight(track.H(), rows, count);
  return PresetList::FirstForThumbTop(y - thumbHeight * 0.5f, track.T, track.H(), rows, count);
}

enum class PresetScrollDragTarget
{
  None,
  Folders,
  Presets
};

/** Remembers which thumb was grabbed and where, so dragging does not jump. */
struct PresetScrollDragState
{
  PresetScrollDragTarget target = PresetScrollDragTarget::None;
  float grabOffset = 0.f;

  void Clear()
  {
    target = PresetScrollDragTarget::None;
    grabOffset = 0.f;
  }

  void Begin(PresetScrollDragTarget nextTarget,
             float y,
             const IRECT& list,
             int first,
             int rows,
             std::size_t count)
  {
    target = nextTarget;
    const IRECT thumb = PresetScrollbarThumbRect(list, first, rows, count);
    grabOffset = std::clamp(y - thumb.T, 0.f, thumb.H());
  }

  bool Apply(float y, int& first, const IRECT& list, int rows, std::size_t count) const
  {
    if (target == PresetScrollDragTarget::None)
      return false;

    const IRECT track = PresetScrollbarRect(list);
    const int next = PresetList::FirstForThumbTop(y - grabOffset, track.T, track.H(), rows, count);
    const int clamped = PresetList::ClampFirst(next, rows, count);

    if (clamped == first)
      return false;

    first = clamped;
    return true;
  }
};

// Gutter reserved beside a meter for its dB scale labels.
constexpr float kMeterScaleWidth = 30.f;

// Panel-neutral meter colors: the RMS body reuses the knob-ring grey-blue and
// the peak line reuses the knob-dot white, so the meters read as part of the
// same flat control family. Red is reserved for actual clipping.
const IColor kMeterRmsFillColor(255, 116, 124, 140);
const IColor kMeterPeakColor(255, 236, 238, 242);
const IColor kMeterClipZoneColor(60, 186, 66, 66);
const IColor kMeterClipColor(255, 186, 66, 66);
const IColor kMeterIdealFillColor(217, 52, 72, 96);
const IColor kMeterIdealEdgeColor(184, 150, 168, 190);
const IColor kMeterTargetLineColor(191, 139, 168, 201);
const IColor kMeterMarkerColor(150, 190, 198, 210);
const IColor kMeterZeroMarkerColor(255, 201, 210, 223);
const IColor kMeterChannelLabelColor(160, 178, 186, 198);

enum class MeterScaleSide
{
  Left,
  Right
};

/**
 * Peak/RMS meter that highlights the gain-match reference range, shows a readable
 * sample-peak line and latches clipping per channel. Expects an
 * IPeakAvgSender<2> with a matching control tag; in mono routing the same
 * signal is sent to both channels.
 *
 * The filled bar is 5 ms RMS, the thin bright line is held sample peak, and a
 * peak at or above 0 dBFS turns the IN/OUT label background solid red for about
 * 1.5 s. The gate threshold is intentionally not drawn here: after the gate runs
 * before input gain, the meter shows the signal the model receives.
 *
 * The dB scale numbers are drawn in the gutter beside the widget, so the layout
 * must reserve kMeterScaleWidth on the requested side.
 */
class GainMeterControl final : public igraphics::IVPeakAvgMeterControl<2>
{
public:
  using Base = igraphics::IVPeakAvgMeterControl<2>;

  GainMeterControl(const IRECT& bounds, const char* label, const igraphics::IVStyle& style,
                   MeterScaleSide scaleSide = MeterScaleSide::Left,
                   float lowRangeDb = static_cast<float>(MeterMath::kLowRangeDb),
                   float highRangeDb = static_cast<float>(MeterMath::kHighRangeDb),
                   float idealLowDb = static_cast<float>(MeterMath::kIdealLowDb),
                    float idealHighDb = static_cast<float>(MeterMath::kIdealHighDb))
  : Base(bounds, label, style.WithShowValue(false), igraphics::EDirection::Vertical, {}, 0, lowRangeDb, highRangeDb, {})
  , mIdealLowDb(idealLowDb)
  , mIdealHighDb(idealHighDb)
  , mScaleSide(scaleSide)
  , mLastMessageMs(NowMs())
  {
    mPeakSize = 3.f;
    mPeakValues.fill(0.f);
  }

  void Draw(IGraphics& g) override
  {
    ClearStaleMeter();

    DrawBackground(g, mRECT);
    DrawClipZone(g);
    DrawIdealZone(g);
    DrawChannelLabels(g);
    DrawWidget(g);
    DrawScale(g);
    DrawPeakOverlay(g);
    DrawClipLabel(g);
    DrawLabel(g);

    if (mStyle.drawFrame)
      g.DrawRect(GetColor(igraphics::kFR), mWidgetBounds, &mBlend, mStyle.frameThickness);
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
  void DrawTrackHandle(IGraphics& g, const IRECT& r, int, bool) override
  {
    g.FillRect(kMeterRmsFillColor, r, &mBlend);
  }

  // The peak line is drawn after the scale so it stays legible; the base class
  // peak draw is suppressed for that reason.
  void DrawPeak(IGraphics&, const IRECT&, int, bool) override {}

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

  IRECT RectForDbRange(float lowDb, float highDb) const
  {
    const float bottom = mWidgetBounds.B - mWidgetBounds.H() * PosForDb(lowDb);
    const float top = mWidgetBounds.B - mWidgetBounds.H() * PosForDb(highDb);
    return IRECT(mWidgetBounds.L, top, mWidgetBounds.R, bottom);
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

  void DrawClipZone(IGraphics& g) const
  {
    g.FillRect(kMeterClipZoneColor,
               RectForDbRange(static_cast<float>(MeterMath::kClipDb), static_cast<float>(MeterMath::kHighRangeDb)));
  }

  void DrawIdealZone(IGraphics& g) const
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

  void DrawScale(IGraphics& g) const
  {
    static const int kMarkers[] = {0, -6, -12, -18, -24, -36, -48};

    for (int db : kMarkers)
    {
      if (db > mHighRangeDB || db < mLowRangeDB)
        continue;

      const float y = mWidgetBounds.B - mWidgetBounds.H() * PosForDb(static_cast<float>(db));
      const float x1 = mWidgetBounds.L + 1.f;
      const float x2 = mWidgetBounds.R - 1.f;
      const IColor color = db == 0 ? kMeterZeroMarkerColor : kMeterMarkerColor;

      g.DrawLine(color, x1, y, x2, y, nullptr, db == 0 ? 2.f : 1.f);
    }

    // Numbers sit in the gutter beside the meter so the bars stay uncluttered.
    // Selected markers are labelled so the text does not crowd itself.
    static const int kLabels[] = {0, -12, -24, -36};
    const IText scaleText(UiFont::kMicro, mScaleSide == MeterScaleSide::Left ? EAlign::Far : EAlign::Near,
                          IColor(255, 190, 198, 210));

    for (int db : kLabels)
    {
      if (db > mHighRangeDB || db < mLowRangeDB)
        continue;

      const float y = mWidgetBounds.B - mWidgetBounds.H() * PosForDb(static_cast<float>(db));
      WDL_String str;
      str.SetFormatted(16, "%d", db);

      const IRECT r = mScaleSide == MeterScaleSide::Left
                        ? IRECT(mRECT.L, y - 7.f, mWidgetBounds.L - 3.f, y + 7.f)
                        : IRECT(mWidgetBounds.R + 3.f, y - 7.f, mRECT.R, y + 7.f);

      g.DrawText(db == 0 ? scaleText.WithFGColor(kMeterZeroMarkerColor) : scaleText, str.Get(), r);
    }
  }

  void DrawChannelLabels(IGraphics& g) const
  {
    // Small L/R hints so stereo meters read as two channels, not one wider bar.
    const IText text(UiFont::kMicro, EAlign::Center, kMeterChannelLabelColor);
    const IRECT top(mWidgetBounds.L, mWidgetBounds.T - 14.f, mWidgetBounds.R, mWidgetBounds.T - 1.f);
    g.DrawText(text, "L", top.SubRectHorizontal(2, 0));
    g.DrawText(text, "R", top.SubRectHorizontal(2, 1));
  }

  void DrawPeakOverlay(IGraphics& g) const
  {
    for (int ch = 0; ch < 2; ch++)
    {
      const float position = mPeakValues[ch];

      if (position <= 0.0001f)
        continue;

      IRECT peakRect = mWidgetBounds.FracRect(igraphics::EDirection::Vertical, std::clamp(position, 0.f, 1.f));
      peakRect = peakRect.GetFromTop(mPeakSize);
      peakRect.L = mWidgetBounds.L;
      peakRect.R = mWidgetBounds.R;

      IBlend blend = Base::GetBlend();
      g.FillRect(kMeterPeakColor, peakRect, &blend);
    }
  }

  bool IsClipActive() const
  {
    const double now = NowMs();
    return mClipLatches[0].IsActive(now) || mClipLatches[1].IsActive(now);
  }

  void DrawClipLabel(IGraphics& g)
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

/** Compact parameter-bound toggle used for GATE/MUTE/SOLO/LITE. */
class FlagButtonControl final : public IControl
{
public:
  FlagButtonControl(const IRECT& bounds, int paramIdx, const char* label, const IColor& onColor,
                    const IColor& offColor, const IText& textStyle)
  : IControl(bounds, paramIdx)
  , mOnColor(onColor)
  , mOffColor(offColor)
  , mBorderColor(190, 12, 14, 18)
  {
    mText = textStyle;
    mText.mVAlign = EVAlign::Middle;
    mLabel.Set(label);
  }

  void Draw(IGraphics& g) override
  {
    const bool on = GetValue() > 0.5;
    const IBlend* pBlend = IsDisabled() ? &mBlend : nullptr;

    g.FillRoundRect(on ? mOnColor : mOffColor, mRECT, 4.f, pBlend);
    g.DrawRoundRect(mBorderColor, FramedButtonRect(mRECT), 4.f, pBlend, 1.f);
    g.DrawText(mText, mLabel.Get(), mRECT, pBlend);
  }

  void OnMouseDown(float x, float y, const IMouseMod& mod) override
  {
    mPressed = mod.L && !IsDisabled() && mRECT.Contains(x, y);
    SetDirty(false);
  }

  void OnMouseUp(float x, float y, const IMouseMod& mod) override
  {
    if (!mPressed)
      return;

    mPressed = false;

    if (mRECT.Contains(x, y) && !IsDisabled())
      SetValueFromUserInput(GetValue() > 0.5 ? 0.0 : 1.0);
    else
      SetDirty(false);
  }

  void OnMouseOut() override
  {
    IControl::OnMouseOut();
    mPressed = false;
  }

private:
  IColor mOnColor;
  IColor mOffColor;
  IColor mBorderColor;
  WDL_String mLabel;
  bool mPressed = false;
};

/**
 * Parameter-bound routing toggle that swaps a Fontaudio mono/stereo glyph and a
 * short caption. Used under the INPUT and OUTPUT knobs, where a text-only flag
 * would be too wide for the compact global row.
 */
class ModeToggleControl final : public IControl
{
public:
  ModeToggleControl(const IRECT& bounds, int paramIdx, const char* offIcon, const char* onIcon,
                    const char* offLabel, const char* onLabel, const IColor& onColor, const IColor& offColor,
                    const IText& textStyle, const IText& iconStyle)
  : IControl(bounds, paramIdx)
  , mOnColor(onColor)
  , mOffColor(offColor)
  , mBorderColor(190, 12, 14, 18)
  {
    mText = textStyle;
    mText.mVAlign = EVAlign::Middle;
    mText.mAlign = EAlign::Near;
    mIconText = iconStyle;
    mIconText.mVAlign = EVAlign::Middle;
    mIconText.mAlign = EAlign::Center;
    mOffIcon.Set(offIcon);
    mOnIcon.Set(onIcon);
    mOffLabel.Set(offLabel);
    mOnLabel.Set(onLabel);
  }

  void Draw(IGraphics& g) override
  {
    const bool stereo = GetValue() > 0.5;
    const IBlend* pBlend = IsDisabled() ? &mBlend : nullptr;

    g.FillRoundRect(stereo ? mOnColor : mOffColor, mRECT, 4.f, pBlend);
    g.DrawRoundRect(mBorderColor, FramedButtonRect(mRECT), 4.f, pBlend, 1.f);

    const IRECT iconRect(mRECT.L + 2.f, mRECT.T + 1.f, mRECT.L + 22.f, mRECT.B - 1.f);
    const IRECT labelRect(iconRect.R, mRECT.T, mRECT.R - 4.f, mRECT.B);

    g.DrawText(mIconText, stereo ? mOnIcon.Get() : mOffIcon.Get(), iconRect, pBlend);
    g.DrawText(mText, stereo ? mOnLabel.Get() : mOffLabel.Get(), labelRect, pBlend);
  }

  void OnMouseDown(float x, float y, const IMouseMod& mod) override
  {
    mPressed = mod.L && !IsDisabled() && mRECT.Contains(x, y);
    SetDirty(false);
  }

  void OnMouseUp(float x, float y, const IMouseMod& mod) override
  {
    if (!mPressed)
      return;

    mPressed = false;

    if (mRECT.Contains(x, y) && !IsDisabled())
      SetValueFromUserInput(GetValue() > 0.5 ? 0.0 : 1.0);
    else
      SetDirty(false);
  }

  void OnMouseOut() override
  {
    IControl::OnMouseOut();
    mPressed = false;
  }

private:
  IColor mOnColor;
  IColor mOffColor;
  IColor mBorderColor;
  IText mText;
  IText mIconText;
  WDL_String mOffIcon;
  WDL_String mOnIcon;
  WDL_String mOffLabel;
  WDL_String mOnLabel;
  bool mPressed = false;
};

/**
 * Connected OUTPUT / widening split button. It owns three linked parameters:
 * output mono/stereo, widen enable and the click-to-edit widening delay. The
 * three segments share rounded outside corners and square inner edges, like
 * the other split buttons. The delay segment takes the primary accent while
 * widening is active.
 */
class OutputWidenSplitControl final : public IControl
{
public:
  static constexpr float kModeWidth = 60.f;
  static constexpr float kWidenWidth = 22.f;

  OutputWidenSplitControl(const IRECT& bounds, int outputModeIdx, int widenEnableIdx, int widenDelayIdx,
                          const IText& textStyle, const IText& modeIconStyle, const IText& widenIconStyle,
                          const char* monoIcon, const char* stereoIcon, const char* widenIcon, const IColor& onColor,
                          const IColor& offColor)
  : IControl(bounds, {outputModeIdx, widenEnableIdx, widenDelayIdx})
  , mOnColor(onColor)
  , mOffColor(offColor)
  {
    mText = textStyle;
    mText.mAlign = EAlign::Center;
    mText.mVAlign = EVAlign::Middle;
    mModeIconText = modeIconStyle;
    mModeIconText.mAlign = EAlign::Center;
    mModeIconText.mVAlign = EVAlign::Middle;
    mWidenIconText = widenIconStyle;
    mWidenIconText.mAlign = EAlign::Center;
    mWidenIconText.mVAlign = EVAlign::Middle;
    mMonoIcon.Set(monoIcon);
    mStereoIcon.Set(stereoIcon);
    mWidenIcon.Set(widenIcon);
    SetTextEntryLength(10);
  }

  void OnInit() override
  {
    if (const IParam* pParam = GetParam(kDelayValIdx))
    {
      mDelayMs = pParam->Value();
      FormatDelay();
    }
  }

  void SetRoutingState(bool outputEnabled, bool canWiden, bool canEditDelay)
  {
    mOutputEnabled = outputEnabled;
    mCanWiden = canWiden;
    mCanEditDelay = canEditDelay;
    SetDirty(false);
  }

  int GetValIdxForPos(float x, float y) const override
  {
    if (x < ModeRect().R)
      return kModeValIdx;

    return x < WidenRect().R ? kWidenValIdx : kDelayValIdx;
  }

  void Draw(IGraphics& g) override
  {
    constexpr float kRadius = 4.f;
    const IBlend* pBlend = IsDisabled() ? &mBlend : nullptr;
    const bool stereo = GetParam(kModeValIdx) != nullptr && GetParam(kModeValIdx)->Value() > 0.5;
    const bool widened = GetParam(kWidenValIdx) != nullptr && GetParam(kWidenValIdx)->Value() > 0.5;

    // A forced STEREO output is locked but still active. Grey the blue fill
    // instead of falling back to the neutral off colour, so the locked state
    // reads as "enabled and unavailable" rather than "off".
    const bool modeLocked = !mOutputEnabled && stereo;
    IBlend grayedMode = mBlend;
    grayedMode.mWeight = GRAYED_ALPHA;
    const IBlend* pModeBlend = modeLocked ? &grayedMode : pBlend;
    const IColor modeFill = stereo ? mOnColor : mOffColor;
    const IColor widenFill = mCanWiden && widened ? mOnColor : mOffColor;
    const IColor delayFill = mCanEditDelay ? mOnColor : mOffColor;
    const IText dimText = mText.WithFGColor(IColor(255, 118, 126, 138));

    // The four-corner overload takes TL, TR, BL, BR in practice (see
    // IGraphics::PathRoundRect), so only the outside corners are rounded.
    g.FillRoundRect(modeFill, ModeRect(), kRadius, 0.f, kRadius, 0.f, pModeBlend);
    g.FillRect(widenFill, WidenRect(), pBlend);
    g.FillRoundRect(delayFill, DelayRect(), 0.f, kRadius, 0.f, kRadius, pBlend);
    g.DrawRoundRect(mBorderColor, FramedButtonRect(mRECT), kRadius, pBlend, 1.f);
    g.DrawLine(mBorderColor, WidenRect().L, mRECT.T + 3.f, WidenRect().L, mRECT.B - 3.f, pBlend, 1.f);
    g.DrawLine(mBorderColor, DelayRect().L, mRECT.T + 3.f, DelayRect().L, mRECT.B - 3.f, pBlend, 1.f);

    const IRECT modeIconRect(ModeRect().L + 2.f, ModeRect().T, ModeRect().L + 20.f, ModeRect().B);
    const IRECT modeLabelRect(modeIconRect.R, ModeRect().T, ModeRect().R - 2.f, ModeRect().B);
    g.DrawText(mModeIconText, stereo ? mStereoIcon.Get() : mMonoIcon.Get(), modeIconRect, pModeBlend);
    // MONO is an active mode, not a disabled state, so both captions stay white.
    g.DrawText(mText, stereo ? "STEREO" : "MONO", modeLabelRect, pModeBlend);

    const IText widenIconText =
      mCanWiden && widened ? mWidenIconText : mWidenIconText.WithFGColor(IColor(255, 118, 126, 138));
    g.DrawText(widenIconText, mWidenIcon.Get(), WidenRect(), pBlend);

    g.DrawText(mCanEditDelay ? mText : dimText, mDisplay.Get(), DelayRect(), pBlend);
  }

  void OnMouseDown(float x, float y, const IMouseMod& mod) override
  {
    mPressedValIdx = -1;

    if (!mod.L || IsDisabled() || !mRECT.Contains(x, y))
      return;

    mPressedValIdx = GetValIdxForPos(x, y);
    SetDirty(false);
  }

  void OnMouseUp(float x, float y, const IMouseMod& mod) override
  {
    const int pressed = mPressedValIdx;
    mPressedValIdx = -1;

    if (pressed < 0)
      return;

    if (!mRECT.Contains(x, y) || IsDisabled() || GetValIdxForPos(x, y) != pressed)
    {
      SetDirty(false);
      return;
    }

    if (pressed == kModeValIdx)
    {
      if (mOutputEnabled)
        SetValueFromUserInput(GetValue(kModeValIdx) > 0.5 ? 0.0 : 1.0, kModeValIdx);
    }
    else if (pressed == kWidenValIdx)
    {
      if (mCanWiden)
        SetValueFromUserInput(GetValue(kWidenValIdx) > 0.5 ? 0.0 : 1.0, kWidenValIdx);
    }
    else if (pressed == kDelayValIdx && mCanEditDelay)
    {
      if (IGraphics* pGraphics = GetUI())
      {
        const IText entryText = WithTextEntryColors(mText).WithVAlign(EVAlign::Middle);
        pGraphics->CreateTextEntry(*this, entryText, TextEntryRect(*pGraphics), mDisplay.Get(), kDelayValIdx);
      }
    }
  }

  void OnMouseOut() override
  {
    IControl::OnMouseOut();
    mPressedValIdx = -1;
  }

  void SetValueFromDelegate(double value, int valIdx = 0) override
  {
    IControl::SetValueFromDelegate(value, valIdx);

    if (valIdx == kDelayValIdx)
    {
      if (const IParam* pParam = GetParam(valIdx))
      {
        mDelayMs = pParam->FromNormalized(value);
        FormatDelay();
      }
    }
  }

private:
  enum EValIdx
  {
    kModeValIdx = 0,
    kWidenValIdx = 1,
    kDelayValIdx = 2
  };

  IRECT ModeRect() const { return IRECT(mRECT.L, mRECT.T, mRECT.L + kModeWidth, mRECT.B); }
  IRECT WidenRect() const
  {
    return IRECT(mRECT.L + kModeWidth, mRECT.T, mRECT.L + kModeWidth + kWidenWidth, mRECT.B);
  }
  IRECT DelayRect() const { return IRECT(mRECT.L + kModeWidth + kWidenWidth, mRECT.T, mRECT.R, mRECT.B); }

  // Editable knobs open their text entry in a text-tight rect, not the whole
  // control. Match that height here so the ms field does not get the full 22 px
  // segment worth of vertical padding.
  IRECT TextEntryRect(IGraphics& g) const
  {
    IRECT measured;
    g.MeasureText(mText, mDisplay.Get(), measured);
    const IRECT tight = DelayRect().GetMidVPadded(std::max(8.f, measured.H()) * 0.5f);
    return InsetTextEntryRect(tight, 4.f, 0.f);
  }

  void FormatDelay()
  {
    mDisplay.SetFormatted(32, "%.1f ms", mDelayMs);
    SetDirty(false);
  }

  IColor mOnColor;
  IColor mOffColor;
  IColor mBorderColor = IColor(190, 12, 14, 18);
  IText mText;
  IText mModeIconText;
  IText mWidenIconText;
  WDL_String mMonoIcon;
  WDL_String mStereoIcon;
  WDL_String mWidenIcon;
  WDL_String mDisplay;
  double mDelayMs = DspUtils::kWidenDefaultMs;
  int mPressedValIdx = -1;
  bool mOutputEnabled = true;
  bool mCanWiden = false;
  bool mCanEditDelay = false;
};

/**
 * Footer control for the crossover method. "BAND SPLIT" is drawn as plain white
 * text before the button strip; the strip itself only contains BW2/LR2/LR4.
 * BAND LIMIT lives in the right-hand global group, so this strip can be
 * disabled as a unit in AMP mode without dimming those other settings.
 */
class FooterSplitMethodControl final : public IControl
{
public:
  static constexpr int kAlignmentValIdx = 0;
  static constexpr int kNumMethods = 3;

  FooterSplitMethodControl(const IRECT& bounds, int alignmentIdx, const char* const* methodLabels,
                           const IText& textStyle, const IColor& onColor, const IColor& offColor)
  : IControl(bounds, {alignmentIdx})
  , mOnColor(onColor)
  , mOffColor(offColor)
  , mBorderColor(190, 12, 14, 18)
  {
    mText = textStyle;
    mText.mAlign = EAlign::Center;
    mText.mVAlign = EVAlign::Middle;

    mLabelText = textStyle;
    mLabelText.mAlign = EAlign::Near;
    mLabelText.mFGColor = COLOR_WHITE;

    for (int i = 0; i < kNumMethods; i++)
      mMethodLabels[i].Set(methodLabels[i]);
  }

  void Draw(IGraphics& g) override
  {
    constexpr float kRadius = 4.f;
    const IBlend* pBlend = IsDisabled() ? &mBlend : nullptr;
    const int selected = GetSelectedMethod();

    UpdateSizes(g);
    g.DrawText(mLabelText, "BAND SPLIT", LabelRect(), pBlend);

    for (int i = 0; i < kNumMethods; i++)
    {
      const IRECT r = SegmentRect(i);
      const bool active = i == selected;
      float tl = 0.f;
      float tr = 0.f;
      float bl = 0.f;
      float br = 0.f;

      if (i == 0)
      {
        tl = kRadius;
        bl = kRadius;
      }
      if (i == kNumMethods - 1)
      {
        tr = kRadius;
        br = kRadius;
      }

      g.FillRoundRect(active ? mOnColor : mOffColor, r, tl, tr, bl, br, pBlend);

      if (i > 0)
        g.DrawLine(mBorderColor, r.L, mRECT.T + 2.f, r.L, mRECT.B - 2.f, pBlend, 1.f);

      g.DrawText(mText, mMethodLabels[i].Get(), r, pBlend);
    }

    g.DrawRoundRect(mBorderColor, FramedButtonRect(MethodRect()), kRadius, pBlend, 1.f);
  }

  void OnMouseDown(float x, float y, const IMouseMod& mod) override
  {
    mPressedSegment = -1;

    if (!mod.L || IsDisabled() || !mRECT.Contains(x, y))
      return;

    const int segment = GetSegmentForPoint(x, y);

    if (segment >= 0) // the label is not a button
      mPressedSegment = segment;

    SetDirty(false);
  }

  void OnMouseUp(float x, float y, const IMouseMod& mod) override
  {
    const int pressed = mPressedSegment;
    mPressedSegment = -1;

    if (pressed < 0)
      return;

    if (!mRECT.Contains(x, y) || IsDisabled() || GetSegmentForPoint(x, y) != pressed)
    {
      SetDirty(false);
      return;
    }

    if (const IParam* pParam = GetParam(kAlignmentValIdx))
      SetValueFromUserInput(pParam->ToNormalized(pressed), kAlignmentValIdx);
  }

  void OnMouseOut() override
  {
    IControl::OnMouseOut();
    mPressedSegment = -1;
  }

  int GetValIdxForPos(float x, float y) const override
  {
    return kAlignmentValIdx;
  }

private:
  void UpdateSizes(IGraphics& g)
  {
    mLabelWidth = FooterLabelWidth(g, mLabelText, "BAND SPLIT");

    float maxLabelWidth = 0.f;

    for (int i = 0; i < kNumMethods; i++)
    {
      IRECT measured;
      g.MeasureText(mText, mMethodLabels[i].Get(), measured);
      maxLabelWidth = std::max(maxLabelWidth, measured.W());
    }

    mStripWidth = (maxLabelWidth + kFooterSegmentTextPadding * 2.f) * kNumMethods;
  }

  float LabelWidth() const
  {
    return std::min(mLabelWidth, mRECT.W() * 0.5f);
  }

  IRECT LabelRect() const
  {
    return IRECT(mRECT.L, mRECT.T, mRECT.L + LabelWidth(), mRECT.B);
  }

  IRECT MethodRect() const
  {
    const float left = mRECT.L + LabelWidth();
    return IRECT(left, mRECT.T, std::min(mRECT.R, left + mStripWidth), mRECT.B);
  }

  IRECT SegmentRect(int segment) const
  {
    const IRECT methods = MethodRect();
    const float width = methods.W() / kNumMethods;
    const float left = methods.L + static_cast<float>(segment) * width;
    return IRECT(left, methods.T, left + width, methods.B);
  }

  int GetSegmentForPoint(float x, float y) const
  {
    const IRECT methods = MethodRect();

    if (x < methods.L)
      return -1;

    const float width = methods.W() / kNumMethods;
    return std::clamp(static_cast<int>((x - methods.L) / width), 0, kNumMethods - 1);
  }

  int GetSelectedMethod() const
  {
    const IParam* pParam = GetParam(kAlignmentValIdx);

    if (pParam == nullptr)
      return 0;

    return std::clamp(static_cast<int>(std::lround(pParam->Value())), 0, kNumMethods - 1);
  }

  IColor mOnColor;
  IColor mOffColor;
  IColor mBorderColor;
  IText mText;
  IText mLabelText;
  WDL_String mMethodLabels[kNumMethods];
  float mLabelWidth = 0.f;
  float mStripWidth = 0.f;
  int mPressedSegment = -1;
};

/**
 * Right-hand footer group: three independent global gain-match toggles.
 * "OUTPUT MATCH" is drawn as plain white text before the button strip, like the
 * BAND SPLIT group; the strip itself only contains NAM/CAB/REVERB.
 */
class FooterMatchControl final : public IControl
{
public:
  static constexpr int kNamMatchValIdx = 0;
  static constexpr int kCabMatchValIdx = 1;
  static constexpr int kReverbMatchValIdx = 2;
  static constexpr int kNumSegments = 3;

  FooterMatchControl(const IRECT& bounds, int namMatchIdx, int cabMatchIdx, int reverbMatchIdx,
                     const IText& textStyle, const IColor& onColor, const IColor& offColor)
  : IControl(bounds, {namMatchIdx, cabMatchIdx, reverbMatchIdx})
  , mOnColor(onColor)
  , mOffColor(offColor)
  , mBorderColor(190, 12, 14, 18)
  {
    mText = textStyle;
    mText.mAlign = EAlign::Center;
    mText.mVAlign = EVAlign::Middle;

    mLabelText = textStyle;
    mLabelText.mAlign = EAlign::Near;
    mLabelText.mFGColor = COLOR_WHITE;
  }

  void Draw(IGraphics& g) override
  {
    constexpr float kRadius = 4.f;
    const IBlend* pBlend = IsDisabled() ? &mBlend : nullptr;
    const char* const segmentLabels[kNumSegments] = {"NAM", "CAB", "REVERB"};

    UpdateSizes(g);
    g.DrawText(mLabelText, "OUTPUT MATCH", LabelRect(), pBlend);

    for (int i = 0; i < kNumSegments; i++)
    {
      const IRECT r = SegmentRect(i);
      const bool active = GetValue(i) > 0.5;
      float tl = 0.f;
      float tr = 0.f;
      float bl = 0.f;
      float br = 0.f;

      if (i == 0)
      {
        tl = kRadius;
        bl = kRadius;
      }
      if (i == kNumSegments - 1)
      {
        tr = kRadius;
        br = kRadius;
      }

      g.FillRoundRect(active ? mOnColor : mOffColor, r, tl, tr, bl, br, pBlend);

      if (i > 0)
        g.DrawLine(mBorderColor, r.L, mRECT.T + 2.f, r.L, mRECT.B - 2.f, pBlend, 1.f);

      g.DrawText(mText, segmentLabels[i], r, pBlend);
    }

    g.DrawRoundRect(mBorderColor, FramedButtonRect(StripRect()), kRadius, pBlend, 1.f);
  }

  void OnMouseDown(float x, float y, const IMouseMod& mod) override
  {
    mPressedSegment = -1;

    if (!mod.L || IsDisabled() || !StripRect().Contains(x, y))
      return;

    mPressedSegment = GetSegmentForPoint(x, y);
    SetDirty(false);
  }

  void OnMouseUp(float x, float y, const IMouseMod& mod) override
  {
    const int pressed = mPressedSegment;
    mPressedSegment = -1;

    if (pressed < 0)
      return;

    if (!StripRect().Contains(x, y) || IsDisabled() || GetSegmentForPoint(x, y) != pressed)
    {
      SetDirty(false);
      return;
    }

    SetValueFromUserInput(GetValue(pressed) > 0.5 ? 0.0 : 1.0, pressed);
  }

  void OnMouseOut() override
  {
    IControl::OnMouseOut();
    mPressedSegment = -1;
  }

  int GetValIdxForPos(float x, float y) const override
  {
    return GetSegmentForPoint(x, y);
  }

private:
  void UpdateSizes(IGraphics& g)
  {
    const char* const segmentLabels[kNumSegments] = {"NAM", "CAB", "REVERB"};

    mLabelWidth = FooterLabelWidth(g, mLabelText, "OUTPUT MATCH");
    mStripWidth = FooterSegmentWidth(g, mText, segmentLabels, kNumSegments) * kNumSegments;
  }

  float LabelWidth() const
  {
    return std::min(mLabelWidth, mRECT.W() * 0.5f);
  }

  IRECT LabelRect() const
  {
    return IRECT(mRECT.L, mRECT.T, mRECT.L + LabelWidth(), mRECT.B);
  }

  IRECT StripRect() const
  {
    const float left = mRECT.L + LabelWidth();
    return IRECT(left, mRECT.T, std::min(mRECT.R, left + mStripWidth), mRECT.B);
  }

  IRECT SegmentRect(int segment) const
  {
    const IRECT strip = StripRect();
    const float width = strip.W() / static_cast<float>(kNumSegments);
    const float left = strip.L + static_cast<float>(segment) * width;
    return IRECT(left, strip.T, left + width, strip.B);
  }

  int GetSegmentForPoint(float x, float y) const
  {
    const IRECT strip = StripRect();

    if (x < strip.L)
      return -1;

    const float width = strip.W() / static_cast<float>(kNumSegments);
    return std::clamp(static_cast<int>((x - strip.L) / width), 0, kNumSegments - 1);
  }

  IColor mOnColor;
  IColor mOffColor;
  IColor mBorderColor;
  IText mText;
  IText mLabelText;
  float mLabelWidth = 0.f;
  float mStripWidth = 0.f;
  int mPressedSegment = -1;
};

/**
 * Flat momentary button for file actions (loading/clearing models and IRs).
 * Mirrors FlagButtonControl so action buttons and toggles share one readable
 * dark style instead of the default light-grey IVButtonControl fill.
 */
class ActionButtonControl final : public IControl
{
public:
  // Selectively square the inner corners when buttons are joined into a strip.
  enum class CornerStyle
  {
    All,
    Left,
    Right,
    None
  };

  // Set ellipsize to false for icon-font labels: those glyphs are intentionally
  // wider than the button, and ellipsizing them would swap in "..." which the
  // icon font cannot draw.
  ActionButtonControl(const IRECT& bounds, IActionFunction action, const char* label, const IColor& color,
                      const IText& textStyle, bool ellipsize = true, CornerStyle corners = CornerStyle::All)
  : IControl(bounds, action)
  , mColor(color)
  , mBorderColor(190, 12, 14, 18)
  , mEllipsize(ellipsize)
  , mCorners(corners)
  {
    mText = textStyle;
    mText.mVAlign = EVAlign::Middle;
    mLabel.Set(label);
  }

  void SetLabel(const char* label)
  {
    mLabel.Set(label);
    // SetDirty(false) marks the control for redraw without firing its action.
    SetDirty(false);
  }

  // Loaded file buttons switch to the primary accent; empty ones use the dark fill.
  void SetColor(const IColor& color)
  {
    mColor = color;
    SetDirty(false);
  }

  void Draw(IGraphics& g) override
  {
    IColor fill = mColor;

    if (mPressed)
      fill = mColor.WithContrast(0.2f);
    else if (mMouseIsOver)
      fill = mColor.WithContrast(0.1f);

    const IBlend* pBlend = IsDisabled() ? &mBlend : nullptr;

    // iPlug2's individual-corner overloads take TL, TR, BL, BR (see
    // IGraphics::PathRoundRect), so mirrored sides use the same radius twice.
    constexpr float kRadius = 4.f;
    const float roundTL = mCorners == CornerStyle::All || mCorners == CornerStyle::Left ? kRadius : 0.f;
    const float roundTR = mCorners == CornerStyle::All || mCorners == CornerStyle::Right ? kRadius : 0.f;
    const float roundBL = roundTL;
    const float roundBR = roundTR;

    g.FillRoundRect(fill, mRECT, roundTL, roundTR, roundBL, roundBR, pBlend);
    g.DrawRoundRect(mBorderColor, FramedButtonRect(mRECT), roundTL, roundTR, roundBL, roundBR, pBlend, 1.f);
    g.DrawText(mText, mEllipsize ? FitLabel(g).Get() : mLabel.Get(), mRECT, pBlend);
  }

  void OnMouseDown(float x, float y, const IMouseMod& mod) override
  {
    mPressed = mod.L && !IsDisabled() && mRECT.Contains(x, y);
    SetDirty(false);
  }

  void OnMouseUp(float x, float y, const IMouseMod& mod) override
  {
    if (!mPressed)
      return;

    mPressed = false;

    if (!mRECT.Contains(x, y) || IsDisabled())
    {
      SetDirty(false);
      return;
    }

    // SetDirty(true) invokes the action function stored by IControl.
    SetDirty(true);
  }

  void OnMouseOut() override
  {
    IControl::OnMouseOut();
    mPressed = false;
  }

private:
  // Shrinks the label with a trailing ellipsis so a long filename stays inside
  // the button instead of spilling over its neighbours.
  const WDL_String& FitLabel(IGraphics& g)
  {
    mFitted.Set(mLabel.Get());

    const float maxWidth = mRECT.W() - 8.f;

    if (mFitted.GetLength() == 0 || maxWidth <= 0.f)
      return mFitted;

    IRECT measured = mRECT;

    if (g.MeasureText(mText, mFitted.Get(), measured) <= maxWidth)
      return mFitted;

    int low = 0;
    int high = mFitted.GetLength();
    WDL_String best("...");

    while (low <= high)
    {
      const int mid = (low + high) / 2;
      WDL_String trial;
      trial.Set(mFitted.Get());
      trial.SetLen(Utf8PrefixBytes(mFitted.Get(), mid));
      trial.Append("...");
      IRECT bounds = mRECT;

      if (g.MeasureText(mText, trial.Get(), bounds) <= maxWidth)
      {
        best.Set(trial.Get());
        low = mid + 1;
      }
      else
      {
        high = mid - 1;
      }
    }

    mFitted.Set(best.Get());
    return mFitted;
  }

  IColor mColor;
  IColor mBorderColor;
  WDL_String mLabel;
  WDL_String mFitted;
  bool mPressed = false;
  bool mEllipsize = true;
  CornerStyle mCorners = CornerStyle::All;
};

/**
 * Compact enable button for an optional effect stage. The left segment is the
 * parameter-bound on/off toggle; the narrow right segment shows a settings
 * glyph from Remix Icon and asks the host UI to open that stage's settings.
 * The glyph is dimmed and inert while the stage is off, while the label stays
 * live so it can be switched on. Keeping both actions in one control avoids
 * adding another button to an already crowded panel.
 */
class SplitButtonControl final : public IControl
{
public:
  static constexpr float kCogWidth = 22.f;

  SplitButtonControl(const IRECT& bounds, int paramIdx, const char* label, const IColor& onColor,
                         const IColor& offColor, const IText& textStyle, const IText& iconStyle,
                         IActionFunction settingsFunc, IActionFunction toggleFunc = nullptr)
  : IControl(bounds, paramIdx)
  , mOnColor(onColor)
  , mOffColor(offColor)
  , mBorderColor(190, 12, 14, 18)
  , mSettingsFunc(std::move(settingsFunc))
  , mToggleFunc(std::move(toggleFunc))
  {
    mText = textStyle;
    mText.mVAlign = EVAlign::Middle;
    mIconText = iconStyle;
    mIconText.mVAlign = EVAlign::Middle;
    mLabel.Set(label);
  }

  void SetOn(bool on) { mExternalOn = on; SetDirty(false); }
  void SetOnColor(const IColor& c) { mOnColor = c; SetDirty(false); }

  void Draw(IGraphics& g) override
  {
    const bool on = (GetParamIdx() >= 0) ? (GetValue() > 0.5) : mExternalOn;
    const IBlend* pBlend = IsDisabled() ? &mBlend : nullptr;
    const IColor fill = on ? mOnColor : mOffColor;
    const IRECT labelRect(mRECT.L, mRECT.T, mRECT.R - kCogWidth, mRECT.B);
    const IRECT cogRect(mRECT.R - kCogWidth, mRECT.T, mRECT.R, mRECT.B);

    constexpr float kRadius = 4.f;
    g.FillRoundRect(fill, labelRect, kRadius, 0.f, kRadius, 0.f, pBlend);
    g.FillRoundRect(fill.WithContrast(-0.12f), cogRect, 0.f, kRadius, 0.f, kRadius, pBlend);
    g.DrawRoundRect(mBorderColor, FramedButtonRect(mRECT), kRadius, pBlend, 1.f);
    g.DrawLine(mBorderColor, cogRect.L, mRECT.T + 3.f, cogRect.L, mRECT.B - 3.f, pBlend, 1.f);

    g.DrawText(mText, mLabel.Get(), labelRect, pBlend);

    const IText iconText =
      on ? mIconText : mIconText.WithFGColor(IColor(255, 118, 126, 138));
    g.DrawText(iconText, ICON_RI_SETTINGS_3_FILL, cogRect, pBlend);
  }

  void OnMouseDown(float x, float y, const IMouseMod& mod) override
  {
    mPressed = mod.L && !IsDisabled() ? SegmentAt(x, y) : Segment::None;
    SetDirty(false);
  }

  void OnMouseUp(float x, float y, const IMouseMod& mod) override
  {
    const Segment pressed = mPressed;
    mPressed = Segment::None;

    if (pressed == Segment::None)
      return;

    if (!mRECT.Contains(x, y) || IsDisabled() || SegmentAt(x, y) != pressed)
    {
      SetDirty(false);
      return;
    }

    if (pressed == Segment::Cog)
    {
      if (mSettingsFunc)
        mSettingsFunc(this);
    }
    else
    {
      if (mToggleFunc)
        mToggleFunc(this);
      else
        SetValueFromUserInput(GetValue() > 0.5 ? 0.0 : 1.0);
    }
  }

  void OnMouseOut() override
  {
    IControl::OnMouseOut();
    mPressed = Segment::None;
  }

private:
  enum class Segment
  {
    None,
    Label,
    Cog
  };

  Segment SegmentAt(float x, float y) const
  {
    if (!mRECT.Contains(x, y))
      return Segment::None;

    return x >= mRECT.R - kCogWidth ? Segment::Cog : Segment::Label;
  }

  IColor mOnColor;
  IColor mOffColor;
  IColor mBorderColor;
  IText mText;
  IText mIconText;
  WDL_String mLabel;
  IActionFunction mSettingsFunc;
  IActionFunction mToggleFunc;
  bool mExternalOn = false;
  Segment mPressed = Segment::None;
};

/**
 * Modal-style settings layer shared by the compressor and NAM settings pop-ups.
 * The container covers the whole editor so a click outside the inset panel
 * dismisses it, while nested controls stay above the panel in draw order.
 * Hide() propagates to the child controls via IContainerBase.
 */
class SettingsPopupControl final : public IContainerBase
{
public:
  SettingsPopupControl(const IRECT& bounds, const IRECT& panelBounds, const char* title, AttachFunc attachFunc)
  : IContainerBase(bounds)
  , mPanelBounds(panelBounds)
  {
    SetIgnoreMouse(false);
    mAttachFunc = std::move(attachFunc);
    mTitle.Set(title);
  }

  /** Keeps the dialog heading in sync with a band whose routing label changed. */
  void SetTitle(const char* title)
  {
    mTitle.Set(title);
    SetDirty(false);
  }

  void Draw(IGraphics& g) override
  {
    g.FillRect(IColor(150, 8, 10, 14), mRECT);
    g.FillRoundRect(IColor(255, 38, 41, 48), mPanelBounds, 8.f);
    g.DrawRoundRect(IColor(255, 96, 104, 122), mPanelBounds, 8.f, nullptr, 1.f);

    const IText title(UiFont::kPopupTitle, EAlign::Center, COLOR_WHITE);
    g.DrawText(title, mTitle.Get(), IRECT(mPanelBounds.L + 8.f, mPanelBounds.T + 10.f,
                                          mPanelBounds.R - 44.f, mPanelBounds.T + 38.f));
  }

  void OnMouseDown(float x, float y, const IMouseMod& mod) override
  {
    mPressOutside = mod.L && !mPanelBounds.Contains(x, y) && mRECT.Contains(x, y);
  }

  void OnMouseUp(float x, float y, const IMouseMod& mod) override
  {
    if (!mPressOutside)
      return;

    mPressOutside = false;

    if (mRECT.Contains(x, y) && !mPanelBounds.Contains(x, y))
      Hide(true);
  }

  void OnMouseOut() override
  {
    IControl::OnMouseOut();
    mPressOutside = false;
  }

private:
  IRECT mPanelBounds;
  WDL_String mTitle;
  bool mPressOutside = false;
};

/**
 * Small icon button used by the preset strip and its pop-ups. Header actions
 * use the Remix Icon font already bundled for the footer; popup plus/folder
 * marks stay vector so no new font or asset is needed.
 */
enum class PresetIcon
{
  Save,
  Copy,
  Trash,
  Settings,
  Rename,
  NewPreset,
  Reset,
  AddFolder,
  Plus,
  Folder,
  Close
};

class PresetIconButtonControl final : public IControl
{
public:
  PresetIconButtonControl(const IRECT& bounds, IActionFunction action, PresetIcon icon)
  : IControl(bounds, action)
  , mIcon(icon)
  {
  }

  void Draw(IGraphics& g) override
  {
    // Header actions are plain glyphs: no button body, border or hover fill.
    const IColor iconColor = IsDisabled() ? kPresetSecondaryTextColor
                             : mPressed  ? kPresetSecondaryTextColor
                                         : kPresetPrimaryTextColor;
    DrawIcon(g, mIcon, mRECT, iconColor);
  }

  void OnMouseDown(float x, float y, const IMouseMod& mod) override
  {
    mPressed = mod.L && !IsDisabled() && mRECT.Contains(x, y);
    SetDirty(false);
  }

  void OnMouseUp(float x, float y, const IMouseMod& mod) override
  {
    if (!mPressed)
      return;

    mPressed = false;

    if (!mRECT.Contains(x, y) || IsDisabled())
    {
      SetDirty(false);
      return;
    }

    SetDirty(true);
  }

  void OnMouseOut() override
  {
    IControl::OnMouseOut();
    mPressed = false;
  }

  static const char* IconGlyph(PresetIcon icon)
  {
    switch (icon)
    {
      case PresetIcon::Save: return ICON_RI_SAVE_3_LINE;
      case PresetIcon::Copy: return ICON_RI_FILE_COPY_LINE;
      case PresetIcon::Trash: return ICON_RI_DELETE_BIN_LINE;
      case PresetIcon::Settings: return ICON_RI_SETTINGS_3_LINE;
      case PresetIcon::Rename: return ICON_RI_PENCIL_LINE;
      case PresetIcon::NewPreset: return ICON_RI_FILE_ADD_LINE;
      case PresetIcon::Reset: return ICON_RI_ARROW_GO_BACK_LINE;
      case PresetIcon::AddFolder: return ICON_RI_FOLDER_ADD_LINE;
      default: return nullptr;
    }
  }

  static void DrawIcon(IGraphics& g,
                       PresetIcon icon,
                       const IRECT& rect,
                       const IColor& color,
                       const IBlend* pBlend = nullptr)
  {
    if (const char* glyph = IconGlyph(icon))
    {
      const IText iconText(UiFont::kIcon, color, "RemixIcon", EAlign::Center, EVAlign::Middle);
      g.DrawText(iconText, glyph, rect, pBlend);
      return;
    }

    const float cx = rect.MW();
    const float cy = rect.MH();
    const float s = std::min(rect.W(), rect.H());

    switch (icon)
    {
      case PresetIcon::Plus:
      {
        g.DrawLine(color, cx - s * 0.30f, cy, cx + s * 0.30f, cy, pBlend, 1.8f);
        g.DrawLine(color, cx, cy - s * 0.30f, cx, cy + s * 0.30f, pBlend, 1.8f);
        break;
      }
      case PresetIcon::Folder:
      {
        g.DrawLine(color, cx - s * 0.34f, cy - s * 0.24f, cx - s * 0.06f, cy - s * 0.24f, pBlend, 1.4f);
        g.DrawLine(color, cx - s * 0.06f, cy - s * 0.24f, cx + s * 0.02f, cy - s * 0.12f, pBlend, 1.4f);
        g.DrawRect(color, IRECT(cx - s * 0.34f, cy - s * 0.12f, cx + s * 0.34f, cy + s * 0.32f), pBlend, 1.4f);
        break;
      }
      case PresetIcon::Close:
      {
        g.DrawLine(color, cx - s * 0.24f, cy - s * 0.24f, cx + s * 0.24f, cy + s * 0.24f, pBlend, 1.6f);
        g.DrawLine(color, cx + s * 0.24f, cy - s * 0.24f, cx - s * 0.24f, cy + s * 0.24f, pBlend, 1.6f);
        break;
      }
      default: break;
    }
  }

private:
  PresetIcon mIcon;
  bool mPressed = false;
};

/**
 * Small stepper split control: [<] VALUE [>], used for indexed mode/subdivision steps.
 */
class StepSplitControl final : public IControl
{
public:
  using StepFunc = std::function<void(int dir)>; // -1 prev, +1 next

  StepSplitControl(const IRECT& bounds, StepFunc onStep, const IText& valueText, const IText& arrowText)
  : IControl(bounds), mOnStep(std::move(onStep)), mValueText(valueText), mArrowText(arrowText)
  {
    mValueText.mAlign = EAlign::Center;
    mValueText.mVAlign = EVAlign::Middle;
    mArrowText.mAlign = EAlign::Center;
    mArrowText.mVAlign = EVAlign::Middle;
  }

  void SetValue(const char* text) { mValue.Set(text ? text : ""); SetDirty(false); }
  void SetArrowsEnabled(bool enabled) { mArrowsEnabled = enabled; SetDirty(false); }

  void Draw(IGraphics& g) override
  {
    const float r = 4.f;
    const IColor fill = kPresetButtonOffColor;
    const IColor border = kPresetPanelBorderColor;
    g.FillRoundRect(fill, mRECT, r);
    g.DrawRoundRect(border, mRECT, r, nullptr, 1.f);

    const IRECT leftBtn(mRECT.L, mRECT.T, mRECT.L + kArrowW, mRECT.B);
    const IRECT rightBtn(mRECT.R - kArrowW, mRECT.T, mRECT.R, mRECT.B);
    g.DrawLine(border, leftBtn.R, mRECT.T + 2.f, leftBtn.R, mRECT.B - 2.f, nullptr, 1.f);
    g.DrawLine(border, rightBtn.L, mRECT.T + 2.f, rightBtn.L, mRECT.B - 2.f, nullptr, 1.f);

    const IText arrowText = mArrowsEnabled ? mArrowText : mArrowText.WithFGColor(IColor(255, 118, 126, 138));
    g.DrawText(arrowText, ICON_FAU_CARET_LEFT, leftBtn);
    g.DrawText(mValueText, mValue.Get(), IRECT(leftBtn.R + 1.f, mRECT.T, rightBtn.L - 1.f, mRECT.B));
    g.DrawText(arrowText, ICON_FAU_CARET_RIGHT, rightBtn);
  }

  void OnMouseDown(float x, float y, const IMouseMod& mod) override
  {
    if (!mod.L || !mArrowsEnabled) return;
    const IRECT leftBtn(mRECT.L, mRECT.T, mRECT.L + kArrowW, mRECT.B);
    const IRECT rightBtn(mRECT.R - kArrowW, mRECT.T, mRECT.R, mRECT.B);
    if (leftBtn.Contains(x, y)) { if (mOnStep) mOnStep(-1); }
    else if (rightBtn.Contains(x, y)) { if (mOnStep) mOnStep(+1); }
  }

private:
  static constexpr float kArrowW = 22.f;
  StepFunc mOnStep;
  IText mValueText;
  IText mArrowText;
  WDL_String mValue;
  bool mArrowsEnabled = true;
};

/**
 * Centre of the preset header. The previous arrow, single-row name and next
 * arrow are one segmented control, matching the split buttons elsewhere. The
 * name itself opens the browser popup, so there is no duplicate caret.
 */
class PresetNavControl final : public IControl
{
public:
  static constexpr float kArrowWidth = 22.f;

  PresetNavControl(const IRECT& bounds, IActionFunction onPrev, IActionFunction onBrowse, IActionFunction onNext,
                   const IText& nameText, const IText& arrowText)
  : IControl(bounds)
  , mOnPrev(std::move(onPrev))
  , mOnBrowse(std::move(onBrowse))
  , mOnNext(std::move(onNext))
  , mNameText(nameText)
  , mArrowText(arrowText)
  {
    mNameText.mAlign = EAlign::Center;
    mNameText.mVAlign = EVAlign::Middle;
    mArrowText.mAlign = EAlign::Center;
    mArrowText.mVAlign = EVAlign::Middle;
  }

  /** No folder line: the browse popup is where folders are chosen. */
  void SetInfo(const char* name, bool dirty)
  {
    mLoaded = name != nullptr && name[0] != '\0';

    // The caller supplies the "New Preset" fallback. Keep the stored name's
    // original case; uppercasing UTF-8 bytes was locale-dependent.
    std::string display(dirty ? "* " : "");

    if (mLoaded)
      display += name;

    mName.Set(display.c_str());
    SetDirty(false);
  }

  void SetArrowsEnabled(bool enabled)
  {
    if (!enabled && (mPressed == Segment::Prev || mPressed == Segment::Next))
      mPressed = Segment::None;

    mArrowsEnabled = enabled;
    SetDirty(false);
  }

  void Draw(IGraphics& g) override
  {
    constexpr float kRadius = 4.f;
    IBlend dimArrow = mBlend;
    dimArrow.mWeight = GRAYED_ALPHA;
    const IBlend* pArrowBlend = mArrowsEnabled ? nullptr : &dimArrow;
    const IText arrowText = mArrowsEnabled ? mArrowText
                                           : mArrowText.WithFGColor(IColor(255, 118, 126, 138));

    const IColor prevFill = ArrowFill(Segment::Prev);
    const IColor nextFill = ArrowFill(Segment::Next);
    const IColor nameFill = mLoaded ? kPresetSelectedFillColor : kPresetButtonOffColor;

    // Only the outside corners are rounded. The two inner joins stay square,
    // with the same short separator lines used by the other split controls.
    g.FillRoundRect(prevFill, PrevRect(), kRadius, 0.f, kRadius, 0.f, pArrowBlend);
    g.FillRect(nameFill, NameRect());
    g.FillRoundRect(nextFill, NextRect(), 0.f, kRadius, 0.f, kRadius, pArrowBlend);
    g.DrawRoundRect(kPresetPanelBorderColor, FramedButtonRect(mRECT), kRadius, nullptr, 1.f);
    g.DrawLine(kPresetPanelBorderColor, PrevRect().R, mRECT.T + 3.f, PrevRect().R, mRECT.B - 3.f, nullptr, 1.f);
    g.DrawLine(kPresetPanelBorderColor, NameRect().R, mRECT.T + 3.f, NameRect().R, mRECT.B - 3.f, nullptr, 1.f);

    g.DrawText(arrowText, ICON_FAU_CARET_LEFT, PrevRect(), pArrowBlend);

    const IRECT textRect(NameRect().GetPadded(-11.f, 0.f, -11.f, 0.f));
    DrawBoldPresetText(g, mNameText, FitPresetText(g, mName.Get(), mNameText, textRect.W()).Get(), textRect);

    g.DrawText(arrowText, ICON_FAU_CARET_RIGHT, NextRect(), pArrowBlend);
  }

  void OnMouseOver(float x, float y, const IMouseMod& mod) override
  {
    IControl::OnMouseOver(x, y, mod);

    const Segment next = SegmentAt(x, y);

    if (next != mHovered)
    {
      mHovered = next;
      SetDirty(false);
    }
  }

  void OnMouseOut() override
  {
    IControl::OnMouseOut();
    mHovered = Segment::None;
    mPressed = Segment::None;
    SetDirty(false);
  }

  void OnMouseDown(float x, float y, const IMouseMod& mod) override
  {
    if (!mod.L)
    {
      mPressed = Segment::None;
      return;
    }

    Segment segment = SegmentAt(x, y);

    if (!mArrowsEnabled && (segment == Segment::Prev || segment == Segment::Next))
      segment = Segment::None;

    mPressed = segment;
    SetDirty(false);
  }

  void OnMouseUp(float x, float y, const IMouseMod& mod) override
  {
    const Segment released = mPressed;
    mPressed = Segment::None;

    if (released != Segment::None && mRECT.Contains(x, y) && released == SegmentAt(x, y))
    {
      if (released == Segment::Prev && mOnPrev)
        mOnPrev(this);
      else if (released == Segment::Name && mOnBrowse)
        mOnBrowse(this);
      else if (released == Segment::Next && mOnNext)
        mOnNext(this);
    }

    SetDirty(false);
  }

private:
  enum class Segment
  {
    None,
    Prev,
    Name,
    Next
  };

  IRECT PrevRect() const { return IRECT(mRECT.L, mRECT.T, mRECT.L + kArrowWidth, mRECT.B); }
  IRECT NextRect() const { return IRECT(mRECT.R - kArrowWidth, mRECT.T, mRECT.R, mRECT.B); }
  IRECT NameRect() const { return IRECT(PrevRect().R, mRECT.T, NextRect().L, mRECT.B); }

  Segment SegmentAt(float x, float y) const
  {
    if (!mRECT.Contains(x, y))
      return Segment::None;
    if (x < PrevRect().R)
      return Segment::Prev;
    if (x < NameRect().R)
      return Segment::Name;
    return Segment::Next;
  }

  IColor ArrowFill(Segment segment) const
  {
    if (!mArrowsEnabled)
      return kPresetButtonOffColor;
    if (mPressed == segment)
      return kPresetSelectedFillColor.WithContrast(0.2f);
    if (mHovered == segment)
      return kPresetSelectedFillColor.WithContrast(0.12f);
    return kPresetSelectedFillColor;
  }

  IActionFunction mOnPrev;
  IActionFunction mOnBrowse;
  IActionFunction mOnNext;
  IText mNameText;
  IText mArrowText;
  WDL_String mName;
  Segment mHovered = Segment::None;
  Segment mPressed = Segment::None;
  bool mLoaded = false;
  bool mArrowsEnabled = false;
};

/** Free-text box used for preset/folder names. */
class PresetTextEntryControl final : public IControl
{
public:
  using CommitFunc = std::function<void(const char*)>;

  PresetTextEntryControl(const IRECT& bounds,
                         const char* initial,
                         const char* placeholder,
                         const IText& text,
                         CommitFunc commit)
  : IControl(bounds)
  , mText(text)
  , mPlaceholder(placeholder)
  , mCommit(std::move(commit))
  {
    mValue.Set(initial != nullptr ? initial : "");
    SetTextEntryLength(static_cast<int>(PresetManager::kMaxNameLength));
  }

  void SetText(const char* value)
  {
    mValue.Set(value != nullptr ? value : "");
    SetDirty(false);
  }

  const char* GetText() const { return mValue.Get(); }

  void Draw(IGraphics& g) override
  {
    g.FillRoundRect(kPresetButtonOffColor, mRECT, 4.f);
    g.DrawRoundRect(kPresetPanelBorderColor, mRECT, 4.f, nullptr, 1.f);

    // Positive GetPadded expands, so negative values inset the editor text.
    const IRECT textRect = TextEntryRect();

    if (mValue.GetLength() > 0)
      g.DrawText(mText, mValue.Get(), textRect);
    else
      g.DrawText(mText.WithFGColor(kPresetSecondaryTextColor), mPlaceholder.Get(), textRect);
  }

  void OnMouseDown(float x, float y, const IMouseMod& mod) override
  {
    mPressed = mod.L && !IsDisabled() && mRECT.Contains(x, y);
    SetDirty(false);
  }

  void OnMouseUp(float x, float y, const IMouseMod& mod) override
  {
    if (!mPressed)
      return;

    mPressed = false;

    if (!mRECT.Contains(x, y) || IsDisabled())
      return;

    if (IGraphics* pGraphics = GetUI())
    {
      const IText entryText =
        WithTextEntryColors(mText, kPresetButtonOffColor, kPresetPrimaryTextColor).WithVAlign(EVAlign::Middle);
      pGraphics->CreateTextEntry(*this, entryText, TextEntryRect(), mValue.Get());
    }
  }

  void OnMouseOut() override
  {
    IControl::OnMouseOut();
    mPressed = false;
  }

  void OnTextEntryCompletion(const char* str, int valIdx) override
  {
    mValue.Set(str != nullptr ? str : "");
    SetDirty(false);

    if (mCommit)
      mCommit(mValue.Get());
  }

private:
  /** Same inset for the drawn value and its text entry. */
  IRECT TextEntryRect() const { return InsetTextEntryRect(mRECT, 12.f, 5.f); }

  IText mText;
  WDL_String mValue;
  WDL_String mPlaceholder;
  CommitFunc mCommit;
  bool mPressed = false;
};

/**
 * Preset dropdown. It is a browser with row actions: click a preset to load it
 * and close the browser, use the pencil/trash to rename or delete it, and do
 * the same on folder rows. All Presets is the first list item and the last item
 * opens a new-folder dialog. Save/Save As/Delete stay in the header strip too.
 */
class PresetManagerPopupControl final : public IContainerBase
{
public:
  struct Actions
  {
    std::function<void(const std::string&)> onFolderSelected;
    /** folder then name, so an All Presets row can load from the right folder. */
    std::function<void(const std::string&, const std::string&)> onPresetSelected;
    /** No argument: the last folder-list row opens the create dialog. */
    std::function<void()> onNewFolder;
    std::function<void(const std::string&)> onRenameFolder;
    std::function<void(const std::string&)> onDeleteFolder;
    /** folder then old name; the rename dialog supplies the new name. */
    std::function<void(const std::string&, const std::string&)> onRenamePreset;
    /** folder then name, so All Presets rows delete from the right folder. */
    std::function<void(const std::string&, const std::string&)> onDeletePreset;
  };

  PresetManagerPopupControl(const IRECT& bounds, const IRECT& panelBounds, Actions actions)
  : IContainerBase(bounds)
  , mPanelBounds(panelBounds)
  , mActions(std::move(actions))
  {
    SetIgnoreMouse(false);
    mAttachFunc = [this, panelBounds](IContainerBase*, const IRECT&) { Build(panelBounds); };
  }

  void SetLists(const std::vector<std::string>& folders,
                const std::string& browserFolder,
                const std::vector<PresetItem>& presets,
                const std::string& currentFolder,
                const std::string& currentPreset,
                bool dirty)
  {
    std::vector<std::string> nextFolders;
    nextFolders.push_back(""); // All Presets is the first item in the same scrolling list.
    nextFolders.insert(nextFolders.end(), folders.begin(), folders.end());
    nextFolders.push_back(kNewFolderMarker); // New folder is always the last item.

    const bool foldersChanged = nextFolders != mFolders;
    const bool presetsChanged = !SamePresets(mPresets, presets);

    mFolders = std::move(nextFolders);
    mPresets = presets;
    mBrowserFolder = browserFolder;
    mCurrentFolder = currentFolder;
    mCurrentPreset = currentPreset;
    mCurrentDirty = dirty;

    // Refreshing the same lists must not move the scroll position or abandon an
    // in-progress thumb drag.
    mFolderFirst = PresetList::ClampFirst(mFolderFirst, kRows, mFolders.size());
    mPresetFirst = PresetList::ClampFirst(mPresetFirst, kRows, mPresets.size());

    if (foldersChanged)
      ShowFolderSelection(mFolders, browserFolder, mFolderFirst);

    if (presetsChanged)
      ShowPresetSelection(mPresets, currentPreset.empty() ? "" : PresetList::Key({currentFolder, currentPreset}),
                          mPresetFirst);

    SetDirty(false);
  }

  void Draw(IGraphics& g) override
  {
    g.FillRect(IColor(150, 8, 10, 14), mRECT);
    g.FillRoundRect(IColor(255, 38, 41, 48), mPanelBounds, 8.f);
    g.DrawRoundRect(IColor(255, 96, 104, 122), mPanelBounds, 8.f, nullptr, 1.f);

    // Same title treatment as SettingsPopupControl: centred, 18 px, white.
    const IText title(UiFont::kPopupTitle, EAlign::Center, COLOR_WHITE);
    g.DrawText(title, "PRESETS", IRECT(mPanelBounds.L + 8.f, mPanelBounds.T + 10.f, mPanelBounds.R - 44.f,
                                       mPanelBounds.T + 38.f));

    const IText headerText(UiFont::kFlag, kPresetSecondaryTextColor, nullptr, EAlign::Near, EVAlign::Middle);
    g.DrawText(headerText, "Folders", mFolderHeader);
    g.DrawText(headerText, "Presets", mPresetHeader);

    DrawFolderList(g);
    DrawPresetList(g);
  }

  void OnMouseDown(float x, float y, const IMouseMod& mod) override
  {
    mRowPress.Clear();
    mPressOutside = false;

    if (!mod.L || !mRECT.Contains(x, y))
      return;

    if (!mPanelBounds.Contains(x, y))
    {
      mPressOutside = true;
      return;
    }

    // The scrollbars are inside the list bounds, so handle them before rows.
    if (PresetScrollbarRect(mFolderList).Contains(x, y))
    {
      // Capture the grab offset before changing first, or the thumb jumps.
      mScrollDrag.Begin(PresetScrollDragTarget::Folders, y, mFolderList, mFolderFirst, kRows, mFolders.size());

      if (!PresetScrollbarThumbRect(mFolderList, mFolderFirst, kRows, mFolders.size()).Contains(x, y))
        mFolderFirst = FirstForScrollbarY(y, mFolderList, kRows, mFolders.size());

      SetDirty(false);
      return;
    }

    if (PresetScrollbarRect(mPresetList).Contains(x, y))
    {
      mScrollDrag.Begin(PresetScrollDragTarget::Presets, y, mPresetList, mPresetFirst, kRows, mPresets.size());

      if (!PresetScrollbarThumbRect(mPresetList, mPresetFirst, kRows, mPresets.size()).Contains(x, y))
        mPresetFirst = FirstForScrollbarY(y, mPresetList, kRows, mPresets.size());

      SetDirty(false);
      return;
    }

    mRowPress = RowHitAt(x, y);
    SetDirty(false);
  }

  // A single click already loads and closes; suppress IControl's default
  // double-click behaviour (SetValueToDefault) on every row.
  void OnMouseDblClick(float, float, const IMouseMod&) override {}

  void OnMouseDrag(float x, float y, float dX, float dY, const IMouseMod& mod) override
  {
    bool changed = false;

    if (mScrollDrag.target == PresetScrollDragTarget::Folders)
      changed = mScrollDrag.Apply(y, mFolderFirst, mFolderList, kRows, mFolders.size());
    else if (mScrollDrag.target == PresetScrollDragTarget::Presets)
      changed = mScrollDrag.Apply(y, mPresetFirst, mPresetList, kRows, mPresets.size());

    if (changed)
      SetDirty(false);
  }

  void OnMouseUp(float x, float y, const IMouseMod& mod) override
  {
    mScrollDrag.Clear();

    const RowPress press = mRowPress;
    mRowPress.Clear();

    const bool pressedOutside = mPressOutside;
    mPressOutside = false;

    if (press.action == RowAction::None)
    {
      if (pressedOutside && mRECT.Contains(x, y) && !mPanelBounds.Contains(x, y))
        Hide(true);

      return;
    }

    // Only a release on the same row/segment that was pressed may act.
    if (!mRECT.Contains(x, y) || !mPanelBounds.Contains(x, y))
      return;

    const RowPress released = RowHitAt(x, y);

    if (released.action != press.action || released.row != press.row)
      return;

    switch (press.action)
    {
      case RowAction::NewFolder:
        if (mActions.onNewFolder)
          mActions.onNewFolder();
        break;
      case RowAction::FolderRename:
        if (mActions.onRenameFolder)
          mActions.onRenameFolder(press.folder);
        break;
      case RowAction::FolderDelete:
        if (mActions.onDeleteFolder)
          mActions.onDeleteFolder(press.folder);
        break;
      case RowAction::FolderSelected:
        if (mActions.onFolderSelected)
          mActions.onFolderSelected(press.folder);
        break;
      case RowAction::PresetRename:
        if (mActions.onRenamePreset)
          mActions.onRenamePreset(press.folder, press.name);
        break;
      case RowAction::PresetDelete:
        if (mActions.onDeletePreset)
          mActions.onDeletePreset(press.folder, press.name);
        break;
      case RowAction::PresetLoad:
        // One click selects the preset and dismisses the browser. Hide first so
        // a "discard changes?" confirmation is shown over the editor rather
        // than over the browser's dim backdrop.
        Hide(true);
        if (mActions.onPresetSelected)
          mActions.onPresetSelected(press.folder, press.name);
        break;
      default:
        break;
    }
  }

  void OnMouseOut() override
  {
    IContainerBase::OnMouseOut();
    mRowPress.Clear();
    mScrollDrag.Clear();
    mPressOutside = false;
  }

  void OnMouseWheel(float x, float y, const IMouseMod& mod, float d) override
  {
    // Pass the raw delta through; PresetList accumulates fractional notches.
    if (mFolderList.Contains(x, y))
      mFolderFirst = PresetList::ClampFirst(mFolderFirst + PresetList::RowsForWheel(d, mFolderWheelAccumulator), kRows,
                                            mFolders.size());
    else if (mPresetList.Contains(x, y))
      mPresetFirst = PresetList::ClampFirst(mPresetFirst + PresetList::RowsForWheel(d, mPresetWheelAccumulator), kRows,
                                            mPresets.size());
    else
      return;

    SetDirty(false);
  }

private:
  static constexpr int kRows = 9;
  static constexpr float kRowHeight = 22.f;
  // SanitizeName() removes control characters, so this cannot collide with a
  // real folder. It is the fixed last item of the folder list.
  static constexpr const char* kNewFolderMarker = "\x01";

  enum class RowAction
  {
    None,
    NewFolder,
    FolderSelected,
    FolderRename,
    FolderDelete,
    PresetLoad,
    PresetRename,
    PresetDelete
  };

  struct RowPress
  {
    RowAction action = RowAction::None;
    int row = -1;
    std::string folder;
    std::string name;

    void Clear()
    {
      action = RowAction::None;
      row = -1;
      folder.clear();
      name.clear();
    }
  };

  static bool SamePresets(const std::vector<PresetItem>& a, const std::vector<PresetItem>& b)
  {
    if (a.size() != b.size())
      return false;

    for (size_t i = 0; i < a.size(); i++)
    {
      if (a[i].folder != b[i].folder || a[i].name != b[i].name)
        return false;
    }

    return true;
  }

  /** Resolves a point to a row action without changing any click state. */
  RowPress RowHitAt(float x, float y) const
  {
    RowPress press;

    if (!mPanelBounds.Contains(x, y))
      return press;

    const int folderRow = FolderRowAt(x, y);

    if (folderRow >= 0)
    {
      const int index = PresetList::ItemIndex(mFolderFirst, folderRow);

      if (index < 0 || index >= static_cast<int>(mFolders.size()))
        return press;

      const std::string& folder = mFolders[static_cast<size_t>(index)];
      press.row = folderRow;

      if (folder == kNewFolderMarker)
        press.action = RowAction::NewFolder;
      else if (!folder.empty() && FolderRenameRect(mFolderList, folderRow).Contains(x, y))
      {
        press.action = RowAction::FolderRename;
        press.folder = folder;
      }
      else if (!folder.empty() && FolderTrashRect(mFolderList, folderRow).Contains(x, y))
      {
        press.action = RowAction::FolderDelete;
        press.folder = folder;
      }
      else
      {
        press.action = RowAction::FolderSelected;
        press.folder = folder;
      }

      return press;
    }

    const int presetRow = PresetRowAt(x, y);

    if (presetRow >= 0)
    {
      const int index = PresetList::ItemIndex(mPresetFirst, presetRow);

      if (index < 0 || index >= static_cast<int>(mPresets.size()))
        return press;

      const PresetItem& item = mPresets[static_cast<size_t>(index)];
      press.row = presetRow;
      press.folder = item.folder;
      press.name = item.name;

      // Rename/trash are row actions, not loads: handle them before the
      // click-to-load bookkeeping so the icons cannot change the loaded preset.
      if (PresetRenameRect(mPresetList, presetRow).Contains(x, y))
        press.action = RowAction::PresetRename;
      else if (PresetTrashRect(mPresetList, presetRow).Contains(x, y))
        press.action = RowAction::PresetDelete;
      else
        press.action = RowAction::PresetLoad;
    }

    return press;
  }

  void Build(const IRECT& panel)
  {
    const float left = panel.L + 18.f;
    const float right = panel.R - 18.f;
    const float gap = 16.f;
    const float folderWidth = (right - left - gap) * 0.40f;
    const float presetLeft = left + folderWidth + gap;

    const float headerTop = panel.T + 48.f;
    const float listTop = headerTop + 18.f;
    const float listBottom = listTop + kRows * kRowHeight;

    mFolderHeader = IRECT(left + 8.f, headerTop, left + folderWidth - 16.f, headerTop + 16.f);
    mPresetHeader = IRECT(presetLeft + 8.f, headerTop, right - 16.f, headerTop + 16.f);
    mFolderList = IRECT(left, listTop, left + folderWidth, listBottom);
    mPresetList = IRECT(presetLeft, listTop, right, listBottom);

    // Same close control as the gate/NAM/comp popups.
    AddChildControl(new ActionButtonControl(
      IRECT(panel.R - 36.f, panel.T + 8.f, panel.R - 12.f, panel.T + 32.f), [this](IControl*) { Hide(true); },
      ICON_RI_CLOSE_FILL, kPresetButtonOffColor, kPresetCloseIconText, false));
  }

  static IRECT FolderRenameRect(const IRECT& list, int row)
  {
    const IRECT cell(list.L, list.T + row * kRowHeight, list.R, list.T + (row + 1) * kRowHeight);
    return IRECT(cell.R - 54.f, cell.T + 3.f, cell.R - 36.f, cell.B - 3.f);
  }

  static IRECT FolderTrashRect(const IRECT& list, int row)
  {
    const IRECT cell(list.L, list.T + row * kRowHeight, list.R, list.T + (row + 1) * kRowHeight);
    return IRECT(cell.R - 34.f, cell.T + 3.f, cell.R - 16.f, cell.B - 3.f);
  }

  static IRECT PresetRenameRect(const IRECT& list, int row)
  {
    const IRECT cell(list.L, list.T + row * kRowHeight, list.R, list.T + (row + 1) * kRowHeight);
    return IRECT(cell.R - 54.f, cell.T + 3.f, cell.R - 36.f, cell.B - 3.f);
  }

  static IRECT PresetTrashRect(const IRECT& list, int row)
  {
    const IRECT cell(list.L, list.T + row * kRowHeight, list.R, list.T + (row + 1) * kRowHeight);
    return IRECT(cell.R - 34.f, cell.T + 3.f, cell.R - 16.f, cell.B - 3.f);
  }

  int FolderRowAt(float x, float y) const
  {
    if (PresetScrollbarRect(mFolderList).Contains(x, y))
      return -1;

    return RowAt(x, y, mFolderList, mFolderFirst, kRows, mFolders.size());
  }

  void DrawFolderList(IGraphics& g) const
  {
    const IText rowText(UiFont::kValue, IColor(255, 225, 228, 234), nullptr, EAlign::Near, EVAlign::Middle);

    for (int row = 0; row < kRows; row++)
    {
      const int index = PresetList::ItemIndex(mFolderFirst, row);
      const IRECT cell(mFolderList.L, mFolderList.T + row * kRowHeight, mFolderList.R,
                       mFolderList.T + (row + 1) * kRowHeight);

      if (index < 0 || index >= static_cast<int>(mFolders.size()))
        continue;

      const std::string& folder = mFolders[static_cast<size_t>(index)];

      if (folder == kNewFolderMarker)
      {
        const IRECT row(cell.L, cell.T + 1.f, cell.R - 14.f, cell.B - 1.f);
        g.FillRoundRect(kPresetQuietRowFillColor, row, 3.f);
        PresetIconButtonControl::DrawIcon(g, PresetIcon::AddFolder, row, kPresetPrimaryTextColor);
        continue;
      }

      const bool selected = folder == mBrowserFolder;
      const IColor textColor = selected ? kPresetPrimaryTextColor : rowText.mFGColor;

      if (folder.empty() || selected)
      {
        const IColor fill = selected ? kPresetSelectedFillColor : kPresetQuietRowFillColor;
        g.FillRoundRect(fill, IRECT(cell.L, cell.T + 1.f, cell.R - 14.f, cell.B - 1.f), 3.f);
      }

      const IRECT text(cell.L + 10.f, cell.T, folder.empty() ? cell.R - 16.f : cell.R - 62.f, cell.B);
      const WDL_String label = FitPresetText(g, folder.empty() ? "All Presets" : folder.c_str(), rowText, text.W());
      g.DrawText(rowText.WithFGColor(textColor), label.Get(), text);

      if (!folder.empty())
      {
        const IColor iconColor = selected ? kPresetPrimaryTextColor : kPresetSecondaryTextColor;
        PresetIconButtonControl::DrawIcon(g, PresetIcon::Rename, FolderRenameRect(mFolderList, row), iconColor);
        PresetIconButtonControl::DrawIcon(g, PresetIcon::Trash, FolderTrashRect(mFolderList, row), iconColor);
      }
    }

    DrawPresetScrollbar(g, mFolderList, mFolderFirst, kRows, mFolders.size());
  }

  void DrawPresetList(IGraphics& g) const
  {
    const std::string currentKey =
      mCurrentPreset.empty() ? "" : PresetList::Key({mCurrentFolder, mCurrentPreset});

    for (int row = 0; row < kRows; row++)
    {
      const int index = PresetList::ItemIndex(mPresetFirst, row);
      const IRECT cell(mPresetList.L, mPresetList.T + row * kRowHeight, mPresetList.R,
                       mPresetList.T + (row + 1) * kRowHeight);

      if (index >= static_cast<int>(mPresets.size()))
        continue;

      const PresetItem& item = mPresets[static_cast<size_t>(index)];
      const bool current = !currentKey.empty() && PresetList::Key(item) == currentKey;
      const IColor textColor = current ? kPresetPrimaryTextColor : IColor(255, 225, 228, 234);

      if (current)
        g.FillRoundRect(kPresetSelectedFillColor, IRECT(cell.L, cell.T + 1.f, cell.R - 14.f, cell.B - 1.f), 3.f);

      const IRECT text(cell.L + 10.f, cell.T, cell.R - 62.f, cell.B);

      WDL_String raw;
      raw.Set(current && mCurrentDirty ? "* " : "");
      raw.Append(item.Label().c_str());

      const IText rowText(UiFont::kValue, textColor, nullptr, EAlign::Near, EVAlign::Middle);
      const WDL_String label = FitPresetText(g, raw.Get(), rowText, text.W());
      g.DrawText(rowText, label.Get(), text);

      const IColor iconColor = current ? kPresetPrimaryTextColor : kPresetSecondaryTextColor;
      PresetIconButtonControl::DrawIcon(g, PresetIcon::Rename, PresetRenameRect(mPresetList, row), iconColor);
      PresetIconButtonControl::DrawIcon(g, PresetIcon::Trash, PresetTrashRect(mPresetList, row), iconColor);
    }

    DrawPresetScrollbar(g, mPresetList, mPresetFirst, kRows, mPresets.size());
  }

  static void ShowFolderSelection(const std::vector<std::string>& items, const std::string& selected, int& first)
  {
    // Keep the current scroll position when the selection disappeared; if it is
    // present, scroll it into view instead of relying on fixed pages.
    first = PresetList::ClampFirst(first, kRows, items.size());

    for (size_t i = 0; i < items.size(); i++)
    {
      if (items[i] == selected)
      {
        first = PresetList::FirstForItem(static_cast<int>(i), kRows, items.size());
        return;
      }
    }
  }

  static void ShowPresetSelection(const std::vector<PresetItem>& items, const std::string& selectedKey, int& first)
  {
    first = PresetList::ClampFirst(first, kRows, items.size());

    if (selectedKey.empty())
      return;

    for (size_t i = 0; i < items.size(); i++)
    {
      if (PresetList::Key(items[i]) == selectedKey)
      {
        first = PresetList::FirstForItem(static_cast<int>(i), kRows, items.size());
        return;
      }
    }
  }

  /** Returns the row within the visible window, or -1. Callers add first. */
  static int RowAt(float x, float y, const IRECT& list, int first, int rows, size_t count)
  {
    if (!list.Contains(x, y))
      return -1;

    return PresetList::RowForY(y, list.T, kRowHeight, first, rows, count);
  }

  int PresetRowAt(float x, float y) const
  {
    if (PresetScrollbarRect(mPresetList).Contains(x, y))
      return -1;

    return RowAt(x, y, mPresetList, mPresetFirst, kRows, mPresets.size());
  }

  IRECT mPanelBounds;
  IRECT mFolderHeader;
  IRECT mPresetHeader;
  IRECT mFolderList;
  IRECT mPresetList;
  Actions mActions;
  std::vector<std::string> mFolders;
  std::vector<PresetItem> mPresets;
  std::string mBrowserFolder;
  std::string mCurrentFolder;
  std::string mCurrentPreset;
  PresetScrollDragState mScrollDrag;
  RowPress mRowPress;
  bool mCurrentDirty = false;
  bool mPressOutside = false;
  float mFolderWheelAccumulator = 0.f;
  float mPresetWheelAccumulator = 0.f;
  int mFolderFirst = 0;
  int mPresetFirst = 0;
};

/**
 * Two-column effect picker, shown as an extra modal above the FX pedal board.
 * Left: every category, always present and never scrolled (empty categories
 * are dimmed). Right: the selected category's effects, scrollable. Reuses the
 * preset browser's list and scrollbar helpers so both dialogs feel the same.
 */
class FxEffectPickerPopupControl final : public IContainerBase
{
public:
  struct EffectItem
  {
    std::string label;
    int id = -1; // opaque value handed back to onSelect
  };

  struct Category
  {
    std::string name;
    std::vector<EffectItem> effects; // empty => greyed out in the left column
  };

  struct Actions
  {
    /** id is the EffectItem id; front=true inserts at the chain start. */
    std::function<void(int id, bool front)> onSelect;
  };

  FxEffectPickerPopupControl(const IRECT& bounds, const IRECT& panelBounds, Actions actions)
  : IContainerBase(bounds)
  , mPanelBounds(panelBounds)
  , mActions(std::move(actions))
  {
    SetIgnoreMouse(false);
    mAttachFunc = [this, panelBounds](IContainerBase*, const IRECT&) { Build(panelBounds); };
  }

  void SetCategories(std::vector<Category> categories)
  {
    mCategories = std::move(categories);
    ResetView();
    SetDirty(false);
  }

  /** Opens for a front/end insert, resetting to the first populated category. */
  void Open(bool front)
  {
    mFront = front;
    ResetView();
    Hide(false);
    SetDirty(false);
  }

  void Draw(IGraphics& g) override
  {
    g.FillRect(IColor(150, 8, 10, 14), mRECT);
    g.FillRoundRect(IColor(255, 38, 41, 48), mPanelBounds, 8.f);
    g.DrawRoundRect(IColor(255, 96, 104, 122), mPanelBounds, 8.f, nullptr, 1.f);

    const IText title(UiFont::kPopupTitle, EAlign::Center, COLOR_WHITE);
    g.DrawText(title, "ADD EFFECT", IRECT(mPanelBounds.L + 8.f, mPanelBounds.T + 10.f,
                                          mPanelBounds.R - 44.f, mPanelBounds.T + 36.f));

    const IText headerText(UiFont::kFlag, kPresetSecondaryTextColor, nullptr, EAlign::Near, EVAlign::Middle);
    g.DrawText(headerText, "CATEGORY", mCategoryHeader);
    g.DrawText(headerText, "EFFECT", mEffectHeader);

    DrawCategoryList(g);
    DrawEffectList(g);
  }

  void OnMouseDown(float x, float y, const IMouseMod& mod) override
  {
    mRowPress.Clear();
    mPressOutside = false;
    mScrollDrag.Clear();

    if (!mod.L || !mRECT.Contains(x, y))
      return;

    if (!mPanelBounds.Contains(x, y))
    {
      mPressOutside = true;
      return;
    }

    const std::size_t count = EffectCount();

    // The scrollbar sits inside the effect list, so handle it before rows.
    if (PresetScrollbarRect(mEffectList).Contains(x, y))
    {
      mScrollDrag.Begin(PresetScrollDragTarget::Presets, y, mEffectList, mFirst, kRows, count);

      if (!PresetScrollbarThumbRect(mEffectList, mFirst, kRows, count).Contains(x, y))
        mFirst = FirstForScrollbarY(y, mEffectList, kRows, count);

      SetDirty(false);
      return;
    }

    mRowPress = RowHitAt(x, y);
    SetDirty(false);
  }

  // A single click selects; suppress IControl's default double-click reset.
  void OnMouseDblClick(float, float, const IMouseMod&) override {}

  void OnMouseDrag(float x, float y, float dX, float dY, const IMouseMod& mod) override
  {
    if (mScrollDrag.Apply(y, mFirst, mEffectList, kRows, EffectCount()))
      SetDirty(false);
  }

  void OnMouseUp(float x, float y, const IMouseMod& mod) override
  {
    mScrollDrag.Clear();

    const RowPress press = mRowPress;
    mRowPress.Clear();
    const bool pressedOutside = mPressOutside;
    mPressOutside = false;

    if (press.action == RowAction::None)
    {
      if (pressedOutside && mRECT.Contains(x, y) && !mPanelBounds.Contains(x, y))
        Hide(true);
      SetDirty(false);
      return;
    }

    if (!mRECT.Contains(x, y) || !mPanelBounds.Contains(x, y))
    {
      SetDirty(false);
      return;
    }

    // Only a release on the same row that was pressed may act.
    const RowPress released = RowHitAt(x, y);
    if (released.action != press.action || released.row != press.row)
    {
      SetDirty(false);
      return;
    }

    switch (press.action)
    {
      case RowAction::Category:
        mSelected = press.row;
        mFirst = 0;
        break;
      case RowAction::Effect:
        // Hide first, then let the caller add the pedal to the board beneath.
        Hide(true);
        if (mActions.onSelect)
          mActions.onSelect(press.id, mFront);
        break;
      default:
        break;
    }

    SetDirty(false);
  }

  void OnMouseOut() override
  {
    IContainerBase::OnMouseOut();
    mRowPress.Clear();
    mScrollDrag.Clear();
    mPressOutside = false;
  }

  void OnMouseWheel(float x, float y, const IMouseMod& mod, float d) override
  {
    if (!mEffectList.Contains(x, y))
      return;

    mFirst = PresetList::ClampFirst(mFirst + PresetList::RowsForWheel(d, mWheelAccumulator), kRows, EffectCount());
    SetDirty(false);
  }

private:
  static constexpr int kRows = 9;
  static constexpr float kRowHeight = 22.f;

  enum class RowAction
  {
    None,
    Category,
    Effect
  };

  struct RowPress
  {
    RowAction action = RowAction::None;
    int row = -1; // category index, or visible effect row
    int id = -1;  // EffectItem id (Effect action only)

    void Clear()
    {
      action = RowAction::None;
      row = -1;
      id = -1;
    }
  };

  void ResetView()
  {
    mFirst = 0;
    mSelected = -1;
    for (int i = 0; i < static_cast<int>(mCategories.size()); i++)
      if (!mCategories[static_cast<size_t>(i)].effects.empty())
      {
        mSelected = i;
        break;
      }
    if (mSelected < 0 && !mCategories.empty())
      mSelected = 0;
    mRowPress.Clear();
    mScrollDrag.Clear();
    mPressOutside = false;
    mWheelAccumulator = 0.f;
  }

  const std::vector<EffectItem>& SelectedEffects() const
  {
    static const std::vector<EffectItem> empty;
    if (mSelected < 0 || mSelected >= static_cast<int>(mCategories.size()))
      return empty;
    return mCategories[static_cast<size_t>(mSelected)].effects;
  }

  std::size_t EffectCount() const { return SelectedEffects().size(); }

  int CategoryRowAt(float x, float y) const
  {
    if (!mCategoryList.Contains(x, y))
      return -1;

    const int row = static_cast<int>((y - mCategoryList.T) / kRowHeight);
    return (row >= 0 && row < kRows && row < static_cast<int>(mCategories.size())) ? row : -1;
  }

  RowPress RowHitAt(float x, float y) const
  {
    RowPress press;

    if (!mPanelBounds.Contains(x, y))
      return press;

    const int categoryRow = CategoryRowAt(x, y);
    if (categoryRow >= 0)
    {
      // Empty categories are present but disabled: greying them is the whole
      // feedback, so a click does not select them.
      if (mCategories[static_cast<size_t>(categoryRow)].effects.empty())
        return press;
      press.action = RowAction::Category;
      press.row = categoryRow;
      return press;
    }

    // The scrollbar gutter is not a selectable row.
    if (PresetScrollbarRect(mEffectList).Contains(x, y))
      return press;

    const std::size_t count = EffectCount();
    const int effectRow = PresetList::RowForY(y, mEffectList.T, kRowHeight, mFirst, kRows, count);
    if (effectRow < 0)
      return press;

    const int index = PresetList::ItemIndex(mFirst, effectRow);
    const std::vector<EffectItem>& items = SelectedEffects();
    if (index < 0 || index >= static_cast<int>(items.size()))
      return press;

    press.action = RowAction::Effect;
    press.row = effectRow;
    press.id = items[static_cast<size_t>(index)].id;
    return press;
  }

  void Build(const IRECT& panel)
  {
    const float left = panel.L + 18.f;
    const float right = panel.R - 18.f;
    const float gap = 16.f;
    const float categoryWidth = (right - left - gap) * 0.40f;
    const float effectLeft = left + categoryWidth + gap;

    const float headerTop = panel.T + 48.f;
    const float listTop = headerTop + 18.f;
    const float listBottom = listTop + kRows * kRowHeight;

    mCategoryHeader = IRECT(left + 8.f, headerTop, left + categoryWidth - 16.f, headerTop + 16.f);
    mEffectHeader = IRECT(effectLeft + 8.f, headerTop, right - 16.f, headerTop + 16.f);
    mCategoryList = IRECT(left, listTop, left + categoryWidth, listBottom);
    mEffectList = IRECT(effectLeft, listTop, right, listBottom);

    // Same close control as the presets browser.
    AddChildControl(new ActionButtonControl(
      IRECT(panel.R - 36.f, panel.T + 8.f, panel.R - 12.f, panel.T + 32.f),
      [this](IControl*) { Hide(true); }, ICON_RI_CLOSE_FILL, kPresetButtonOffColor,
      kPresetCloseIconText, false));
  }

  void DrawCategoryList(IGraphics& g) const
  {
    const IColor emptyColor(255, 112, 120, 134);
    const IText rowText(UiFont::kValue, kPresetPrimaryTextColor, nullptr, EAlign::Near, EVAlign::Middle);
    const IText emptyText(UiFont::kValue, emptyColor, nullptr, EAlign::Near, EVAlign::Middle);

    for (int row = 0; row < kRows && row < static_cast<int>(mCategories.size()); row++)
    {
      const Category& category = mCategories[static_cast<size_t>(row)];
      const IRECT cell(mCategoryList.L, mCategoryList.T + row * kRowHeight,
                       mCategoryList.R, mCategoryList.T + (row + 1) * kRowHeight);

      if (row == mSelected)
        g.FillRoundRect(kPresetSelectedFillColor, IRECT(cell.L, cell.T + 1.f, cell.R - 2.f, cell.B - 1.f), 3.f);

      const bool empty = category.effects.empty();
      const IText& text = empty ? emptyText : rowText;
      const IRECT label(cell.L + 10.f, cell.T, cell.R - 6.f, cell.B);
      g.DrawText(text, FitPresetText(g, category.name.c_str(), text, label.W()).Get(), label);
    }
  }

  void DrawEffectList(IGraphics& g) const
  {
    const std::vector<EffectItem>& items = SelectedEffects();
    const IText rowText(UiFont::kValue, kPresetPrimaryTextColor, nullptr, EAlign::Near, EVAlign::Middle);

    if (items.empty())
    {
      const IText hint(UiFont::kFlag, kPresetSecondaryTextColor, nullptr, EAlign::Center, EVAlign::Middle);
      g.DrawText(hint, "(no effects in this category yet)", mEffectList);
    }
    else
    {
      for (int row = 0; row < kRows; row++)
      {
        const int index = PresetList::ItemIndex(mFirst, row);
        if (index < 0 || index >= static_cast<int>(items.size()))
          continue;

        const IRECT cell(mEffectList.L, mEffectList.T + row * kRowHeight,
                         mEffectList.R, mEffectList.T + (row + 1) * kRowHeight);

        if (mRowPress.action == RowAction::Effect && mRowPress.row == row)
          g.FillRoundRect(kPresetQuietRowFillColor, IRECT(cell.L, cell.T + 1.f, cell.R - 14.f, cell.B - 1.f), 3.f);

        const IRECT label(cell.L + 10.f, cell.T, cell.R - 16.f, cell.B);
        const EffectItem& item = items[static_cast<size_t>(index)];
        g.DrawText(rowText, FitPresetText(g, item.label.c_str(), rowText, label.W()).Get(), label);
      }
    }

    // Full-height thumb even when everything fits, like the presets browser.
    DrawPresetScrollbar(g, mEffectList, mFirst, kRows, items.size());
  }

  IRECT mPanelBounds;
  IRECT mCategoryHeader;
  IRECT mEffectHeader;
  IRECT mCategoryList;
  IRECT mEffectList;
  Actions mActions;
  std::vector<Category> mCategories;
  PresetScrollDragState mScrollDrag;
  RowPress mRowPress;
  bool mFront = false;
  bool mPressOutside = false;
  float mWheelAccumulator = 0.f;
  int mSelected = -1;
  int mFirst = 0;
};

/**
 * Compact Save As dialog: one name field, a Folder label and a pick-list of
 * existing folders whose highlighted row is the selection. Folders cannot be
 * created here, so there is no free-text folder entry. Both entry points save
 * the current settings and activate the result; the caller decides whether to
 * start from an empty name.
 */
class PresetSaveCopyPopupControl final : public IContainerBase
{
public:
  struct Actions
  {
    /** folder then name; the caller saves and switches to the result. */
    std::function<void(const std::string&, const std::string&)> onSave;
    std::function<void()> onCancel;
  };

  PresetSaveCopyPopupControl(const IRECT& bounds, const IRECT& panelBounds, Actions actions)
  : IContainerBase(bounds)
  , mPanelBounds(panelBounds)
  , mActions(std::move(actions))
  {
    mTitle.Set("SAVE AS");
    mSaveLabel.Set("SAVE");
    SetIgnoreMouse(false);
    mAttachFunc = [this, panelBounds](IContainerBase*, const IRECT&) { Build(panelBounds); };
  }

  void SetFolders(const std::vector<std::string>& folders, const std::string& selectedFolder)
  {
    std::vector<std::string> nextFolders;
    nextFolders.push_back("");
    nextFolders.insert(nextFolders.end(), folders.begin(), folders.end());

    mFolders = std::move(nextFolders);
    mSelectedFolder = selectedFolder;
    mFolderFirst = PresetList::ClampFirst(mFolderFirst, kRows, mFolders.size());
    ShowSelection(mFolders, mSelectedFolder, mFolderFirst);

    SetDirty(false);
  }

  void SetName(const char* name)
  {
    if (mNameEntry)
      mNameEntry->SetText(name != nullptr ? name : "");

    UpdateSaveAvailability();
    SetDirty(false);
  }

  /** true starts with an empty name for New Preset; false is Save As. */
  void SetNewPreset(bool newPreset)
  {
    mNewPreset = newPreset;
    mTitle.Set(newPreset ? "SAVE NEW PRESET" : "SAVE AS");
    mSaveLabel.Set("SAVE");

    if (mSaveButton)
      mSaveButton->SetLabel(mSaveLabel.Get());

    SetDirty(false);
  }

  void Draw(IGraphics& g) override
  {
    g.FillRect(IColor(150, 8, 10, 14), mRECT);
    g.FillRoundRect(IColor(255, 38, 41, 48), mPanelBounds, 8.f);
    g.DrawRoundRect(IColor(255, 96, 104, 122), mPanelBounds, 8.f, nullptr, 1.f);

    const IText title(UiFont::kPopupTitle, EAlign::Center, COLOR_WHITE);
    g.DrawText(title, mTitle.Get(), IRECT(mPanelBounds.L + 8.f, mPanelBounds.T + 10.f, mPanelBounds.R - 44.f,
                                          mPanelBounds.T + 36.f));

    const IText hint(UiFont::kFlag, kPresetSecondaryTextColor, nullptr, EAlign::Near, EVAlign::Middle);
    const bool hasError = mError.GetLength() > 0;

    if (hasError && mFolderError)
      g.DrawText(hint.WithFGColor(IColor(255, 235, 120, 90)), FitPresetText(g, mError.Get(), hint, mFolderLabel.W()).Get(),
                 mFolderLabel);
    else
      g.DrawText(hint, "Folder", mFolderLabel);

    if (hasError && !mFolderError)
      g.DrawText(hint.WithFGColor(IColor(255, 235, 120, 90)), FitPresetText(g, mError.Get(), hint, mNameLabel.W()).Get(),
                 mNameLabel);
    else
      g.DrawText(hint, "Preset name", mNameLabel);

    DrawFolderList(g);
  }

  void OnMouseDown(float x, float y, const IMouseMod& mod) override
  {
    mPressedFolderRow = -1;
    mPressOutside = false;

    if (!mod.L || !mRECT.Contains(x, y))
      return;

    if (!mPanelBounds.Contains(x, y))
    {
      mPressOutside = true;
      return;
    }

    if (PresetScrollbarRect(mFolderList).Contains(x, y))
    {
      // Capture the grab offset before changing first, or the thumb jumps.
      mScrollDrag.Begin(PresetScrollDragTarget::Folders, y, mFolderList, mFolderFirst, kRows, mFolders.size());

      if (!PresetScrollbarThumbRect(mFolderList, mFolderFirst, kRows, mFolders.size()).Contains(x, y))
        mFolderFirst = FirstForScrollbarY(y, mFolderList, kRows, mFolders.size());

      SetDirty(false);
      return;
    }

    mPressedFolderRow = RowAt(x, y, mFolderList, mFolderFirst, mFolders.size());
    SetDirty(false);
  }

  void OnMouseDrag(float x, float y, float dX, float dY, const IMouseMod& mod) override
  {
    if (mScrollDrag.Apply(y, mFolderFirst, mFolderList, kRows, mFolders.size()))
      SetDirty(false);
  }

  void OnMouseUp(float x, float y, const IMouseMod& mod) override
  {
    mScrollDrag.Clear();

    const bool pressedOutside = mPressOutside;
    mPressOutside = false;

    if (pressedOutside && mRECT.Contains(x, y) && !mPanelBounds.Contains(x, y))
    {
      Cancel();
      return;
    }

    const int pressed = mPressedFolderRow;
    mPressedFolderRow = -1;

    if (pressed < 0 || !mRECT.Contains(x, y) || !mPanelBounds.Contains(x, y))
      return;

    if (RowAt(x, y, mFolderList, mFolderFirst, mFolders.size()) != pressed)
      return;

    const int index = PresetList::ItemIndex(mFolderFirst, pressed);

    if (index >= 0 && index < static_cast<int>(mFolders.size()))
    {
      mSelectedFolder = mFolders[static_cast<size_t>(index)];
      SetDirty(false);
    }
  }

  void OnMouseOut() override
  {
    IContainerBase::OnMouseOut();
    mPressedFolderRow = -1;
    mPressOutside = false;
    mScrollDrag.Clear();
  }

  void OnMouseWheel(float x, float y, const IMouseMod& mod, float d) override
  {
    if (!mFolderList.Contains(x, y))
      return;

    // Pass the raw delta through; PresetList accumulates fractional notches.
    mFolderFirst =
      PresetList::ClampFirst(mFolderFirst + PresetList::RowsForWheel(d, mWheelAccumulator), kRows, mFolders.size());
    SetDirty(false);
  }

private:
  static constexpr int kRows = 6;
  static constexpr float kRowHeight = 20.f;

  void Build(const IRECT& panel)
  {
    const float left = panel.L + 18.f;
    const float right = panel.R - 18.f;
    const IText fieldText = FieldText();

    mNameLabel = IRECT(left + 8.f, panel.T + 40.f, right - 8.f, panel.T + 54.f);
    mNameEntry = new PresetTextEntryControl(IRECT(left, panel.T + 56.f, right, panel.T + 80.f), "", "Preset name",
                                            fieldText, [this](const char*) { UpdateSaveAvailability(); });
    AddChildControl(mNameEntry);

    // With no folder field, the label sits just above the selection list.
    mFolderLabel = IRECT(left + 8.f, panel.T + 116.f, right - 8.f, panel.T + 130.f);
    mFolderList = IRECT(left, panel.T + 140.f, right, panel.T + 140.f + kRows * kRowHeight);

    const float buttonTop = panel.B - 38.f;
    const float buttonBottom = panel.B - 12.f;
    const float buttonWidth = (right - left - 8.f) * 0.5f;
    const IText buttonText(UiFont::kFlag, kPresetPrimaryTextColor, nullptr, EAlign::Center, EVAlign::Middle);

    mSaveButton = new ActionButtonControl(IRECT(left, buttonTop, left + buttonWidth, buttonBottom),
                                          [this](IControl*) { Save(); }, mSaveLabel.Get(), kPresetSelectedFillColor,
                                          buttonText);
    AddChildControl(mSaveButton);
    AddChildControl(new ActionButtonControl(
      IRECT(left + buttonWidth + 8.f, buttonTop, right, buttonBottom), [this](IControl*) { Cancel(); }, "CANCEL",
      kPresetButtonOffColor, buttonText));

    AddChildControl(new ActionButtonControl(
      IRECT(panel.R - 34.f, panel.T + 8.f, panel.R - 12.f, panel.T + 30.f), [this](IControl*) { Cancel(); },
      ICON_RI_CLOSE_FILL, kPresetButtonOffColor, kPresetCloseIconText, false));

    UpdateSaveAvailability();
  }

  void Save()
  {
    const std::string folder = mSelectedFolder;
    const std::string name = mNameEntry ? mNameEntry->GetText() : "";

    if (!PresetManager::IsValidName(name))
    {
      SetError("Invalid preset name", false);
      return;
    }

    if (!folder.empty() && !PresetManager::IsValidFolder(folder))
    {
      SetError("Invalid folder name", true);
      return;
    }

    mError.Set("");
    mFolderError = false;

    if (mActions.onSave)
      mActions.onSave(folder, name);

    Hide(true);
  }

  void Cancel()
  {
    Hide(true);

    if (mActions.onCancel)
      mActions.onCancel();
  }

  void UpdateSaveAvailability()
  {
    // Any edit clears the last validation error; the next Save revalidates.
    mError.Set("");
    mFolderError = false;

    if (mSaveButton)
      mSaveButton->SetDisabled(mNameEntry == nullptr || mNameEntry->GetText()[0] == '\0');
  }

  void SetError(const char* message, bool folderError)
  {
    mError.Set(message != nullptr ? message : "");
    mFolderError = folderError;
    SetDirty(false);
  }

  /** Root is the browser's "All Presets" row, so use that label here too. */
  static const char* FolderLabel(const std::string& folder)
  {
    return folder.empty() ? "All Presets" : folder.c_str();
  }

  static IText FieldText()
  {
    return IText(UiFont::kValue, IColor(255, 225, 228, 234), nullptr, EAlign::Near, EVAlign::Middle);
  }

  void DrawFolderList(IGraphics& g) const
  {
    const IText rowText = FieldText();

    for (int row = 0; row < kRows; row++)
    {
      const int index = PresetList::ItemIndex(mFolderFirst, row);
      const IRECT cell(mFolderList.L, mFolderList.T + row * kRowHeight, mFolderList.R,
                       mFolderList.T + (row + 1) * kRowHeight);

      if (index >= static_cast<int>(mFolders.size()))
        continue;

      const std::string& folder = mFolders[static_cast<size_t>(index)];
      const bool selected = folder == mSelectedFolder;

      if (selected)
        g.FillRoundRect(kPresetSelectedFillColor, IRECT(cell.L, cell.T + 1.f, cell.R - 14.f, cell.B - 1.f), 3.f);

      const IRECT text(cell.L + 10.f, cell.T, cell.R - 16.f, cell.B);
      const WDL_String label = FitPresetText(g, FolderLabel(folder), rowText, text.W());
      g.DrawText(rowText.WithFGColor(selected ? kPresetPrimaryTextColor : rowText.mFGColor), label.Get(), text);
    }

    DrawPresetScrollbar(g, mFolderList, mFolderFirst, kRows, mFolders.size());
  }

  static void ShowSelection(const std::vector<std::string>& items, const std::string& selected, int& first)
  {
    first = PresetList::ClampFirst(first, kRows, items.size());

    for (size_t i = 0; i < items.size(); i++)
    {
      if (items[i] == selected)
      {
        first = PresetList::FirstForItem(static_cast<int>(i), kRows, items.size());
        return;
      }
    }
  }

  /** Returns the row within the visible window, or -1. Callers add first. */
  static int RowAt(float x, float y, const IRECT& list, int first, size_t count)
  {
    if (!list.Contains(x, y))
      return -1;

    return PresetList::RowForY(y, list.T, kRowHeight, first, kRows, count);
  }

  IRECT mPanelBounds;
  IRECT mNameLabel;
  IRECT mFolderLabel;
  IRECT mFolderList;
  Actions mActions;
  std::vector<std::string> mFolders;
  std::string mSelectedFolder;
  PresetTextEntryControl* mNameEntry = nullptr;
  ActionButtonControl* mSaveButton = nullptr;
  WDL_String mTitle;
  WDL_String mSaveLabel;
  WDL_String mError;
  PresetScrollDragState mScrollDrag;
  float mWheelAccumulator = 0.f;
  int mFolderFirst = 0;
  int mPressedFolderRow = -1;
  bool mNewPreset = false;
  bool mPressOutside = false;
  bool mFolderError = false;
};

/**
 * Rename dialog opened from a pencil icon in the preset browser. It changes
 * only the name: for a preset it rewrites the file identity, and for a folder
 * it rewrites the folder stored in every contained preset. Settings stay put.
 */
class PresetRenamePopupControl final : public IContainerBase
{
public:
  enum class Target
  {
    Preset,
    Folder
  };

  struct Actions
  {
    /** folder + oldName locate the target; newName is typed by the user. */
    std::function<void(Target, const std::string&, const std::string&, const std::string&)> onRename;
    std::function<void()> onCancel;
  };

  PresetRenamePopupControl(const IRECT& bounds, const IRECT& panelBounds, Actions actions)
  : IContainerBase(bounds)
  , mPanelBounds(panelBounds)
  , mActions(std::move(actions))
  {
    mFolderText.Set("Folder: All Presets");
    SetIgnoreMouse(false);
    mAttachFunc = [this, panelBounds](IContainerBase*, const IRECT&) { Build(panelBounds); };
  }

  void SetPreset(const std::string& folder, const std::string& name)
  {
    mTarget = Target::Preset;
    mFolder = folder;
    mOriginalName = name;

    mFolderText.Set("Folder: ");
    mFolderText.Append(folder.empty() ? "All Presets" : folder.c_str());

    if (mNameEntry)
      mNameEntry->SetText(name.c_str());

    UpdateRenameAvailability();
    SetDirty(false);
  }

  void SetFolder(const std::string& folder)
  {
    mTarget = Target::Folder;
    mFolder = folder;
    mOriginalName = folder;

    mFolderText.Set("Current name: ");
    mFolderText.Append(folder.c_str());

    if (mNameEntry)
      mNameEntry->SetText(folder.c_str());

    UpdateRenameAvailability();
    SetDirty(false);
  }

  Target Kind() const { return mTarget; }

  void GetTarget(std::string& folder, std::string& originalName) const
  {
    folder = mFolder;
    originalName = mOriginalName;
  }

  void Draw(IGraphics& g) override
  {
    g.FillRect(IColor(150, 8, 10, 14), mRECT);
    g.FillRoundRect(IColor(255, 38, 41, 48), mPanelBounds, 8.f);
    g.DrawRoundRect(IColor(255, 96, 104, 122), mPanelBounds, 8.f, nullptr, 1.f);

    const IText title(UiFont::kPopupTitle, EAlign::Center, COLOR_WHITE);
    g.DrawText(title, mTarget == Target::Folder ? "RENAME FOLDER" : "RENAME PRESET",
               IRECT(mPanelBounds.L + 8.f, mPanelBounds.T + 10.f, mPanelBounds.R - 44.f, mPanelBounds.T + 36.f));

    const IText hint(UiFont::kFlag, kPresetSecondaryTextColor, nullptr, EAlign::Near, EVAlign::Middle);

    if (mError.GetLength() > 0)
      g.DrawText(hint.WithFGColor(IColor(255, 235, 120, 90)), FitPresetText(g, mError.Get(), hint, mNameLabel.W()).Get(),
                 mNameLabel);
    else
      g.DrawText(hint, mTarget == Target::Folder ? "New folder name" : "New name", mNameLabel);

    g.DrawText(hint, mFolderText.Get(), mFolderLabel);
  }

  void OnMouseDown(float x, float y, const IMouseMod& mod) override
  {
    mPressOutside = mod.L && mRECT.Contains(x, y) && !mPanelBounds.Contains(x, y);
  }

  void OnMouseUp(float x, float y, const IMouseMod& mod) override
  {
    if (!mPressOutside)
      return;

    mPressOutside = false;

    if (mRECT.Contains(x, y) && !mPanelBounds.Contains(x, y))
      Cancel();
  }

  void OnMouseOut() override
  {
    IControl::OnMouseOut();
    mPressOutside = false;
  }

private:
  void Build(const IRECT& panel)
  {
    const float left = panel.L + 18.f;
    const float right = panel.R - 18.f;
    const IText fieldText(UiFont::kValue, IColor(255, 225, 228, 234), nullptr, EAlign::Near, EVAlign::Middle);

    mNameLabel = IRECT(left + 8.f, panel.T + 50.f, right - 8.f, panel.T + 64.f);
    mNameEntry = new PresetTextEntryControl(IRECT(left, panel.T + 66.f, right, panel.T + 90.f), "", "Preset name",
                                            fieldText, [this](const char*) { UpdateRenameAvailability(); });
    AddChildControl(mNameEntry);

    mFolderLabel = IRECT(left + 8.f, panel.T + 102.f, right - 8.f, panel.T + 120.f);

    const float buttonTop = panel.B - 38.f;
    const float buttonBottom = panel.B - 12.f;
    const float buttonWidth = (right - left - 8.f) * 0.5f;
    const IText buttonText(UiFont::kFlag, kPresetPrimaryTextColor, nullptr, EAlign::Center, EVAlign::Middle);

    mRenameButton = new ActionButtonControl(IRECT(left, buttonTop, left + buttonWidth, buttonBottom),
                                            [this](IControl*) { Rename(); }, "RENAME", kPresetSelectedFillColor,
                                            buttonText);
    AddChildControl(mRenameButton);
    AddChildControl(new ActionButtonControl(
      IRECT(left + buttonWidth + 8.f, buttonTop, right, buttonBottom), [this](IControl*) { Cancel(); }, "CANCEL",
      kPresetButtonOffColor, buttonText));

    AddChildControl(new ActionButtonControl(
      IRECT(panel.R - 34.f, panel.T + 8.f, panel.R - 12.f, panel.T + 30.f), [this](IControl*) { Cancel(); },
      ICON_RI_CLOSE_FILL, kPresetButtonOffColor, kPresetCloseIconText, false));

    UpdateRenameAvailability();
  }

  void Rename()
  {
    const std::string name = mNameEntry ? mNameEntry->GetText() : "";
    const bool valid = mTarget == Target::Folder ? PresetManager::IsValidFolder(name) : PresetManager::IsValidName(name);

    if (!valid)
    {
      SetError(mTarget == Target::Folder ? "Invalid folder name" : "Invalid preset name");
      return;
    }

    mError.Set("");

    if (mActions.onRename)
      mActions.onRename(mTarget, mFolder, mOriginalName, name);

    Hide(true);
  }

  void Cancel()
  {
    Hide(true);

    if (mActions.onCancel)
      mActions.onCancel();
  }

  void UpdateRenameAvailability()
  {
    mError.Set("");

    if (mRenameButton)
      mRenameButton->SetDisabled(mNameEntry == nullptr || mNameEntry->GetText()[0] == '\0' ||
                                 mOriginalName == mNameEntry->GetText());
  }

  void SetError(const char* message)
  {
    mError.Set(message != nullptr ? message : "");
    SetDirty(false);
  }

  IRECT mPanelBounds;
  IRECT mNameLabel;
  IRECT mFolderLabel;
  Actions mActions;
  PresetTextEntryControl* mNameEntry = nullptr;
  ActionButtonControl* mRenameButton = nullptr;
  WDL_String mFolderText;
  WDL_String mError;
  std::string mFolder;
  std::string mOriginalName;
  Target mTarget = Target::Preset;
  bool mPressOutside = false;
};

/**
 * Dialog opened by the last item in the folder list. It uses the same compact
 * layout as the rename dialog but asks only for the new folder name.
 */
class PresetCreateFolderPopupControl final : public IContainerBase
{
public:
  struct Actions
  {
    std::function<void(const std::string&)> onCreate;
    std::function<void()> onCancel;
  };

  PresetCreateFolderPopupControl(const IRECT& bounds, const IRECT& panelBounds, Actions actions)
  : IContainerBase(bounds)
  , mPanelBounds(panelBounds)
  , mActions(std::move(actions))
  {
    SetIgnoreMouse(false);
    mAttachFunc = [this, panelBounds](IContainerBase*, const IRECT&) { Build(panelBounds); };
  }

  void SetName(const char* name)
  {
    if (mNameEntry)
      mNameEntry->SetText(name != nullptr ? name : "");

    UpdateCreateAvailability();
    SetDirty(false);
  }

  void Draw(IGraphics& g) override
  {
    g.FillRect(IColor(150, 8, 10, 14), mRECT);
    g.FillRoundRect(IColor(255, 38, 41, 48), mPanelBounds, 8.f);
    g.DrawRoundRect(IColor(255, 96, 104, 122), mPanelBounds, 8.f, nullptr, 1.f);

    const IText title(UiFont::kPopupTitle, EAlign::Center, COLOR_WHITE);
    g.DrawText(title, "NEW FOLDER", IRECT(mPanelBounds.L + 8.f, mPanelBounds.T + 10.f, mPanelBounds.R - 44.f,
                                          mPanelBounds.T + 36.f));

    const IText hint(UiFont::kFlag, kPresetSecondaryTextColor, nullptr, EAlign::Near, EVAlign::Middle);

    if (mError.GetLength() > 0)
      g.DrawText(hint.WithFGColor(IColor(255, 235, 120, 90)), FitPresetText(g, mError.Get(), hint, mNameLabel.W()).Get(),
                 mNameLabel);
    else
      g.DrawText(hint, "Folder name", mNameLabel);
  }

  void OnMouseDown(float x, float y, const IMouseMod& mod) override
  {
    mPressOutside = mod.L && mRECT.Contains(x, y) && !mPanelBounds.Contains(x, y);
  }

  void OnMouseUp(float x, float y, const IMouseMod& mod) override
  {
    if (!mPressOutside)
      return;

    mPressOutside = false;

    if (mRECT.Contains(x, y) && !mPanelBounds.Contains(x, y))
      Cancel();
  }

  void OnMouseOut() override
  {
    IControl::OnMouseOut();
    mPressOutside = false;
  }

private:
  void Build(const IRECT& panel)
  {
    const float left = panel.L + 18.f;
    const float right = panel.R - 18.f;
    const IText fieldText(UiFont::kValue, IColor(255, 225, 228, 234), nullptr, EAlign::Near, EVAlign::Middle);

    mNameLabel = IRECT(left + 8.f, panel.T + 50.f, right - 8.f, panel.T + 64.f);
    mNameEntry = new PresetTextEntryControl(IRECT(left, panel.T + 66.f, right, panel.T + 90.f), "", "Folder name",
                                            fieldText, [this](const char*) { UpdateCreateAvailability(); });
    AddChildControl(mNameEntry);

    const float buttonTop = panel.B - 38.f;
    const float buttonBottom = panel.B - 12.f;
    const float buttonWidth = (right - left - 8.f) * 0.5f;
    const IText buttonText(UiFont::kFlag, kPresetPrimaryTextColor, nullptr, EAlign::Center, EVAlign::Middle);

    mCreateButton = new ActionButtonControl(IRECT(left, buttonTop, left + buttonWidth, buttonBottom),
                                            [this](IControl*) { Create(); }, "CREATE", kPresetSelectedFillColor,
                                            buttonText);
    AddChildControl(mCreateButton);
    AddChildControl(new ActionButtonControl(
      IRECT(left + buttonWidth + 8.f, buttonTop, right, buttonBottom), [this](IControl*) { Cancel(); }, "CANCEL",
      kPresetButtonOffColor, buttonText));

    AddChildControl(new ActionButtonControl(
      IRECT(panel.R - 34.f, panel.T + 8.f, panel.R - 12.f, panel.T + 30.f), [this](IControl*) { Cancel(); },
      ICON_RI_CLOSE_FILL, kPresetButtonOffColor, kPresetCloseIconText, false));

    UpdateCreateAvailability();
  }

  void Create()
  {
    const std::string name = mNameEntry ? mNameEntry->GetText() : "";

    if (!PresetManager::IsValidFolder(name))
    {
      SetError("Invalid folder name");
      return;
    }

    mError.Set("");

    if (mActions.onCreate)
      mActions.onCreate(name);

    Hide(true);
  }

  void Cancel()
  {
    Hide(true);

    if (mActions.onCancel)
      mActions.onCancel();
  }

  void UpdateCreateAvailability()
  {
    mError.Set("");

    if (mCreateButton)
      mCreateButton->SetDisabled(mNameEntry == nullptr || mNameEntry->GetText()[0] == '\0');
  }

  void SetError(const char* message)
  {
    mError.Set(message != nullptr ? message : "");
    SetDirty(false);
  }

  IRECT mPanelBounds;
  IRECT mNameLabel;
  Actions mActions;
  PresetTextEntryControl* mNameEntry = nullptr;
  ActionButtonControl* mCreateButton = nullptr;
  WDL_String mError;
  bool mPressOutside = false;
};
