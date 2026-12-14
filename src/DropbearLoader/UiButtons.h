#pragma once

// Reusable button, split-button and step-selector controls.
// Split out of the former monolithic UiControls.h; UiControls.h includes
// every UI header as an umbrella.

#include "DspUtils.h"
#include "IconsFontRemix.h"
#include "UiStyle.h"

class FlagButtonControl final : public iplug::igraphics::IControl
{
public:
  FlagButtonControl(const iplug::igraphics::IRECT& bounds, int paramIdx, const char* label, const iplug::igraphics::IColor& onColor,
                    const iplug::igraphics::IColor& offColor, const iplug::igraphics::IText& textStyle)
  : iplug::igraphics::IControl(bounds, paramIdx)
  , mOnColor(onColor)
  , mOffColor(offColor)
  , mBorderColor(kPanelBorderColor)
  {
    mText = textStyle;
    mText.mVAlign = iplug::igraphics::EVAlign::Middle;
    mLabel.Set(label);
  }

  void Draw(iplug::igraphics::IGraphics& g) override
  {
    const bool on = GetValue() > 0.5;
    const iplug::igraphics::IBlend* pBlend = IsDisabled() ? &mBlend : nullptr;

    g.FillRoundRect(on ? mOnColor : mOffColor, mRECT, 4.f, pBlend);
    g.DrawRoundRect(mBorderColor, FramedButtonRect(mRECT), 4.f, pBlend, 1.f);
    g.DrawText(mText, mLabel.Get(), mRECT, pBlend);
  }

  void OnMouseDown(float x, float y, const iplug::igraphics::IMouseMod& mod) override
  {
    mPressed = mod.L && !IsDisabled() && mRECT.Contains(x, y);
    SetDirty(false);
  }

  void OnMouseUp(float x, float y, const iplug::igraphics::IMouseMod& mod) override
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
    iplug::igraphics::IControl::OnMouseOut();
    mPressed = false;
  }

private:
  iplug::igraphics::IColor mOnColor;
  iplug::igraphics::IColor mOffColor;
  iplug::igraphics::IColor mBorderColor;
  WDL_String mLabel;
  bool mPressed = false;
};
class ModeToggleControl final : public iplug::igraphics::IControl
{
public:
  ModeToggleControl(const iplug::igraphics::IRECT& bounds, int paramIdx, const char* offIcon, const char* onIcon,
                    const char* offLabel, const char* onLabel, const iplug::igraphics::IColor& onColor, const iplug::igraphics::IColor& offColor,
                    const iplug::igraphics::IText& textStyle, const iplug::igraphics::IText& iconStyle)
  : iplug::igraphics::IControl(bounds, paramIdx)
  , mOnColor(onColor)
  , mOffColor(offColor)
  , mBorderColor(kPanelBorderColor)
  {
    mText = textStyle;
    mText.mVAlign = iplug::igraphics::EVAlign::Middle;
    mText.mAlign = iplug::igraphics::EAlign::Near;
    mIconText = iconStyle;
    mIconText.mVAlign = iplug::igraphics::EVAlign::Middle;
    mIconText.mAlign = iplug::igraphics::EAlign::Center;
    mOffIcon.Set(offIcon);
    mOnIcon.Set(onIcon);
    mOffLabel.Set(offLabel);
    mOnLabel.Set(onLabel);
  }

  void Draw(iplug::igraphics::IGraphics& g) override
  {
    const bool stereo = GetValue() > 0.5;
    const iplug::igraphics::IBlend* pBlend = IsDisabled() ? &mBlend : nullptr;

    g.FillRoundRect(stereo ? mOnColor : mOffColor, mRECT, 4.f, pBlend);
    g.DrawRoundRect(mBorderColor, FramedButtonRect(mRECT), 4.f, pBlend, 1.f);

    const iplug::igraphics::IRECT iconRect(mRECT.L + 2.f, mRECT.T + 1.f, mRECT.L + 22.f, mRECT.B - 1.f);
    const iplug::igraphics::IRECT labelRect(iconRect.R, mRECT.T, mRECT.R - 4.f, mRECT.B);

    g.DrawText(mIconText, stereo ? mOnIcon.Get() : mOffIcon.Get(), iconRect, pBlend);
    g.DrawText(mText, stereo ? mOnLabel.Get() : mOffLabel.Get(), labelRect, pBlend);
  }

