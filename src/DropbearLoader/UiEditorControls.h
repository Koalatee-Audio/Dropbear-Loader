// Editor-specific control widgets: panels, header/footer strips, brand lockup,
// band headers and rounded tab switches.

#pragma once

#include <algorithm>

#include "ControlTags.h"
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
class RoundedPanelControl final : public iplug::igraphics::IControl
{
public:
  RoundedPanelControl(const iplug::igraphics::IRECT& bounds, const iplug::igraphics::IColor& fillColor, const iplug::igraphics::IColor& borderColor)
  : iplug::igraphics::IControl(bounds)
  , mFillColor(fillColor)
  , mBorderColor(borderColor)
  {
    mIgnoreMouse = true;
  }

  void Draw(iplug::igraphics::IGraphics& g) override
  {
    g.FillRoundRect(mFillColor, mRECT, 4.f, &mBlend);
    g.DrawRoundRect(mBorderColor, mRECT, 4.f, &mBlend, 1.f);
  }

private:
  iplug::igraphics::IColor mFillColor;
  iplug::igraphics::IColor mBorderColor;
};

// The header mirrors the footer: same dark strip, with the hairline on its
// bottom edge so it separates from the canvas below the preset controls.
class HeaderBackgroundControl final : public iplug::igraphics::IControl
{
public:
  HeaderBackgroundControl(const iplug::igraphics::IRECT& bounds, const iplug::igraphics::IColor& fillColor, const iplug::igraphics::IColor& borderColor)
  : iplug::igraphics::IControl(bounds)
  , mFillColor(fillColor)
  , mBorderColor(borderColor)
  {
    mIgnoreMouse = true;
  }

  void Draw(iplug::igraphics::IGraphics& g) override
  {
    g.FillRect(mFillColor, mRECT, &mBlend);
    g.DrawLine(mBorderColor, mRECT.L, mRECT.B, mRECT.R, mRECT.B, &mBlend, 1.f);
  }

private:
  iplug::igraphics::IColor mFillColor;
  iplug::igraphics::IColor mBorderColor;
};

// Brand lockup for the left edge of the header strip: the Dropbear emblem
// followed by the application name and version, vertically centred.
class BrandHeaderControl final : public iplug::igraphics::IControl
{
public:
  BrandHeaderControl(const iplug::igraphics::IRECT& bounds, const iplug::igraphics::IBitmap& logo,
                     const iplug::igraphics::IText& text, const char* name, const char* version)
  : iplug::igraphics::IControl(bounds)
  , mLogo(logo)
  , mText(text)
  , mVersionText(UiFont::kMicro, iplug::igraphics::IColor(255, 178, 186, 198), "SpaceMono",
                iplug::igraphics::EAlign::Near)
  , mName(name)
  , mVersion(version)
  {
    mIgnoreMouse = true;
  }

  void Draw(iplug::igraphics::IGraphics& g) override
  {
    // The emblem is a 24x24 (48x48 @2x) bitmap. DrawBitmap does not scale the
    // image to the destination rect, it only clips, so drawing it into a 20 px
    // box would cut 4 px off its right/bottom edge. DrawFittedBitmap scales it
    // properly into the same 20 px box as the header icon buttons.
    constexpr float kLogoSize = 20.f;
    const float logoTop = mRECT.MH() - kLogoSize * 0.5f;
    const iplug::igraphics::IRECT logoBounds(mRECT.L, logoTop, mRECT.L + kLogoSize, logoTop + kLogoSize);

    if (mLogo.IsValid())
      g.DrawFittedBitmap(mLogo, logoBounds, &mBlend);

    // Two stacked lines share the emblem's column: the wordmark on top and the
    // plugin version underneath, centred as one group on the strip.
    constexpr float kLineGap = 1.f;
    const float totalHeight = mText.mSize + kLineGap + mVersionText.mSize;
    const float top = mRECT.MH() - totalHeight * 0.5f;
    const float textLeft = logoBounds.R + 7.f;

    const iplug::igraphics::IRECT textBounds(textLeft, top, mRECT.R, top + mText.mSize);
    const iplug::igraphics::IRECT versionBounds(textLeft, textBounds.B + kLineGap, mRECT.R,
                                                textBounds.B + kLineGap + mVersionText.mSize);

    g.DrawText(mText, mName.Get(), textBounds, &mBlend);
    g.DrawText(mVersionText, mVersion.Get(), versionBounds, &mBlend);
  }

private:
  iplug::igraphics::IBitmap mLogo;
  iplug::igraphics::IText mText;
  iplug::igraphics::IText mVersionText;
  WDL_String mName;
  WDL_String mVersion;
};

// The footer is a full-width strip at the bottom edge, so it stays square and
// simply separates from the canvas with a dark top hairline.
class FooterBackgroundControl final : public iplug::igraphics::IControl
{
public:
  FooterBackgroundControl(const iplug::igraphics::IRECT& bounds, const iplug::igraphics::IColor& fillColor, const iplug::igraphics::IColor& borderColor)
  : iplug::igraphics::IControl(bounds)
  , mFillColor(fillColor)
  , mBorderColor(borderColor)
  {
    mIgnoreMouse = true;
  }

  void Draw(iplug::igraphics::IGraphics& g) override
  {
    g.FillRect(mFillColor, mRECT, &mBlend);
    g.DrawLine(mBorderColor, mRECT.L, mRECT.T, mRECT.R, mRECT.T, &mBlend, 1.f);
  }

private:
  iplug::igraphics::IColor mFillColor;
  iplug::igraphics::IColor mBorderColor;
};

