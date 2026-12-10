#pragma once

// Reusable button, split-button and step-selector controls.
// Split out of the former monolithic UiControls.h; UiControls.h includes
// every UI header as an umbrella.

#include "UiStyle.h"

class FlagButtonControl final : public IControl
{
public:
  FlagButtonControl(const IRECT& bounds, int paramIdx, const char* label, const IColor& onColor,
                    const IColor& offColor, const IText& textStyle)
  : IControl(bounds, paramIdx)
  , mOnColor(onColor)
  , mOffColor(offColor)
  , mBorderColor(kPanelBorderColor)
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
class ModeToggleControl final : public IControl
{
public:
  ModeToggleControl(const IRECT& bounds, int paramIdx, const char* offIcon, const char* onIcon,
                    const char* offLabel, const char* onLabel, const IColor& onColor, const IColor& offColor,
                    const IText& textStyle, const IText& iconStyle)
  : IControl(bounds, paramIdx)
  , mOnColor(onColor)
  , mOffColor(offColor)
  , mBorderColor(kPanelBorderColor)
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
  IColor mBorderColor = kPanelBorderColor;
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
  , mBorderColor(kPanelBorderColor)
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
  , mBorderColor(kPanelBorderColor)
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
  , mBorderColor(kPanelBorderColor)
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
class SplitButtonControl final : public IControl
{
public:
  static constexpr float kEditWidth = 22.f;

  SplitButtonControl(const IRECT& bounds, int paramIdx, const char* label, const IColor& onColor,
                         const IColor& offColor, const IText& textStyle, const IText& iconStyle,
                         IActionFunction settingsFunc, IActionFunction toggleFunc = nullptr)
  : IControl(bounds, paramIdx)
  , mOnColor(onColor)
  , mOffColor(offColor)
  , mBorderColor(kPanelBorderColor)
  , mSettingsFunc(std::move(settingsFunc))
  , mToggleFunc(std::move(toggleFunc))
  {
    mText = textStyle;
    mText.mVAlign = EVAlign::Middle;
    mIconText = iconStyle;
    mIconText.mVAlign = EVAlign::Middle;
    mLabel.Set(label);
  }

  void SetOn(bool on)
  {
    if (mExternalOn == on)
      return;
    mExternalOn = on;
    SetDirty(false);
  }
  void SetOnColor(const IColor& c) { mOnColor = c; SetDirty(false); }

  void Draw(IGraphics& g) override
  {
    const bool on = (GetParamIdx() >= 0) ? (GetValue() > 0.5) : mExternalOn;
    const IBlend* pBlend = IsDisabled() ? &mBlend : nullptr;
    const IColor fill = on ? mOnColor : mOffColor;
    const IRECT labelRect(mRECT.L, mRECT.T, mRECT.R - kEditWidth, mRECT.B);
    const IRECT editRect(mRECT.R - kEditWidth, mRECT.T, mRECT.R, mRECT.B);

    constexpr float kRadius = 4.f;
    g.FillRoundRect(fill, labelRect, kRadius, 0.f, kRadius, 0.f, pBlend);
    g.FillRoundRect(fill.WithContrast(-0.12f), editRect, 0.f, kRadius, 0.f, kRadius, pBlend);
    g.DrawRoundRect(mBorderColor, FramedButtonRect(mRECT), kRadius, pBlend, 1.f);
    g.DrawLine(mBorderColor, editRect.L, mRECT.T + 3.f, editRect.L, mRECT.B - 3.f, pBlend, 1.f);

    g.DrawText(mText, mLabel.Get(), labelRect, pBlend);

    const IText iconText =
      on ? mIconText : mIconText.WithFGColor(IColor(255, 118, 126, 138));
    g.DrawText(iconText, ICON_RI_PENCIL_LINE, editRect, pBlend);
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
    IControl::OnMouseOut();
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
