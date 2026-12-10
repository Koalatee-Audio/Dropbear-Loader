// Editor-specific control widgets: panels, header/footer strips, brand lockup,
// band headers and rounded tab switches.

#pragma once

#include "UiStyle.h"


// Control tags for the editor layout and its update methods.
const int kModelLabelTags[3] = {kCtrlLowModelLabel, kCtrlMidModelLabel, kCtrlHighModelLabel};
const int kLoadTags[3] = {kCtrlLowLoad, kCtrlMidLoad, kCtrlHighLoad};
const int kNamSettingsTags[3] = {kCtrlLowNamSettings, kCtrlMidNamSettings, kCtrlHighNamSettings};
const int kNamUnloadTags[3] = {kCtrlLowUnload, kCtrlMidUnload, kCtrlHighUnload};
const int kStepTags[3][2] = {
  {kCtrlLowPrev, kCtrlLowNext},
  {kCtrlMidPrev, kCtrlMidNext},
  {kCtrlHighPrev, kCtrlHighNext},
};
const int kBandHeaderTags[3] = {kCtrlLowHeader, kCtrlMidHeader, kCtrlHighHeader};
const int kBandAutoLevelTags[3] = {kCtrlAutoLowLevel, kCtrlAutoMidLevel, kCtrlAutoHighLevel};
const int kSharedIRLabelTags[2] = {kCtrlSharedIRLabelA, kCtrlSharedIRLabelB};
const int kSharedIRLoadTags[2] = {kCtrlSharedIRLoadA, kCtrlSharedIRLoadB};
const int kSharedIRStepTags[2][2] = {
  {kCtrlSharedIRPrevA, kCtrlSharedIRNextA},
  {kCtrlSharedIRPrevB, kCtrlSharedIRNextB},
};
const int kSharedIRClearTags[2] = {kCtrlSharedIRClearA, kCtrlSharedIRClearB};

const char* const kBandNames[3] = {"LOW", "MID", "HIGH"};
// Panels use the same 4 px corner radius and dark hairline border as the flag
// buttons, so the band, IR and reverb blocks read as one family of controls.
class RoundedPanelControl final : public IControl
{
public:
  RoundedPanelControl(const IRECT& bounds, const IColor& fillColor, const IColor& borderColor)
  : IControl(bounds)
  , mFillColor(fillColor)
  , mBorderColor(borderColor)
  {
    mIgnoreMouse = true;
  }

  void Draw(IGraphics& g) override
  {
    g.FillRoundRect(mFillColor, mRECT, 4.f, &mBlend);
    g.DrawRoundRect(mBorderColor, mRECT, 4.f, &mBlend, 1.f);
  }

private:
  IColor mFillColor;
  IColor mBorderColor;
};

// The header mirrors the footer: same dark strip, with the hairline on its
// bottom edge so it separates from the canvas below the preset controls.
class HeaderBackgroundControl final : public IControl
{
public:
  HeaderBackgroundControl(const IRECT& bounds, const IColor& fillColor, const IColor& borderColor)
  : IControl(bounds)
  , mFillColor(fillColor)
  , mBorderColor(borderColor)
  {
    mIgnoreMouse = true;
  }

  void Draw(IGraphics& g) override
  {
    g.FillRect(mFillColor, mRECT, &mBlend);
    g.DrawLine(mBorderColor, mRECT.L, mRECT.B, mRECT.R, mRECT.B, &mBlend, 1.f);
  }

private:
  IColor mFillColor;
  IColor mBorderColor;
};

// Brand lockup for the left edge of the header strip: the Dropbear emblem
// followed by the application name, both vertically centred.
class BrandHeaderControl final : public IControl
{
public:
  BrandHeaderControl(const IRECT& bounds, const IBitmap& logo, const IText& text, const char* name)
  : IControl(bounds)
  , mLogo(logo)
  , mText(text)
  , mName(name)
  {
    mIgnoreMouse = true;
  }

  void Draw(IGraphics& g) override
  {
    // The emblem is a 24x24 (48x48 @2x) bitmap. DrawBitmap does not scale the
    // image to the destination rect, it only clips, so drawing it into a 20 px
    // box would cut 4 px off its right/bottom edge. DrawFittedBitmap scales it
    // properly into the same 20 px box as the header icon buttons.
    constexpr float kLogoSize = 20.f;
    const float logoTop = mRECT.MH() - kLogoSize * 0.5f;
    const IRECT logoBounds(mRECT.L, logoTop, mRECT.L + kLogoSize, logoTop + kLogoSize);

    if (mLogo.IsValid())
      g.DrawFittedBitmap(mLogo, logoBounds, &mBlend);

    // Keep the wordmark's text box aligned with the emblem box. An earlier
    // +2 px downward nudge was compensating for a different font metric and is
    // no longer correct, so the ink now sits centred with the icon buttons.
    const IRECT textBounds(logoBounds.R + 7.f, logoBounds.T, mRECT.R, logoBounds.B);
    g.DrawText(mText, mName.Get(), textBounds, &mBlend);
  }

private:
  IBitmap mLogo;
  IText mText;
  WDL_String mName;
};

