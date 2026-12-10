#include "DropbearLoader.h"
#include "DropbearLoaderInternal.h"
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

#if defined(APP_API) && defined(OS_WIN)
// The standalone host stores its audio settings in settings.ini but keeps the
// RtAudio stream private, so the plug-in reads the same file to estimate the
// device buffer latency. SHGetSpecialFolderPathUTF8 comes from WDL (used by
// iPlug2 itself), so no iPlug2 changes are needed.
#include <dwmapi.h>
#include <shlobj.h>
#include "resources/resource.h" // ID_PREFERENCES
#include "win32_utf8.h"

// Older bundled SDKs may not expose the Windows 10 dark-mode attribute value.
#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif
#endif

namespace
{
const IColor kBackgroundColor(255, 22, 24, 28);
const IColor kPanelColor(255, 38, 41, 48);
// Full-width footer strip: darker than the canvas so it reads as a separate
// band without adding a raised panel or rounded corners.
const IColor kFooterBackgroundColor(255, 10, 11, 14);
const IColor kFooterBorderColor(255, 6, 7, 9);

// Cool blue / desaturated teal / muted indigo keeps the three blocks distinct
// without leaving the dark-blue theme.
const IColor kBandColors[3] = {kPrimaryAccentColor, IColor(255, 44, 86, 92), IColor(255, 72, 64, 104)};
const IColor kDisabledHeaderColor(255, 168, 168, 168);
// Match the blue-grey used by the disabled buttons in inactive NAM blocks.
const IColor kDisabledHeaderBackgroundColor = kButtonOffColor;

const IColor kMuteColor(255, 186, 66, 66);
const IColor kSoloColor(255, 205, 158, 48);
// All action/mode accents now share the centre NAM header blue. The old names
// stay in place so call sites keep describing what each button controls.
const IColor kAutoColor = kPrimaryAccentColor;
const IColor kPostFilterColor = kPrimaryAccentColor;
const IColor kCompColor = kPrimaryAccentColor;
const IColor kBypassIRColor = kPrimaryAccentColor;

const IText kLabelText(UiFont::kLabel, EVAlign::Top, IColor(255, 225, 228, 234));
const IText kValueText(UiFont::kValue, EVAlign::Bottom, kTextEntryTextColor);
const IText kCaptionText(UiFont::kCaption, EAlign::Center, IColor(255, 178, 186, 198));
const IText kHeaderText(UiFont::kHeader, EAlign::Center, IColor(255, 242, 244, 248));
const IText kFlagText(UiFont::kFlag, EAlign::Center, IColor(255, 236, 238, 242));
// Brand lockup in the top-left header strip. The wordmark is deliberately
// all-caps so it reads as branding rather than another UI label.
const IText kBrandText(UiFont::kBrand, IColor(255, 242, 244, 248), "SpaceGrotesk", EAlign::Near, EVAlign::Middle);
constexpr const char* kBrandName = "DROPBEAR LOADER";
// Slightly smaller than the flag text so a model filename fits in the button.
const IText kModelButtonText(UiFont::kButton, EAlign::Center, IColor(255, 236, 238, 242));
// Icon-font style for the prev/next carets. 26 px keeps a solid stroke while
// leaving room for the taller model rows.
const IText kArrowText(UiFont::kArrow, IColor(255, 236, 238, 242), "Fontaudio");
// Routing glyphs use Fontaudio's dedicated mono/stereo icons.
const IText kModeIconText(UiFont::kIcon, IColor(255, 236, 238, 242), "Fontaudio");
// General-purpose UI glyphs (cog and modal close) come from Remix Icon.
const IText kRemixIconText(UiFont::kIcon, IColor(255, 236, 238, 242), "RemixIcon", EAlign::Center, EVAlign::Middle);
// Square icon buttons use a slightly larger, explicitly centered glyph so the
// filled close-circle and cog read clearly at 26 px.
const IText kRemixIconButtonText(UiFont::kIcon, IColor(255, 242, 244, 248), "RemixIcon", EAlign::Center, EVAlign::Middle);
// Auto-level buttons sit beside a knob's value readout, so they are the
// smallest squares in the UI. The magic wand reads as "normalize this".
const IText kAutoLevelIconText(UiFont::kButton, IColor(255, 236, 238, 242), "RemixIcon", EAlign::Center, EVAlign::Middle);

// The iPlug2 default indicator arc is black, which disappears on our dark
// panels. kX1 is the knob's indicator-track color in IVStyle; we reuse it for
// the outline-only knob face so the dial reads as a light ring.
const IColor kKnobTrackColor(255, 116, 124, 140);
const IColor kKnobDotColor(255, 236, 238, 242);

const IVStyle kControlStyle = DEFAULT_STYLE.WithLabelText(kLabelText)
                                .WithValueText(WithTextEntryColors(kValueText))
                                .WithDrawShadows(false)
                                .WithColor(kX1, kKnobTrackColor);

const IVStyle kSmallControlStyle = kControlStyle
                                     .WithLabelText(IText(UiFont::kSmallLabel, EVAlign::Top,
                                                          IColor(255, 214, 219, 228)))
                                     .WithValueText(WithTextEntryColors(
                                       IText(UiFont::kSmallValue, EVAlign::Bottom, kTextEntryTextColor)));

// Project-local dial look: keep iPlug2's editable-value behavior and arc, but
// draw the knob face as an outline only and replace the radial pointer line
// with a small light dot.
class DialKnobControl final : public IVKnobControl
{
public:
  using IVKnobControl::IVKnobControl;

  // PromptUserInput() would use IControl::mText, which is not the styled value
  // readout below the dial. Open the editor with the value style directly so
  // the dark field and light text match the rest of the plugin.
  void OnMouseDown(float x, float y, const IMouseMod& mod) override
  {
    if (mStyle.showValue && mValueBounds.Contains(x, y))
    {
      IGraphics* pGraphics = GetUI();
      const IParam* pParam = GetParam(0);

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
        const IText entryText = WithTextEntryColors(mStyle.valueText).WithVAlign(EVAlign::Middle);
        pGraphics->CreateTextEntry(*this, entryText, InsetTextEntryRect(mValueBounds, 2.f, 0.f), currentText.Get(), 0);
      }
    }
    else
      IKnobControlBase::OnMouseDown(x, y, mod);

    SetDirty(false);
  }

  void DrawHandle(IGraphics& g, const IRECT& bounds) override
  {
    g.DrawEllipse(GetColor(kX1), bounds, &mBlend, mStyle.frameThickness);
  }

  void DrawPointer(IGraphics& g, float angle, float cx, float cy, float radius) override
  {
    constexpr float kDotDistanceFrac = 0.76f;
    // Scale with the knob: the small IR trims have very little inner radius,
    // where a fixed 2.5 px dot looked oversized.
    const float dotRadius = std::clamp(radius * 0.25f, 1.f, 2.5f);
    float point[2][2];
    RadialPoints(angle, cx, cy, radius * kDotDistanceFrac, radius * kDotDistanceFrac, 2, point);
    g.FillCircle(kKnobDotColor, point[0][0], point[0][1], dotRadius, &mBlend);
  }
};

// Every dial exposes an editable value readout: click the number (or right-click
// the dial) to type an exact value instead of dragging. iPlug2 calls this
// "valueIsEditable"; the flag also enables the hover highlight on the readout.
IVKnobControl* MakeEditableKnob(const IRECT& bounds, int paramIdx, const char* label, const IVStyle& style)
{
  return new DialKnobControl(bounds, paramIdx, label, style, /*valueIsEditable=*/ true);
}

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

// Standalone status uses Remix's CPU and timer glyphs followed by compact
// numbers, left aligned in the footer instead of centred in a left column.
class StatusIconsControl final : public IControl
{
public:
  StatusIconsControl(const IRECT& bounds)
  : IControl(bounds)
  , mIconText(UiFont::kIcon, IColor(255, 178, 186, 198), "RemixIcon", EAlign::Near, EVAlign::Middle)
  , mValueText(UiFont::kFlag, IColor(255, 225, 228, 234), nullptr, EAlign::Near, EVAlign::Middle)
  {
    mIgnoreMouse = true;
    mCpuText.Set("--");
    mLatencyText.Set("-- ms");
  }

  void Draw(IGraphics& g) override
  {
    constexpr float iconWidth = 18.f;
    constexpr float gap = 5.f;
    constexpr float groupGap = 7.f;
    constexpr float cpuValueWidth = 40.f;
    constexpr float latencyValueWidth = 66.f;

    const IRECT cpuIcon(mRECT.L, mRECT.T, mRECT.L + iconWidth, mRECT.B);
    const IRECT cpuValue(cpuIcon.R + gap, mRECT.T, cpuIcon.R + gap + cpuValueWidth, mRECT.B);
    const IRECT timerIcon(cpuValue.R + groupGap, mRECT.T, cpuValue.R + groupGap + iconWidth, mRECT.B);
    const IRECT timerValue(timerIcon.R + gap, mRECT.T, timerIcon.R + gap + latencyValueWidth, mRECT.B);

    g.DrawText(mIconText, ICON_RI_CPU_LINE, cpuIcon, &mBlend);
    g.DrawText(mValueText, mCpuText.Get(), cpuValue, &mBlend);
    g.DrawText(mIconText, ICON_RI_TIMER_LINE, timerIcon, &mBlend);
    g.DrawText(mValueText, mLatencyText.Get(), timerValue, &mBlend);
  }