  void OnMouseDown(float x, float y, const iplug::igraphics::IMouseMod& mod) override
  {
    mPressed = mod.L && !IsDisabled() && mRECT.Contains(x, y);
    SetDirty(false);
  }

  void OnMouseUp(float x, float y, const iplug::igraphics::IMouseMod& mod) override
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
    iplug::igraphics::IControl::OnMouseOut();
    mPressed = false;
  }

private:
  iplug::igraphics::IColor mOnColor;
  iplug::igraphics::IColor mOffColor;
  iplug::igraphics::IColor mBorderColor;
  iplug::igraphics::IText mText;
  iplug::igraphics::IText mIconText;
  WDL_String mOffIcon;
  WDL_String mOnIcon;
  WDL_String mOffLabel;
  WDL_String mOnLabel;
  bool mPressed = false;
};
class OutputWidenSplitControl final : public iplug::igraphics::IControl
{
public:
  static constexpr float kModeWidth = 60.f;
  static constexpr float kWidenWidth = 22.f;

  OutputWidenSplitControl(const iplug::igraphics::IRECT& bounds, int outputModeIdx, int widenEnableIdx, int widenDelayIdx,
                          const iplug::igraphics::IText& textStyle, const iplug::igraphics::IText& modeIconStyle, const iplug::igraphics::IText& widenIconStyle,
                          const char* monoIcon, const char* stereoIcon, const char* widenIcon, const iplug::igraphics::IColor& onColor,
                          const iplug::igraphics::IColor& offColor)
  : iplug::igraphics::IControl(bounds, {outputModeIdx, widenEnableIdx, widenDelayIdx})
  , mOnColor(onColor)
  , mOffColor(offColor)
  {
    mText = textStyle;
    mText.mAlign = iplug::igraphics::EAlign::Center;
    mText.mVAlign = iplug::igraphics::EVAlign::Middle;
    mModeIconText = modeIconStyle;
    mModeIconText.mAlign = iplug::igraphics::EAlign::Center;
    mModeIconText.mVAlign = iplug::igraphics::EVAlign::Middle;
    mWidenIconText = widenIconStyle;
    mWidenIconText.mAlign = iplug::igraphics::EAlign::Center;
    mWidenIconText.mVAlign = iplug::igraphics::EVAlign::Middle;
    mMonoIcon.Set(monoIcon);
    mStereoIcon.Set(stereoIcon);
    mWidenIcon.Set(widenIcon);
    SetTextEntryLength(10);
  }