// The footer is a full-width strip at the bottom edge, so it stays square and
// simply separates from the canvas with a dark top hairline.
class FooterBackgroundControl final : public IControl
{
public:
  FooterBackgroundControl(const IRECT& bounds, const IColor& fillColor, const IColor& borderColor)
  : IControl(bounds)
  , mFillColor(fillColor)
  , mBorderColor(borderColor)
  {
    mIgnoreMouse = true;
  }

  void Draw(IGraphics& g) override
  {
    g.FillRect(mFillColor, mRECT, &mBlend);
    g.DrawLine(mBorderColor, mRECT.L, mRECT.T, mRECT.R, mRECT.T, &mBlend, 1.f);
  }

private:
  IColor mFillColor;
  IColor mBorderColor;
};

// ITextControl keeps its background colour protected, so block headers use a
// tiny subclass that can switch to the neutral disabled fill at runtime and
// round the header corners to match the panels and buttons.
class BandHeaderControl final : public ITextControl
{
public:
  using ITextControl::ITextControl;

  void SetBackgroundColor(const IColor& color)
  {
    mBGColor = color;
    SetDirty(false);
  }

  void Draw(IGraphics& g) override
  {
    const IBlend* pBlend = IsDisabled() ? &mBlend : nullptr;
    g.FillRoundRect(mBGColor, mRECT, 4.f, pBlend);
    g.DrawRoundRect(kPanelBorderColor, mRECT, 4.f, pBlend, 1.f);

    if (mStr.GetLength() && g.GetControlInTextEntry() != this)
      g.DrawText(mText, mStr.Get(), mRECT, pBlend);
  }
};


// iPlug2's EndsRounded tab shape only rounds the two top corners of a
// horizontal strip. Round both corners of each outer segment so the group has
// the same 4 px corner radius as the other buttons, with square inner joins.
class OuterRoundedTabSwitchControl : public IVTabSwitchControl
{
public:
  using IVTabSwitchControl::IVTabSwitchControl;

  void DrawButton(IGraphics& g, const IRECT& bounds, bool pressed, bool mouseOver,
                  ETabSegment segment, bool disabled) override
  {
    if (mDirection == EDirection::Horizontal)
    {
      const bool roundLeft = segment == ETabSegment::Start;
      const bool roundRight = segment == ETabSegment::End;

      DrawPressableRectangle(g, bounds, pressed, mouseOver, disabled, roundLeft, roundRight, roundLeft, roundRight);
    }
    else
    {
      IVTabSwitchControl::DrawButton(g, bounds, pressed, mouseOver, segment, disabled);
    }
  }
};

// The AMP/SPLIT tabs are ordered AMP first, but kAmpModeEnabled stores AMP as
// the high state. Invert both drawing and clicks so the default (true) renders
// as the left, active AMP tab without changing the parameter's state meaning.
class AmpModeTabSwitchControl final : public OuterRoundedTabSwitchControl
{
public:
  using OuterRoundedTabSwitchControl::OuterRoundedTabSwitchControl;

  void OnMouseDown(float x, float y, const IMouseMod& mod) override
  {
    const int index = GetButtonForPoint(x, y);

    if (index > -1 && mNumStates == 2)
      SetValue(index == 0 ? 1.0 : 0.0);

    SetDirty(true);
  }

  void DrawWidget(IGraphics& g) override
  {
    const int selected = mNumStates - 1 - GetSelectedIdx();
    ETabSegment segment = ETabSegment::Start;

    for (int i = 0; i < mNumStates; i++)
    {
      const IRECT r = mButtons.Get()[i];

      if (i > 0)
        segment = ETabSegment::Mid;

      if (i == mNumStates - 1)
        segment = ETabSegment::End;

      const bool isSelected = i == selected;
      const bool isMouseOver = mMouseOverButton == i;
      const bool isDisabled = IsDisabled() || GetStateDisabled(i);

      DrawButton(g, r, isSelected, isMouseOver, segment, isDisabled);

      if (mTabLabels.Get(i))
        DrawButtonText(g, r, isSelected, isMouseOver, segment, isDisabled, mTabLabels.Get(i)->Get());
    }
  }
};