  void SetStatus(double cpuPercent, double latencyMs)
  {
    mCpuText.SetFormatted(16, "%.0f%%", cpuPercent);
    mLatencyText.SetFormatted(24, "%.1f ms", latencyMs);
    SetDirty(false);
  }

private:
  IText mIconText;
  IText mValueText;
  WDL_String mCpuText;
  WDL_String mLatencyText;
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

// Segmented selector for the split topology. Tab labels inherit the knob value
// style (bottom-aligned for text entry), which leaves a dead band above the
// text inside each short button; use the centred flag style instead.
const IVStyle kTabStyle = kControlStyle.WithShowLabel(false)
                            .WithShowValue(false)
                            .WithValueText(kFlagText.WithVAlign(EVAlign::Middle))
                            .WithColor(kFG, kButtonOffColor)
                            .WithColor(kPR, kPostFilterColor)
                            .WithColor(kFR, kPanelBorderColor)
                            .WithDrawFrame(true)
                            .WithRoundness(0.4f);

// Two-segment mode selector: Fontaudio glyphs only, no captions.
const IVStyle kIconTabStyle = kTabStyle.WithValueText(kModeIconText);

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

const char* BlockHeaderTitle(int block, bool ampMode, int ampCountIndex, int splitMode)
{
  if (!IsBlockActive(block, ampMode, ampCountIndex, splitMode))
    return "DISABLED";

  return BlockTitle(block, ampMode, ampCountIndex, splitMode);
}

// Dialog headings reuse the panel heading so a pop-up always names the same
// block the user clicked.
WDL_String CompPopupTitle(int block, bool ampMode, int ampCountIndex, int splitMode)
{
  WDL_String title;
  title.SetFormatted(64, "%s POST COMP", BlockTitle(block, ampMode, ampCountIndex, splitMode));
  return title;
}

WDL_String NamPopupTitle(int block, bool ampMode, int ampCountIndex, int splitMode)
{
  WDL_String title;
  title.SetFormatted(64, "%s NAM SETTINGS", BlockTitle(block, ampMode, ampCountIndex, splitMode));
  return title;
}

IVStyle MakePopupStyle()
{
  return kControlStyle.WithLabelText(IText(UiFont::kSmallLabel, EVAlign::Top, IColor(255, 214, 219, 228)))
                      .WithValueText(WithTextEntryColors(IText(UiFont::kSmallValue, EVAlign::Bottom,
                                                               kTextEntryTextColor)));
}

IControl* AttachFlag(IGraphics* pGraphics, const IRECT& bounds, int paramIdx, const char* label,
                     const IColor& onColor, const char* tooltip = nullptr)
{
  auto* pFlag = new FlagButtonControl(bounds, paramIdx, label, onColor, kButtonOffColor, kFlagText);

  if (tooltip != nullptr)
    pFlag->SetTooltip(tooltip);

  pGraphics->AttachControl(pFlag);
  return pFlag;
}

// Auto-level icon button: a small square tucked into the bottom-right corner
// of a knob's cell, beside the editable dB value readout. The caller supplies
// the slot action (it owns the plugin pointer) and keeps the returned pointer
// so topology/match updates can dim it and the pending state can light it up
// while the offline measurement runs.
ActionButtonControl* AttachAutoLevelButton(IGraphics* pGraphics, int tag, const IRECT& knobCell,
                                            const char* tooltip, IActionFunction action)
{
  const IRECT button(knobCell.R - 17.f, knobCell.B - 17.f, knobCell.R - 1.f, knobCell.B - 1.f);
  auto* pButton =
    new ActionButtonControl(button, action, ICON_RI_MAGIC_FILL, kButtonOffColor, kAutoLevelIconText, false);
  pButton->SetTooltip(tooltip);
  pGraphics->AttachControl(pButton, tag);
  return pButton;
}

struct FileRowTags
{
  int prev = -1;
  int load = -1;
  int next = -1;
  int label = -1;
};

// Shared prev / load / next / status-row construction for models and IR slots.
// The three buttons share edges: the outer segments round only their outside
// corners while the center stays square, matching the split-mode selector.
void AttachFileRow(IGraphics* pGraphics, const IRECT& prevButton, const IRECT& loadButton, const IRECT& nextButton,
                   const IRECT& labelRect, const char* loadText, const char* initialLabel, const IText& buttonText,
                   IActionFunction onPrev, IActionFunction onLoad, IActionFunction onNext, const char* prevTip,
                   const char* loadTip, const char* nextTip, const FileRowTags& tags)
{
  auto* pPrev = new ActionButtonControl(prevButton, onPrev, ICON_FAU_CARET_LEFT, kButtonOffColor, kArrowText, false,
                                        ActionButtonControl::CornerStyle::Left);
  pPrev->SetTooltip(prevTip);
  pGraphics->AttachControl(pPrev, tags.prev);

  auto* pLoad = new ActionButtonControl(loadButton, onLoad, loadText, kButtonOffColor, buttonText, true,
                                        ActionButtonControl::CornerStyle::None);
  pLoad->SetTooltip(loadTip);
  pGraphics->AttachControl(pLoad, tags.load);

  auto* pNext = new ActionButtonControl(nextButton, onNext, ICON_FAU_CARET_RIGHT, kButtonOffColor, kArrowText, false,
                                        ActionButtonControl::CornerStyle::Right);
  pNext->SetTooltip(nextTip);
  pGraphics->AttachControl(pNext, tags.next);

  pGraphics->AttachControl(new ITextControl(labelRect, initialLabel, kCaptionText, kPanelColor), tags.label);
}

void AddPopupCloseButton(IContainerBase* pContainer, const IRECT& panel)
{
  auto* pClose = new ActionButtonControl(
    ModalCloseButtonRect(panel),
    [pContainer](IControl*) { pContainer->Hide(true); }, ICON_RI_CLOSE_FILL, kButtonOffColor,
    kRemixIconButtonText, false);
  pContainer->AddChildControl(pClose);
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

constexpr float kMargin = 18.f;
// One height for every button-like control in the editor: the top-row routing
// selectors, GATE, the section PRE/POST FX buttons and every footer group. The
// controls are separate IControl subclasses, so their size comes from the rect
// passed at construction - this constant is the single source of truth.
constexpr float kControlHeight = 24.f;
constexpr float kGlobalRowHeight = 176.f;
// Tall enough for the NAM block's second file row (unload/settings icons) to
// sit fully inside the panel; the 12 px gap above the footer is the budget.
constexpr float kBandsRowHeight = 242.f;
// One combined cabinet + room row replaces the old full-width IR and reverb rows.
constexpr float kCabRoomRowHeight = 212.f;
constexpr float kAmpsHeaderHeight = 28.f;
constexpr float kCabRoomHeaderHeight = 28.f;
constexpr float kFooterHeight = 32.f;
// The top preset strip sits slightly taller than the footer to fit the name.
constexpr float kPresetHeaderHeight = 42.f;
constexpr float kFooterSidePadding = 10.f;
constexpr float kFooterStatusWidth = 166.f;
// Centre the shared kControlHeight controls inside the footer strip.
constexpr float kFooterButtonInset = (kFooterHeight - kControlHeight) * 0.5f;
// State v3 uses shrunk param block; runtime param count remains kNumParams.




IRECT ColumnRect(const IRECT& area, int column, int numColumns, float gap)
{
  const float width = (area.W() - gap * (numColumns - 1)) / numColumns;
  const float left = area.L + column * (width + gap);
  return IRECT(left, area.T, left + width, area.B);
}

IRECT SmallKnobCell(const IRECT& area, int column, int total)
{
  return ColumnRect(area, column, total, 6.f).GetPadded(-2.f);
}

// Keeps a variable number of mix knobs inside the fixed three-slot mix area.
// With three visible knobs this matches SmallKnobCell(); with two, the pair is
// centred around the same point the single global MIX knob occupies.
IRECT CenteredSmallKnobCell(const IRECT& area, int index, int visible, int slots)
{
  constexpr float gap = 6.f;
  const float slotWidth = (area.W() - gap * (slots - 1)) / slots;
  const float groupWidth = visible * slotWidth + gap * (visible - 1);
  const float left = area.L + (area.W() - groupWidth) * 0.5f + index * (slotWidth + gap);
  return IRECT(left, area.T, left + slotWidth, area.B).GetPadded(-2.f);
}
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

    pGraphics->AttachCornerResizer(EUIResizerMode::Scale, false);
    pGraphics->AttachPanelBackground(kBackgroundColor);
    // Use iPlug's drawn text entry instead of the native Windows EDIT overlay.
    // The native control paints white before IGraphics stores the styled colors
    // and never invalidates itself, so dark fields can stay white with white
    // text. The drawn control respects the colors passed to CreateTextEntry().
    pGraphics->AttachTextEntryControl();

    // Modals get keyboard handling: Escape dismisses the topmost one, Return
    // runs its default action (save / rename / create).
    pGraphics->SetKeyHandlerFunc([this](const IKeyPress& key, bool isUp) {
      return HandleEditorKey(key.VK, isUp);
    });
    // IText styles with no explicit font use DEFAULT_FONT. Register the bundled
    // UI face under that ID before any control is attached.
    // IBM Plex Sans Medium is the app-wide UI font: open counters, clear
    // letterforms and a medium stem weight stay readable at a distance.
    // Space Grotesk still renders the wordmark; Space Mono remains registered
    // for numeric/tabular readouts.
    pGraphics->LoadFont(DEFAULT_FONT, IBMPLEXSANS_FN);
    pGraphics->LoadFont("IBMPlexSans", IBMPLEXSANS_FN);
    pGraphics->LoadFont("SpaceGrotesk", SPACEGROTESK_FN);
    pGraphics->LoadFont("SpaceMono", SPACEMONO_FN);
    pGraphics->LoadFont("Fontaudio", FONTAUDIO_FN);
    pGraphics->LoadFont("RemixIcon", REMIXICON_FN);

    const IRECT bounds = pGraphics->GetBounds();
    const IRECT inner = bounds.GetPadded(-kMargin);
    const int initialSplitMode =
      std::clamp(static_cast<int>(std::lround(GetParam(kSplitMode)->Value())), 0, 2);
    const bool initialAmpMode = GetParam(kAmpModeEnabled)->Value() > 0.5;
    const int initialAmpCount =
      std::clamp(static_cast<int>(std::lround(GetParam(kAmpCount)->Value())), 0, 2);

    // A full-width header strip replaces the old main heading. It uses the
    // footer's dark separation treatment, with the divider along its bottom.
    const IRECT presetHeader(bounds.L, bounds.T, bounds.R, bounds.T + kPresetHeaderHeight);
    pGraphics->AttachControl(
      new HeaderBackgroundControl(presetHeader, kFooterBackgroundColor, kFooterBorderColor));

    // Previous / name / next are one segmented group centred on the editor.
    // Every element in the header is centred on the strip's mid-line and uses
    // the shared control height, so the brand, buttons and settings icon line
    // up with the preset selector regardless of the font size.
    const float headerMidY = presetHeader.MH();
    const float stripTop = headerMidY - kControlHeight * 0.5f;
    const float stripBottom = headerMidY + kControlHeight * 0.5f;

    // Brand lockup pinned to the left edge. The preset group stays centred, so
    // the two never collide.
    const IRECT brandBounds(bounds.L + kFooterSidePadding, stripTop,
                            bounds.L + kFooterSidePadding + 210.f, stripBottom);
    pGraphics->AttachControl(new BrandHeaderControl(brandBounds, pGraphics->LoadBitmap(DROPBEAR_LOGO_FN),
                                                    kBrandText, kBrandName));

    const float nameWidth = 280.f;
    const float navWidth = PresetNavControl::kArrowWidth * 2.f + nameWidth;
    const float navLeft = bounds.MW() - navWidth * 0.5f;
    const IRECT presetNav(navLeft, stripTop, navLeft + navWidth, stripBottom);
    // Square icon buttons, centred on the same mid-line as the preset group.
    constexpr float iconSize = 20.f;
    const float iconTop = headerMidY - iconSize * 0.5f;
    const float iconBottom = iconTop + iconSize;

    // New / Save / Save As hug the left of the centred selector, mirroring the
    // 10 px gutter and 3 px spacing of Reset / Rename / Trash on its right.
    const float leftIconsWidth = iconSize * 3.f + 3.f * 2.f;
    const float leftIconsLeft = presetNav.L - 10.f - leftIconsWidth;
    const IRECT presetNew(leftIconsLeft, iconTop, leftIconsLeft + iconSize, iconBottom);
    const IRECT presetSave(presetNew.R + 3.f, iconTop, presetNew.R + 3.f + iconSize, iconBottom);
    const IRECT presetCopy(presetSave.R + 3.f, iconTop, presetSave.R + 3.f + iconSize, iconBottom);

    const IRECT presetReset(presetNav.R + 10.f, iconTop, presetNav.R + 10.f + iconSize, iconBottom);
    const IRECT presetRename(presetReset.R + 3.f, iconTop, presetReset.R + 3.f + iconSize, iconBottom);
    const IRECT presetDelete(presetRename.R + 3.f, iconTop, presetRename.R + 3.f + iconSize, iconBottom);

    auto* pPresetNew = new PresetIconButtonControl(presetNew, [this](IControl*) { StartNewPreset(); },
                                                    PresetIcon::NewPreset);
    pPresetNew->SetTooltip("New: reset to defaults and start an unnamed preset");
    pGraphics->AttachControl(pPresetNew, kCtrlPresetNew);

    auto* pPresetSave = new PresetIconButtonControl(presetSave, [this](IControl*) { SaveCurrentPreset(); },
                                                     PresetIcon::Save);
    pPresetSave->SetTooltip("Save: overwrite the loaded preset, or name a new one");
    pGraphics->AttachControl(pPresetSave, kCtrlPresetSave);

    auto* pPresetCopy = new PresetIconButtonControl(presetCopy, [this](IControl*) { OpenSaveCopyPopup(false); },
                                                     PresetIcon::Copy);
    pPresetCopy->SetTooltip("Save as: store the current settings under a new name or folder, then switch to it");
    pGraphics->AttachControl(pPresetCopy, kCtrlPresetCopy);

    auto* pPresetReset = new PresetIconButtonControl(presetReset, [this](IControl*) { ResetCurrentPreset(); },
                                                      PresetIcon::Reset);
    pPresetReset->SetTooltip("Reset: discard unsaved changes and reload the saved preset");
    pGraphics->AttachControl(pPresetReset, kCtrlPresetReset);

    auto* pPresetRename = new PresetIconButtonControl(presetRename, [this](IControl*) { RenameCurrentPreset(); },
                                                       PresetIcon::Rename);
    pPresetRename->SetTooltip("Rename the loaded preset");
    pGraphics->AttachControl(pPresetRename, kCtrlPresetRenameButton);

    auto* pPresetDelete = new PresetIconButtonControl(presetDelete, [this](IControl*) { DeleteCurrentPreset(); },
                                                       PresetIcon::Trash);
    pPresetDelete->SetTooltip("Delete the loaded preset");
    pGraphics->AttachControl(pPresetDelete, kCtrlPresetDelete);

#if defined(APP_API) && defined(OS_WIN)
    // Standalone audio settings live at the far right of the header, using the
    // same borderless Remix glyph styling as the preset actions. The preset
    // group stays centred because this button is anchored to the header edge.
    const IRECT appSettings(presetHeader.R - kFooterSidePadding - iconSize, iconTop,
                            presetHeader.R - kFooterSidePadding, iconBottom);
    auto* pAppSettings = new PresetIconButtonControl(appSettings, [this](IControl*) { OpenStandaloneAudioSettings(); },
                                                     PresetIcon::Settings);
    pAppSettings->SetTooltip("Open audio settings (ASIO device, buffer size, sample rate)");
    pGraphics->AttachControl(pAppSettings, kCtrlAppSettings);
#endif

    mPresetNavControl =
      new PresetNavControl(presetNav, [this](IControl*) { StepPreset(-1); }, [this](IControl*) { OpenPresetManager(); },
                           [this](IControl*) { StepPreset(1); },
                           IText(UiFont::kLabel, kPresetPrimaryTextColor, nullptr, EAlign::Center, EVAlign::Middle),
                           kArrowText.WithSize(UiFont::kArrowCompact));
    mPresetNavControl->SetTooltip("Previous / preset name / next. Click the name to browse and load a preset.");
    pGraphics->AttachControl(mPresetNavControl, kCtrlPresetName);

    // Global settings now live in a dedicated footer below the CAB/ROOM row.

    // Every section opens with a caption strip; GLOBAL matches AMPS / BANDS and
    // the CAB / ROOM captions below so the top row belongs to the same family.
    const IText sectionCaption(UiFont::kFlag, kPresetSecondaryTextColor, nullptr, EAlign::Near, EVAlign::Middle);
    const IRECT globalHeaderArea(inner.L, presetHeader.B + 8.f, inner.R,
                                 presetHeader.B + 8.f + kAmpsHeaderHeight);
    IRECT globalCaptionMeasure;
    pGraphics->MeasureText(sectionCaption, "GLOBAL", globalCaptionMeasure);
    const float globalCaptionRight = globalHeaderArea.L + 2.f + globalCaptionMeasure.W() + 4.f;
    pGraphics->AttachControl(new ITextControl(
      IRECT(globalHeaderArea.L + 2.f, globalHeaderArea.T, globalCaptionRight, globalHeaderArea.B), "GLOBAL",
      sectionCaption, COLOR_TRANSPARENT));

    // ---------------------------------------------------------------------
    // Global row: input meter, main knobs, output meter
    // ---------------------------------------------------------------------
    const IRECT globalRow(inner.L, globalHeaderArea.B + 4.f, inner.R, globalHeaderArea.B + 4.f + kGlobalRowHeight);
    const float meterWidth = 54.f;
    // Meters run down to the same baseline as the gate/routing buttons.
    const float topButtonBottom = globalRow.B - 10.f;
    const float meterHeight = topButtonBottom - globalRow.T;
    const float knobAreaHeight = meterHeight - 34.f;
    constexpr float kBottomButtonHeight = kControlHeight;
    const IVStyle meterStyle = kControlStyle.WithShowLabel(true).WithShowValue(false);

    // Leave a gutter beside each meter for its dB scale numbers.
    const IRECT inputMeterArea(globalRow.L, globalRow.T,
                               globalRow.L + kMeterScaleWidth + meterWidth, globalRow.T + meterHeight);
    const IRECT outputMeterArea(globalRow.R - kMeterScaleWidth - meterWidth, globalRow.T,
                                globalRow.R, globalRow.T + meterHeight);

    auto* pInputMeter = new GainMeterControl(inputMeterArea, "IN", meterStyle, MeterScaleSide::Left);
    pInputMeter->SetTooltip("Signal sent to the models: after the gate and the global INPUT knob. The red strip and "
                            "per-channel LED latch peaks at or above 0 dBFS for 1.5 s.");
    pGraphics->AttachControl(pInputMeter, kCtrlInputMeter);

    auto* pOutputMeter = new GainMeterControl(outputMeterArea, "OUT", meterStyle, MeterScaleSide::Right);
    pOutputMeter->SetTooltip("Final level after OUTPUT gain and reverb. The red strip and per-channel LED latch "
                             "peaks at or above 0 dBFS for 1.5 s.");
    pGraphics->AttachControl(pOutputMeter, kCtrlOutputMeter);

    const IRECT knobArea(inputMeterArea.R + 18.f, globalRow.T, outputMeterArea.L - 18.f,
                         globalRow.T + knobAreaHeight);
    const int globalParams[5] = {kInputGain, kGateThreshold, kLowSplit, kHighSplit, kOutputGain};
    const char* globalLabels[5] = {"INPUT", "GATE", "LOW SPLIT", "HIGH SPLIT", "OUTPUT"};

    for (int i = 0; i < 5; i++)
    {
      const IRECT cell = ColumnRect(knobArea, i, 5, 12.f);
      auto* pKnob = MakeEditableKnob(cell, globalParams[i], globalLabels[i], kControlStyle);

      if (globalParams[i] == kInputGain)
        pKnob->SetTooltip("Global gain after the gate and before the splitter, -48 to +48 dB with 0 dB centred. Use "
                          "this for general gain staging.");
      else if (globalParams[i] == kGateThreshold)
        pKnob->SetTooltip("Gate opens above this raw input level, before INPUT gain. The other gate values are in the "
                          "settings popup behind the GATE button below.");
      else if (globalParams[i] == kOutputGain)
        pKnob->SetTooltip("Final output trim, -48 to +48 dB with 0 dB centred. Applied before the reverb stage.");

      pGraphics->AttachControl(pKnob);
    }

    mAutoLevelButtons[kAutoSlotMasterOut] = AttachAutoLevelButton(
      pGraphics, kCtrlAutoOutput, ColumnRect(knobArea, 4, 5, 12.f),
      "Auto level: measures the whole chain offline and sets OUTPUT so the final level matches what is entering "
      "right after the INPUT knob - roughly the same dBFS on the OUT meter as on the IN meter. The measurement "
      "assumes your input peaks around the -12 dBFS target the IN meter highlights. Drive, models, NAM EQ, "
      "compressors, IRs, widening and the reverb are all included; the gate sits before INPUT and is not "
      "measured. The button lights up while the background measurement runs.",
      [this](IControl*) { RequestAutoLevel(kAutoSlotMasterOut); });

    const IRECT gateCell = ColumnRect(knobArea, 1, 5, 12.f);
    const float toggleBottom = topButtonBottom;
    const float toggleTop = toggleBottom - kBottomButtonHeight;

    auto* pGate = new SplitButtonControl(
      IRECT(gateCell.MW() - 48.f, toggleTop, gateCell.MW() + 48.f, toggleBottom), kGateEnable, "GATE",
      kGateColor, kButtonOffColor, kFlagText, kRemixIconText, [this](IControl*) { OpenGatePopup(); });
    pGate->SetTooltip("Click the left side to enable/disable the gate; once enabled, click the pencil to edit attack, "
                      "release, detector release, hold and hysteresis");
    pGraphics->AttachControl(pGate, kCtrlGateSettings);

    // Routing toggles share the button row under the knobs. Input stereo keeps
    // L/R separate through the whole chain; output stereo writes L/R to the two
    // outputs. Mono input is duplicated, so mono-in/stereo-out still works.
    const IRECT inputCell = ColumnRect(knobArea, 0, 5, 12.f);
    const IRECT outputCell = ColumnRect(knobArea, 4, 5, 12.f);

    // The input toggle shares the output control's height, radius and text/icon
    // styles so the two routing families read as one consistent group.
    auto* pInputMode = new ModeToggleControl(
      IRECT(inputCell.MW() - 37.f, toggleTop, inputCell.MW() + 37.f, toggleBottom), kInputStereoMode, ICON_FAU_MONO,
      ICON_FAU_STEREO, "MONO", "STEREO", kPostFilterColor, kButtonOffColor, kFlagText, kModeIconText);
    pInputMode->SetTooltip("MONO: average connected inputs and run one DSP chain (default). STEREO: process left and "
                           "right independently; a mono source is duplicated to both sides.");
    pGraphics->AttachControl(pInputMode, kCtrlInputMode);

    // OUTPUT, widening and its delay are one split button, like GATE + cog.
    // The three segments stay linked to their own parameters, so host
    // automation and state keep the same tags as before.
    mOutputWidenControl = new OutputWidenSplitControl(
      IRECT(outputCell.MW() - 70.f, toggleTop, outputCell.MW() + 70.f, toggleBottom), kOutputStereoMode, kWidenEnable,
      kWidenDelayMs, kFlagText, kModeIconText, kRemixIconText, ICON_FAU_MONO, ICON_FAU_STEREO,
      ICON_RI_EXPAND_WIDTH_LINE, kPrimaryAccentColor, kButtonOffColor);
    mOutputWidenControl->SetTooltip(
      "Left: MONO downmixes to one signal copied to every output; STEREO sends the processed L/R sides to outputs 1 "
      "and 2 (a single output receives their average). Middle: enable mono-input widening before the shared IRs. "
      "Right: click to type a 5-15 ms delay with the suffix shown for you; it uses the blue accent while widening "
      "is active.");
    pGraphics->AttachControl(mOutputWidenControl, kCtrlOutputMode);

    // The AMP/SPLIT and 1/2/3 selectors are back in the top control band,
    // under the crossover knobs where they originally lived.
    const IRECT lowSplitCell = ColumnRect(knobArea, 2, 5, 12.f);
    const IRECT highSplitCell = ColumnRect(knobArea, 3, 5, 12.f);
    const IRECT modeRect(lowSplitCell.L + 4.f, toggleTop, lowSplitCell.L + 56.f, toggleBottom);

    mAmpModeControl = new AmpModeTabSwitchControl(
      modeRect, kAmpModeEnabled, {ICON_FAU_DUPLICATE, ICON_FAU_FILTER_LOWPASS}, "", kIconTabStyle);
    mAmpModeControl->SetTooltip(
      "Left: AMP, full-range parallel amps. Right: SPLIT, the crossover-driven LOW/MID/HIGH topology. "
      "Multi-amp paths are folded into stereo outputs.");
    pGraphics->AttachControl(mAmpModeControl);

    const IRECT countRect(modeRect.R + 6.f, toggleTop, highSplitCell.R - 4.f, toggleBottom);

    mSplitModeControl = new OuterRoundedTabSwitchControl(
      countRect, kSplitMode, {"1 BAND", "2 BANDS", "3 BANDS"}, "", kTabStyle);
    mSplitModeControl->SetTooltip("SPLIT mode: 1 band is full range, 2 bands are low / mid+high, 3 bands are "
                                  "low / mid / high");
    mSplitModeControl->Hide(initialAmpMode);
    pGraphics->AttachControl(mSplitModeControl);

    mAmpCountControl =
      new OuterRoundedTabSwitchControl(countRect, kAmpCount, {"1 AMP", "2 AMPS", "3 AMPS"}, "", kTabStyle);
    mAmpCountControl->SetTooltip("AMP mode: route full range to one, two or three parallel NAM blocks. Two amps use "
                                 "left/right outputs; three amps fold the centre into both.");
    mAmpCountControl->Hide(!initialAmpMode);
    pGraphics->AttachControl(mAmpCountControl);

    // ---------------------------------------------------------------------
    // Band panels
    // ---------------------------------------------------------------------
    const IRECT ampsHeaderArea(inner.L, globalRow.B + 8.f, inner.R, globalRow.B + 8.f + kAmpsHeaderHeight);
    const IRECT bandsArea(inner.L, ampsHeaderArea.B + 4.f, inner.R, ampsHeaderArea.B + 4.f + kBandsRowHeight);
    const IRECT cabRoomHeaderArea(inner.L, bandsArea.B + 8.f, inner.R,
                                  bandsArea.B + 8.f + kCabRoomHeaderHeight);
    const IRECT cabRoomRow(inner.L, cabRoomHeaderArea.B + 4.f, inner.R,
                           cabRoomHeaderArea.B + 4.f + kCabRoomRowHeight);

    // CAB (2/3) and ROOM (1/3) panels. Defined here so the header captions can
    // line up with their sections.
    const float cabRoomGap = 12.f;
    const float cabWidth = (cabRoomRow.W() - cabRoomGap) * (2.f / 3.f);
    const IRECT cabPanel(cabRoomRow.L, cabRoomRow.T, cabRoomRow.L + cabWidth, cabRoomRow.B);
    const IRECT roomPanel(cabPanel.R + cabRoomGap, cabRoomRow.T, cabRoomRow.R, cabRoomRow.B);

    // Labelled section strips. PRE FX / POST FX sit immediately after the
    // AMPS / BANDS caption and use the shared control height; CABS and ROOM
    // each caption their own panel below.
    IRECT ampsCaptionMeasure;
    IRECT cabCaptionMeasure;
    IRECT roomCaptionMeasure;
    pGraphics->MeasureText(sectionCaption, "AMPS / BANDS", ampsCaptionMeasure);
    pGraphics->MeasureText(sectionCaption, "CABS", cabCaptionMeasure);
    pGraphics->MeasureText(sectionCaption, "ROOM", roomCaptionMeasure);

    const float ampsCaptionRight = ampsHeaderArea.L + 2.f + ampsCaptionMeasure.W() + 4.f;
    const float cabCaptionRight = cabRoomHeaderArea.L + 2.f + cabCaptionMeasure.W() + 4.f;
    const float roomCaptionRight = roomPanel.L + 2.f + roomCaptionMeasure.W() + 4.f;
    pGraphics->AttachControl(new ITextControl(
      IRECT(ampsHeaderArea.L + 2.f, ampsHeaderArea.T, ampsCaptionRight, ampsHeaderArea.B),
      "AMPS / BANDS", sectionCaption, COLOR_TRANSPARENT));
    pGraphics->AttachControl(new ITextControl(
      IRECT(cabRoomHeaderArea.L + 2.f, cabRoomHeaderArea.T, cabCaptionRight, cabRoomHeaderArea.B),
      "CABS", sectionCaption, COLOR_TRANSPARENT));
    pGraphics->AttachControl(new ITextControl(
      IRECT(roomPanel.L + 2.f, cabRoomHeaderArea.T, roomCaptionRight, cabRoomHeaderArea.B),
      "ROOM", sectionCaption, COLOR_TRANSPARENT));

    constexpr float kSectionFxWidth = 96.f;
    constexpr float kSectionFxGap = 6.f;
    const float sectionButtonInset = (kAmpsHeaderHeight - kControlHeight) * 0.5f;
    const float preFxLeft = ampsCaptionRight + 12.f;
    const IRECT preFxRect(preFxLeft, ampsHeaderArea.T + sectionButtonInset,
                          preFxLeft + kSectionFxWidth, ampsHeaderArea.T + sectionButtonInset + kControlHeight);
    // POST FX sits directly to the right of PRE FX so both global loops read as
    // one group, instead of being split across the AMPS and CAB/ROOM headers.
    const IRECT postFxRect(preFxRect.R + kSectionFxGap, preFxRect.T,
                           preFxRect.R + kSectionFxGap + kSectionFxWidth, preFxRect.B);

    auto* pGPre = new SplitButtonControl(
      preFxRect, -1, "PRE FX", kPostFilterColor, kButtonOffColor, kFlagText, kRemixIconText,
      [this](IControl*) {
        if (!FxChainFor(FxChainScope::GlobalPre, 0).enabled) return;
        OpenGlobalPreFxPopup();
      },
      [this](IControl* ctrl) {
        const bool en = ToggleFxChainEnabled(FxChainScope::GlobalPre, 0);
        if (auto* sb = dynamic_cast<SplitButtonControl*>(ctrl)) sb->SetOn(en);
      });
    pGPre->SetOn(mFxDescriptions.globalPre[0].enabled);
    pGPre->SetTooltip("Click left to toggle the global Pre FX chain; the pencil opens the pedal board when enabled");
    pGraphics->AttachControl(pGPre);
    mGlobalPreFxButton = pGPre;

    auto* pGPost = new SplitButtonControl(
      postFxRect, -1, "POST FX", kCompColor, kButtonOffColor, kFlagText, kRemixIconText,
      [this](IControl*) {
        if (!FxChainFor(FxChainScope::GlobalPost, 0).enabled) return;
        OpenGlobalPostFxPopup();
      },
      [this](IControl* ctrl) {
        const bool en = ToggleFxChainEnabled(FxChainScope::GlobalPost, 0);
        if (auto* sb = dynamic_cast<SplitButtonControl*>(ctrl)) sb->SetOn(en);
      });
    pGPost->SetOn(mFxDescriptions.globalPost[0].enabled);
    pGPost->SetTooltip("Click left to toggle the global Post FX chain (wet-only); the pencil opens the pedal board when enabled");
    pGraphics->AttachControl(pGPost);
    mGlobalPostFxButton = pGPost;

    // Band split method and band limit belong with the AMPS / BANDS section
    // (they shape the bands), not in the footer.
    {
      const char* const methodLabels[] = {"BW2", "LR2", "LR4"};
      const float splitLabelWidth = FooterLabelWidth(*pGraphics, kFlagText, "BAND SPLIT");
      const float splitStripWidth = FooterSegmentWidth(*pGraphics, kFlagText, methodLabels, 3) * 3.f;
      const IRECT headerSplit(postFxRect.R + 12.f, preFxRect.T,
                              postFxRect.R + 12.f + splitLabelWidth + splitStripWidth, preFxRect.B);
      constexpr float kHeaderBandLimitWidth = 92.f;
      const IRECT headerBandLimit(headerSplit.R + 8.f, preFxRect.T,
                                  headerSplit.R + 8.f + kHeaderBandLimitWidth, preFxRect.B);

      auto* pSplitMethod =
        new FooterSplitMethodControl(headerSplit, kCrossoverAlign, methodLabels, kFlagText, kPostFilterColor,
                                     kButtonOffColor);
      pSplitMethod->SetTooltip(
        "BAND SPLIT chooses the crossover alignment: BW2 (12 dB/oct, +3 dB at the split), LR2 (12 dB/oct, flat sum "
        "when the high side is inverted) or LR4 (the original 24 dB/oct flat split, and the default). Disabled in AMP "
        "mode, where every block is full range.");
      pGraphics->AttachControl(pSplitMethod, kCtrlFooterSplitMethod);

      auto* pBandLimit =
        new FlagButtonControl(headerBandLimit, kPostFilter, "BAND LIMIT", kPostFilterColor, kButtonOffColor, kFlagText);
      pBandLimit->SetTooltip(
        "BAND LIMIT re-applies each band's crossover after its model. Disabled in AMP mode, where every block is full "
        "range.");
      pGraphics->AttachControl(pBandLimit);

      // NAM MODE is one global switch, so it lives with the other global band
      // controls in this header instead of the footer.
      const char* const namSizeLabels[] = {"FULL", "LITE"};
      const float namLabelWidth = FooterLabelWidth(*pGraphics, kFlagText, "NAM MODE");
      const float namStripWidth = FooterSegmentWidth(*pGraphics, kFlagText, namSizeLabels, 2) * 2.f;
      const IRECT namSizeGroup(headerBandLimit.R + 12.f, preFxRect.T,
                               headerBandLimit.R + 12.f + namLabelWidth + namStripWidth, preFxRect.B);

      pGraphics->AttachControl(new ITextControl(
        IRECT(namSizeGroup.L, namSizeGroup.T, namSizeGroup.L + namLabelWidth, namSizeGroup.B), "NAM MODE",
        kFlagText.WithAlign(EAlign::Near).WithFGColor(COLOR_WHITE), COLOR_TRANSPARENT));

      auto* pNamSize = new OuterRoundedTabSwitchControl(
        IRECT(namSizeGroup.L + namLabelWidth, namSizeGroup.T, namSizeGroup.R, namSizeGroup.B), kNamLite,
        {"FULL", "LITE"}, "", kTabStyle);
      pNamSize->SetTooltip("Global NAM model size. FULL keeps the complete model; LITE uses NAM slimming on models "
                           "that support it and re-runs gain matching. Applies to all three blocks.");
      pGraphics->AttachControl(pNamSize);
    }

    for (int b = 0; b < kNumBands; b++)
    {
      // Keep the band/amp panels flush with the shared IR row horizontally;
      // only the vertical inset remains, so inner control spacing is unchanged.
      const IRECT panel = ColumnRect(bandsArea, b, 3, 14.f).GetPadded(0.f, -4.f, 0.f, -4.f);

      pGraphics->AttachControl(new RoundedPanelControl(panel, kPanelColor, kPanelBorderColor));

      const IRECT header(panel.L + 8.f, panel.T + 6.f, panel.R - 8.f, panel.T + 38.f);
      const bool initialActive = IsBlockActive(b, initialAmpMode, initialAmpCount, initialSplitMode);
      const IText headerText = initialActive ? kHeaderText : kHeaderText.WithFGColor(kDisabledHeaderColor);
      const IColor headerBackground = initialActive ? kBandColors[b] : kDisabledHeaderBackgroundColor;
      pGraphics->AttachControl(
        new BandHeaderControl(header, BlockHeaderTitle(b, initialAmpMode, initialAmpCount, initialSplitMode),
                              headerText, headerBackground),
        kBandHeaderTags[b]);

      const IRECT content(panel.L + 8.f, header.B + 2.f, panel.R - 8.f, panel.B - 8.f);

      // Drive and level knobs on the left, flag buttons in a column on the right.
      // Knobs keep their generous height but leave room for two file-control rows.
      const float knobHeight = 112.f;
      const IRECT knobRect(content.L, content.T, content.R - 96.f, content.T + knobHeight);
      const IRECT driveKnob(knobRect.L, knobRect.T, knobRect.MW() - 4.f, knobRect.B);
      const IRECT levelKnob(knobRect.MW() + 4.f, knobRect.T, knobRect.R, knobRect.B);

      auto* pDrive = MakeEditableKnob(driveKnob, kDriveParams[b], "DRIVE", kControlStyle);
      pDrive->SetTooltip("Gain into this band's NAM model. NAM Gain Match is measured before this gain.");
      pGraphics->AttachControl(pDrive);

      auto* pLevel = MakeEditableKnob(levelKnob, kLevelParams[b], "OUT", kControlStyle);
      pLevel->SetTooltip("This band's contribution level, applied just before the bands are summed");
      pGraphics->AttachControl(pLevel);

      mAutoLevelButtons[b] = AttachAutoLevelButton(
        pGraphics, kBandAutoLevelTags[b], levelKnob,
        "Auto level: re-measures this block offline and sets OUT LEVEL to the exact value that restores the block's "
        "default volume - Drive 0 dB, flat NAM EQ, POST COMP off. Unchanged settings snap the dial to 0.0 dB; "
        "tweaks that made the block louder land it at a negative value. The button lights up while the background "
        "measurement runs.",
        [this, b](IControl*) { RequestAutoLevel(b); });

      // Five stacked controls (3 flags + PRE/POST FX) define the column height;
      // the file rows below start after it.
      const IRECT flagColumn(content.R - 88.f, content.T, content.R, content.T + 128.f);
      const float flagHeight = kControlHeight;
      const float flagGap = 2.f;
      const int flagParams[3] = {kMuteParams[b], kSoloParams[b], kIRBypassParams[b]};
      const char* flagLabels[3] = {"MUTE", "SOLO", "BYPASS IR"};
      const IColor flagColors[3] = {kMuteColor, kSoloColor, kBypassIRColor};

      for (int f = 0; f < 3; f++)
      {
        const float top = flagColumn.T + static_cast<float>(f) * (flagHeight + flagGap);
        AttachFlag(pGraphics, IRECT(flagColumn.L, top, flagColumn.R, top + flagHeight), flagParams[f], flagLabels[f],
                   flagColors[f], f == 2 ? "Bypass the shared IR for this band" : nullptr);
      }

      const IText fxLabelText = kFlagText;
      const IText fxIconText = kRemixIconText;
      const float preTop = flagColumn.T + 3.f * (flagHeight + flagGap);
      const float postTop = preTop + flagHeight + flagGap;
      auto* pPreFx = new SplitButtonControl(
        IRECT(flagColumn.L, preTop, flagColumn.R, preTop + flagHeight), -1,
        "PRE FX", kPostFilterColor, kButtonOffColor, fxLabelText, fxIconText,
        [this, b](IControl*) {
          if (!FxChainFor(FxChainScope::BlockPre, b).enabled) return;
          OpenBlockPreFxPopup(b);
        },
        [this, b](IControl* ctrl) {
          const bool en = ToggleFxChainEnabled(FxChainScope::BlockPre, b);
          if (auto* sb = dynamic_cast<SplitButtonControl*>(ctrl)) sb->SetOn(en);
        });
      pPreFx->SetOn(mFxDescriptions.blockPre[b][0].enabled);
      pPreFx->SetTooltip("Click left side to toggle Pre FX chain; pencil opens editor");
      pGraphics->AttachControl(pPreFx);
      mBlockPreFxButtons[b] = pPreFx;
      auto* pPostFx = new SplitButtonControl(
        IRECT(flagColumn.L, postTop, flagColumn.R, postTop + flagHeight), -1,
        "POST FX", kCompColor, kButtonOffColor, fxLabelText, fxIconText,
        [this, b](IControl* ctrl) {
          if (!FxChainFor(FxChainScope::BlockPost, b).enabled) return;
          OpenBlockPostFxPopup(b);
        },
        [this, b](IControl* ctrl) {
          const bool en = ToggleFxChainEnabled(FxChainScope::BlockPost, b);
          if (auto* sb = dynamic_cast<SplitButtonControl*>(ctrl)) sb->SetOn(en);
        });
      pPostFx->SetOn(mFxDescriptions.blockPost[b][0].enabled);
      pPostFx->SetTooltip("Click left side to toggle Post FX chain; pencil opens editor when enabled");
      pGraphics->AttachControl(pPostFx);
      mBlockPostFxButtons[b] = pPostFx;

      const float stepWidth = 26.f;
      const float iconWidth = 26.f;
      const float buttonGap = 4.f;
      // File controls start below the whole flag column (which is taller than
      // the knob row) and use the full block width.
      const float fileTop = content.T + 130.f;
      const IRECT prevButton(content.L, fileTop, content.L + stepWidth, fileTop + 26.f);
      const IRECT nextButton(content.R - stepWidth, fileTop, content.R, fileTop + kControlHeight);
      const IRECT modelButton(prevButton.R, fileTop, nextButton.L, fileTop + kControlHeight);

      // Row 2 holds the unload/settings icons on the right and the status
      // caption centred under the load button.
      const float y2 = fileTop + kControlHeight + buttonGap;
      const IRECT settingsButton(content.R - iconWidth, y2, content.R, y2 + kControlHeight);
      const IRECT unloadButton(settingsButton.L - buttonGap - iconWidth, y2, settingsButton.L - buttonGap,
                               y2 + kControlHeight);
      const IRECT modelLabel(modelButton.L, y2, modelButton.R, y2 + 16.f);

      AttachFileRow(pGraphics, prevButton, modelButton, nextButton, modelLabel, "LOAD NAM MODEL", "No model loaded",
                    kModelButtonText, [this, b](IControl*) { StepModel(b, -1); },
                    [this, b](IControl*) { LoadFile(b); }, [this, b](IControl*) { StepModel(b, 1); },
                    "Load the previous .nam file in this model's folder",
                    "Click to load a .nam model; the loaded model's filename is shown here",
                    "Load the next .nam file in this model's folder",
                    FileRowTags{kStepTags[b][0], kLoadTags[b], kStepTags[b][1], kModelLabelTags[b]});

      auto* pSettings = new ActionButtonControl(settingsButton, [this, b](IControl*) { OpenNamPopup(b); },
                                                ICON_RI_SETTINGS_3_FILL, kButtonOffColor, kRemixIconButtonText, false, ActionButtonControl::CornerStyle::None);
      pSettings->SetTooltip("Open this model's settings: the three tone EQ bands. Model size FULL/LITE is in the "
                            "AMPS/BANDS header.");
      auto* pUnload = new ActionButtonControl(unloadButton, [this, b](IControl*) { ClearModel(b); },
                                              ICON_RI_DELETE_BIN_LINE, kButtonOffColor, kRemixIconButtonText, false,
                                              ActionButtonControl::CornerStyle::None);
      pUnload->SetTooltip("Unload the NAM model in this slot");
      pGraphics->AttachControl(pUnload, kNamUnloadTags[b]);

      pGraphics->AttachControl(pSettings, kNamSettingsTags[b]);
    }

    // ---------------------------------------------------------------------
    // CAB + ROOM: cabinet IRs (2/3) beside the final reverb (1/3); the panel
    // rects are defined with the header captions above.
    // ---------------------------------------------------------------------
    pGraphics->AttachControl(new RoundedPanelControl(cabPanel, kPanelColor, kPanelBorderColor));
    pGraphics->AttachControl(new RoundedPanelControl(roomPanel, kPanelColor, kPanelBorderColor));

    // CAB: three full-size dials on the left, two stacked IR loaders on the right.
    const IRECT cabInner = cabPanel.GetPadded(-10.f);
    const IRECT cabDialArea(cabInner.L, cabInner.T + 6.f, cabInner.L + 320.f, cabInner.B - 6.f);
    // IR IN / IR OUT stack vertically in the first third, leaving two thirds
    // for the A/B mix controls (which are squeezed in stereo / 3-amp routing).
    const float irColW = (cabDialArea.W() - 12.f) / 3.f;
    const float irHalfH = cabDialArea.H() * 0.5f;
    const IRECT irInCell(cabDialArea.L, cabDialArea.T, cabDialArea.L + irColW, cabDialArea.T + irHalfH - 3.f);
    const IRECT irOutCell(cabDialArea.L, cabDialArea.T + irHalfH + 3.f, cabDialArea.L + irColW, cabDialArea.B);
    const IRECT mixSpan(cabDialArea.L + irColW + 12.f, cabDialArea.T, cabDialArea.R, cabDialArea.B);

    pGraphics->AttachControl(MakeEditableKnob(irInCell, kSharedIRIn, "IR IN", kControlStyle));
    auto* pIROut = MakeEditableKnob(irOutCell, kSharedIROut, "IR OUT", kControlStyle);
    pIROut->SetTooltip("Output trim for the whole shared IR stage, applied after both slots are blended");
    pGraphics->AttachControl(pIROut);

    mAutoLevelButtons[kAutoSlotIROut] = AttachAutoLevelButton(
      pGraphics, kCtrlAutoIROut, irOutCell,
      "Auto level: re-measures the shared IR stage offline and sets IR OUT to the exact value that restores the "
      "stage's default volume - IR IN 0 dB, the default A/B blend and 0 dB slot trims. Unchanged settings snap the "
      "dial to 0.0 dB; tweaks that made the stage louder land it at a negative value. The button lights up while "
      "the background measurement runs.",
      [this](IControl*) { RequestAutoLevel(kAutoSlotIROut); });

    // Mix dials share one centred three-slot span: MIX alone in mono, a centred
    // L/R pair in stereo / two-amp, and L/C/R in three-amp routing. Storing the
    // span means every routing mode lines up with the stacked IR IN / OUT
    // column instead of leaving the single MIX dial in a grid quadrant.
    mIRMixSpan = mixSpan;

    mGlobalIRMixControl = MakeEditableKnob(CenteredSmallKnobCell(mixSpan, 0, 1, 3), kSharedIRMix, "MIX", kControlStyle);
    mGlobalIRMixControl->SetTooltip("Crossfades IR A and B for the whole signal. Stereo and AMP routing replace this "
                                     "with independent per-path mix knobs.");
    pGraphics->AttachControl(mGlobalIRMixControl);

    mIRMixLeftControl = MakeEditableKnob(CenteredSmallKnobCell(mixSpan, 0, 3, 3), kIRMixLeft, "L MIX", kControlStyle);
    mIRMixLeftControl->SetTooltip("IR A/B crossfade for amp 1 / the left side. 0% is IR A, 100% is IR B; a single "
                                   "loaded IR always runs at full level.");
    pGraphics->AttachControl(mIRMixLeftControl);

    mIRMixCenterControl = MakeEditableKnob(CenteredSmallKnobCell(mixSpan, 1, 3, 3), kIRMixCenter, "C MIX", kControlStyle);
    mIRMixCenterControl->SetTooltip("IR A/B crossfade for the centre amp in three-amp mode. The 50% default feeds "
                                     "half of both IRs into the centre output.");
    pGraphics->AttachControl(mIRMixCenterControl);

    mIRMixRightControl = MakeEditableKnob(CenteredSmallKnobCell(mixSpan, 2, 3, 3), kIRMixRight, "R MIX", kControlStyle);
    mIRMixRightControl->SetTooltip("IR A/B crossfade for the right side, or amp 3 in three-amp mode. 0% is IR A, "
                                    "100% is IR B; a single loaded IR always runs at full level.");
    pGraphics->AttachControl(mIRMixRightControl);

    const IRECT cabSlots(cabDialArea.R + 16.f, cabInner.T + 6.f, cabInner.R, cabInner.B - 6.f);
    const float slotGroupGap = 6.f;
    const float slotGroupHeight = (cabSlots.H() - slotGroupGap) * 0.5f;
    constexpr float stepWidth = 26.f;
    constexpr float clearWidth = 28.f;
    constexpr float clearGap = 4.f;
    constexpr float levelWidth = 58.f;

    for (int slot = 0; slot < 2; slot++)
    {
      const float groupTop = cabSlots.T + slot * (slotGroupHeight + slotGroupGap);
      // Row 1 is the full-width file strip (with the clear icon at its right);
      // row 2 holds the level trim and the match status, so long IR file names
      // are no longer squeezed by the knob.
      const IRECT fileRow(cabSlots.L, groupTop + 2.f, cabSlots.R, groupTop + 30.f);
      const IRECT prevButton(fileRow.L, fileRow.T, fileRow.L + stepWidth, fileRow.B);
      const IRECT nextButton(fileRow.R - stepWidth, fileRow.T, fileRow.R, fileRow.B);
      const IRECT loadButton(prevButton.R, fileRow.T, nextButton.L, fileRow.B);
      const IRECT levelRect(cabSlots.L, fileRow.B + 2.f, cabSlots.L + levelWidth, groupTop + slotGroupHeight);
      // The remove icon goes below the right arrow, matching the other rows.
      const IRECT clearButton(cabSlots.R - clearWidth, fileRow.B + 2.f, cabSlots.R,
                              fileRow.B + 2.f + kControlHeight);

      WDL_String levelLabel;
      levelLabel.SetFormatted(16, "IR %c dB", slot == 0 ? 'A' : 'B');
      auto* pLevel = MakeEditableKnob(levelRect, slot == 0 ? kIRALevel : kIRBLevel, levelLabel.Get(), kSmallControlStyle);
      pLevel->SetTooltip("Manual trim for this cabinet IR slot, applied after output matching. Use it when matching "
                         "is off or when a capture needs a small level correction.");
      pGraphics->AttachControl(pLevel);
      mIRLevelControls[slot] = pLevel;

      WDL_String loadText;
      loadText.SetFormatted(32, "LOAD IR %c", slot == 0 ? 'A' : 'B');

      // Gain-match status only; the filename lives in the button above. Centre
      // it under the load button, bounded by the level knob and clear icon.
      const float statusMid = loadButton.MW();
      const float statusHalf =
        std::min(statusMid - (levelRect.R + 6.f), (clearButton.L - 4.f) - statusMid);
      const IRECT slotLabel(statusMid - statusHalf, fileRow.B + 2.f, statusMid + statusHalf, fileRow.B + 20.f);
      WDL_String initialLabel;
      initialLabel.SetFormatted(32, "No IR %c loaded", slot == 0 ? 'A' : 'B');

      AttachFileRow(pGraphics, prevButton, loadButton, nextButton, slotLabel, loadText.Get(), initialLabel.Get(),
                    kModelButtonText, [this, slot](IControl*) { StepIR(slot, -1); },
                    [this, slot](IControl*) { LoadSharedIR(slot); }, [this, slot](IControl*) { StepIR(slot, 1); },
                    "Load the previous .wav IR in this slot's folder",
                    "Click to load a .wav IR; the loaded IR's filename is shown here",
                    "Load the next .wav IR in this slot's folder",
                    FileRowTags{kSharedIRStepTags[slot][0], kSharedIRLoadTags[slot], kSharedIRStepTags[slot][1],
                                kSharedIRLabelTags[slot]});

      auto* pClear = new ActionButtonControl(clearButton, [this, slot](IControl*) { ClearSharedIR(slot); },
                                             ICON_RI_DELETE_BIN_LINE, kButtonOffColor, kRemixIconButtonText, false,
                                             ActionButtonControl::CornerStyle::None);
      pClear->SetTooltip(slot == 0 ? "Unload IR A" : "Unload IR B");
      pGraphics->AttachControl(pClear, kSharedIRClearTags[slot]);
    }

    // ROOM: 2 x 2 dials above one reverb IR strip. REVERB OUT is a calibrated
    // wet send added on top of the dry output, not a crossfade.
    const IRECT roomInner = roomPanel.GetPadded(-10.f);
    const IRECT roomKnobs(roomInner.L, roomInner.T + 4.f, roomInner.R, roomInner.B - 54.f);
    // Top row: filters. Bottom row: trim then the wet send.
    const int reverbKnobParams[4] = {kReverbIRHighPassHz, kReverbIRLowPassHz, kReverbTrimDb, kReverbLevelDb};
    const char* const reverbKnobLabels[4] = {"HIGH PASS", "LOW PASS", "IR TRIM", "REVERB OUT"};
    IControl* reverbKnobs[4] = {nullptr, nullptr, nullptr, nullptr};

    const float roomRowHeight = roomKnobs.H() * 0.5f;
    const IRECT roomCells[4] = {
      IRECT(roomKnobs.L, roomKnobs.T, roomKnobs.MW() - 4.f, roomKnobs.T + roomRowHeight),
      IRECT(roomKnobs.MW() + 4.f, roomKnobs.T, roomKnobs.R, roomKnobs.T + roomRowHeight),
      IRECT(roomKnobs.L, roomKnobs.T + roomRowHeight, roomKnobs.MW() - 4.f, roomKnobs.B),
      IRECT(roomKnobs.MW() + 4.f, roomKnobs.T + roomRowHeight, roomKnobs.R, roomKnobs.B),
    };

    for (int i = 0; i < 4; i++)
    {
      auto* pKnob = MakeEditableKnob(roomCells[i], reverbKnobParams[i], reverbKnobLabels[i], kControlStyle);

      switch (reverbKnobParams[i])
      {
        case kReverbLevelDb:
          pKnob->SetTooltip("Calibrated wet send in dB. Dry is never attenuated. 0 dB puts a matched reverb about 12 "
                            "dB below the dry signal; -60 dB is effectively off.");
          break;
        case kReverbTrimDb:
          pKnob->SetTooltip("Manual trim after the reverb output match and before REVERB OUT. Use it to correct "
                            "an IR you personally find too hot or too quiet.");
          break;
        case kReverbIRHighPassHz:
          pKnob->SetTooltip("High-pass filter after the reverb convolution. 20 Hz is fully open.");
          break;
        default:
          pKnob->SetTooltip("Low-pass filter after the reverb convolution. 20 kHz is fully open.");
          break;
      }

      pGraphics->AttachControl(pKnob);
      reverbKnobs[i] = pKnob;
    }

    mAutoLevelButtons[kAutoSlotReverbOut] = AttachAutoLevelButton(
      pGraphics, kCtrlAutoReverbOut, roomCells[3],
      "Auto level: re-measures the reverb wet path offline and sets REVERB OUT to the exact value that restores the "
      "wet send's default volume - IR TRIM 0 dB with fully open HIGH PASS and LOW PASS. Unchanged settings snap the "
      "dial to 0.0 dB; tweaks that made the reverb louder land it at a negative value. The button lights up while "
      "the background measurement runs.",
      [this](IControl*) { RequestAutoLevel(kAutoSlotReverbOut); });

    mReverbHighPassControl = reverbKnobs[0];
    mReverbLowPassControl = reverbKnobs[1];
    mReverbTrimControl = reverbKnobs[2];
    mReverbLevelControl = reverbKnobs[3];

    // The file strip uses the full room width; the clear icon sits below the
    // right arrow on a full-height row like the other clear buttons.
    const IRECT reverbFileRow(roomInner.L, roomInner.B - 52.f, roomInner.R, roomInner.B - 28.f);
    const IRECT reverbPrevButton(reverbFileRow.L, reverbFileRow.T, reverbFileRow.L + stepWidth,
                                 reverbFileRow.B);
    const IRECT reverbNextButton(reverbFileRow.R - stepWidth, reverbFileRow.T, reverbFileRow.R,
                                 reverbFileRow.B);
    const IRECT reverbLoadButton(reverbPrevButton.R, reverbFileRow.T, reverbNextButton.L, reverbFileRow.B);
    const IRECT reverbClearButton(reverbFileRow.R - clearWidth, reverbFileRow.B + 2.f, reverbFileRow.R,
                                  reverbFileRow.B + 2.f + kControlHeight);
    // Status text is centred under the load button, bounded by the clear icon.
    const float reverbStatusMid = reverbLoadButton.MW();
    const float reverbStatusHalf =
      std::min(reverbStatusMid - roomInner.L, (reverbClearButton.L - 4.f) - reverbStatusMid);
    const IRECT reverbStatus(reverbStatusMid - reverbStatusHalf, reverbFileRow.B + 2.f,
                             reverbStatusMid + reverbStatusHalf, reverbFileRow.B + 2.f + kControlHeight);

    AttachFileRow(pGraphics, reverbPrevButton, reverbLoadButton, reverbNextButton, reverbStatus, "ROOM REVERB IR",
                  "No reverb IR loaded", kModelButtonText, [this](IControl*) { StepReverbIR(-1); },
                  [this](IControl*) { LoadReverbIR(); }, [this](IControl*) { StepReverbIR(1); },
                  "Load the previous .wav reverb IR in this folder",
                  "Click to load a mono or stereo .wav reverb IR; its filename appears here",
                  "Load the next .wav reverb IR in this folder",
                  FileRowTags{kCtrlReverbPrev, kCtrlReverbLoad, kCtrlReverbNext, kCtrlReverbLabel});

    auto* pReverbClear = new ActionButtonControl(reverbClearButton, [this](IControl*) { ClearReverbIR(); },
                                                 ICON_RI_DELETE_BIN_LINE, kButtonOffColor, kRemixIconButtonText, false,
                                                 ActionButtonControl::CornerStyle::None);
    pReverbClear->SetTooltip("Unload the final reverb IR");
    pGraphics->AttachControl(pReverbClear, kCtrlReverbClear);

    // ---------------------------------------------------------------------
    // Footer: full-width strip | status | band split methods | global settings
    // ---------------------------------------------------------------------
    const IRECT footer(bounds.L, bounds.B - kFooterHeight, bounds.R, bounds.B);
    pGraphics->AttachControl(new FooterBackgroundControl(footer, kFooterBackgroundColor, kFooterBorderColor));

    const float footerButtonTop = footer.T + kFooterButtonInset;
    const float footerButtonBottom = footer.B - kFooterButtonInset;

    // Left: status readouts, then the global NAM mode switch. Right: OUTPUT
    // MATCH and the BPM box. BAND SPLIT / BAND LIMIT now live in the
    // AMPS / BANDS header above.
    const IRECT footerStatus(footer.L + kFooterSidePadding, footerButtonTop,
                             footer.L + kFooterSidePadding + kFooterStatusWidth, footerButtonBottom);
    constexpr float kFooterGroupGap = 8.f;
    constexpr float kFooterBpmWidth = 64.f;

    const char* const matchLabels[] = {"NAM", "CAB", "REVERB"};
    const float footerMatchWidth = FooterLabelWidth(*pGraphics, kFlagText, "OUTPUT MATCH")
                                   + FooterSegmentWidth(*pGraphics, kFlagText, matchLabels, 3) * 3.f;

    const IRECT footerBpm(footer.R - kFooterSidePadding - kFooterBpmWidth, footerButtonTop,
                          footer.R - kFooterSidePadding, footerButtonBottom);
    const float matchRight = footerBpm.L - kFooterGroupGap;

    // OUTPUT MATCH takes the remaining width and scales its label/segments to
    // the rect it is given (NAM MODE moved to the AMPS / BANDS header).
    const float matchLeftLimit = footerStatus.R + kFooterGroupGap;
    const float matchWidth = std::max(0.f, std::min(footerMatchWidth, matchRight - matchLeftLimit));
    const IRECT footerRight(matchRight - matchWidth, footerButtonTop, matchRight, footerButtonBottom);

    auto* pStatus = new StatusIconsControl(footerStatus);
#if defined(APP_API)
    pStatus->SetTooltip("The processor icon reports this plugin's share of audio-callback time. The timer icon "
                        "reports model/IR resampler delay plus the estimated device buffer round trip from "
                        "settings.ini (input + output).");
    pGraphics->AttachControl(pStatus, kCtrlStatusReadout);
#else
    pStatus->SetTooltip("CPU and latency are reported by the standalone app only.");
    pGraphics->AttachControl(pStatus);
#endif

    auto* pMatchControl = new FooterMatchControl(footerRight, kNamGainMatch, kIRGainMatch, kReverbMatchEnable,
                                                 kFlagText, kPostFilterColor, kButtonOffColor);
    pMatchControl->SetTooltip(
      "OUTPUT MATCH has three independent switches: NAM measures each model once, CAB measures cabinet IRs A/B once "
      "for unity output, and REVERB measures the final reverb IR to a calibrated ambience level.");
    pGraphics->AttachControl(pMatchControl, kCtrlFooterMatch);

    // Settings layers are attached last so they draw above every panel.
    // Old comp popups removed (the Compressor effect now lives in FX chains)

    for (int b = 0; b < kNumBands; b++)
    {
      const IRECT panel(bounds.MW() - 260.f, bounds.MH() - 140.f,
                        bounds.MW() + 260.f, bounds.MH() + 140.f);

      const WDL_String title = NamPopupTitle(b, initialAmpMode, initialAmpCount, initialSplitMode);

      auto* pPopup = new SettingsPopupControl(
        bounds, panel, title.Get(), [this, b, panel](IContainerBase* pContainer, const IRECT&) {
          AddPopupCloseButton(pContainer, panel);

          const IText hintText(UiFont::kValue, EAlign::Center, IColor(255, 178, 186, 198));
          pContainer->AddChildControl(new ITextControl(
            IRECT(panel.L + 24.f, panel.T + 52.f, panel.R - 24.f, panel.T + 72.f),
            "Model size FULL / LITE is set globally in the AMPS/BANDS header.", hintText, COLOR_TRANSPARENT));

          const IVStyle popupStyle = MakePopupStyle();

          const IRECT eqArea(panel.L + 20.f, panel.T + 96.f, panel.R - 20.f, panel.B - 20.f);
          const char* const eqLabels[3] = {"EQ LOW", "EQ MID", "EQ HIGH"};
          const char* const eqTips[3] = {
            "120 Hz low shelf, +/-15 dB",
            "1.2 kHz bell, +/-15 dB",
            "5 kHz high shelf, +/-15 dB",
          };

          for (int e = 0; e < 3; e++)
          {
            auto* pKnob = MakeEditableKnob(ColumnRect(eqArea, e, 3, 10.f), kEqParams[b][e], eqLabels[e], popupStyle);
            pKnob->SetTooltip(eqTips[e]);
            pContainer->AddChildControl(pKnob);
          }
        });

      pGraphics->AttachControl(pPopup);
      pPopup->Hide(true);
      mNamPopups[b] = pPopup;
    }

    // One shared FX pedal-board popup. Each PRE/POST cog rebinds its callbacks
    // to the chain group it edits (see OpenFxChainPopup). The header's top-right
    // strip holds the FX OUT dB readout, its magic auto-level button and the
    // close button.
    {
      const IRECT panel(bounds.MW() - 400.f, bounds.MH() - 225.f, bounds.MW() + 400.f, bounds.MH() + 225.f);
      auto* pPopup = new SettingsPopupControl(bounds, panel, "FX PEDAL BOARD",
        [this, panel](IContainerBase* pContainer, const IRECT&) {
          AddPopupCloseButton(pContainer, panel);

          const IRECT gainRect(panel.R - 196.f, panel.T + 8.f, panel.R - 64.f, panel.T + 34.f);
          mFxChainGainControl = new FxChainGainControl(
            gainRect,
            [this](double db) { SetFxChainOutputGain(mFxChainScope, mFxChainBand, db); },
            IText(UiFont::kSmallValue, EAlign::Center, FxBoardColors::kText));
          mFxChainGainControl->SetTooltip("FX chain output volume: drag, wheel, click to type, double-click resets to 0 dB");
          pContainer->AddChildControl(mFxChainGainControl);

          const IRECT magicRect(panel.R - 58.f, panel.T + 12.f, panel.R - 42.f, panel.T + 28.f);
          auto* pMagic = new ActionButtonControl(
            magicRect,
            [this](IControl*) { RequestAutoLevel(kAutoSlotChainOut); },
            ICON_RI_MAGIC_FILL, kButtonOffColor, kAutoLevelIconText, false);
          pMagic->SetTooltip("Auto level this FX chain (sweep through the pedals)");
          pContainer->AddChildControl(pMagic);
          mAutoLevelButtons[kAutoSlotChainOut] = pMagic;

          const IRECT board(panel.L + 12.f, panel.T + 46.f, panel.R - 12.f, panel.B - 12.f);
          mFxBoard = new FxPedalBoardControl(board, MakeFxBoardCallbacks(FxChainScope::BlockPost, 0));
          // The board is rebound when the popup opens; a scope/band left over
          // from the previous editor generation must not drive auto-level.
          mFxChainScope = FxChainScope::BlockPost;
          mFxChainBand = 0;
          pContainer->AddChildControl(mFxBoard);
        });
      pPopup->SetTitleRightInset(200.f);
      pGraphics->AttachControl(pPopup);
      pPopup->Hide(true);
      mFxChainPopup = pPopup;
    }

    // Footer tempo control at the far right, after OUTPUT MATCH: metronome icon
    // plus a black text box. Plugin builds show the DAW BPM read-only; standalone
    // builds let you edit kBpm by clicking the box.
    {
      const IRECT bpmRect = footerBpm;
      const bool editable =
#if defined(APP_API)
        true;
#else
        false;
#endif
      mBpmControl = new BpmControl(bpmRect, editable,
        [this]() { return CurrentBpm(); },
        [this](double bpm) { SetParameterValue(kBpm, bpm); },
        IText(UiFont::kFlag, EAlign::Center, kFlagText.mFGColor));
      mBpmControl->SetTooltip(editable ? "Metronome: click the value to type a tempo (20-300 BPM); "
                                         "future time-based effects read it"
                                       : "Metronome: current DAW tempo; future time-based effects read it");
      pGraphics->AttachControl(mBpmControl);
    }

    // The threshold dial stays in the top row; the remaining gate timing and
    // hysteresis values live here so the main section stays compact.
    {
      const IRECT panel(bounds.MW() - 300.f, bounds.MH() - 111.f, bounds.MW() + 300.f, bounds.MH() + 111.f);

      auto* pPopup = new SettingsPopupControl(
        bounds, panel, "NOISE GATE", [this, panel](IContainerBase* pContainer, const IRECT&) {
          AddPopupCloseButton(pContainer, panel);

          const IVStyle popupStyle = MakePopupStyle();
          const IRECT dialArea(panel.L + 16.f, panel.T + 50.f, panel.R - 16.f, panel.B - 16.f);
          const int gateParams[5] = {kGateAttack, kGateCloseFade, kGateDetectSmooth, kGateHold, kGateHysteresis};
          const char* const gateLabels[5] = {"ATTACK", "CLOSE FADE", "DETECT SMOOTH", "HOLD", "HYSTERESIS"};
          const char* const gateTips[5] = {
            "How quickly the applied gain opens after a peak above the raw input threshold",
            "Finite fade from the last muted note peak to silence",
            "Smoothing time of the peak/RMS detector that decides when the gate may close",
            "Minimum time the gate stays open after a trigger; noise spikes do not refresh it",
            "Extra distance below the open threshold before the gate closes, which prevents chatter",
          };

          for (int i = 0; i < 5; i++)
          {
            auto* pKnob = MakeEditableKnob(ColumnRect(dialArea, i, 5, 8.f), gateParams[i], gateLabels[i], popupStyle);
            pKnob->SetTooltip(gateTips[i]);
            pContainer->AddChildControl(pKnob);
            // Popup children are created after the initial parameter sync.
            pKnob->SetValueFromDelegate(GetParam(gateParams[i])->GetNormalized());
          }
        });

      pGraphics->AttachControl(pPopup);
      pPopup->Hide(true);
      mGatePopup = pPopup;
    }

    // The preset layers are attached last so their modal backdrop covers the
    // editor. Save-copy, rename and create-folder sit above the browser.
    {
      // Centred in the editor, like the gate/NAM/comp popup panels.
      const IRECT panel(bounds.MW() - 310.f, bounds.MH() - 140.f, bounds.MW() + 310.f, bounds.MH() + 140.f);

      PresetManagerPopupControl::Actions actions;

      actions.onFolderSelected = [this](const std::string& folder) {
        {
          std::lock_guard<std::mutex> lock(mPresetStateMutex);
          mPresetBrowserFolder = folder;
        }

        UpdatePresetManagerLists();
      };

      // Clicking a row loads it directly. Each row carries its own folder, so
      // All Presets can load from any folder without switching the browser away
      // from the All Presets view.
      actions.onPresetSelected = [this](const std::string& folder, const std::string& name) {
        std::string browserFolder;

        {
          std::lock_guard<std::mutex> lock(mPresetStateMutex);
          browserFolder = mPresetBrowserFolder;
        }

        RequestPresetChange([this, folder, name, browserFolder]() {
          LoadPreset(folder, name);

          {
            std::lock_guard<std::mutex> lock(mPresetStateMutex);
            mPresetBrowserFolder = browserFolder;
          }

          UpdatePresetManagerLists();
        });
      };

      actions.onNewFolder = [this]() { OpenCreateFolderPopup(); };

      actions.onRenameFolder = [this](const std::string& folder) { OpenFolderRenamePopup(folder); };

      actions.onRenamePreset = [this](const std::string& folder, const std::string& name) {
        OpenPresetRenamePopup(folder, name);
      };

      actions.onDeletePreset = [this](const std::string& folder, const std::string& name) {
        ConfirmDeletePreset(folder, name);
      };

      actions.onDeleteFolder = [this](const std::string& folder) {
        IGraphics* pGraphics = GetUI();

        if (pGraphics == nullptr || folder.empty())
          return;

        const size_t count = PresetManager::ListPresets(folder).size();
        std::string message = "Delete folder \"" + folder + "\" and its " + std::to_string(count) + " preset(s)?";

        std::string currentFolder;
        bool currentDirty = false;

        {
          std::lock_guard<std::mutex> lock(mPresetStateMutex);
          currentFolder = mPresetFolder;
          currentDirty = mPresetDirty.load(std::memory_order_acquire);
        }

        if (currentFolder == folder)
        {
          message += "\n\nThe loaded settings become New Preset.";

          if (currentDirty)
            message += "\nThe currently active preset has unsaved changes. They will be discarded.";
        }

        const auto guard = mPresetChangeAlive;
        pGraphics->ShowMessageBox(message.c_str(), "Delete folder", kMB_YESNO,
                                  [this, guard, folder](EMsgBoxResult result) {
                                    if (result == kYES)
                                      guard->Invoke([this, folder]() { DeletePresetFolder(folder); });
                                  });
      };

      mPresetPopup = new PresetManagerPopupControl(bounds, panel, std::move(actions));
      pGraphics->AttachControl(mPresetPopup, kCtrlPresetManager);
      mPresetPopup->Hide(true);
      UpdatePresetManagerLists();
    }

    {
      const IRECT panel(bounds.MW() - 260.f, bounds.MH() - 156.f, bounds.MW() + 260.f, bounds.MH() + 156.f);

      PresetSaveCopyPopupControl::Actions actions;

      actions.onSave = [this](const std::string& folder, const std::string& name) {
        IGraphics* pGraphics = GetUI();

        if (pGraphics != nullptr && PresetManager::Exists(folder, name))
        {
          const auto guard = mPresetChangeAlive;
          const std::string message = "A preset named \"" + name + "\" already exists in " +
                                      (folder.empty() ? "the root folder" : folder) + ". Overwrite it?";
          pGraphics->ShowMessageBox(message.c_str(), "Save preset", kMB_YESNO,
                                    [this, guard, folder, name](EMsgBoxResult result) {
                                      if (result == kYES)
                                        guard->Invoke([this, folder, name]() { SavePreset(folder, name); });
                                    });
          return;
        }

        SavePreset(folder, name);
      };

      actions.onCancel = [this]() { mNeedsPresetUiUpdate.store(true, std::memory_order_release); };

      mSaveCopyPopup = new PresetSaveCopyPopupControl(bounds, panel, std::move(actions));
      pGraphics->AttachControl(mSaveCopyPopup, kCtrlPresetSaveCopy);
      mSaveCopyPopup->Hide(true);
    }

    {
      const IRECT panel(bounds.MW() - 220.f, bounds.MH() - 88.f, bounds.MW() + 220.f, bounds.MH() + 88.f);

      PresetRenamePopupControl::Actions actions;

      actions.onRename = [this](PresetRenamePopupControl::Target target,
                                const std::string& folder,
                                const std::string& oldName,
                                const std::string& newName) {
        if (target == PresetRenamePopupControl::Target::Folder)
          RenamePresetFolder(oldName, newName);
        else
          RenamePreset(folder, oldName, newName);
      };

      actions.onCancel = [this]() { mNeedsPresetUiUpdate.store(true, std::memory_order_release); };

      mRenamePopup = new PresetRenamePopupControl(bounds, panel, std::move(actions));
      pGraphics->AttachControl(mRenamePopup, kCtrlPresetRename);
      mRenamePopup->Hide(true);
    }

    {
      const IRECT panel(bounds.MW() - 220.f, bounds.MH() - 70.f, bounds.MW() + 220.f, bounds.MH() + 70.f);

      PresetCreateFolderPopupControl::Actions actions;

      actions.onCreate = [this](const std::string& folder) { CreatePresetFolder(folder); };

      actions.onCancel = [this]() { mNeedsPresetUiUpdate.store(true, std::memory_order_release); };

      mCreateFolderPopup = new PresetCreateFolderPopupControl(bounds, panel, std::move(actions));
      pGraphics->AttachControl(mCreateFolderPopup, kCtrlPresetCreateFolder);
      mCreateFolderPopup->Hide(true);
    }

    // ADD EFFECT picker: an extra modal above the FX pedal board, laid out like
    // the presets browser (fixed category column + scrollable effect column).
    // Attached last so its dim backdrop covers the editor and the pedal board.
    {
      const IRECT panel(bounds.MW() - 310.f, bounds.MH() - 140.f,
                        bounds.MW() + 310.f, bounds.MH() + 140.f);

      FxEffectPickerPopupControl::Actions actions;
      actions.onSelect = [this](int id, bool front) {
        const auto& available = AvailableEffects();
        if (mFxBoard && id >= 0 && id < static_cast<int>(available.size()))
          mFxBoard->AddEffect(available[static_cast<size_t>(id)], front);
      };

      mFxAddPopup = new FxEffectPickerPopupControl(bounds, panel, std::move(actions));

      const auto& available = AvailableEffects();
      std::vector<FxEffectPickerPopupControl::Category> categories;
      for (EffectCategory category : AllEffectCategories())
      {
        FxEffectPickerPopupControl::Category cat;
        cat.name = EffectCategoryName(category);
        std::vector<std::pair<int, const FxEffectDescriptor*>> effects;
        for (int i = 0; i < static_cast<int>(available.size()); i++)
          if (available[static_cast<size_t>(i)].category == category)
            effects.push_back({ i, &available[static_cast<size_t>(i)] });
        std::sort(effects.begin(), effects.end(),
                  [](const std::pair<int, const FxEffectDescriptor*>& a,
                     const std::pair<int, const FxEffectDescriptor*>& b)
                  { return std::strcmp(a.second->name, b.second->name) < 0; });
        for (const auto& entry : effects)
          cat.effects.push_back({ entry.second->name, entry.first });
        categories.push_back(std::move(cat));
      }
      mFxAddPopup->SetCategories(std::move(categories));
      pGraphics->AttachControl(mFxAddPopup);
      mFxAddPopup->Hide(true);
    }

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

#if defined(APP_API) && defined(OS_WIN)
  if (mStandaloneIconBig != nullptr)
  {
    DestroyIcon(mStandaloneIconBig);
    mStandaloneIconBig = nullptr;
  }
  if (mStandaloneIconSmall != nullptr)
  {
    DestroyIcon(mStandaloneIconSmall);
    mStandaloneIconSmall = nullptr;
  }
#endif
}

#if IPLUG_DSP
void DropbearLoader::OnReset()
{
  const double sampleRate = GetSampleRate() > 0.0 ? GetSampleRate() : 48000.0;
  mSampleRate.store(sampleRate, std::memory_order_release);

#if defined(APP_API)
  // A reset means the audio callback was restarted; old block timings would
  // produce a meaningless CPU reading until they expire.
  mCpuProcessSeconds = 0.0;
  mCpuElapsedSeconds = 0.0;
  mCpuTimingStarted = false;
  mCpuLoadPercent.store(0.0, std::memory_order_release);
#endif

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
#if defined(APP_API)
  const double blockBpm = GetParam(kBpm)->Value();
#else
  const double hostBpm = GetTempo();
  const double blockBpm = hostBpm > 0.0 ? hostBpm : 120.0;
#endif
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

#if defined(APP_API)
  const auto cpuBlockStart = std::chrono::steady_clock::now();
#endif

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

    if (hasModel)
      mBands[block][path].ProcessModel(blockBuffer, numFrames);

    const double targetNamGain = (hasModel && namGainMatch) ? mNamMatchedGain[block].load() : 1.0;
    ApplySmoothedGain(blockBuffer, numFrames, mNamMatchSmoother[block][path], targetNamGain);

    if (hasModel)
      mModelEq[block][path].Process(blockBuffer, numFrames);

    if (postFilter)
      mSplitters[path].ProcessPostFilter(block, blockBuffer, blockBuffer, numFrames);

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

#if defined(APP_API)
  RecordCpuBlock(cpuBlockStart);
#endif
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

#if defined(APP_API)
  // Standalone: iPlug2's platform resize adjusts the plug window from inside
  // this callback, which feeds back on itself and the window runs away no
  // matter which scale we divide by. Until a dedicated standalone scaling path
  // exists, ignore the resize here: the native window can be dragged, the
  // content stays stable and nothing explodes.
  return;
#else
  // Must match the scale iPlug2's platform resize uses (GetScreenScale);
  // dividing by a different scale multiplies the window size on every cycle.
  const float windowScale = pGraphics->GetScreenScale();
  const int logicalW = std::max(1, static_cast<int>(std::lround(static_cast<float>(mPendingWindowWidth) / windowScale)));
  const int logicalH = std::max(1, static_cast<int>(std::lround(static_cast<float>(mPendingWindowHeight) / windowScale)));

  pGraphics->Resize(logicalW, logicalH, 1.f, false);

  // Draw at 1:1 logical pixels and rebuild the layout for the new bounds so
  // the editor reflows to fill the host window.
  LayoutUI(pGraphics);
#endif
}

#if defined(APP_API)
void DropbearLoader::RecordCpuBlock(std::chrono::steady_clock::time_point blockStart)
{
  const auto blockEnd = std::chrono::steady_clock::now();

  // The wall time between block starts is the audio callback period, so the
  // ratio is the share of callback time spent in this plugin's DSP. Publish a
  // smoothed value about four times a second to keep the display readable.
  // Host pauses can produce enormous gaps; ignore those instead of diluting the
  // reading with time in which the audio thread did no work.
  const double gapSeconds = std::chrono::duration<double>(blockStart - mCpuLastBlockStart).count();
  const double processSeconds = std::chrono::duration<double>(blockEnd - blockStart).count();

  if (mCpuTimingStarted && gapSeconds > 0.0 && gapSeconds < 1.0)
  {
    mCpuElapsedSeconds += gapSeconds;
    mCpuProcessSeconds += std::clamp(processSeconds, 0.0, gapSeconds);
  }
  else if (gapSeconds >= 1.0)
  {
    mCpuProcessSeconds = 0.0;
    mCpuElapsedSeconds = 0.0;
  }

  mCpuLastBlockStart = blockStart;
  mCpuTimingStarted = true;

  if (mCpuElapsedSeconds >= 0.25)
  {
    mCpuLoadPercent.store(std::clamp(100.0 * mCpuProcessSeconds / mCpuElapsedSeconds, 0.0, 100.0),
                          std::memory_order_release);
    mCpuProcessSeconds = 0.0;
    mCpuElapsedSeconds = 0.0;
  }
}

double DropbearLoader::GetDeviceLatencyMs()
{
#if defined(OS_WIN)
  // iPlug2 keeps the ASIO/device buffer size in settings.ini but does not
  // expose the RtAudio stream to plug-in code, so RtAudio::getStreamLatency()
  // is unreachable without patching iPlug2. Read the same file instead: ASIO
  // reports roughly one buffer for the input and one for the output, which is
  // what getStreamLatency() sums, so the round trip is about two buffers.
  static const std::string iniPath = []
  {
    char folder[512] = {};
    SHGetSpecialFolderPathUTF8(nullptr, folder, static_cast<int>(sizeof(folder)), CSIDL_LOCAL_APPDATA, FALSE);

    std::string path(folder);
    path += "\\";
    path += BUNDLE_NAME;
    path += "\\settings.ini";
    return path;
  }();

  const auto now = std::chrono::steady_clock::now();
  if (now - mDeviceBufferReadTime > std::chrono::seconds(2))
  {
    mDeviceBufferReadTime = now;
    mCachedDeviceBuffer = GetPrivateProfileIntA("audio", "buffer", 0, iniPath.c_str());
  }

  const UINT buffer = mCachedDeviceBuffer;
  const double sampleRate = CurrentSampleRate();

  if (buffer == 0 || sampleRate <= 0.0)
    return 0.0;

  return 2000.0 * static_cast<double>(buffer) / sampleRate;
#else
  return 0.0;
#endif
}

void DropbearLoader::UpdateStatusReadout()
{
  auto* pUI = GetUI();

  if (pUI == nullptr)
    return;

  const auto now = std::chrono::steady_clock::now();

  if (now - mLastStatusUpdate < std::chrono::milliseconds(250))
    return;

  mLastStatusUpdate = now;

  // Each active model can resample to the device rate, and the shared/final IRs
  // add their own resampler delay. Report the maximum active delay; blocks are
  // not delayed to match each other.
  int bandLatency = 0;
  int irLatency = 0;
  GetActiveDspLatencySamples(bandLatency, irLatency);

  const double sampleRate = CurrentSampleRate();
  const double dspLatencyMs = sampleRate > 0.0 ? 1000.0 * (bandLatency + irLatency) / sampleRate : 0.0;
  const double latencyMs = dspLatencyMs + GetDeviceLatencyMs();

  if (auto* pControl = dynamic_cast<StatusIconsControl*>(pUI->GetControlWithTag(kCtrlStatusReadout)))
    pControl->SetStatus(mCpuLoadPercent.load(std::memory_order_acquire), latencyMs);
}

#endif // APP_API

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

#if defined(APP_API)
  UpdateStatusReadout();
#if defined(OS_WIN)
  ApplyStandaloneIcon();
  ApplyStandaloneDarkMode();
  CenterStandalonePreferences();
#endif
#endif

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