// ITextControl keeps its background colour protected, so block headers use a
// tiny subclass that can switch to the neutral disabled fill at runtime and
// round the header corners to match the panels and buttons.
class BandHeaderControl final : public iplug::igraphics::ITextControl
{
public:
  using ITextControl::ITextControl;

  void SetBackgroundColor(const iplug::igraphics::IColor& color)
  {
    mBGColor = color;
    SetDirty(false);
  }

  void Draw(iplug::igraphics::IGraphics& g) override
  {
    const iplug::igraphics::IBlend* pBlend = IsDisabled() ? &mBlend : nullptr;
    g.FillRoundRect(mBGColor, mRECT, 4.f, pBlend);
    g.DrawRoundRect(kPanelBorderColor, mRECT, 4.f, pBlend, 1.f);

    if (mStr.GetLength() && g.GetControlInTextEntry() != this)
      g.DrawText(mText, mStr.Get(), mRECT, pBlend);
  }
};


// iPlug2's EndsRounded tab shape only rounds the two top corners of a
// horizontal strip. Round both corners of each outer segment so the group has
// the same 4 px corner radius as the other buttons, with square inner joins.
class OuterRoundedTabSwitchControl : public iplug::igraphics::IVTabSwitchControl
{
public:
  using IVTabSwitchControl::IVTabSwitchControl;

  void DrawButton(iplug::igraphics::IGraphics& g, const iplug::igraphics::IRECT& bounds, bool pressed, bool mouseOver,
                  ETabSegment segment, bool disabled) override
  {
    if (mDirection == iplug::igraphics::EDirection::Horizontal)
    {
      const bool roundLeft = segment == ETabSegment::Start;
      const bool roundRight = segment == ETabSegment::End;

      DrawPressableRectangle(g, bounds, pressed, mouseOver, disabled, roundLeft, roundRight, roundLeft, roundRight);
    }
    else
    {
      iplug::igraphics::IVTabSwitchControl::DrawButton(g, bounds, pressed, mouseOver, segment, disabled);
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

  void OnMouseDown(float x, float y, const iplug::igraphics::IMouseMod& mod) override
  {
    const int index = GetButtonForPoint(x, y);

    if (index > -1 && mNumStates == 2)
      SetValue(index == 0 ? 1.0 : 0.0);

    SetDirty(true);
  }

  void DrawWidget(iplug::igraphics::IGraphics& g) override
  {
    const int selected = mNumStates - 1 - GetSelectedIdx();
    ETabSegment segment = ETabSegment::Start;

    for (int i = 0; i < mNumStates; i++)
    {
      const iplug::igraphics::IRECT r = mButtons.Get()[i];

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

// Project-local dial look: keep iPlug2's editable-value behavior and arc, but
// draw the knob face as an outline only and replace the radial pointer line
// with a small light dot.
class DialKnobControl final : public iplug::igraphics::IVKnobControl
{
public:
  using IVKnobControl::IVKnobControl;

  // PromptUserInput() would use IControl::mText, which is not the styled value
  // readout below the dial. Open the editor with the value style directly so
  // the dark field and light text match the rest of the plugin.
  void OnMouseDown(float x, float y, const iplug::igraphics::IMouseMod& mod) override
  {
    if (mStyle.showValue && mValueBounds.Contains(x, y))
    {
      iplug::igraphics::IGraphics* pGraphics = GetUI();
      const iplug::IParam* pParam = GetParam(0);

      if (pGraphics != nullptr && pParam != nullptr)
      {
        WDL_String currentText;
        pParam->GetDisplay(currentText, false);

        if (GetPromptShowsParamLabel())
        {
          currentText.Append(" ");
          currentText.Append(pParam->GetLabel());
        }

        // Keep the full readout height so the 13 px entry text is not clipped,
        // and center it in the drawn entry control.
        const iplug::igraphics::IText entryText =
          WithTextEntryColors(mStyle.valueText).WithVAlign(iplug::igraphics::EVAlign::Middle);
        pGraphics->CreateTextEntry(*this, entryText, InsetTextEntryRect(mValueBounds, 2.f, 0.f), currentText.Get(), 0);
      }
    }
    else
      iplug::igraphics::IKnobControlBase::OnMouseDown(x, y, mod);

    SetDirty(false);
  }

  void DrawHandle(iplug::igraphics::IGraphics& g, const iplug::igraphics::IRECT& bounds) override
  {
    g.DrawEllipse(GetColor(iplug::igraphics::kX1), bounds, &mBlend, mStyle.frameThickness);
  }

  void DrawPointer(iplug::igraphics::IGraphics& g, float angle, float cx, float cy, float radius) override
  {
    constexpr float kDotDistanceFrac = 0.76f;
    // Scale with the knob: the small IR trims have very little inner radius,
    // where a fixed 2.5 px dot looked oversized.
    const float dotRadius = std::clamp(radius * 0.25f, 1.f, 2.5f);
    float point[2][2];
    iplug::igraphics::RadialPoints(angle, cx, cy, radius * kDotDistanceFrac, radius * kDotDistanceFrac, 2, point);
    g.FillCircle(kKnobDotColor, point[0][0], point[0][1], dotRadius, &mBlend);
  }
};

// Tag bundle for one prev / load / next / status file row.
struct FileRowTags
{
  int prev = -1;
  int load = -1;
  int next = -1;
  int label = -1;
};