  void OnInit() override
  {
    if (const iplug::IParam* pParam = GetParam(kDelayValIdx))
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

  void Draw(iplug::igraphics::IGraphics& g) override
  {
    constexpr float kRadius = 4.f;
    const iplug::igraphics::IBlend* pBlend = IsDisabled() ? &mBlend : nullptr;
    const bool stereo = GetParam(kModeValIdx) != nullptr && GetParam(kModeValIdx)->Value() > 0.5;
    const bool widened = GetParam(kWidenValIdx) != nullptr && GetParam(kWidenValIdx)->Value() > 0.5;

    // A forced STEREO output is locked but still active. Grey the blue fill
    // instead of falling back to the neutral off colour, so the locked state
    // reads as "enabled and unavailable" rather than "off".
    const bool modeLocked = !mOutputEnabled && stereo;
    iplug::igraphics::IBlend grayedMode = mBlend;
    grayedMode.mWeight = iplug::igraphics::GRAYED_ALPHA;
    const iplug::igraphics::IBlend* pModeBlend = modeLocked ? &grayedMode : pBlend;
    const iplug::igraphics::IColor modeFill = stereo ? mOnColor : mOffColor;
    const iplug::igraphics::IColor widenFill = mCanWiden && widened ? mOnColor : mOffColor;
    const iplug::igraphics::IColor delayFill = mCanEditDelay ? mOnColor : mOffColor;
    const iplug::igraphics::IText dimText = mText.WithFGColor(iplug::igraphics::IColor(255, 118, 126, 138));

    // The four-corner overload takes TL, TR, BL, BR in practice (see
    // iplug::igraphics::IGraphics::PathRoundRect), so only the outside corners are rounded.
    g.FillRoundRect(modeFill, ModeRect(), kRadius, 0.f, kRadius, 0.f, pModeBlend);
    g.FillRect(widenFill, WidenRect(), pBlend);
    g.FillRoundRect(delayFill, DelayRect(), 0.f, kRadius, 0.f, kRadius, pBlend);
    g.DrawRoundRect(mBorderColor, FramedButtonRect(mRECT), kRadius, pBlend, 1.f);
    g.DrawLine(mBorderColor, WidenRect().L, mRECT.T + 3.f, WidenRect().L, mRECT.B - 3.f, pBlend, 1.f);
    g.DrawLine(mBorderColor, DelayRect().L, mRECT.T + 3.f, DelayRect().L, mRECT.B - 3.f, pBlend, 1.f);

    const iplug::igraphics::IRECT modeIconRect(ModeRect().L + 2.f, ModeRect().T, ModeRect().L + 20.f, ModeRect().B);
    const iplug::igraphics::IRECT modeLabelRect(modeIconRect.R, ModeRect().T, ModeRect().R - 2.f, ModeRect().B);
    g.DrawText(mModeIconText, stereo ? mStereoIcon.Get() : mMonoIcon.Get(), modeIconRect, pModeBlend);
    // MONO is an active mode, not a disabled state, so both captions stay white.
    g.DrawText(mText, stereo ? "STEREO" : "MONO", modeLabelRect, pModeBlend);

    const iplug::igraphics::IText widenIconText =
      mCanWiden && widened ? mWidenIconText : mWidenIconText.WithFGColor(iplug::igraphics::IColor(255, 118, 126, 138));
    g.DrawText(widenIconText, mWidenIcon.Get(), WidenRect(), pBlend);

    g.DrawText(mCanEditDelay ? mText : dimText, mDisplay.Get(), DelayRect(), pBlend);
  }

  void OnMouseDown(float x, float y, const iplug::igraphics::IMouseMod& mod) override
  {
    mPressedValIdx = -1;

    if (!mod.L || IsDisabled() || !mRECT.Contains(x, y))
      return;

    mPressedValIdx = GetValIdxForPos(x, y);
    SetDirty(false);
  }

  void OnMouseUp(float x, float y, const iplug::igraphics::IMouseMod& mod) override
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
      if (iplug::igraphics::IGraphics* pGraphics = GetUI())
      {
        const iplug::igraphics::IText entryText = WithTextEntryColors(mText).WithVAlign(iplug::igraphics::EVAlign::Middle);
        pGraphics->CreateTextEntry(*this, entryText, TextEntryRect(*pGraphics), mDisplay.Get(), kDelayValIdx);
      }
    }
  }

  void OnMouseOut() override
  {
    iplug::igraphics::IControl::OnMouseOut();
    mPressedValIdx = -1;
  }

  void SetValueFromDelegate(double value, int valIdx = 0) override
  {
    iplug::igraphics::IControl::SetValueFromDelegate(value, valIdx);

    if (valIdx == kDelayValIdx)
    {
      if (const iplug::IParam* pParam = GetParam(valIdx))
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

  iplug::igraphics::IRECT ModeRect() const { return iplug::igraphics::IRECT(mRECT.L, mRECT.T, mRECT.L + kModeWidth, mRECT.B); }
  iplug::igraphics::IRECT WidenRect() const
  {
    return iplug::igraphics::IRECT(mRECT.L + kModeWidth, mRECT.T, mRECT.L + kModeWidth + kWidenWidth, mRECT.B);
  }
  iplug::igraphics::IRECT DelayRect() const { return iplug::igraphics::IRECT(mRECT.L + kModeWidth + kWidenWidth, mRECT.T, mRECT.R, mRECT.B); }

  // Editable knobs open their text entry in a text-tight rect, not the whole
  // control. Match that height here so the ms field does not get the full 22 px
  // segment worth of vertical padding.
  iplug::igraphics::IRECT TextEntryRect(iplug::igraphics::IGraphics& g) const
  {
    iplug::igraphics::IRECT measured;
    g.MeasureText(mText, mDisplay.Get(), measured);
    const iplug::igraphics::IRECT tight = DelayRect().GetMidVPadded(std::max(8.f, measured.H()) * 0.5f);
    return InsetTextEntryRect(tight, 4.f, 0.f);
  }

  void FormatDelay()
  {
    mDisplay.SetFormatted(32, "%.1f ms", mDelayMs);
    SetDirty(false);
  }

  iplug::igraphics::IColor mOnColor;
  iplug::igraphics::IColor mOffColor;
  iplug::igraphics::IColor mBorderColor = kPanelBorderColor;
  iplug::igraphics::IText mText;
  iplug::igraphics::IText mModeIconText;
  iplug::igraphics::IText mWidenIconText;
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
 * Shared segment strip: a label followed by a row of joined segments with
 * rounded outer corners. Subclasses provide the labels and what a segment
 * means; geometry, drawing and press handling live here.
 */
class SegmentStripControl : public iplug::igraphics::IControl
{
public:
  SegmentStripControl(const iplug::igraphics::IRECT& bounds, const std::initializer_list<int>& paramIdx, const iplug::igraphics::IText& textStyle,
                       const iplug::igraphics::IColor& onColor, const iplug::igraphics::IColor& offColor)
  : iplug::igraphics::IControl(bounds, paramIdx)
  , mOnColor(onColor)
  , mOffColor(offColor)
  , mBorderColor(kPanelBorderColor)
  {
    mText = textStyle;
    mText.mAlign = iplug::igraphics::EAlign::Center;
    mText.mVAlign = iplug::igraphics::EVAlign::Middle;

    mLabelText = textStyle;
    mLabelText.mAlign = iplug::igraphics::EAlign::Near;
    mLabelText.mFGColor = iplug::igraphics::COLOR_WHITE;
  }

  void Draw(iplug::igraphics::IGraphics& g) override
  {
    constexpr float kRadius = 4.f;
    const iplug::igraphics::IBlend* pBlend = IsDisabled() ? &mBlend : nullptr;
    const int segments = NumSegments();

    UpdateSizes(g);
    g.DrawText(mLabelText, StripLabel(), LabelRect(), pBlend);

    for (int i = 0; i < segments; i++)
    {
      const iplug::igraphics::IRECT r = SegmentRect(i);
      float tl = 0.f;
      float tr = 0.f;
      float bl = 0.f;
      float br = 0.f;

      if (i == 0)
      {
        tl = kRadius;
        bl = kRadius;
      }
      if (i == segments - 1)
      {
        tr = kRadius;
        br = kRadius;
      }

      g.FillRoundRect(IsSegmentActive(i) ? mOnColor : mOffColor, r, tl, tr, bl, br, pBlend);

      if (i > 0)
        g.DrawLine(mBorderColor, r.L, mRECT.T + 2.f, r.L, mRECT.B - 2.f, pBlend, 1.f);

      g.DrawText(mText, SegmentLabel(i), r, pBlend);
    }

    g.DrawRoundRect(mBorderColor, FramedButtonRect(StripRect()), kRadius, pBlend, 1.f);
  }

  void OnMouseDown(float x, float y, const iplug::igraphics::IMouseMod& mod) override
  {
    mPressedSegment = -1;

    if (!mod.L || IsDisabled() || !mRECT.Contains(x, y))
      return;

    const int segment = GetSegmentForPoint(x, y);

    if (segment >= 0) // the label is not a button
      mPressedSegment = segment;

    SetDirty(false);
  }

  void OnMouseUp(float x, float y, const iplug::igraphics::IMouseMod& mod) override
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

    ActivateSegment(pressed);
  }

  void OnMouseOut() override
  {
    iplug::igraphics::IControl::OnMouseOut();
    mPressedSegment = -1;
  }

  int GetValIdxForPos(float x, float y) const override { return ValIdxForPos(x, y); }

protected:
  virtual int NumSegments() const = 0;
  virtual const char* StripLabel() const = 0;
  virtual const char* SegmentLabel(int segment) const = 0;
  virtual bool IsSegmentActive(int segment) const = 0;
  virtual void ActivateSegment(int segment) = 0;
  virtual int ValIdxForPos(float x, float y) const { return GetSegmentForPoint(x, y); }

private:
  void UpdateSizes(iplug::igraphics::IGraphics& g)
  {
    mLabelWidth = FooterLabelWidth(g, mLabelText, StripLabel());

    float maxLabelWidth = 0.f;

    for (int i = 0; i < NumSegments(); i++)
    {
      iplug::igraphics::IRECT measured;
      g.MeasureText(mText, SegmentLabel(i), measured);
      maxLabelWidth = std::max(maxLabelWidth, measured.W());
    }

    mStripWidth = (maxLabelWidth + kFooterSegmentTextPadding * 2.f) * static_cast<float>(NumSegments());
  }

  float LabelWidth() const { return std::min(mLabelWidth, mRECT.W() * 0.5f); }

  iplug::igraphics::IRECT LabelRect() const { return iplug::igraphics::IRECT(mRECT.L, mRECT.T, mRECT.L + LabelWidth(), mRECT.B); }

  iplug::igraphics::IRECT StripRect() const
  {
    const float left = mRECT.L + LabelWidth();
    return iplug::igraphics::IRECT(left, mRECT.T, std::min(mRECT.R, left + mStripWidth), mRECT.B);
  }

  iplug::igraphics::IRECT SegmentRect(int segment) const
  {
    const iplug::igraphics::IRECT strip = StripRect();
    const float width = strip.W() / static_cast<float>(NumSegments());
    const float left = strip.L + static_cast<float>(segment) * width;
    return iplug::igraphics::IRECT(left, strip.T, left + width, strip.B);
  }

  int GetSegmentForPoint(float x, float y) const
  {
    const iplug::igraphics::IRECT strip = StripRect();

    if (x < strip.L)
      return -1;

    const float width = strip.W() / static_cast<float>(NumSegments());
    return std::clamp(static_cast<int>((x - strip.L) / width), 0, NumSegments() - 1);
  }

  iplug::igraphics::IColor mOnColor;
  iplug::igraphics::IColor mOffColor;
  iplug::igraphics::IColor mBorderColor;
  iplug::igraphics::IText mText;
  iplug::igraphics::IText mLabelText;
  float mLabelWidth = 0.f;
  float mStripWidth = 0.f;
  int mPressedSegment = -1;
};

class FooterSplitMethodControl final : public SegmentStripControl
{
public:
  static constexpr int kAlignmentValIdx = 0;
  static constexpr int kNumMethods = 3;

  FooterSplitMethodControl(const iplug::igraphics::IRECT& bounds, int alignmentIdx, const char* const* methodLabels,
                           const iplug::igraphics::IText& textStyle, const iplug::igraphics::IColor& onColor, const iplug::igraphics::IColor& offColor)
  : SegmentStripControl(bounds, {alignmentIdx}, textStyle, onColor, offColor)
  {
    for (int i = 0; i < kNumMethods; i++)
      mMethodLabels[i].Set(methodLabels[i]);
  }

protected:
  int NumSegments() const override { return kNumMethods; }
  const char* StripLabel() const override { return "BAND SPLIT"; }
  const char* SegmentLabel(int segment) const override { return mMethodLabels[segment].Get(); }
  bool IsSegmentActive(int segment) const override { return segment == GetSelectedMethod(); }
  int ValIdxForPos(float, float) const override { return kAlignmentValIdx; }

  void ActivateSegment(int segment) override
  {
    if (const iplug::IParam* pParam = GetParam(kAlignmentValIdx))
      SetValueFromUserInput(pParam->ToNormalized(segment), kAlignmentValIdx);
  }

private:
  int GetSelectedMethod() const
  {
    const iplug::IParam* pParam = GetParam(kAlignmentValIdx);

    if (pParam == nullptr)
      return 0;

    return std::clamp(static_cast<int>(std::lround(pParam->Value())), 0, kNumMethods - 1);
  }

  WDL_String mMethodLabels[kNumMethods];
};

class FooterMatchControl final : public SegmentStripControl
{
public:
  static constexpr int kNamMatchValIdx = 0;
  static constexpr int kCabMatchValIdx = 1;
  static constexpr int kReverbMatchValIdx = 2;
  static constexpr int kNumSegments = 3;

  FooterMatchControl(const iplug::igraphics::IRECT& bounds, int namMatchIdx, int cabMatchIdx, int reverbMatchIdx,
                     const iplug::igraphics::IText& textStyle, const iplug::igraphics::IColor& onColor, const iplug::igraphics::IColor& offColor)
  : SegmentStripControl(bounds, {namMatchIdx, cabMatchIdx, reverbMatchIdx}, textStyle, onColor, offColor)
  {
  }

protected:
  int NumSegments() const override { return kNumSegments; }
  const char* StripLabel() const override { return "OUTPUT MATCH"; }

  const char* SegmentLabel(int segment) const override
  {
    static const char* const labels[kNumSegments] = {"NAM", "CAB", "REVERB"};
    return labels[std::clamp(segment, 0, kNumSegments - 1)];
  }

  bool IsSegmentActive(int segment) const override { return GetValue(segment) > 0.5; }

  void ActivateSegment(int segment) override
  {
    SetValueFromUserInput(GetValue(segment) > 0.5 ? 0.0 : 1.0, segment);
  }
};
class ActionButtonControl final : public iplug::igraphics::IControl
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
  ActionButtonControl(const iplug::igraphics::IRECT& bounds, iplug::igraphics::IActionFunction action, const char* label, const iplug::igraphics::IColor& color,
                      const iplug::igraphics::IText& textStyle, bool ellipsize = true, CornerStyle corners = CornerStyle::All)
  : iplug::igraphics::IControl(bounds, action)
  , mColor(color)
  , mBorderColor(kPanelBorderColor)
  , mEllipsize(ellipsize)
  , mCorners(corners)
  {
    mText = textStyle;
    mText.mVAlign = iplug::igraphics::EVAlign::Middle;
    mLabel.Set(label);
  }

  void SetLabel(const char* label)
  {
    mLabel.Set(label);
    // SetDirty(false) marks the control for redraw without firing its action.
    SetDirty(false);
  }

  // Loaded file buttons switch to the primary accent; empty ones use the dark fill.
  void SetColor(const iplug::igraphics::IColor& color)
  {
    mColor = color;
    SetDirty(false);
  }

  void Draw(iplug::igraphics::IGraphics& g) override
  {
    iplug::igraphics::IColor fill = mColor;

    if (mPressed)
      fill = mColor.WithContrast(0.2f);
    else if (mMouseIsOver)
      fill = mColor.WithContrast(0.1f);

    const iplug::igraphics::IBlend* pBlend = IsDisabled() ? &mBlend : nullptr;

    // iPlug2's individual-corner overloads take TL, TR, BL, BR (see
    // iplug::igraphics::IGraphics::PathRoundRect), so mirrored sides use the same radius twice.
    constexpr float kRadius = 4.f;
    const float roundTL = mCorners == CornerStyle::All || mCorners == CornerStyle::Left ? kRadius : 0.f;
    const float roundTR = mCorners == CornerStyle::All || mCorners == CornerStyle::Right ? kRadius : 0.f;
    const float roundBL = roundTL;
    const float roundBR = roundTR;

    g.FillRoundRect(fill, mRECT, roundTL, roundTR, roundBL, roundBR, pBlend);
    g.DrawRoundRect(mBorderColor, FramedButtonRect(mRECT), roundTL, roundTR, roundBL, roundBR, pBlend, 1.f);
    g.DrawText(mText, mEllipsize ? FitLabel(g).Get() : mLabel.Get(), mRECT, pBlend);
  }

  void OnMouseDown(float x, float y, const iplug::igraphics::IMouseMod& mod) override
  {
    mPressed = mod.L && !IsDisabled() && mRECT.Contains(x, y);
    SetDirty(false);
  }

  void OnMouseUp(float x, float y, const iplug::igraphics::IMouseMod& mod) override
  {
    if (!mPressed)
      return;

    mPressed = false;

    if (!mRECT.Contains(x, y) || IsDisabled())
    {
      SetDirty(false);
      return;
    }

    // SetDirty(true) invokes the action function stored by iplug::igraphics::IControl.
    SetDirty(true);
  }

  void OnMouseOut() override
  {
    iplug::igraphics::IControl::OnMouseOut();
    mPressed = false;
  }

private:
  // Shrinks the label with a trailing ellipsis so a long filename stays inside
  // the button instead of spilling over its neighbours.
  const WDL_String& FitLabel(iplug::igraphics::IGraphics& g)
  {
    mFitted.Set(mLabel.Get());

    const float maxWidth = mRECT.W() - 8.f;

    if (mFitted.GetLength() == 0 || maxWidth <= 0.f)
      return mFitted;

    iplug::igraphics::IRECT measured = mRECT;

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
      iplug::igraphics::IRECT bounds = mRECT;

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

  iplug::igraphics::IColor mColor;
  iplug::igraphics::IColor mBorderColor;
  WDL_String mLabel;
  WDL_String mFitted;
  bool mPressed = false;
  bool mEllipsize = true;
  CornerStyle mCorners = CornerStyle::All;
};
class SplitButtonControl final : public iplug::igraphics::IControl
{
public:
  static constexpr float kEditWidth = 22.f;

  SplitButtonControl(const iplug::igraphics::IRECT& bounds, int paramIdx, const char* label, const iplug::igraphics::IColor& onColor,
                         const iplug::igraphics::IColor& offColor, const iplug::igraphics::IText& textStyle, const iplug::igraphics::IText& iconStyle,
                         iplug::igraphics::IActionFunction settingsFunc, iplug::igraphics::IActionFunction toggleFunc = nullptr)
  : iplug::igraphics::IControl(bounds, paramIdx)
  , mOnColor(onColor)
  , mOffColor(offColor)
  , mBorderColor(kPanelBorderColor)
  , mSettingsFunc(std::move(settingsFunc))
  , mToggleFunc(std::move(toggleFunc))
  {
    mText = textStyle;
    mText.mVAlign = iplug::igraphics::EVAlign::Middle;
    mIconText = iconStyle;
    mIconText.mVAlign = iplug::igraphics::EVAlign::Middle;
    mLabel.Set(label);
  }

  void SetOn(bool on)
  {
    if (mExternalOn == on)
      return;
    mExternalOn = on;
    SetDirty(false);
  }
  void SetOnColor(const iplug::igraphics::IColor& c) { mOnColor = c; SetDirty(false); }

  void Draw(iplug::igraphics::IGraphics& g) override
  {
    const bool on = (GetParamIdx() >= 0) ? (GetValue() > 0.5) : mExternalOn;
    const iplug::igraphics::IBlend* pBlend = IsDisabled() ? &mBlend : nullptr;
    const iplug::igraphics::IColor fill = on ? mOnColor : mOffColor;
    const iplug::igraphics::IRECT labelRect(mRECT.L, mRECT.T, mRECT.R - kEditWidth, mRECT.B);
    const iplug::igraphics::IRECT editRect(mRECT.R - kEditWidth, mRECT.T, mRECT.R, mRECT.B);

    constexpr float kRadius = 4.f;
    g.FillRoundRect(fill, labelRect, kRadius, 0.f, kRadius, 0.f, pBlend);
    g.FillRoundRect(fill.WithContrast(-0.12f), editRect, 0.f, kRadius, 0.f, kRadius, pBlend);
    g.DrawRoundRect(mBorderColor, FramedButtonRect(mRECT), kRadius, pBlend, 1.f);
    g.DrawLine(mBorderColor, editRect.L, mRECT.T + 3.f, editRect.L, mRECT.B - 3.f, pBlend, 1.f);

    g.DrawText(mText, mLabel.Get(), labelRect, pBlend);

    const iplug::igraphics::IText iconText =
      on ? mIconText : mIconText.WithFGColor(iplug::igraphics::IColor(255, 118, 126, 138));
    g.DrawText(iconText, ICON_RI_PENCIL_LINE, editRect, pBlend);
  }

  void OnMouseDown(float x, float y, const iplug::igraphics::IMouseMod& mod) override
  {
    mPressed = mod.L && !IsDisabled() ? SegmentAt(x, y) : Segment::None;
    SetDirty(false);
  }

  void OnMouseUp(float x, float y, const iplug::igraphics::IMouseMod& mod) override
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

    if (pressed == Segment::Pencil)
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
    iplug::igraphics::IControl::OnMouseOut();
    mPressed = Segment::None;
  }

private:
  enum class Segment
  {
    None,
    Label,
    Pencil
  };

  Segment SegmentAt(float x, float y) const
  {
    if (!mRECT.Contains(x, y))
      return Segment::None;

    return x >= mRECT.R - kEditWidth ? Segment::Pencil : Segment::Label;
  }

  iplug::igraphics::IColor mOnColor;
  iplug::igraphics::IColor mOffColor;
  iplug::igraphics::IColor mBorderColor;
  iplug::igraphics::IText mText;
  iplug::igraphics::IText mIconText;
  WDL_String mLabel;
  iplug::igraphics::IActionFunction mSettingsFunc;
  iplug::igraphics::IActionFunction mToggleFunc;
  bool mExternalOn = false;
  Segment mPressed = Segment::None;
};