  WDL_String fileName;
  WDL_String initialDir;

  {
    std::lock_guard<std::mutex> lock(mPathMutex);
    initialDir.Set(mModelPaths[band].Get());
  }

  if (initialDir.GetLength() > 0)
    initialDir.remove_filepart();

  pGraphics->PromptForFile(fileName, initialDir, EFileAction::Open, "nam",
                           [this, band](const WDL_String& chosenFile, const WDL_String&) {
                             if (!mShuttingDown.load(std::memory_order_acquire) && chosenFile.GetLength() > 0)
                               StageFile(band, chosenFile.Get());
                           });
}

void DropbearLoader::LoadSharedIR(int slot)
{
  IGraphics* pGraphics = GetUI();

  if (pGraphics == nullptr || slot < 0 || slot >= kNumIRSlots)
    return;

  WDL_String fileName;
  WDL_String initialDir;

  {
    std::lock_guard<std::mutex> lock(mPathMutex);
    initialDir.Set(mSharedIRPaths[slot].Get());
  }

  if (initialDir.GetLength() > 0)
    initialDir.remove_filepart();

  pGraphics->PromptForFile(fileName, initialDir, EFileAction::Open, "wav",
                           [this, slot](const WDL_String& chosenFile, const WDL_String&) {
                             if (!mShuttingDown.load(std::memory_order_acquire) && chosenFile.GetLength() > 0)
                               StageSharedIR(slot, chosenFile.Get());
                           });
}

void DropbearLoader::StageFile(int band, const char* path)
{
  if (band < 0 || band >= kNumBands || path == nullptr)
    return;

  MarkPresetDirty();

  // Stop any measurement still running for the previous file. Its result is no
  // longer valid and must not swap that file back in after this load.
  CancelModelMatch(band);

  // A deferred load keeps the previous DSP audible. Remember its path/counter
  // so a failure can put them back instead of advertising the failed file.
  if (!mPendingModelApply[band].load(std::memory_order_acquire))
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

void DropbearLoader::StageSharedIR(int slot, const char* path)
{
  if (slot < 0 || slot >= kNumIRSlots || path == nullptr)
    return;

  MarkPresetDirty();

  CancelIRMatch(slot);

  // As with models, a deferred IR load leaves the old IR playing until the
  // measurement finishes, so keep its identity for failure recovery.
  if (!mPendingIRApply[slot].load(std::memory_order_acquire))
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

  WDL_String fileName;
  WDL_String initialDir;

  {
    std::lock_guard<std::mutex> lock(mPathMutex);
    initialDir.Set(mSharedIRPaths[kReverbIRSlot].Get());
  }

  if (initialDir.GetLength() > 0)
    initialDir.remove_filepart();

  pGraphics->PromptForFile(fileName, initialDir, EFileAction::Open, "wav",
                           [this](const WDL_String& chosenFile, const WDL_String&) {
                             if (!mShuttingDown.load(std::memory_order_acquire) && chosenFile.GetLength() > 0)
                               StageReverbIR(chosenFile.Get());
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

void DropbearLoader::StageReverbIR(const char* path)
{
  if (path == nullptr)
    return;

  MarkPresetDirty();

  CancelIRMatch(kReverbIRSlot);

  if (!mPendingIRApply[kReverbIRSlot].load(std::memory_order_acquire))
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
        pButton->SetLabel(hasModel ? modelPaths[b].get_filepart() : "LOAD NAM MODEL");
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
          pButton->SetLabel(irPaths[slot].get_filepart());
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
      pButton->SetLabel(hasReverb ? irPaths[kReverbIRSlot].get_filepart() : "ROOM REVERB IR");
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
