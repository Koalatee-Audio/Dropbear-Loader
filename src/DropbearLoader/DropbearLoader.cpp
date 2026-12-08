#include "DropbearLoader.h"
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
/** Decode a mono/stereo WAV IR into interleaved float samples at host rate. */
bool DecodeConvolutionIR(const std::string& path, double hostSr,
                         std::vector<float>& interleaved, int& outFrames, int& outChannels)
{
  outFrames = 0;
  outChannels = 0;
  interleaved.clear();
  if (path.empty() || hostSr <= 0.0)
    return false;
  try
  {
    double fileSr = 0.0;
    int channels = 1;
    const std::vector<float> data = nam::detail::load_wav_ir(std::filesystem::u8path(path), fileSr, channels);
    channels = std::clamp(channels, 1, 2);
    const int frames = static_cast<int>(data.size() / static_cast<size_t>(channels));
    if (frames <= 0)
      return false;

    // load_wav_ir is channel-major; SetIR expects interleaved. Linearly
    // resample when the WAV rate differs from the host rate.
    const double ratio = (fileSr > 0.0) ? fileSr / hostSr : 1.0;
    const int framesOut = std::clamp(static_cast<int>(std::lround(frames / ratio)), 1,
                                     ConvolutionReverbEffect::kMaxIRTaps);
    interleaved.assign(static_cast<size_t>(framesOut) * static_cast<size_t>(channels), 0.f);
    for (int o = 0; o < framesOut; o++)
    {
      const double srcPos = static_cast<double>(o) * ratio;
      const int i0 = std::min(static_cast<int>(srcPos), frames - 1);
      const int i1 = std::min(i0 + 1, frames - 1);
      const double frac = srcPos - i0;
      for (int c = 0; c < channels; c++)
      {
        const float a = data[static_cast<size_t>(c) * frames + i0];
        const float bval = data[static_cast<size_t>(c) * frames + i1];
        interleaved[static_cast<size_t>(o) * channels + c] = static_cast<float>(a + (bval - a) * frac);
      }
    }
    outFrames = framesOut;
    outChannels = channels;
    return true;
  }
  catch (const std::exception&)
  {
    return false;
  }
}

const IColor kBackgroundColor(255, 22, 24, 28);
const IColor kPanelColor(255, 38, 41, 48);
const IColor kPanelBorderColor(190, 12, 14, 18);
// Full-width footer strip: darker than the canvas so it reads as a separate
// band without adding a raised panel or rounded corners.
const IColor kFooterBackgroundColor(255, 10, 11, 14);
const IColor kFooterBorderColor(255, 6, 7, 9);
const IColor kButtonOffColor(255, 52, 57, 66);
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

    // The wordmark's visible ink is shorter than the 20 px icon box, so a pure
    // centre alignment leaves its bottom ~2 px above the icons. Nudge the text
    // box down so the ink bottom lines up with the icon buttons' bottom edge.
    const IRECT textBounds(logoBounds.R + 7.f, logoBounds.T + 2.f, mRECT.R, logoBounds.B + 2.f);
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
                            .WithColor(kFR, IColor(190, 12, 14, 18))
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
const int kMuteParams[3] = {kLowMute, kMidMute, kHighMute};
const int kSoloParams[3] = {kLowSolo, kMidSolo, kHighSolo};
const int kIRBypassParams[3] = {kLowIRBypass, kMidIRBypass, kHighIRBypass};
const int kEqParams[3][3] = {
  {kEqLow, kEqMid, kEqHigh},
  {kMidEqLow, kMidEqMid, kMidEqHigh},
  {kHighEqLow, kHighEqMid, kHighEqHigh},
};
const int kLevelParams[3] = {kLowLevel, kMidLevel, kHighLevel};
const int kDriveParams[3] = {kLowDrive, kMidDrive, kHighDrive};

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

// Block names used by panel headers and dialog titles. Inactive panels are
// handled separately by BlockHeaderTitle() so they read simply "DISABLED".
const char* BandTitle(int band, int splitMode)
{
  static const char* const titles[3][3] = {
    {"FULL RANGE", "MID", "HIGH"},
    {"LOW", "MID + HIGH", "HIGH"},
    {"LOW", "MID", "HIGH"},
  };

  if (band < 0 || band >= 3 || splitMode < 0 || splitMode > 2)
    return "";

  return titles[splitMode][band];
}

const char* BlockTitle(int block, bool ampMode, int ampCountIndex, int splitMode)
{
  if (ampMode)
  {
    // AMP count 0 -> one centre/full-range block; 1 -> L/R pair; 2 -> L/C/R.
    static const char* const ampTitles[3][3] = {
      {"CENTER", "AMP 2", "AMP 3"},
      {"LEFT", "RIGHT", "AMP 3"},
      {"LEFT", "CENTER", "RIGHT"},
    };

    if (block < 0 || block >= 3)
      return "";

    return ampTitles[std::clamp(ampCountIndex, 0, 2)][block];
  }

  return BandTitle(block, splitMode);
}

// A block participates in the current topology when its index is at or below
// the active block count: the split mode in SPLIT, the amp count in AMP.
bool IsBlockActive(int block, bool ampMode, int ampCountIndex, int splitMode)
{
  const int numBlocks = static_cast<int>(std::size(kBandColors));
  const int active = DspUtils::ResolveRoutingLayout(ampMode, ampCountIndex, splitMode, false).activeBlocks - 1;

  return block >= 0 && block < numBlocks && block <= active;
}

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
    IRECT(panel.R - 36.f, panel.T + 8.f, panel.R - 12.f, panel.T + 32.f),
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
constexpr float kBandsRowHeight = 230.f;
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

constexpr int kMatchBlockSize = 512;
constexpr double kMatchMaxGainDb = 30.0;
constexpr double kMatchSmoothSeconds = 0.03;

void ScaleBlock(iplug::sample* buffer, int nFrames, iplug::sample gain)
{
  if (gain == static_cast<iplug::sample>(1.0))
    return;

  for (int i = 0; i < nFrames; i++)
    buffer[i] *= gain;
}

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
  mMakeGraphicsFunc = [&]() {
    return MakeGraphics(*this, PLUG_WIDTH, PLUG_HEIGHT, PLUG_FPS, GetScaleForScreen(PLUG_WIDTH, PLUG_HEIGHT));
  };

  mLayoutFunc = [this](IGraphics* pGraphics) {
    pGraphics->AttachCornerResizer(EUIResizerMode::Scale, false);
    pGraphics->AttachPanelBackground(kBackgroundColor);
    // Use iPlug's drawn text entry instead of the native Windows EDIT overlay.
    // The native control paints white before IGraphics stores the styled colors
    // and never invalidates itself, so dark fields can stay white with white
    // text. The drawn control respects the colors passed to CreateTextEntry().
    pGraphics->AttachTextEntryControl();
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
    // the two never collide at the fixed 960 px editor width.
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
    // 10 px gutter and 3 px spacing of Reset / Rename / Trash on its right. At
    // the fixed 960 px width the left group spans x=248..308, clear of the brand.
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
                           kArrowText.WithSize(24.f));
    mPresetNavControl->SetTooltip("Previous / preset name / next. Click the name to browse and load a preset.");
    pGraphics->AttachControl(mPresetNavControl, kCtrlPresetName);

    // Global settings now live in a dedicated footer below the CAB/ROOM row.

    // ---------------------------------------------------------------------
    // Global row: input meter, main knobs, output meter
    // ---------------------------------------------------------------------
    // The preset header and the global row are separated by one 12 px gutter.
    const IRECT globalRow(inner.L, presetHeader.B + 12.f, inner.R, presetHeader.B + 12.f + kGlobalRowHeight);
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
                            "per-channel LED latch peaks at or above 0 dBFS for 1.5 s; click an LED to clear it.");
    pGraphics->AttachControl(pInputMeter, kCtrlInputMeter);

    auto* pOutputMeter = new GainMeterControl(outputMeterArea, "OUT", meterStyle, MeterScaleSide::Right);
    pOutputMeter->SetTooltip("Final level after OUTPUT gain and reverb. The red strip and per-channel LED latch "
                             "peaks at or above 0 dBFS for 1.5 s; click an LED to clear it.");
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
    pGate->SetTooltip("Click the left side to enable/disable the gate; once enabled, click the cog to edit attack, "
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

    // Two labelled section strips. PRE FX / POST FX sit immediately after
    // their section caption and use the shared control height.
    const IText sectionCaption(UiFont::kFlag, kPresetSecondaryTextColor, nullptr, EAlign::Near, EVAlign::Middle);
    IRECT ampsCaptionMeasure;
    IRECT roomCaptionMeasure;
    pGraphics->MeasureText(sectionCaption, "AMPS / BANDS", ampsCaptionMeasure);
    pGraphics->MeasureText(sectionCaption, "CAB / ROOM", roomCaptionMeasure);

    const float ampsCaptionRight = ampsHeaderArea.L + 2.f + ampsCaptionMeasure.W() + 4.f;
    const float roomCaptionRight = cabRoomHeaderArea.L + 2.f + roomCaptionMeasure.W() + 4.f;
    pGraphics->AttachControl(new ITextControl(
      IRECT(ampsHeaderArea.L + 2.f, ampsHeaderArea.T, ampsCaptionRight, ampsHeaderArea.B),
      "AMPS / BANDS", sectionCaption, COLOR_TRANSPARENT));
    pGraphics->AttachControl(new ITextControl(
      IRECT(cabRoomHeaderArea.L + 2.f, cabRoomHeaderArea.T, roomCaptionRight, cabRoomHeaderArea.B),
      "CAB / ROOM", sectionCaption, COLOR_TRANSPARENT));

    constexpr float kSectionFxWidth = 96.f;
    const float sectionButtonInset = (kAmpsHeaderHeight - kControlHeight) * 0.5f;
    const float preFxLeft = ampsCaptionRight + 12.f;
    const float postFxLeft = roomCaptionRight + 12.f;
    const IRECT preFxRect(preFxLeft, ampsHeaderArea.T + sectionButtonInset,
                          preFxLeft + kSectionFxWidth, ampsHeaderArea.T + sectionButtonInset + kControlHeight);
    const IRECT postFxRect(postFxLeft, cabRoomHeaderArea.T + sectionButtonInset,
                           postFxLeft + kSectionFxWidth,
                           cabRoomHeaderArea.T + sectionButtonInset + kControlHeight);

    auto* pGPre = new SplitButtonControl(
      preFxRect, -1, "PRE FX", kPostFilterColor, kButtonOffColor, kFlagText, kRemixIconText,
      [this](IControl*) {
        if (!mGlobalPre[0].enabled) return;
        OpenGlobalPreFxPopup();
      },
      [this](IControl* ctrl) {
        const bool en = !mGlobalPre[0].enabled;
        for (int pth = 0; pth < kNumPaths; pth++) mGlobalPre[pth].enabled = en;
        MarkPresetDirty();
        if (auto* sb = dynamic_cast<SplitButtonControl*>(ctrl)) sb->SetOn(en);
      });
    pGPre->SetOn(mGlobalPre[0].enabled);
    pGPre->SetTooltip("Click left to toggle the global Pre FX chain; the cog opens the pedal board when enabled");
    pGraphics->AttachControl(pGPre);
    mGlobalPreFxButton = pGPre;

    auto* pGPost = new SplitButtonControl(
      postFxRect, -1, "POST FX", kCompColor, kButtonOffColor, kFlagText, kRemixIconText,
      [this](IControl*) {
        if (!mGlobalPost[0].enabled) return;
        OpenGlobalPostFxPopup();
      },
      [this](IControl* ctrl) {
        const bool en = !mGlobalPost[0].enabled;
        for (int pth = 0; pth < kNumPaths; pth++) mGlobalPost[pth].enabled = en;
        MarkPresetDirty();
        if (auto* sb = dynamic_cast<SplitButtonControl*>(ctrl)) sb->SetOn(en);
      });
    pGPost->SetOn(mGlobalPost[0].enabled);
    pGPost->SetTooltip("Click left to toggle the global Post FX chain (wet-only); the cog opens the pedal board when enabled");
    pGraphics->AttachControl(pGPost);
    mGlobalPostFxButton = pGPost;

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
      const float knobHeight = 132.f;
      const IRECT knobRect(content.L, content.T, content.R - 96.f, content.T + knobHeight);
      const IRECT driveKnob(knobRect.L, knobRect.T, knobRect.MW() - 4.f, knobRect.B);
      const IRECT levelKnob(knobRect.MW() + 4.f, knobRect.T, knobRect.R, knobRect.B);

      auto* pDrive = MakeEditableKnob(driveKnob, kDriveParams[b], "DRIVE", kControlStyle);
      pDrive->SetTooltip("Gain into this band's NAM model. NAM Gain Match is measured before this gain.");
      pGraphics->AttachControl(pDrive);

      auto* pLevel = MakeEditableKnob(levelKnob, kLevelParams[b], "OUT LEVEL", kControlStyle);
      pLevel->SetTooltip("This band's contribution level, applied just before the bands are summed");
      pGraphics->AttachControl(pLevel);

      mAutoLevelButtons[b] = AttachAutoLevelButton(
        pGraphics, kBandAutoLevelTags[b], levelKnob,
        "Auto level: re-measures this block offline and sets OUT LEVEL to the exact value that restores the block's "
        "default volume - Drive 0 dB, flat NAM EQ, POST COMP off. Unchanged settings snap the dial to 0.0 dB; "
        "tweaks that made the block louder land it at a negative value. The button lights up while the background "
        "measurement runs.",
        [this, b](IControl*) { RequestAutoLevel(b); });

      const IRECT flagColumn(content.R - 88.f, content.T, content.R, content.T + knobHeight);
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
          if (!mBlockPre[b][0].enabled) return;
          OpenBlockPreFxPopup(b);
        },
        [this, b](IControl* ctrl) {
          const bool en = !(mBlockPre[b][0].enabled);
          for (int pth = 0; pth < kNumPaths; pth++) mBlockPre[b][pth].enabled = en;
          SyncBlockPreChainRuntimeForBand(b);
          MarkPresetDirty();
          if (auto* sb = dynamic_cast<SplitButtonControl*>(ctrl)) sb->SetOn(en);
        });
      pPreFx->SetOn(mBlockPre[b][0].enabled);
      pPreFx->SetTooltip("Click left side to toggle Pre FX chain; cog opens editor");
      pGraphics->AttachControl(pPreFx);
      mBlockPreFxButtons[b] = pPreFx;
      auto* pPostFx = new SplitButtonControl(
        IRECT(flagColumn.L, postTop, flagColumn.R, postTop + flagHeight), -1,
        "POST FX", kCompColor, kButtonOffColor, fxLabelText, fxIconText,
        [this, b](IControl* ctrl) {
          if (!mBlockPost[b][0].enabled) return;
          OpenBlockPostFxPopup(b);
        },
        [this, b](IControl* ctrl) {
          const bool en = !(mBlockPost[b][0].enabled);
          for (int pth = 0; pth < kNumPaths; pth++) mBlockPost[b][pth].enabled = en;
          SyncBlockPostChainRuntimeForBand(b);
          MarkPresetDirty();
          if (auto* sb = dynamic_cast<SplitButtonControl*>(ctrl)) sb->SetOn(en);
        });
      pPostFx->SetOn(mBlockPost[b][0].enabled);
      pPostFx->SetTooltip("Click left side to toggle Post FX chain; cog opens editor when enabled");
      pGraphics->AttachControl(pPostFx);
      mBlockPostFxButtons[b] = pPostFx;

      const float y = knobRect.B + 6.f;
      const float stepWidth = 26.f;
      const float cogWidth = 26.f;
      const float unloadWidth = 26.f;
      const float buttonGap = 4.f;
      // The prev/load/next buttons form one attached strip. An unload icon sits
      // between that strip and the settings cog.
      const IRECT prevButton(content.L, y, content.L + stepWidth, y + 26.f);
      const IRECT settingsButton(content.R - cogWidth, y, content.R, y + 26.f);
      const IRECT unloadButton(settingsButton.L - buttonGap - unloadWidth, y, settingsButton.L - buttonGap, y + 26.f);
      const IRECT nextButton(unloadButton.L - buttonGap - stepWidth, y, unloadButton.L - buttonGap, y + 26.f);
      const IRECT modelButton(prevButton.R, y, nextButton.L, y + 26.f);

      // Level-match status only; center it under the load button rather than
      // the full panel so it reads as that button's caption.
      const IRECT modelLabel(modelButton.L, modelButton.B + 1.f, modelButton.R, modelButton.B + 18.f);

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
                            "footer.");
      auto* pUnload = new ActionButtonControl(unloadButton, [this, b](IControl*) { ClearModel(b); },
                                              ICON_RI_DELETE_BIN_LINE, kButtonOffColor, kRemixIconButtonText, false,
                                              ActionButtonControl::CornerStyle::None);
      pUnload->SetTooltip("Unload the NAM model in this slot");
      pGraphics->AttachControl(pUnload, kNamUnloadTags[b]);

      pGraphics->AttachControl(pSettings, kNamSettingsTags[b]);
    }

    // ---------------------------------------------------------------------
    // CAB + ROOM: cabinet IRs (2/3) beside the final reverb (1/3)
    // ---------------------------------------------------------------------
    const float cabRoomGap = 12.f;
    const float cabWidth = (cabRoomRow.W() - cabRoomGap) * (2.f / 3.f);
    const IRECT cabPanel(cabRoomRow.L, cabRoomRow.T, cabRoomRow.L + cabWidth, cabRoomRow.B);
    const IRECT roomPanel(cabPanel.R + cabRoomGap, cabRoomRow.T, cabRoomRow.R, cabRoomRow.B);

    pGraphics->AttachControl(new RoundedPanelControl(cabPanel, kPanelColor, kPanelBorderColor));
    pGraphics->AttachControl(new RoundedPanelControl(roomPanel, kPanelColor, kPanelBorderColor));

    // CAB: three full-size dials on the left, two stacked IR loaders on the right.
    const IRECT cabInner = cabPanel.GetPadded(-10.f);
    const IRECT cabDialArea(cabInner.L, cabInner.T + 6.f, cabInner.L + 320.f, cabInner.B - 6.f);
    const IRECT irInCell = ColumnRect(cabDialArea, 0, 3, 12.f);
    const IRECT irOutCell = ColumnRect(cabDialArea, 1, 3, 12.f);
    const IRECT mixSpan = ColumnRect(cabDialArea, 2, 3, 12.f);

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

    mGlobalIRMixControl = MakeEditableKnob(mixSpan, kSharedIRMix, "MIX", kControlStyle);
    mGlobalIRMixControl->SetTooltip("Crossfades IR A and B for the whole signal. Stereo and AMP routing replace this "
                                     "with independent per-path mix knobs.");
    pGraphics->AttachControl(mGlobalIRMixControl);

    mIRMixLeftControl = MakeEditableKnob(SmallKnobCell(mixSpan, 0, 3), kIRMixLeft, "L MIX", kSmallControlStyle);
    mIRMixLeftControl->SetTooltip("IR A/B crossfade for amp 1 / the left side. 0% is IR A, 100% is IR B; a single "
                                   "loaded IR always runs at full level.");
    pGraphics->AttachControl(mIRMixLeftControl);

    mIRMixCenterControl = MakeEditableKnob(SmallKnobCell(mixSpan, 1, 3), kIRMixCenter, "C MIX", kSmallControlStyle);
    mIRMixCenterControl->SetTooltip("IR A/B crossfade for the centre amp in three-amp mode. The 50% default feeds "
                                     "half of both IRs into the centre output.");
    pGraphics->AttachControl(mIRMixCenterControl);

    mIRMixRightControl = MakeEditableKnob(SmallKnobCell(mixSpan, 2, 3), kIRMixRight, "R MIX", kSmallControlStyle);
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
    constexpr float levelGap = 6.f;

    for (int slot = 0; slot < 2; slot++)
    {
      const float groupTop = cabSlots.T + slot * (slotGroupHeight + slotGroupGap);
      const IRECT levelRect(cabSlots.L, groupTop, cabSlots.L + levelWidth, groupTop + 62.f);
      const IRECT fileRow(cabSlots.L + levelWidth + levelGap, groupTop + 6.f, cabSlots.R, groupTop + 34.f);
      const IRECT prevButton(fileRow.L, fileRow.T, fileRow.L + stepWidth, fileRow.B);
      const IRECT clearButton(fileRow.R - clearWidth, fileRow.T, fileRow.R, fileRow.B);
      // Only the unload icon stays separated from the attached file strip.
      const IRECT nextButton(clearButton.L - clearGap - stepWidth, fileRow.T, clearButton.L - clearGap, fileRow.B);
      const IRECT loadButton(prevButton.R, fileRow.T, nextButton.L, fileRow.B);

      WDL_String levelLabel;
      levelLabel.SetFormatted(16, "IR %c dB", slot == 0 ? 'A' : 'B');
      auto* pLevel = MakeEditableKnob(levelRect, slot == 0 ? kIRALevel : kIRBLevel, levelLabel.Get(), kSmallControlStyle);
      pLevel->SetTooltip("Manual trim for this cabinet IR slot, applied after output matching. Use it when matching "
                         "is off or when a capture needs a small level correction.");
      pGraphics->AttachControl(pLevel);
      mIRLevelControls[slot] = pLevel;

      WDL_String loadText;
      loadText.SetFormatted(32, "LOAD IR %c", slot == 0 ? 'A' : 'B');

      // Gain-match status only; the filename lives in the button above.
      const IRECT slotLabel(fileRow.L, fileRow.B + 2.f, fileRow.R, fileRow.B + 20.f);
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
    const int reverbKnobParams[4] = {kReverbLevelDb, kReverbTrimDb, kReverbIRHighPassHz, kReverbIRLowPassHz};
    const char* const reverbKnobLabels[4] = {"REVERB OUT", "IR TRIM", "HIGH PASS", "LOW PASS"};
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

      switch (i)
      {
        case 0:
          pKnob->SetTooltip("Calibrated wet send in dB. Dry is never attenuated. 0 dB puts a matched reverb about 12 "
                            "dB below the dry signal; -60 dB is effectively off.");
          break;
        case 1:
          pKnob->SetTooltip("Manual trim after the reverb output match and before REVERB OUT. Use it to correct "
                            "an IR you personally find too hot or too quiet.");
          break;
        case 2:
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
      pGraphics, kCtrlAutoReverbOut, roomCells[0],
      "Auto level: re-measures the reverb wet path offline and sets REVERB OUT to the exact value that restores the "
      "wet send's default volume - IR TRIM 0 dB with fully open HIGH PASS and LOW PASS. Unchanged settings snap the "
      "dial to 0.0 dB; tweaks that made the reverb louder land it at a negative value. The button lights up while "
      "the background measurement runs.",
      [this](IControl*) { RequestAutoLevel(kAutoSlotReverbOut); });

    mReverbLevelControl = reverbKnobs[0];
    mReverbTrimControl = reverbKnobs[1];
    mReverbHighPassControl = reverbKnobs[2];
    mReverbLowPassControl = reverbKnobs[3];

    const IRECT reverbFileRow(roomInner.L, roomInner.B - 48.f, roomInner.R, roomInner.B - 20.f);
    const IRECT reverbPrevButton(reverbFileRow.L, reverbFileRow.T, reverbFileRow.L + stepWidth,
                                 reverbFileRow.B);
    const IRECT reverbClearButton(reverbFileRow.R - clearWidth, reverbFileRow.T, reverbFileRow.R,
                                  reverbFileRow.B);
    const IRECT reverbNextButton(reverbClearButton.L - clearGap - stepWidth, reverbFileRow.T,
                                 reverbClearButton.L - clearGap, reverbFileRow.B);
    const IRECT reverbLoadButton(reverbPrevButton.R, reverbFileRow.T, reverbNextButton.L, reverbFileRow.B);
    const IRECT reverbStatus(reverbPrevButton.L, reverbFileRow.B + 2.f, reverbNextButton.R,
                             reverbFileRow.B + 18.f);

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

    // Left column: status, then the complete BAND SPLIT group. Middle: the
    // global NAM mode switch. Right: OUTPUT MATCH and the BPM box. The swap
    // puts the split controls immediately after the status readouts and moves
    // NAM mode into the middle of the strip.
    const IRECT footerStatus(footer.L + kFooterSidePadding, footerButtonTop,
                             footer.L + kFooterSidePadding + kFooterStatusWidth, footerButtonBottom);
    constexpr float kFooterBandLimitWidth = 92.f;
    constexpr float kFooterGroupGap = 8.f;
    constexpr float kFooterBpmWidth = 64.f;

    const char* const methodLabels[] = {"BW2", "LR2", "LR4"};
    const char* const matchLabels[] = {"NAM", "CAB", "REVERB"};
    const char* const namSizeLabels[] = {"FULL", "LITE"};
    const float footerSplitLabelWidth = FooterLabelWidth(*pGraphics, kFlagText, "BAND SPLIT");
    const float footerSplitStripWidth = FooterSegmentWidth(*pGraphics, kFlagText, methodLabels, 3) * 3.f;
    const float footerMatchWidth = FooterLabelWidth(*pGraphics, kFlagText, "OUTPUT MATCH")
                                   + FooterSegmentWidth(*pGraphics, kFlagText, matchLabels, 3) * 3.f;
    const float namLabelWidth = FooterLabelWidth(*pGraphics, kFlagText, "NAM MODE");
    const float namStripWidth = FooterSegmentWidth(*pGraphics, kFlagText, namSizeLabels, 2) * 2.f;
    const float namModeGroupWidth = namLabelWidth + namStripWidth;

    const float splitLeft = footerStatus.R + kFooterGroupGap;
    const IRECT footerSplit(splitLeft, footerButtonTop,
                            splitLeft + footerSplitLabelWidth + footerSplitStripWidth, footerButtonBottom);
    const IRECT footerBandLimit(footerSplit.R + kFooterGroupGap, footerButtonTop,
                                footerSplit.R + kFooterGroupGap + kFooterBandLimitWidth, footerButtonBottom);
    const IRECT footerBpm(footer.R - kFooterSidePadding - kFooterBpmWidth, footerButtonTop,
                          footer.R - kFooterSidePadding, footerButtonBottom);
    const float matchRight = footerBpm.L - kFooterGroupGap;

    // NAM mode sits in the middle; OUTPUT MATCH takes the remaining width and
    // scales its label/segments to the rect it is given.
    const IRECT namSizeGroup(footerBandLimit.R + kFooterGroupGap, footerButtonTop,
                             footerBandLimit.R + kFooterGroupGap + namModeGroupWidth, footerButtonBottom);
    const float matchLeftLimit = namSizeGroup.R + kFooterGroupGap;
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

    // "NAM MODE" is one global switch, so a preset can only ever be fully
    // FULL or fully LITE.
    {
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

    mFooterSplitMethodControl = new FooterSplitMethodControl(footerSplit, kCrossoverAlign, methodLabels, kFlagText,
                                                             kPostFilterColor, kButtonOffColor);
    mFooterSplitMethodControl->SetTooltip(
      "BAND SPLIT chooses the crossover alignment: BW2 (12 dB/oct, +3 dB at the split), LR2 (12 dB/oct, flat sum "
      "when the high side is inverted) or LR4 (the original 24 dB/oct flat split, and the default). Disabled in AMP "
      "mode, where every block is full range.");
    pGraphics->AttachControl(mFooterSplitMethodControl, kCtrlFooterSplitMethod);

    auto* pBandLimit =
      new FlagButtonControl(footerBandLimit, kPostFilter, "BAND LIMIT", kPostFilterColor, kButtonOffColor, kFlagText);
    pBandLimit->SetTooltip(
      "BAND LIMIT re-applies each band's crossover after its model. Disabled in AMP mode, where every block is full "
      "range.");
    pGraphics->AttachControl(pBandLimit);

    mFooterMatchControl = new FooterMatchControl(footerRight, kNamGainMatch, kIRGainMatch, kReverbMatchEnable,
                                                 kFlagText, kPostFilterColor, kButtonOffColor);
    mFooterMatchControl->SetTooltip(
      "OUTPUT MATCH has three independent switches: NAM measures each model once, CAB measures cabinet IRs A/B once "
      "for unity output, and REVERB measures the final reverb IR to a calibrated ambience level.");
    pGraphics->AttachControl(mFooterMatchControl, kCtrlFooterMatch);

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
            "Model size FULL / LITE is set globally in the footer.", hintText, COLOR_TRANSPARENT));

          const IVStyle popupStyle = MakePopupStyle();

          const IRECT eqArea(panel.L + 20.f, panel.T + 96.f, panel.R - 20.f, panel.B - 20.f);
          const char* const eqLabels[3] = {"EQ LOW", "EQ MID", "EQ HIGH"};
          const char* const eqTips[3] = {
            "120 Hz low shelf, ±15 dB",
            "1.2 kHz bell, ±15 dB",
            "5 kHz high shelf, ±15 dB",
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
          mFxBoard = new FxPedalBoardControl(board, MakeFxBoardCallbacks(FxChainScope::BlockPost, 0),
                                             IText(UiFont::kFlag, EAlign::Center, kFlagText.mFGColor));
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

  ResetAudioState(sampleRate);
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

void DropbearLoader::ResetAudioState(double sampleRate)
{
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

  mNeedsSlimUpdate.store(true);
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

void DropbearLoader::ProcessBlock(sample** inputs, sample** outputs, int nFrames)
{
  // Publish the tempo once per block so future time-based effects can read a
  // stable value. Plugin builds follow the DAW; standalone uses the editable
  // kBpm parameter.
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

  // Apply a staged FX chain edit on the audio thread so DSP state is never
  // mutated by the UI thread mid-block.
  if (mNeedsFxEdit.exchange(false, std::memory_order_acq_rel))
    ApplyPendingFxEdit(CurrentSampleRate());

  const int nChansIn = std::max(NInChansConnected(), 0);
  const int nChansOut = std::max(NOutChansConnected(), 0);

  if (nChansOut == 0)
    return;

#if defined(APP_API)
  const auto cpuBlockStart = std::chrono::steady_clock::now();
#endif

  // A routing switch changes which stateful chains are running. Reset them on
  // the audio thread before applying any queued model/IR mutations. This is a
  // safe reset (avoids stale filter/detector/convolution state) but may be
  // audible as a brief drop; routing toggles are not expected to be automated.
  if (mNeedsRoutingReset.exchange(false, std::memory_order_acq_rel))
    ResetAudioState(CurrentSampleRate());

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

  const sample inputGain = static_cast<sample>(DBToAmp(GetParam(kInputGain)->Value()));
  const sample outputGain = static_cast<sample>(DBToAmp(GetParam(kOutputGain)->Value()));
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

  const sample sharedIRInGain = static_cast<sample>(DBToAmp(GetParam(kSharedIRIn)->Value()));
  const sample sharedIROutGain = static_cast<sample>(DBToAmp(GetParam(kSharedIROut)->Value()));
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

    // Inactive blocks receive no detector input. Flush them so switching back to
    // a wider topology cannot resume from a stale envelope.
    for (int b = activeBlocks; b < kNumBands; b++)
      mBlockPost[b][path].Flush();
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

    for (int i = 0; i < numFrames; i++)
      blockBuffer[i] *= blockGain[block] * static_cast<sample>(mBandFadeSmoother[block][path].Step(blockTarget[block]));
  };

  for (int offset = 0; offset < nFrames; offset += BandSplitter::kMaxBlockSize)
  {
    const int numFrames = std::min(BandSplitter::kMaxBlockSize, nFrames - offset);

    // Build raw input paths first. Legacy routing averages connected inputs to
    // mono and optionally duplicates it; stereo input keeps L/R separate.
    // Three-amp stereo uses L / centre-sum / R so the centre amp sits between
    // the outer two. Mono sources are duplicated to every amp.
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
      for (int i = 0; i < numFrames; i++)
        mInput[path][i] *= inputGain;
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

      ScaleBlock(mMix[path].data(), numFrames, sharedIRInGain);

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

      ScaleBlock(mMix[path].data(), numFrames, sharedIROutGain);
    }

    // Bypassed blocks join the IR-processed mix here, after the IR trims.
    for (int path = 0; path < activePaths; path++)
    {
      for (int i = 0; i < numFrames; i++)
        mMix[path][i] += mDry[path][i];
    }

    {
      iplug::sample* outL = mOutputMeterBuffer.data();
      iplug::sample* outR = outL + BandSplitter::kMaxBlockSize;

      if (!layout.ampMode || layout.ampCount == 1)
      {
        if (activePaths == 1)
        {
          for (int i = 0; i < numFrames; i++)
          {
            const sample out = outputGain * mMix[0][i];
            mMix[0][i] = out;
            outL[i] = outR[i] = out;
          }
        }
        else if (outputStereo)
        {
          for (int i = 0; i < numFrames; i++)
          {
            const sample left = outputGain * mMix[0][i];
            const sample right = outputGain * mMix[1][i];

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
            const sample out = outputGain * ((mMix[0][i] + mMix[1][i]) * static_cast<sample>(0.5));

            outL[i] = outR[i] = out;
          }
        }
      }
      else if (layout.ampCount == 2)
      {
        // Two amps are always stereo: amp 1 to output 1, amp 2 to output 2.
        for (int i = 0; i < numFrames; i++)
        {
          const sample left = outputGain * mMix[0][i];
          const sample right = outputGain * mMix[1][i];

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
          const sample left = outputGain * mMix[0][i];
          const sample center = outputGain * mMix[1][i];
          const sample right = outputGain * mMix[2][i];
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
  }

#if defined(APP_API)
  RecordCpuBlock(cpuBlockStart);
#endif
}

#endif // IPLUG_DSP

#if defined(APP_API)
#if defined(OS_WIN)
void DropbearLoader::OpenStandaloneAudioSettings()
{
  IGraphics* pGraphics = GetUI();

  if (pGraphics == nullptr)
    return;

  HWND plugWnd = reinterpret_cast<HWND>(pGraphics->GetWindow());

  if (plugWnd == nullptr)
    return;

  HWND root = GetAncestor(plugWnd, GA_ROOT);

  // Post instead of Send so the modal Preferences dialog cannot block the UI
  // thread that is handling this click.
  if (root != nullptr)
    PostMessageW(root, WM_COMMAND, MAKEWPARAM(ID_PREFERENCES, 0), 0);
}

void DropbearLoader::ApplyStandaloneIcon()
{
  if (mStandaloneIconApplied)
    return;

  IGraphics* pGraphics = GetUI();
  if (pGraphics == nullptr)
    return;

  HWND plugWnd = reinterpret_cast<HWND>(pGraphics->GetWindow());
  if (plugWnd == nullptr)
    return;

  HWND root = GetAncestor(plugWnd, GA_ROOT);
  if (root == nullptr)
    return;

  const int bigW = GetSystemMetrics(SM_CXICON);
  const int bigH = GetSystemMetrics(SM_CYICON);
  const int smallW = GetSystemMetrics(SM_CXSMICON);
  const int smallH = GetSystemMetrics(SM_CYSMICON);

  mStandaloneIconBig = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDI_ICON1), IMAGE_ICON,
                                                     bigW > 0 ? bigW : 32, bigH > 0 ? bigH : 32, LR_DEFAULTCOLOR));
  mStandaloneIconSmall = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDI_ICON1), IMAGE_ICON,
                                                       smallW > 0 ? smallW : 16, smallH > 0 ? smallH : 16, LR_DEFAULTCOLOR));

  if (mStandaloneIconBig != nullptr)
    SendMessageW(root, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(mStandaloneIconBig));
  if (mStandaloneIconSmall != nullptr)
    SendMessageW(root, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(mStandaloneIconSmall));

  mStandaloneIconApplied = (mStandaloneIconBig != nullptr) || (mStandaloneIconSmall != nullptr);
}

void DropbearLoader::ApplyStandaloneDarkMode()
{
  if (mStandaloneDarkModeApplied)
    return;

  IGraphics* pGraphics = GetUI();

  if (pGraphics == nullptr)
    return;

  HWND plugWnd = reinterpret_cast<HWND>(pGraphics->GetWindow());

  if (plugWnd == nullptr)
    return;

  HWND root = GetAncestor(plugWnd, GA_ROOT);

  if (root == nullptr)
    return;

  BOOL dark = TRUE;
  DwmSetWindowAttribute(root, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
  // One attempt per window. If the OS or SDK cannot honour the attribute, the
  // native chrome simply stays in its default theme.
  mStandaloneDarkModeApplied = true;
}

void DropbearLoader::CenterStandalonePreferences()
{
  HWND dlg = FindWindowW(nullptr, L"Preferences");

  if (dlg == nullptr)
  {
    // Ready for the next time the dialog is opened.
    mPreferencesCentered = false;
    return;
  }

  if (mPreferencesCentered)
    return;

  DWORD dlgPid = 0;
  GetWindowThreadProcessId(dlg, &dlgPid);

  if (dlgPid != GetCurrentProcessId())
    return;

  HWND owner = GetWindow(dlg, GW_OWNER);

  if (owner == nullptr)
    return;

  RECT ownerRect;
  RECT dlgRect;

  if (!GetWindowRect(owner, &ownerRect) || !GetWindowRect(dlg, &dlgRect))
    return;

  // DS_CENTER centres on the monitor, not on the app window. Reposition once
  // so the iPlug2-owned dialog sits over the window that opened it.
  const int x = ownerRect.left + ((ownerRect.right - ownerRect.left) - (dlgRect.right - dlgRect.left)) / 2;
  const int y = ownerRect.top + ((ownerRect.bottom - ownerRect.top) - (dlgRect.bottom - dlgRect.top)) / 2;
  SetWindowPos(dlg, nullptr, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
  mPreferencesCentered = true;
}
#endif // OS_WIN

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

double DropbearLoader::GetDeviceLatencyMs() const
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

  const UINT buffer = GetPrivateProfileIntA("audio", "buffer", 0, iniPath.c_str());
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

bool DropbearLoader::PresetSnapshot::operator==(const PresetSnapshot& other) const
{
  // Parameters are step-quantised, but a value restored through
  // SetNormalized()/FromNormalized() can differ from the raw baseline value by
  // a ULP. Compare with a tolerance well below every parameter step so float
  // noise cannot make an untouched preset look modified.
  for (size_t i = 0; i < params.size(); i++)
  {
    if (std::fabs(params[i] - other.params[i]) > 1e-9)
      return false;
  }

  return models == other.models && irs == other.irs && folder == other.folder && name == other.name;
}

void DropbearLoader::RefreshPresetParamCache()
{
  // Called on the UI thread after a restore; stores are lock-free so a
  // concurrent automation callback never blocks here either.
  for (int i = 0; i < kNumParams; i++)
    mPresetParamCache[static_cast<size_t>(i)].store(GetParam(i)->Value(), std::memory_order_release);
}

DropbearLoader::PresetSnapshot DropbearLoader::CapturePresetSnapshot() const
{
  PresetSnapshot snapshot;

  // Parameter values are cached from OnParamChange() instead of being read
  // ad-hoc here, so a comparison cannot mix values from different edits.
  for (int i = 0; i < kNumParams; i++)
    snapshot.params[static_cast<size_t>(i)] = mPresetParamCache[static_cast<size_t>(i)].load(std::memory_order_acquire);

  {
    std::lock_guard<std::mutex> lock(mPathMutex);

    for (int b = 0; b < kNumBands; b++)
      snapshot.models[static_cast<size_t>(b)] =
        mModelPaths[b].Get() != nullptr ? mModelPaths[b].Get() : "";

    for (int slot = 0; slot < kNumIRFiles; slot++)
      snapshot.irs[static_cast<size_t>(slot)] =
        mSharedIRPaths[slot].Get() != nullptr ? mSharedIRPaths[slot].Get() : "";
  }

  {
    std::lock_guard<std::mutex> lock(mPresetStateMutex);
    snapshot.folder = mPresetFolder;
    snapshot.name = mPresetName;
  }

  return snapshot;
}

void DropbearLoader::SetPresetBaseline()
{
  RefreshPresetParamCache();
  PresetSnapshot snapshot = CapturePresetSnapshot();

  {
    std::lock_guard<std::mutex> lock(mPresetSnapshotMutex);
    mSavedPresetSnapshot = std::move(snapshot);
  }

  mPresetDirty.store(false, std::memory_order_release);
}

void DropbearLoader::UpdatePresetDirtyState()
{
  if (mPresetDirtySuppression.load(std::memory_order_acquire) > 0)
    return;

  const PresetSnapshot current = CapturePresetSnapshot();
  bool dirty = false;

  {
    std::lock_guard<std::mutex> lock(mPresetSnapshotMutex);
    dirty = !(current == mSavedPresetSnapshot);
  }

  mPresetDirty.store(dirty, std::memory_order_release);
}

void DropbearLoader::MarkPresetDirty()
{
  if (mPresetDirtySuppression.load(std::memory_order_acquire) > 0)
    return;

  // OnParamChange can be called on the audio thread, so keep this path cheap.
  // OnIdle reconciles the flag against the real state, which also clears the
  // misleading dot after a restore touches every parameter.
  if (!mPresetDirty.exchange(true, std::memory_order_release))
    mNeedsPresetUiUpdate.store(true, std::memory_order_release);
}

DropbearLoader::PresetDirtySuppression::PresetDirtySuppression(DropbearLoader& plugin) : plugin(plugin)
{
  plugin.mPresetDirtySuppression.fetch_add(1, std::memory_order_acq_rel);
}

DropbearLoader::PresetDirtySuppression::~PresetDirtySuppression()
{
  plugin.mPresetDirtySuppression.fetch_sub(1, std::memory_order_acq_rel);
}

void DropbearLoader::SetParameterValue(int paramIdx, double value)
{
  if (paramIdx < 0 || paramIdx >= kNumParams)
    return;

  IParam* pParam = GetParam(paramIdx);

  if (std::fabs(pParam->Value() - value) < 1e-9)
    return;

  // Publish the value first so the audio thread sees it immediately, then let
  // iPlug notify the host and both parameter callbacks. The guard prevents the
  // nested OnParamChange() from repeating forced routing decisions.
  mApplyingForcedParam.store(true, std::memory_order_release);
  pParam->Set(value);
  SendParameterValueFromUI(paramIdx, pParam->GetNormalized());
  mApplyingForcedParam.store(false, std::memory_order_release);
}

void DropbearLoader::RefreshPresetUi()
{
  UpdatePresetDirtyState();

  std::string folder;
  std::string name;
  bool dirty = false;

  {
    std::lock_guard<std::mutex> lock(mPresetStateMutex);
    folder = mPresetFolder;
    name = mPresetName;
    dirty = mPresetDirty.load(std::memory_order_acquire);
  }

  if (mPresetNavControl)
    mPresetNavControl->SetInfo(name.empty() ? "New Preset" : name.c_str(), dirty);

  // An unsaved New Preset can step to the first saved preset; a loaded preset
  // needs at least one sibling. A folder holding only the current preset has
  // nowhere to step, so both arrows in the grouped control stay disabled.
  const size_t count = PresetManager::ListPresets(folder).size();
  const bool hasOther = count > (name.empty() ? 0u : 1u);

  if (mPresetNavControl)
    mPresetNavControl->SetArrowsEnabled(hasOther);

  if (IGraphics* pGraphics = GetUI())
  {
    const auto setDisabled = [pGraphics](int tag, bool disabled) {
      if (auto* pButton = dynamic_cast<PresetIconButtonControl*>(pGraphics->GetControlWithTag(tag)))
        pButton->SetDisabled(disabled);
    };

    // New is pointless at a clean, unnamed New Preset; Reset needs a loaded,
    // modified preset to return to; Rename and Trash need a loaded file.
    setDisabled(kCtrlPresetNew, name.empty() && !dirty);
    setDisabled(kCtrlPresetReset, name.empty() || !dirty);
    setDisabled(kCtrlPresetRenameButton, name.empty());
    setDisabled(kCtrlPresetDelete, name.empty());
  }

  UpdatePresetManagerLists();
}

void DropbearLoader::RequestPresetChange(std::function<void()> action)
{
  if (!action)
    return;

  UpdatePresetDirtyState();

  if (!mPresetDirty.load(std::memory_order_acquire))
  {
    action();
    return;
  }

  IGraphics* pGraphics = GetUI();

  if (pGraphics == nullptr)
    return;

  std::string folder;
  std::string name;

  {
    std::lock_guard<std::mutex> lock(mPresetStateMutex);
    folder = mPresetFolder;
    name = mPresetName;
  }

  // Name the preset being abandoned. Root is the browser's "All Presets" row,
  // and an unnamed, edited preset is the "New Preset" state.
  std::string identity;

  if (name.empty())
    identity = "New Preset";
  else
  {
    identity = folder.empty() ? "All Presets" : folder;
    identity += " / ";
    identity += name;
  }

  const std::string message = "The currently active preset (" + identity + ") has unsaved changes. Discard them?";

  const auto guard = mPresetChangeAlive;
  pGraphics->ShowMessageBox(message.c_str(), "Unsaved preset changes",
                            kMB_YESNO,
                            [guard, action](EMsgBoxResult result) {
                              if (result == kYES)
                                guard->Invoke([action]() { action(); });
                            });
}

void DropbearLoader::StepPreset(int direction)
{
  std::string folder;
  std::string currentName;

  {
    std::lock_guard<std::mutex> lock(mPresetStateMutex);
    folder = mPresetFolder;
    currentName = mPresetName;
  }

  const std::vector<std::string> presets = PresetManager::ListPresets(folder);

  if (presets.empty())
    return;

  int selected = -1;

  for (size_t i = 0; i < presets.size(); i++)
  {
    if (presets[i] == currentName)
    {
      selected = static_cast<int>(i);
      break;
    }
  }

  const int count = static_cast<int>(presets.size());
  const int index = selected < 0 ? (direction > 0 ? 0 : count - 1) : (selected + direction + count) % count;
  const std::string name = presets[static_cast<size_t>(index)];

  RequestPresetChange([this, folder, name]() { LoadPreset(folder, name); });
}

void DropbearLoader::LoadPreset(const std::string& folder, const std::string& name)
{
  iplug::IByteChunk chunk;

  if (!PresetManager::Read(folder, name, chunk))
  {
    ReportLoadError("Could not load preset", "The preset file could not be read: " + folder + "/" + name);
    return;
  }

  int endPos = -1;

  {
    const PresetDirtySuppression suppress(*this);
    endPos = UnserializeState(chunk, 0);
  }

  if (endPos < 0)
  {
    ReportLoadError("Could not load preset", "The preset file has an unsupported state format.");
    return;
  }

  {
    std::lock_guard<std::mutex> lock(mPresetStateMutex);
    mPresetFolder = folder;
    mPresetName = name;
    mPresetBrowserFolder = folder;
  }

  SetPresetBaseline();
  OnRestoreState();
  DirtyParametersFromUI();
  RefreshFxButtonStates();
  mNeedsPresetUiUpdate.store(true, std::memory_order_release);
}

void DropbearLoader::SavePreset(const std::string& requestedFolder, const std::string& requestedName)
{
  if (!PresetManager::IsValidFolder(requestedFolder) || !PresetManager::IsValidName(requestedName))
  {
    ReportLoadError("Could not save preset", "Enter a valid preset name and folder before saving.");
    return;
  }

  const std::string folder = requestedFolder;
  const std::string name = requestedName;

  if (!folder.empty() && !PresetManager::FolderExists(folder))
  {
    ReportLoadError("Could not save preset", "The folder \"" + folder + "\" does not exist. Create it first.");
    return;
  }

  IByteChunk chunk;
  const bool ok = SerializePresetState(chunk, folder, name) && PresetManager::Write(folder, name, chunk);

  if (!ok)
  {
    ReportLoadError("Could not save preset", "Check the preset name and that the AppData folder is writable.");
    return;
  }

  {
    std::lock_guard<std::mutex> lock(mPresetStateMutex);
    mPresetFolder = folder;
    mPresetName = name;
    mPresetBrowserFolder = folder;
    mPresetDirty.store(false, std::memory_order_release);
  }

  SetPresetBaseline();
  mNeedsPresetUiUpdate.store(true, std::memory_order_release);
}

void DropbearLoader::RenamePreset(const std::string& folder,
                               const std::string& oldName,
                               const std::string& requestedName)
{
  if (!PresetManager::IsValidFolder(folder) || !PresetManager::IsValidName(oldName) ||
      !PresetManager::IsValidName(requestedName))
  {
    ReportLoadError("Could not rename preset", "Enter a valid preset name before renaming.");
    return;
  }

  const std::string safeName = requestedName;

  if (safeName == oldName)
    return;

  if (PresetManager::Exists(folder, safeName))
  {
    ReportLoadError("Could not rename preset",
                    "A preset named \"" + safeName + "\" already exists in " +
                      (folder.empty() ? "the root folder" : folder) + ".");
    return;
  }

  // v20 has no stored identity, so a filesystem rename is atomic and lossless.
  if (!PresetManager::Rename(folder, oldName, safeName))
  {
    ReportLoadError("Could not rename preset", "The preset file could not be moved: " + oldName);
    return;
  }

  bool wasCurrent = false;

  {
    std::lock_guard<std::mutex> lock(mPresetStateMutex);
    wasCurrent = folder == mPresetFolder && oldName == mPresetName;

    if (wasCurrent)
      mPresetName = safeName;
  }

  if (wasCurrent)
  {
    // The name is part of the dirty snapshot; update both sides so a pure
    // rename does not suddenly look like an unsaved edit.
    std::lock_guard<std::mutex> lock(mPresetSnapshotMutex);
    mSavedPresetSnapshot.name = safeName;
  }

  mNeedsPresetUiUpdate.store(true, std::memory_order_release);
}

void DropbearLoader::RenamePresetFolder(const std::string& oldFolder, const std::string& requestedFolder)
{
  if (!PresetManager::IsValidName(oldFolder) || !PresetManager::IsValidName(requestedFolder))
  {
    ReportLoadError("Could not rename folder", "Enter a valid folder name before renaming.");
    return;
  }

  if (oldFolder == requestedFolder)
    return;

  if (!PresetManager::FolderExists(oldFolder))
  {
    ReportLoadError("Could not rename folder", "The folder could not be found: " + oldFolder);
    return;
  }

  if (PresetManager::FolderExists(requestedFolder))
  {
    ReportLoadError("Could not rename folder", "A folder named \"" + requestedFolder + "\" already exists.");
    return;
  }

  // v20 stores no folder identity inside presets, so the whole folder can be
  // renamed in one filesystem operation with no staged copies to roll back.
  if (!PresetManager::RenameFolder(oldFolder, requestedFolder))
  {
    ReportLoadError("Could not rename folder", "The folder could not be moved: " + oldFolder);
    return;
  }

  {
    std::lock_guard<std::mutex> lock(mPresetStateMutex);

    if (mPresetBrowserFolder == oldFolder)
      mPresetBrowserFolder = requestedFolder;

    if (mPresetFolder == oldFolder)
      mPresetFolder = requestedFolder;
  }

  {
    // Identity is part of the dirty snapshot; update both sides so renaming
    // a folder with unsaved edits does not change the dirty state.
    std::lock_guard<std::mutex> lock(mPresetSnapshotMutex);

    if (mSavedPresetSnapshot.folder == oldFolder)
      mSavedPresetSnapshot.folder = requestedFolder;
  }

  mNeedsPresetUiUpdate.store(true, std::memory_order_release);
}

void DropbearLoader::DeletePreset(const std::string& folder, const std::string& name)
{
  if (!PresetManager::IsValidFolder(folder) || !PresetManager::IsValidName(name))
    return;

  const std::string safeFolder = folder;
  const std::string safeName = name;

  if (!PresetManager::Delete(safeFolder, safeName))
  {
    ReportLoadError("Could not delete preset", "The preset file could not be removed: " + folder + "/" + name);
    return;
  }

  bool wasCurrent = false;

  {
    std::lock_guard<std::mutex> lock(mPresetStateMutex);
    wasCurrent = mPresetFolder == safeFolder && mPresetName == safeName;

    if (wasCurrent)
    {
      // The settings remain in memory as a New Preset, but the file is gone.
      mPresetName.clear();
      mPresetDirty.store(true, std::memory_order_release);
    }
  }

  mNeedsPresetUiUpdate.store(true, std::memory_order_release);
}

void DropbearLoader::SaveCurrentPreset()
{
  std::string folder;
  std::string name;

  {
    std::lock_guard<std::mutex> lock(mPresetStateMutex);
    folder = mPresetFolder;
    name = mPresetName;
  }

  // An unsaved New Preset has no file to overwrite, so the save icon opens the
  // same naming dialog used by Save As and switches to the result.
  if (name.empty())
  {
    OpenSaveCopyPopup(true);
    return;
  }

  SavePreset(folder, name);
}

void DropbearLoader::StartNewPreset()
{
  // RequestPresetChange() shows the same "unsaved changes. Discard them?"
  // confirmation used when switching presets, then runs this on the UI thread.
  RequestPresetChange([this]() {
    if (UnserializeState(mDefaultStateChunk, 0) < 0)
    {
      ReportLoadError("Could not start a new preset", "The default state could not be restored.");
      return;
    }

    OnRestoreState();
    DirtyParametersFromUI();
  });
}

void DropbearLoader::ResetCurrentPreset()
{
  std::string folder;
  std::string name;

  {
    std::lock_guard<std::mutex> lock(mPresetStateMutex);
    folder = mPresetFolder;
    name = mPresetName;
  }

  if (name.empty())
    return;

  // The active preset's file is the authority for its saved state. Reloading
  // it also re-establishes the clean baseline, so the '*' clears.
  RequestPresetChange([this, folder, name]() { LoadPreset(folder, name); });
}

void DropbearLoader::RenameCurrentPreset()
{
  std::string folder;
  std::string name;

  {
    std::lock_guard<std::mutex> lock(mPresetStateMutex);
    folder = mPresetFolder;
    name = mPresetName;
  }

  OpenPresetRenamePopup(folder, name);
}

void DropbearLoader::OpenSaveCopyPopup(bool newPreset)
{
  IGraphics* pGraphics = GetUI();

  if (pGraphics == nullptr || mSaveCopyPopup == nullptr)
    return;

  const bool wasHidden = mSaveCopyPopup->IsHidden();
  CloseSettingsPopups();

  if (!wasHidden)
    return;

  std::string name;

  {
    std::lock_guard<std::mutex> lock(mPresetStateMutex);
    name = mPresetName;
  }

  WDL_String suggested;
  suggested.Set(newPreset ? "" : (name.empty() ? "New Preset" : name.c_str()));

  if (!newPreset)
    suggested.Append(" Copy");

  mSaveCopyPopup->SetNewPreset(newPreset);
  // "All Presets" (the root) is always preselected. The dialog only lists
  // folders that already exist, so there is no free-text folder entry.
  mSaveCopyPopup->SetFolders(PresetManager::ListFolders(), "");
  mSaveCopyPopup->SetName(suggested.Get());
  mSaveCopyPopup->Hide(false);
}

void DropbearLoader::OpenPresetRenamePopup(const std::string& folder, const std::string& name)
{
  IGraphics* pGraphics = GetUI();

  if (pGraphics == nullptr || mRenamePopup == nullptr || name.empty())
    return;

  const bool wasHidden = mRenamePopup->IsHidden();

  // The modal dialogs are separate top layers; never stack them.
  if (mSaveCopyPopup)
    mSaveCopyPopup->Hide(true);

  if (mCreateFolderPopup)
    mCreateFolderPopup->Hide(true);

  if (!wasHidden)
    return;

  mRenamePopup->SetPreset(folder, name);
  mRenamePopup->Hide(false);
}

void DropbearLoader::OpenFolderRenamePopup(const std::string& folder)
{
  IGraphics* pGraphics = GetUI();

  if (pGraphics == nullptr || mRenamePopup == nullptr || folder.empty())
    return;

  const bool wasHidden = mRenamePopup->IsHidden();

  // The modal dialogs are separate top layers; never stack them.
  if (mSaveCopyPopup)
    mSaveCopyPopup->Hide(true);

  if (mCreateFolderPopup)
    mCreateFolderPopup->Hide(true);

  if (!wasHidden)
    return;

  mRenamePopup->SetFolder(folder);
  mRenamePopup->Hide(false);
}

void DropbearLoader::OpenCreateFolderPopup()
{
  IGraphics* pGraphics = GetUI();

  if (pGraphics == nullptr || mCreateFolderPopup == nullptr)
    return;

  const bool wasHidden = mCreateFolderPopup->IsHidden();

  // These dialogs are separate top layers; never stack them.
  if (mSaveCopyPopup)
    mSaveCopyPopup->Hide(true);

  if (mRenamePopup)
    mRenamePopup->Hide(true);

  if (!wasHidden)
    return;

  mCreateFolderPopup->SetName("");
  mCreateFolderPopup->Hide(false);
}

void DropbearLoader::DeleteCurrentPreset()
{
  std::string folder;
  std::string name;

  {
    std::lock_guard<std::mutex> lock(mPresetStateMutex);
    folder = mPresetFolder;
    name = mPresetName;
  }

  if (!name.empty())
    ConfirmDeletePreset(folder, name);
}

void DropbearLoader::ConfirmDeletePreset(const std::string& folder, const std::string& name)
{
  IGraphics* pGraphics = GetUI();

  if (pGraphics == nullptr || name.empty())
    return;

  std::string currentFolder;
  std::string currentName;
  bool dirty = false;

  {
    std::lock_guard<std::mutex> lock(mPresetStateMutex);
    currentFolder = mPresetFolder;
    currentName = mPresetName;
    dirty = mPresetDirty.load(std::memory_order_acquire);
  }

  std::string message = "Delete preset \"" + name + "\" from " + (folder.empty() ? "the root folder" : folder) + "?";

  if (folder == currentFolder && name == currentName && dirty)
    message += "\n\nThe currently active preset has unsaved changes. They will be discarded.";

  const auto guard = mPresetChangeAlive;
  pGraphics->ShowMessageBox(message.c_str(), "Delete preset", kMB_YESNO,
                            [this, guard, folder, name](EMsgBoxResult result) {
                              if (result == kYES)
                                guard->Invoke([this, folder, name]() { DeletePreset(folder, name); });
                            });
}

void DropbearLoader::DeletePresetFolder(const std::string& folder)
{
  if (folder.empty() || !PresetManager::DeleteFolder(folder))
  {
    ReportLoadError("Could not delete folder", "The folder could not be removed: " + folder);
    return;
  }

  {
    std::lock_guard<std::mutex> lock(mPresetStateMutex);

    if (mPresetBrowserFolder == folder)
      mPresetBrowserFolder.clear();

    if (mPresetFolder == folder)
    {
      mPresetFolder.clear();
      mPresetName.clear();
      mPresetDirty.store(true, std::memory_order_release);
    }
  }

  mNeedsPresetUiUpdate.store(true, std::memory_order_release);
}

void DropbearLoader::CreatePresetFolder(const std::string& requestedFolder)
{
  if (!PresetManager::IsValidName(requestedFolder))
  {
    ReportLoadError("Could not create folder", "Enter a valid folder name.");
    return;
  }

  const std::string folder = requestedFolder;

  if (PresetManager::FolderExists(folder))
  {
    ReportLoadError("Could not create folder", "A folder named \"" + folder + "\" already exists.");
    return;
  }

  if (!PresetManager::EnsureDirectory(PresetManager::PresetDirectory(folder)))
  {
    ReportLoadError("Could not create folder", "The folder could not be created: " + folder);
    return;
  }

  {
    std::lock_guard<std::mutex> lock(mPresetStateMutex);
    mPresetBrowserFolder = folder;
  }

  UpdatePresetManagerLists();
  mNeedsPresetUiUpdate.store(true, std::memory_order_release);
}

void DropbearLoader::OpenPresetManager()
{
  const bool wasHidden = mPresetPopup == nullptr || mPresetPopup->IsHidden();

  CloseSettingsPopups();

  if (mPresetPopup == nullptr || !wasHidden)
    return;

  {
    std::lock_guard<std::mutex> lock(mPresetStateMutex);
    mPresetBrowserFolder = mPresetFolder;
  }

  UpdatePresetManagerLists();
  mPresetPopup->Hide(false);
}

void DropbearLoader::UpdatePresetManagerLists()
{
  if (mPresetPopup == nullptr)
    return;

  std::string selectedFolder;
  std::string selectedName;
  std::string browserFolder;
  bool dirty = false;

  {
    std::lock_guard<std::mutex> lock(mPresetStateMutex);
    selectedFolder = mPresetFolder;
    selectedName = mPresetName;
    browserFolder = mPresetBrowserFolder;
    dirty = mPresetDirty.load(std::memory_order_acquire);
  }

  // The root row is a true All Presets view. Other rows still show only their
  // own folder, and the save-copy picker keeps using folders as destinations.
  std::vector<PresetItem> presets;

  if (browserFolder.empty())
  {
    presets = PresetManager::ListAllPresets();
  }
  else
  {
    for (const std::string& name : PresetManager::ListPresets(browserFolder))
      presets.push_back({browserFolder, name});
  }

  mPresetPopup->SetLists(PresetManager::ListFolders(), browserFolder, presets, selectedFolder, selectedName, dirty);
}

void DropbearLoader::RefreshFxButtonStates()
{
  for (int b = 0; b < kNumBands; b++)
  {
    if (mBlockPreFxButtons[b])
      mBlockPreFxButtons[b]->SetOn(mBlockPre[b][0].enabled);
    if (mBlockPostFxButtons[b])
      mBlockPostFxButtons[b]->SetOn(mBlockPost[b][0].enabled);
  }
  if (mGlobalPreFxButton) mGlobalPreFxButton->SetOn(mGlobalPre[0].enabled);
  if (mGlobalPostFxButton) mGlobalPostFxButton->SetOn(mGlobalPost[0].enabled);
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
  bool loaded = true;

  // The same model is staged into every path so either routing mode is ready
  // immediately. A failure clears all paths rather than leaving them unequal.
  for (int side = 0; side < kNumPaths; side++)
  {
    if (!mBands[band][side].StageModel(path, sampleRate, BandSplitter::kMaxBlockSize, error, true, 1.0))
    {
      loaded = false;
      break;
    }
  }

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

int DropbearLoader::ModelFileCount(int band) const
{
  if (band < 0 || band >= kNumBands)
    return 0;

  WDL_String path;

  {
    std::lock_guard<std::mutex> lock(mPathMutex);
    path.Set(mModelPaths[band].Get());
  }

  std::vector<WDL_String> files;
  CollectFilesWithExt(path.Get(), ".nam", files);
  return static_cast<int>(files.size());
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

  std::vector<WDL_String> files;
  CollectFilesWithExt(path.Get(), ".wav", files);
  return static_cast<int>(files.size());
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

  std::vector<WDL_String> files;
  CollectFilesWithExt(currentPath.Get(), ".nam", files);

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

  std::vector<WDL_String> files;
  CollectFilesWithExt(currentPath.Get(), ".wav", files);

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
  bool loaded = true;

  // All paths use the same IR file; per-path MIX knobs choose the balance.
  for (int side = 0; side < kNumPaths; side++)
  {
    if (!mSharedIRChains[slot][side].StageIR(path, sampleRate, BandSplitter::kMaxBlockSize, error, false, nullptr,
                                             true, 1.0))
    {
      loaded = false;
      break;
    }
  }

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

  std::vector<WDL_String> files;
  CollectFilesWithExt(path.Get(), ".wav", files);
  return static_cast<int>(files.size());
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

  std::vector<WDL_String> files;
  CollectFilesWithExt(currentPath.Get(), ".wav", files);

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

const EffectChain* DropbearLoader::FxChainFor(FxChainScope scope, int band) const
{
  const int b = std::clamp(band, 0, kNumBands - 1);
  switch (scope)
  {
    case FxChainScope::GlobalPre: return &mGlobalPre[0];
    case FxChainScope::GlobalPost: return &mGlobalPost[0];
    case FxChainScope::BlockPre: return &mBlockPre[b][0];
    case FxChainScope::BlockPost: return &mBlockPost[b][0];
  }
  return &mBlockPost[0][0];
}

FxBoardCallbacks DropbearLoader::MakeFxBoardCallbacks(FxChainScope scope, int band)
{
  FxBoardCallbacks cb;
  cb.commit = [this, scope, band](const EffectChain& edited, bool structural) {
    ApplyFxChainEdit(scope, band, edited, structural);
  };
  cb.chooseIR = [this, scope, band](int nodeIndex, std::function<void(const char*)> onChosen) {
    ChooseConvolutionIR(scope, band, nodeIndex, onChosen);
  };
  cb.openAddEffect = [this](bool front) {
    if (mFxAddPopup) mFxAddPopup->Open(front);
  };
  return cb;
}

void DropbearLoader::ApplyFxChainEdit(FxChainScope scope, int band, const EffectChain& edited, bool structural)
{
  // Build a plain-data description on the UI thread. WAV decoding happens here
  // (never on the audio thread), then the edit is staged for the next block.
  FxPendingEdit pending;
  pending.scope = scope;
  pending.band = std::clamp(band, 0, kNumBands - 1);
  pending.enabled = edited.enabled;
  pending.outputGainDb = edited.outputGainDb;
  pending.nodes = edited.nodes;
  pending.structural = structural;

  const double sr = mSampleRate.load(std::memory_order_acquire);
  const size_t count = edited.nodes.size();
  pending.irSamples.resize(count);
  pending.irFrames.assign(count, 0);
  pending.irChannels.assign(count, 0);
  // IRs only need decoding when the runtime effects are rebuilt (structural)
  // or an IR path changed. Both are discrete user actions, not per-knob ticks.
  if (structural)
  {
    for (size_t i = 0; i < count; i++)
    {
      if (const auto* rp = std::get_if<ConvolutionReverbParams>(&edited.nodes[i].params))
        DecodeConvolutionIR(rp->irPath, sr, pending.irSamples[i], pending.irFrames[i], pending.irChannels[i]);
    }
  }

  {
    std::lock_guard<std::mutex> lock(mFxEditMutex);
    mFxEdit = std::move(pending);
  }
  mNeedsFxEdit.store(true, std::memory_order_release);

  MarkPresetDirty();
  if (mFxBoard) mFxBoard->SetDirty(false);
}

void DropbearLoader::SetFxChainOutputGain(FxChainScope scope, int band, double db)
{
  // Prefer the board's UI-owned description when the popup shows this chain,
  // so we never read a vector the audio thread may be assigning. A result that
  // arrives after the popup was retargeted uses the live chain for that scope.
  const bool matchesPopup = mFxBoard && scope == mFxChainScope && band == mFxChainBand;
  const EffectChain* src = matchesPopup ? &mFxBoard->View() : FxChainFor(scope, band);
  EffectChain edited;
  edited.enabled = src->enabled;
  edited.nodes = src->nodes;
  edited.outputGainDb = std::clamp(std::round(db * 10.0) / 10.0, -24.0, 24.0);
  ApplyFxChainEdit(scope, band, edited, false);
  if (matchesPopup)
    mFxBoard->SetOutputGain(edited.outputGainDb);
  if (mFxChainGainControl)
    mFxChainGainControl->SetDb(edited.outputGainDb);
}

void DropbearLoader::ApplyPendingFxEdit(double sr)
{
  FxPendingEdit pending;
  {
    std::lock_guard<std::mutex> lock(mFxEditMutex);
    pending = std::move(mFxEdit);
  }
  const int b = std::clamp(pending.band, 0, kNumBands - 1);

  const auto applyTo = [&](EffectChain& chain) {
    chain.enabled = pending.enabled;
    chain.outputGainDb = std::clamp(pending.outputGainDb, -24.0, 24.0);
    chain.nodes = pending.nodes;
    if (pending.structural)
    {
      chain.SyncNodesToRuntime(sr);
      for (size_t i = 0; i < chain.nodes.size(); i++)
      {
        auto* fx = dynamic_cast<ConvolutionReverbEffect*>(chain.EffectAt(i));
        if (fx == nullptr)
          continue;
        if (i < pending.irFrames.size() && pending.irFrames[i] > 0)
          fx->SetIR(pending.irSamples[i].data(), pending.irFrames[i], pending.irChannels[i]);
        else
          fx->SetIR(nullptr, 0, 0);
      }
    }
    else
    {
      chain.SyncParamsToRuntime();
    }
  };

  switch (pending.scope)
  {
    case FxChainScope::GlobalPre:
      for (int p = 0; p < kNumPaths; p++) applyTo(mGlobalPre[p]);
      break;
    case FxChainScope::GlobalPost:
      for (int p = 0; p < kNumPaths; p++) applyTo(mGlobalPost[p]);
      break;
    case FxChainScope::BlockPre:
      for (int p = 0; p < kNumPaths; p++) applyTo(mBlockPre[b][p]);
      break;
    case FxChainScope::BlockPost:
      for (int p = 0; p < kNumPaths; p++) applyTo(mBlockPost[b][p]);
      break;
  }
}

void DropbearLoader::ChooseConvolutionIR(FxChainScope scope, int band, int nodeIndex,
                                         const std::function<void(const char*)>& onChosen)
{
  IGraphics* pGraphics = GetUI();
  if (pGraphics == nullptr)
    return;

  WDL_String fileName;
  WDL_String initialDir;
  if (const EffectChain* chain = FxChainFor(scope, band))
  {
    if (nodeIndex >= 0 && nodeIndex < static_cast<int>(chain->nodes.size()))
    {
      if (const auto* rp = std::get_if<ConvolutionReverbParams>(&chain->nodes[static_cast<size_t>(nodeIndex)].params))
      {
        if (!rp->irPath.empty())
        {
          initialDir.Set(rp->irPath.c_str());
          initialDir.remove_filepart();
        }
      }
    }
  }

  pGraphics->PromptForFile(fileName, initialDir, EFileAction::Open, "wav",
    [this, onChosen](const WDL_String& chosenFile, const WDL_String&) {
      if (!mShuttingDown.load(std::memory_order_acquire) && chosenFile.GetLength() > 0)
        onChosen(chosenFile.Get());
      else
        onChosen("");
    });
}

void DropbearLoader::RefreshConvolutionIRs()
{
  // Used after a state restore / audio reset, where the runtime effects were
  // rebuilt on this (UI) thread by UnserializeState()/ResetAudioState().
  const double sr = mSampleRate.load(std::memory_order_acquire);
  if (sr <= 0.0)
    return;

  const auto refreshChain = [&](EffectChain& chain) {
    for (size_t i = 0; i < chain.nodes.size(); i++)
    {
      const auto* rp = std::get_if<ConvolutionReverbParams>(&chain.nodes[i].params);
      auto* fx = dynamic_cast<ConvolutionReverbEffect*>(chain.EffectAt(i));
      if (rp == nullptr || fx == nullptr)
        continue;
      std::vector<float> samples;
      int frames = 0;
      int channels = 0;
      if (DecodeConvolutionIR(rp->irPath, sr, samples, frames, channels) && frames > 0)
        fx->SetIR(samples.data(), frames, channels);
      else
        fx->SetIR(nullptr, 0, 0);
    }
  };

  for (int p = 0; p < kNumPaths; p++)
  {
    refreshChain(mGlobalPre[p]);
    refreshChain(mGlobalPost[p]);
  }
  for (int b = 0; b < 3; b++)
    for (int p = 0; p < kNumPaths; p++)
    {
      refreshChain(mBlockPre[b][p]);
      refreshChain(mBlockPost[b][p]);
    }
}

void DropbearLoader::OpenFxChainPopup(FxChainScope scope, int band)
{
  CloseSettingsPopups();
  if (mFxChainPopup == nullptr || mFxBoard == nullptr)
    return;

  const char* title = "FX PEDAL BOARD";
  switch (scope)
  {
    case FxChainScope::GlobalPre: title = "GLOBAL PRE FX  |  PEDAL BOARD"; break;
    case FxChainScope::GlobalPost: title = "GLOBAL POST FX  |  PEDAL BOARD"; break;
    case FxChainScope::BlockPre: title = "BLOCK PRE FX  |  PEDAL BOARD"; break;
    case FxChainScope::BlockPost: title = "BLOCK POST FX  |  PEDAL BOARD"; break;
  }
  mFxChainPopup->SetTitle(title);
  mFxChainPopup->SetTitleAlign(EAlign::Near); // left-aligned heading for the FX board
  mFxChainScope = scope;
  mFxChainBand = std::clamp(band, 0, kNumBands - 1);
  const EffectChain* chain = FxChainFor(scope, band);
  mFxBoard->SetContext(
    "Drag knobs vertically - wheel adjusts - double-click resets. Footswitch bypasses, X removes, < > reorders.",
    *chain,
    MakeFxBoardCallbacks(scope, band));
  if (mFxChainGainControl)
    mFxChainGainControl->SetDb(chain->outputGainDb);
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

void DropbearLoader::SyncBlockPreChainRuntimeForBand(int band)
{
  if (band < 0 || band >= kNumBands)
    return;
  const double sr = mSampleRate.load(std::memory_order_acquire);
  for (int path = 0; path < kNumPaths; path++)
    mBlockPre[band][path].SyncNodesToRuntime(sr);
}

void DropbearLoader::SyncBlockPostChainRuntimeForBand(int band)
{
  if (band < 0 || band >= kNumBands)
    return;
  const double sr = mSampleRate.load(std::memory_order_acquire);
  for (int path = 0; path < kNumPaths; path++)
    mBlockPost[band][path].SyncNodesToRuntime(sr);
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
    const IRECT mixSpan = mGlobalIRMixControl->GetRECT();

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

/**
 * Looks for models and IRs that need a new offline level measurement and
 * queues the work.
 *
 * Matching is keyed on the loaded file, a load counter (so reloading the same
 * file re-matches), the lite/full choice, the gain-match switches and the sample
 * rate. Called from OnIdle(), i.e. the UI thread.
 */
void DropbearLoader::UpdateMatching()
{
  if (mShuttingDown.load())
    return;

  const double sampleRate = CurrentSampleRate();
  const bool namGainMatch = GetParam(kNamGainMatch)->Value() > 0.5;
  const bool irGainMatch = GetParam(kIRGainMatch)->Value() > 0.5;

  for (int b = 0; b < kNumBands; b++)
  {
    WDL_String path;
    int counter = 0;

    {
      std::lock_guard<std::mutex> lock(mPathMutex);
      path.Set(mModelPaths[b].Get());
      counter = mModelLoadCounter[b];
    }

    const bool lite = GetParam(kNamLite)->Value() > 0.5;
    const bool changed = !mMatchKeyValid[b] || mMatchKeyCounter[b] != counter ||
                         mMatchKeySampleRate[b] != sampleRate || mMatchKeyLite[b] != lite ||
                         mNamMatchKeyEnabled[b] != namGainMatch ||
                         std::strcmp(mMatchKeyPath[b].Get(), path.Get()) != 0;

    if (!changed)
      continue;

    mMatchKeyPath[b].Set(path.Get());
    mMatchKeyCounter[b] = counter;
    mMatchKeySampleRate[b] = sampleRate;
    mMatchKeyLite[b] = lite;
    mNamMatchKeyEnabled[b] = namGainMatch;
    mMatchKeyValid[b] = true;

    if (!namGainMatch || path.GetLength() == 0)
    {
      // A load that was deferred for matching still has to land when the match
      // switch is turned off; stage it at unity before cancelling the job.
      if (!namGainMatch && path.GetLength() > 0 && mPendingModelApply[b].load(std::memory_order_acquire))
      {
        if (!StageMatchedModel(b, path.Get(), sampleRate, 1.0))
          HandleFileLoadFailure(FileTargetKind::Model, b, path.Get(),
                                "The model could not be staged after gain matching was disabled");
      }

      CancelModelMatch(b);
      mNeedsLabelUpdate.store(true);
    }
    else
    {
      RequestModelMatch(b, path.Get(), lite, mPendingModelApply[b].load(std::memory_order_acquire));
    }
  }

  for (int slot = 0; slot < kNumIRFiles; slot++)
  {
    WDL_String path;
    int counter = 0;

    {
      std::lock_guard<std::mutex> lock(mPathMutex);
      path.Set(mSharedIRPaths[slot].Get());
      counter = mIRLoadCounter[slot];
    }

    // Only the final reverb slot accepts a stereo IR. Include its channel count
    // in the key so swapping mono/stereo files retriggers gain matching. The
    // reverb is always measured; its own match flag only gates application.
    const bool isReverb = slot == kReverbIRSlot;
    const bool stereoIR = isReverb && mReverbIRStereo.load(std::memory_order_acquire);
    const bool matchEnabled = isReverb || irGainMatch;
    const bool changed = !mIRMatchKeyValid[slot] || mIRMatchKeyCounter[slot] != counter ||
                         mIRMatchKeySampleRate[slot] != sampleRate || mIRMatchKeyEnabled[slot] != matchEnabled ||
                         mIRMatchKeyStereo[slot] != stereoIR ||
                         std::strcmp(mIRMatchKeyPath[slot].Get(), path.Get()) != 0;

    if (!changed)
      continue;

    mIRMatchKeyPath[slot].Set(path.Get());
    mIRMatchKeyCounter[slot] = counter;
    mIRMatchKeySampleRate[slot] = sampleRate;
    mIRMatchKeyEnabled[slot] = matchEnabled;
    mIRMatchKeyStereo[slot] = stereoIR;
    mIRMatchKeyValid[slot] = true;

    if (!matchEnabled || path.GetLength() == 0)
    {
      if (!matchEnabled && path.GetLength() > 0 && mPendingIRApply[slot].load(std::memory_order_acquire))
      {
        if (!StageMatchedIR(slot, path.Get(), sampleRate, 1.0))
          HandleFileLoadFailure(FileTargetKind::IR, slot, path.Get(),
                                "The IR could not be staged after gain matching was disabled");
      }

      CancelIRMatch(slot);
      mNeedsLabelUpdate.store(true);
    }
    else
    {
      RequestIRMatch(slot, path.Get(), stereoIR, mPendingIRApply[slot].load(std::memory_order_acquire));
    }
  }
}

/** Queues a match, keeping the current gain until the measurement completes. */
void DropbearLoader::RequestModelMatch(int band, const char* path, bool lite, bool applyOnComplete)
{
  if (band < 0 || band >= kNumBands || path == nullptr || path[0] == '\0')
    return;

  const int generation = mMatchGeneration[band].fetch_add(1) + 1;

  mMatchPending[band].store(true);
  mMatchFailed[band].store(false);
  // Do not reset the published gain here. The old model is still audible while
  // the new one is measured; a measured gain is applied with the DSP swap.

  MatchJob job;
  job.kind = MatchKind::Model;
  job.band = band;
  job.generation = generation;
  job.path = path;
  job.sampleRate = CurrentSampleRate();
  job.lite = lite;
  job.applyOnComplete = applyOnComplete;

  {
    std::lock_guard<std::mutex> lock(mPathMutex);
    job.previousPath = mPreviousModelPath[band].Get();
    job.previousCounter = mPreviousModelCounter[band];
  }

  {
    std::lock_guard<std::mutex> lock(mMatchThreadMutex);
    mMatchThreadQueue.push_back(std::move(job));
  }

  mNeedsLabelUpdate.store(true);
  mMatchThreadCv.notify_one();
}

void DropbearLoader::CancelModelMatch(int band)
{
  if (band < 0 || band >= kNumBands)
    return;

  // Bumping the generation makes any queued or running job discard its result.
  mMatchGeneration[band].fetch_add(1);
  mMatchPending[band].store(false);
  mMatchFailed[band].store(false);
  mPendingModelApply[band].store(false, std::memory_order_release);
  // Keep the current gain: the old model may still be playing, and match off
  // already forces unity in ProcessBlock().
}

/** Queues an IR gain-match measurement without resetting the active IR's gain. */
void DropbearLoader::RequestIRMatch(int slot, const char* path, bool stereoIR, bool applyOnComplete)
{
  if (slot < 0 || slot >= kNumIRFiles || path == nullptr || path[0] == '\0')
    return;

  const int generation = mIRMatchGeneration[slot].fetch_add(1) + 1;

  mIRMatchPending[slot].store(true);
  mIRMatchFailed[slot].store(false);

  MatchJob job;
  job.kind = MatchKind::IR;
  job.irSlot = slot;
  job.generation = generation;
  job.path = path;
  job.sampleRate = CurrentSampleRate();
  job.stereoIR = stereoIR;
  job.applyOnComplete = applyOnComplete;

  {
    std::lock_guard<std::mutex> lock(mPathMutex);
    job.previousPath = mPreviousIRPath[slot].Get();
    job.previousCounter = mPreviousIRCounter[slot];
  }

  {
    std::lock_guard<std::mutex> lock(mMatchThreadMutex);
    mMatchThreadQueue.push_back(std::move(job));
  }

  mNeedsLabelUpdate.store(true);
  mMatchThreadCv.notify_one();
}

void DropbearLoader::CancelIRMatch(int slot)
{
  if (slot < 0 || slot >= kNumIRFiles)
    return;

  mIRMatchGeneration[slot].fetch_add(1);
  mIRMatchPending[slot].store(false);
  mIRMatchFailed[slot].store(false);
  mPendingIRApply[slot].store(false, std::memory_order_release);
  // Keep the current gain for the same reason as CancelModelMatch().
}

/**
 * Stages a file that has already been measured. The gain is attached to the
 * DSP command, so the active model and its correction change in one audio block.
 */
bool DropbearLoader::StageMatchedModel(int band, const char* path, double sampleRate, double gain)
{
  if (band < 0 || band >= kNumBands || path == nullptr)
    return false;

  std::string error;

  // A failure partway through would leave paths unequal, so clear them all.
  const auto clearPaths = [this, band]() {
    for (int side = 0; side < kNumPaths; side++)
      mBands[band][side].ClearModel();
  };

  for (int side = 0; side < kNumPaths; side++)
  {
    if (!mBands[band][side].StageModel(path, sampleRate, BandSplitter::kMaxBlockSize, error, true, gain))
    {
      clearPaths();
      return false;
    }
  }

  mNeedsSlimUpdate.store(true);
  mNeedsLabelUpdate.store(true);
  return true;
}

/**
 * Same atomic handoff for a shared cabinet slot or the final reverb IR.
 */
bool DropbearLoader::StageMatchedIR(int slot, const char* path, double sampleRate, double gain)
{
  if (slot < 0 || slot >= kNumIRFiles || path == nullptr)
    return false;

  const bool isReverb = slot == kReverbIRSlot;
  std::string error;

  // A failed staging partway through would leave paths unequal, so enqueue a
  // clear for every path before reporting the failure.
  const auto clearPaths = [this, slot, isReverb]() {
    for (int side = 0; side < kNumPaths; side++)
    {
      if (isReverb)
        mReverbIRChains[side].ClearIR();
      else
        mSharedIRChains[slot][side].ClearIR();
    }
  };

  for (int side = 0; side < kNumPaths; side++)
  {
    bool staged = false;

    if (isReverb)
      staged = mReverbIRChains[side].StageIR(path, sampleRate, BandSplitter::kMaxBlockSize, error, true, nullptr, true,
                                             gain);
    else
      staged = mSharedIRChains[slot][side].StageIR(path, sampleRate, BandSplitter::kMaxBlockSize, error, false,
                                                   nullptr, true, gain);

    if (!staged)
    {
      clearPaths();
      return false;
    }
  }

  mNeedsLabelUpdate.store(true);
  return true;
}

void DropbearLoader::MatchThreadFn()
{
  for (;;)
  {
    MatchJob job;

    {
      std::unique_lock<std::mutex> lock(mMatchThreadMutex);
      mMatchThreadCv.wait(lock, [this] { return mMatchThreadStop.load() || !mMatchThreadQueue.empty(); });

      if (mMatchThreadStop.load())
        return;

      job = std::move(mMatchThreadQueue.front());
      mMatchThreadQueue.pop_front();
    }

    if (job.kind == MatchKind::AutoLevel)
    {
      // Skip jobs that a newer auto-level click has already superseded.
      if (job.generation == mAutoLevelGeneration[job.autoSlot].load())
        RunAutoLevelMatch(job);
    }
    else if (job.kind == MatchKind::IR)
    {
      // Skip jobs that a newer load has already superseded.
      if (job.generation == mIRMatchGeneration[job.irSlot].load())
        RunIRMatch(job);
    }
    else
    {
      // Skip jobs that a newer load has already superseded.
      if (job.generation == mMatchGeneration[job.band].load())
        RunModelMatch(job);
    }
  }
}

/**
 * Loads a private copy of the model and measures its gain with the training
 * sweep at the same level the audio path feeds the model. Runs entirely on the
 * matching thread, so the audio callback keeps using the loaded model.
 */
void DropbearLoader::RunModelMatch(const MatchJob& job)
{
  const int band = job.band;

  if (band < 0 || band >= kNumBands || mShuttingDown.load())
    return;

  const auto fail = [this, &job, band](const std::string& reason = std::string()) {
    if (job.generation != mMatchGeneration[band].load())
      return;

    mMatchFailed[band].store(true);
    mMatchPending[band].store(false);
    mPendingModelApply[band].store(false, std::memory_order_release);
    mNeedsLabelUpdate.store(true);

    // The old model may still be audible. Put its path/counter back before
    // reporting so arrows and labels do not point at the failed file.
    RestoreFileTarget(FileTargetKind::Model, band, job.previousPath, job.previousCounter);

    if (!reason.empty())
      HandleFileLoadFailure(FileTargetKind::Model, band, job.path, reason);
  };

  NamChain chain;
  std::string error;

  if (!chain.StageModel(job.path.c_str(), job.sampleRate, kMatchBlockSize, error))
  {
    fail(error);
    return;
  }

  chain.ApplyStaging();
  chain.SetSlimmableSize(job.lite ? 0.0 : 1.0);
  // Reset() allocates the processing buffers used by ProcessModel(). The audio
  // thread does this in OnReset(), but this private chain needs it too.
  chain.Reset(job.sampleRate, kMatchBlockSize);

  double matchedGain = 0.0;
  const auto isCancelled = [this, band, &job]() {
    return mShuttingDown.load() || job.generation != mMatchGeneration[band].load();
  };

  const DspUtils::SweepGainStatus sweepStatus = DspUtils::MeasureSweepGain(
    job.sampleRate, kMatchBlockSize, kMatchMaxGainDb,
    [&chain](iplug::sample* buffer, int frames) { chain.ProcessModel(buffer, frames); }, isCancelled, matchedGain);

  if (sweepStatus == DspUtils::SweepGainStatus::Interrupted)
    return;

  if (sweepStatus == DspUtils::SweepGainStatus::Invalid)
  {
    fail("The NAM gain sweep could not be measured");
    return;
  }

  // Re-check: a newer load may have arrived while the sweep was running.
  if (job.generation != mMatchGeneration[band].load())
    return;

  if (job.applyOnComplete && mPendingModelApply[band].load(std::memory_order_acquire))
  {
    if (!StageMatchedModel(band, job.path.c_str(), job.sampleRate, matchedGain))
    {
      fail("The measured NAM model could not be staged");
      return;
    }

    mPendingModelApply[band].store(false, std::memory_order_release);
  }
  else
  {
    // No DSP swap: this is a re-measure of an already active model, so only
    // the gain changes. The smoother ramps it to avoid a zipper transition.
    for (int side = 0; side < kNumPaths; side++)
      mBands[band][side].SetMatchGain(matchedGain);
  }

  mMatchPending[band].store(false);
  mMatchFailed[band].store(false);
  mNeedsLabelUpdate.store(true);
}

/**
 * Loads a private copy of a cabinet IR and measures the gain that makes its
 * output level match its input, using the same training sweep. The final reverb
 * uses its own loudness-based measurement instead.
 */
void DropbearLoader::RunIRMatch(const MatchJob& job)
{
  const int slot = job.irSlot;

  if (slot == kReverbIRSlot)
  {
    RunReverbMatch(job);
    return;
  }

  if (slot < 0 || slot >= kNumIRFiles || mShuttingDown.load())
    return;

  const auto fail = [this, &job, slot](const std::string& reason = std::string()) {
    if (job.generation != mIRMatchGeneration[slot].load())
      return;

    mIRMatchFailed[slot].store(true);
    mIRMatchPending[slot].store(false);
    mPendingIRApply[slot].store(false, std::memory_order_release);
    mNeedsLabelUpdate.store(true);

    RestoreFileTarget(FileTargetKind::IR, slot, job.previousPath, job.previousCounter);

    if (!reason.empty())
      HandleFileLoadFailure(FileTargetKind::IR, slot, job.path, reason);
  };

  NamChain chain;
  std::string error;

  if (!chain.StageIR(job.path.c_str(), job.sampleRate, kMatchBlockSize, error, job.stereoIR))
  {
    fail(error);
    return;
  }

  chain.ApplyStaging();
  // Reset() allocates the processing buffers used by ProcessIRToStereoSum().
  chain.Reset(job.sampleRate, kMatchBlockSize);

  double matchedGain = 0.0;
  const auto isCancelled = [this, slot, &job]() {
    return mShuttingDown.load() || job.generation != mIRMatchGeneration[slot].load();
  };

  // A stereo IR's two outputs are summed for the measurement, so the combined
  // stereo tail is normalised rather than one channel being over-emphasised.
  const DspUtils::SweepGainStatus status = DspUtils::MeasureSweepGain(
    job.sampleRate, kMatchBlockSize, kMatchMaxGainDb,
    [&chain](iplug::sample* buffer, int frames) { chain.ProcessIRToStereoSum(buffer, frames); }, isCancelled,
    matchedGain);

  if (status == DspUtils::SweepGainStatus::Interrupted)
    return;

  if (status == DspUtils::SweepGainStatus::Invalid)
  {
    fail("The IR gain sweep could not be measured");
    return;
  }

  // Re-check: a newer load may have arrived while the sweep was running.
  if (job.generation != mIRMatchGeneration[slot].load())
    return;

  if (job.applyOnComplete && mPendingIRApply[slot].load(std::memory_order_acquire))
  {
    if (!StageMatchedIR(slot, job.path.c_str(), job.sampleRate, matchedGain))
    {
      fail("The measured IR could not be staged");
      return;
    }

    mPendingIRApply[slot].store(false, std::memory_order_release);
  }
  else
  {
    // Re-measure of an already active cabinet IR: only the gain changes.
    for (int side = 0; side < kNumPaths; side++)
      mSharedIRChains[slot][side].SetMatchGain(matchedGain);
  }

  mIRMatchPending[slot].store(false);
  mIRMatchFailed[slot].store(false);
  mNeedsLabelUpdate.store(true);
}

/**
 * Measures the final reverb IR with a calibrated loudness reference. This runs
 * on the matching thread even when REVERB MATCH is off, so the flag only gates
 * application of the stored gain.
 */
void DropbearLoader::RunReverbMatch(const MatchJob& job)
{
  constexpr int slot = kReverbIRSlot;

  if (job.irSlot != slot || mShuttingDown.load())
    return;

  const auto fail = [this, &job](const std::string& reason = std::string()) {
    if (job.generation != mIRMatchGeneration[slot].load())
      return;

    mIRMatchFailed[slot].store(true);
    mIRMatchPending[slot].store(false);
    mPendingIRApply[slot].store(false, std::memory_order_release);
    mNeedsLabelUpdate.store(true);
    RestoreFileTarget(FileTargetKind::IR, slot, job.previousPath, job.previousCounter);

    if (!reason.empty())
      HandleFileLoadFailure(FileTargetKind::IR, slot, job.path, reason);
  };

  // One independent convolution state per input channel, matching the audio
  // path. A mono IR processes each output separately; a stereo IR forms the
  // same true-stereo 2x2 matrix and sums corresponding outputs.
  NamChain chains[2];
  std::string error;

  for (int pass = 0; pass < 2; pass++)
  {
    if (!chains[pass].StageIR(job.path.c_str(), job.sampleRate, kMatchBlockSize, error, true))
    {
      fail(error);
      return;
    }

    chains[pass].ApplyStaging();
    chains[pass].Reset(job.sampleRate, kMatchBlockSize);
  }

  const auto isCancelled = [this, &job]() {
    return mShuttingDown.load() || job.generation != mIRMatchGeneration[slot].load();
  };

  std::vector<sample> pass0L(static_cast<size_t>(kMatchBlockSize));
  std::vector<sample> pass0R(static_cast<size_t>(kMatchBlockSize));
  std::vector<sample> pass1L(static_cast<size_t>(kMatchBlockSize));
  std::vector<sample> pass1R(static_cast<size_t>(kMatchBlockSize));
  const bool stereoIR = job.stereoIR;

  const auto processBlock = [&](const sample* inputL, const sample* inputR, sample* outL, sample* outR, int frames) {
    if (frames <= 0 || frames > kMatchBlockSize)
      return;

    if (stereoIR)
    {
      chains[0].ProcessIRToStereo(inputL, pass0L.data(), pass0R.data(), frames);
      chains[1].ProcessIRToStereo(inputR, pass1L.data(), pass1R.data(), frames);
      DspUtils::SumTrueStereoIR(outL, outR, pass0L.data(), pass0R.data(), pass1L.data(), pass1R.data(), frames);
      return;
    }

    std::copy(inputL, inputL + frames, outL);
    std::copy(inputR, inputR + frames, outR);
    chains[0].ProcessIR(outL, frames);
    chains[1].ProcessIR(outR, frames);
  };

  const ReverbNormalizer::Result result =
    ReverbNormalizer::MeasureMatchGainStereo(job.sampleRate, kMatchBlockSize, processBlock, isCancelled);

  if (job.generation != mIRMatchGeneration[slot].load())
    return;

  if (!result.valid)
  {
    fail("The reverb loudness measurement could not be completed");
    return;
  }

  const double gain = DBToAmp(result.gainDb);

  if (job.applyOnComplete && mPendingIRApply[slot].load(std::memory_order_acquire))
  {
    if (!StageMatchedIR(slot, job.path.c_str(), job.sampleRate, gain))
    {
      fail("The measured reverb IR could not be staged");
      return;
    }

    mPendingIRApply[slot].store(false, std::memory_order_release);
  }
  else
  {
    // Re-measure of an already active IR: only the gain changes.
    for (int side = 0; side < kNumPaths; side++)
      mReverbIRChains[side].SetMatchGain(gain);
  }

  mIRMatchPending[slot].store(false);
  mIRMatchFailed[slot].store(false);
  mNeedsLabelUpdate.store(true);
}

// ----------------------------------------------------------------------------
// Per-section auto level
// ----------------------------------------------------------------------------
// Each button re-renders its section offline on the matching thread: once with
// the current settings and once with the section's defaults (band: Drive 0 dB,
// flat NAM EQ, POST COMP off; IR: IR IN 0 dB, default blend, 0 dB slot trims;
// reverb: IR TRIM 0 dB, open filters; master: one render against the raw
// reference). The dial then lands on the absolute normalized value: unchanged
// settings snap it back to 0.0 dB, and anything that made the section louder
// lands it at a negative dB value.

namespace
{
// Band/IR/reverb corrections are capped like the matches they compose with;
// the master dial is capped by its own ±48 dB parameter range.
constexpr double kAutoLevelMaxCorrectionDb = 24.0;

// Results land on the 0.1 dB dial grid so the readouts match what dragging
// produces.
inline double SnapToDialGrid(double valueDb)
{
  return std::round(valueDb * 10.0) / 10.0;
}
} // namespace

DropbearLoader::AutoLevelSnapshot DropbearLoader::CaptureAutoLevelSnapshot()
{
  AutoLevelSnapshot snapshot;

  snapshot.sampleRate = CurrentSampleRate();
  snapshot.layout = GetRoutingLayout();
  snapshot.inputStereo = GetParam(kInputStereoMode)->Value() > 0.5;
  snapshot.outputStereo = GetParam(kOutputStereoMode)->Value() > 0.5;
  snapshot.splitMode = std::clamp(static_cast<int>(std::lround(GetParam(kSplitMode)->Value())), 0, 2);
  snapshot.crossoverAlign = std::clamp(static_cast<int>(std::lround(GetParam(kCrossoverAlign)->Value())), 0, 2);
  snapshot.lowSplitHz = GetParam(kLowSplit)->Value();
  snapshot.highSplitHz = GetParam(kHighSplit)->Value();
  snapshot.postFilter = GetParam(kPostFilter)->Value() > 0.5;
  snapshot.widenEnable = GetParam(kWidenEnable)->Value() > 0.5;
  snapshot.widenMs = GetParam(kWidenDelayMs)->Value();

  snapshot.namMatch = GetParam(kNamGainMatch)->Value() > 0.5;
  snapshot.irMatch = GetParam(kIRGainMatch)->Value() > 0.5;
  snapshot.reverbMatch = GetParam(kReverbMatchEnable)->Value() > 0.5;
  snapshot.reverbStereo = mReverbIRStereo.load(std::memory_order_acquire);

  for (int b = 0; b < kNumBands; b++)
  {
    snapshot.lite[b] = GetParam(kNamLite)->Value() > 0.5;
    snapshot.driveDb[b] = GetParam(kDriveParams[b])->Value();
    snapshot.levelDb[b] = GetParam(kLevelParams[b])->Value();

    for (int e = 0; e < 3; e++)
      snapshot.eqDb[b][e] = GetParam(kEqParams[b][e])->Value();

    snapshot.mute[b] = GetParam(kMuteParams[b])->Value() > 0.5;
    snapshot.solo[b] = GetParam(kSoloParams[b])->Value() > 0.5;
    snapshot.irBypass[b] = GetParam(kIRBypassParams[b])->Value() > 0.5;
    snapshot.namGain[b] = mNamMatchedGain[b].load(std::memory_order_acquire);
  }

  snapshot.irInDb = GetParam(kSharedIRIn)->Value();
  snapshot.irOutDb = GetParam(kSharedIROut)->Value();
  snapshot.monoMixPercent = GetParam(kSharedIRMix)->Value();
  snapshot.leftMixPercent = GetParam(kIRMixLeft)->Value();
  snapshot.rightMixPercent = GetParam(kIRMixRight)->Value();
  snapshot.centerMixPercent = GetParam(kIRMixCenter)->Value();
  snapshot.irSlotLevelDb[0] = GetParam(kIRALevel)->Value();
  snapshot.irSlotLevelDb[1] = GetParam(kIRBLevel)->Value();
  snapshot.irGain[0] = mIRMatchedGain[0].load(std::memory_order_acquire);
  snapshot.irGain[1] = mIRMatchedGain[1].load(std::memory_order_acquire);

  snapshot.reverbLevelDb = GetParam(kReverbLevelDb)->Value();
  snapshot.reverbTrimDb = GetParam(kReverbTrimDb)->Value();
  snapshot.reverbHighPassHz = GetParam(kReverbIRHighPassHz)->Value();
  snapshot.reverbLowPassHz = GetParam(kReverbIRLowPassHz)->Value();
  snapshot.reverbGain = mIRMatchedGain[kReverbIRSlot].load(std::memory_order_acquire);

  snapshot.fxChainScope = mFxChainScope;
  snapshot.fxChainBand = mFxChainBand;
  if (mFxBoard)
  {
    snapshot.fxChainEnabled = mFxBoard->View().enabled;
    snapshot.fxChainNodes = mFxBoard->View().nodes;
  }

  {
    std::lock_guard<std::mutex> lock(mPathMutex);

    for (int b = 0; b < kNumBands; b++)
      snapshot.modelPaths[b] = mModelPaths[b].Get() != nullptr ? mModelPaths[b].Get() : "";

    for (int slot = 0; slot < kNumIRSlots; slot++)
      snapshot.irPaths[slot] = mSharedIRPaths[slot].Get() != nullptr ? mSharedIRPaths[slot].Get() : "";

    snapshot.reverbPath = mSharedIRPaths[kReverbIRSlot].Get() != nullptr ? mSharedIRPaths[kReverbIRSlot].Get() : "";
  }

  return snapshot;
}

void DropbearLoader::RequestAutoLevel(int slot)
{
  if (slot < 0 || slot >= kNumAutoLevelSlots || mShuttingDown.load(std::memory_order_acquire))
    return;

  // A new click supersedes any running measurement for this slot.
  const int generation = mAutoLevelGeneration[slot].fetch_add(1) + 1;

  mAutoLevelResultReady[slot].store(false, std::memory_order_release);
  mAutoLevelPending[slot].store(true, std::memory_order_release);

  MatchJob job;
  job.kind = MatchKind::AutoLevel;
  job.generation = generation;
  job.autoSlot = slot;
  job.sampleRate = CurrentSampleRate();

  if (slot < kNumBands)
  {
    job.autoTarget = AutoLevelTarget::BandOut;
    job.autoBand = slot;
  }
  else if (slot == kAutoSlotIROut)
  {
    job.autoTarget = AutoLevelTarget::IROut;
  }
  else if (slot == kAutoSlotReverbOut)
  {
    job.autoTarget = AutoLevelTarget::ReverbOut;
  }
  else if (slot == kAutoSlotChainOut)
  {
    job.autoTarget = AutoLevelTarget::ChainOut;
    // Freeze the chain the popup is editing, so a reopened popup elsewhere
    // cannot redirect the result.
    mAutoLevelChainScope = mFxChainScope;
    mAutoLevelChainBand = mFxChainBand;
    job.autoBand = mFxChainBand;
  }
  else
  {
    job.autoTarget = AutoLevelTarget::MasterOut;
  }

  job.autoSnapshot = std::make_unique<AutoLevelSnapshot>(CaptureAutoLevelSnapshot());

  {
    std::lock_guard<std::mutex> lock(mMatchThreadMutex);
    mMatchThreadQueue.push_back(std::move(job));
  }

  // Light the button immediately; the label refresh after completion restores
  // it in the same pass that reports the new knob value.
  UpdateAutoLevelButtonStates();
  mMatchThreadCv.notify_one();
}

void DropbearLoader::RunAutoLevelMatch(const MatchJob& job)
{
  if (job.autoSnapshot == nullptr || mShuttingDown.load())
    return;

  const int slot = job.autoSlot;
  const auto isCancelled = [this, slot, &job]() {
    return mShuttingDown.load() || job.generation != mAutoLevelGeneration[slot].load();
  };

  double resultDb = 0.0;
  std::string error;
  bool ok = false;

  switch (job.autoTarget)
  {
    case AutoLevelTarget::BandOut:
      ok = MeasureAutoLevelBand(*job.autoSnapshot, job.autoBand, isCancelled, resultDb, error);
      break;
    case AutoLevelTarget::IROut:
      ok = MeasureAutoLevelIR(*job.autoSnapshot, isCancelled, resultDb, error);
      break;
    case AutoLevelTarget::ReverbOut:
      ok = MeasureAutoLevelReverb(*job.autoSnapshot, isCancelled, resultDb, error);
      break;
    case AutoLevelTarget::MasterOut:
      ok = MeasureAutoLevelMaster(*job.autoSnapshot, isCancelled, resultDb, error);
      break;
    case AutoLevelTarget::ChainOut:
      ok = MeasureAutoLevelChain(*job.autoSnapshot, isCancelled, resultDb, error);
      break;
  }

  // A newer click (or shutdown) owns the flags now; drop this result silently.
  if (isCancelled())
    return;

  if (ok)
  {
    mAutoLevelResultDb[slot].store(resultDb, std::memory_order_release);
    mAutoLevelResultReady[slot].store(true, std::memory_order_release);
  }
  else if (!error.empty())
  {
    ReportLoadError("Auto level", error);
  }

  mAutoLevelPending[slot].store(false, std::memory_order_release);
  mNeedsLabelUpdate.store(true, std::memory_order_release);
}

bool DropbearLoader::MeasureAutoLevelBand(const AutoLevelSnapshot& snapshot, int band,
                                          const std::function<bool()>& isCancelled, double& levelDbOut,
                                          std::string& error)
{
  if (band < 0 || band >= kNumBands)
    return false;

  const double sampleRate = snapshot.sampleRate > 0.0 ? snapshot.sampleRate : 48000.0;
  const bool hasModel = !snapshot.modelPaths[band].empty();

  // Private copy of this block's chain: the model with its measured match
  // gain, the tone EQ and the band limit. Drive is a scalar folded into each
  // pass. Effect-chain nodes are intentionally not modelled offline.
  NamChain chain;
  std::string stageError;

  if (hasModel)
  {
    if (!chain.StageModel(snapshot.modelPaths[band].c_str(), sampleRate, kMatchBlockSize, stageError))
    {
      error = "This block's NAM model could not be loaded for the measurement: " + stageError;
      return false;
    }

    chain.ApplyStaging();
    chain.SetSlimmableSize(snapshot.lite[band] ? 0.0 : 1.0);
    chain.Reset(sampleRate, kMatchBlockSize);
  }

  ToneEq eq;
  BandSplitter splitter;

  const bool postFilter = snapshot.postFilter && snapshot.layout.useCrossover;

  eq.Reset(sampleRate);

  if (postFilter)
  {
    splitter.Reset(sampleRate);
    splitter.SetAlignment(snapshot.crossoverAlign);
    splitter.SetCrossovers(snapshot.lowSplitHz, snapshot.highSplitHz, true);
    splitter.SetSplitMode(snapshot.splitMode);
  }

  const auto resetSection = [&](bool) {
    if (hasModel)
      chain.Reset(sampleRate, kMatchBlockSize);

    eq.Reset(sampleRate);

    if (postFilter)
      splitter.ResetPostFilters();
  };

  // One pass of the block: drive -> model -> match -> NAM EQ -> band limit.
  // OUT LEVEL itself is excluded; the measured difference moves that knob.
  const auto processSection = [&](iplug::sample* buffer, int frames, bool reference) {
    ScaleBlock(buffer, frames, static_cast<iplug::sample>(DspUtils::DbToAmp(reference ? 0.0 : snapshot.driveDb[band])));

    if (hasModel)
    {
      chain.ProcessModel(buffer, frames);
      ScaleBlock(buffer, frames, static_cast<iplug::sample>(snapshot.namMatch ? snapshot.namGain[band] : 1.0));

      eq.SetGains(reference ? 0.0 : snapshot.eqDb[band][0], reference ? 0.0 : snapshot.eqDb[band][1],
                  reference ? 0.0 : snapshot.eqDb[band][2]);
      eq.Process(buffer, frames);
    }

    if (postFilter)
      splitter.ProcessPostFilter(band, buffer, buffer, frames);
  };

  double relativeDb = 0.0;
  const AutoLevel::RenderStatus status =
    AutoLevel::MeasureSweepRelativeDb(sampleRate, kMatchBlockSize, kAutoLevelMaxCorrectionDb, resetSection,
                                      processSection, isCancelled, relativeDb);

  if (status == AutoLevel::RenderStatus::Interrupted)
    return false;

  if (status == AutoLevel::RenderStatus::Invalid)
  {
    error = "This block's level could not be measured";
    return false;
  }

  // Absolute semantics: the dial lands on the value that restores the
  // section's default volume (OUT LEVEL 0 dB with Drive 0 dB, flat EQ and the
  // comp off), so unchanged settings snap it back to 0.0 dB.
  levelDbOut = std::clamp(SnapToDialGrid(relativeDb), -24.0, 24.0);
  return true;
}

bool DropbearLoader::MeasureAutoLevelChain(const AutoLevelSnapshot& snapshot,
                                           const std::function<bool()>& isCancelled,
                                           double& gainDbOut, std::string& error)
{
  const double sampleRate = snapshot.sampleRate > 0.0 ? snapshot.sampleRate : 48000.0;

  // Private copy of the pedal chain from the UI-owned description. The output
  // gain under test is excluded, so the measured correction is absolute. IR
  // reverb nodes have no decoded WAV here and stay transparent offline.
  EffectChain chain;
  chain.enabled = snapshot.fxChainEnabled;
  chain.nodes = snapshot.fxChainNodes;
  chain.outputGainDb = 0.0;
  chain.Reset(sampleRate, kMatchBlockSize);
  chain.SetTempo(CurrentBpm()); // tempo delays need the live BPM for their time

  // Reference pass = chain bypassed (dry sweep); current pass = chain running.
  const auto resetChain = [&](bool reference) {
    chain.enabled = reference ? false : snapshot.fxChainEnabled;
    chain.Flush();
  };

  const auto processChain = [&](iplug::sample* buffer, int frames, bool /*reference*/) {
    chain.Process(buffer, frames);
  };

  double relativeDb = 0.0;
  const AutoLevel::RenderStatus status =
    AutoLevel::MeasureSweepRelativeDb(sampleRate, kMatchBlockSize, kAutoLevelMaxCorrectionDb,
                                      resetChain, processChain, isCancelled, relativeDb);

  if (status == AutoLevel::RenderStatus::Interrupted)
    return false;

  if (status == AutoLevel::RenderStatus::Invalid)
  {
    error = "This FX chain's level could not be measured";
    return false;
  }

  // The dial lands on the value that restores the dry (bypassed-chain) level:
  // unchanged settings snap back to 0.0 dB, louder chains land negative.
  gainDbOut = std::clamp(SnapToDialGrid(relativeDb), -24.0, 24.0);
  return true;
}

bool DropbearLoader::MeasureAutoLevelIR(const AutoLevelSnapshot& snapshot, const std::function<bool()>& isCancelled,
                                        double& irOutDbOut, std::string& error)
{
  const double sampleRate = snapshot.sampleRate > 0.0 ? snapshot.sampleRate : 48000.0;
  const bool irLoaded[kNumIRSlots] = {!snapshot.irPaths[0].empty(), !snapshot.irPaths[1].empty()};

  if (!irLoaded[0] && !irLoaded[1])
  {
    error = "No cabinet IR is loaded, so the IR stage has no level to measure";
    return false;
  }

  // One private convolution chain per loaded slot. Every active path feeds it
  // the same signal in this render, so the convolution result is shared and
  // only the blend weights differ per path.
  NamChain chains[kNumIRSlots];
  std::string stageError;

  for (int slot = 0; slot < kNumIRSlots; slot++)
  {
    if (!irLoaded[slot])
      continue;

    if (!chains[slot].StageIR(snapshot.irPaths[slot].c_str(), sampleRate, kMatchBlockSize, stageError))
    {
      error = std::string(slot == 0 ? "IR A" : "IR B") +
              " could not be loaded for the measurement: " + stageError;
      return false;
    }

    chains[slot].ApplyStaging();
    chains[slot].Reset(sampleRate, kMatchBlockSize);
  }

  // Default blend: the factory mix values for the active routing (global
  // 50/50 in mono, A on the left / B on the right per path).
  const auto mixValues = [&](bool reference) {
    struct MixValues
    {
      double mono;
      double left;
      double right;
      double center;
    };

    return MixValues{reference ? 50.0 : snapshot.monoMixPercent, reference ? 0.0 : snapshot.leftMixPercent,
                     reference ? 100.0 : snapshot.rightMixPercent, reference ? 50.0 : snapshot.centerMixPercent};
  };

  const int activePaths = snapshot.layout.activePaths;

  std::vector<iplug::sample> stage(static_cast<size_t>(kMatchBlockSize), iplug::sample(0));
  std::vector<iplug::sample> slotOut[kNumIRSlots] = {
    std::vector<iplug::sample>(static_cast<size_t>(kMatchBlockSize), iplug::sample(0)),
    std::vector<iplug::sample>(static_cast<size_t>(kMatchBlockSize), iplug::sample(0)),
  };

  // One pass of the stage, folded like ProcessBlock's output stage so a
  // per-path blend collapses into a single comparable power. IR OUT itself is
  // excluded; the measured difference moves that knob instead.
  const auto processStage = [&](const iplug::sample* input, int frames, iplug::sample* outL, iplug::sample* outR,
                                bool reference) {
    const double inGain = DspUtils::DbToAmp(reference ? 0.0 : snapshot.irInDb);
    const auto mixes = mixValues(reference);

    for (int i = 0; i < frames; i++)
      stage[static_cast<size_t>(i)] = static_cast<iplug::sample>(input[i] * inGain);

    for (int slot = 0; slot < kNumIRSlots; slot++)
    {
      if (!irLoaded[slot])
        continue;

      std::copy(stage.begin(), stage.begin() + frames, slotOut[slot].begin());
      chains[slot].ProcessIR(slotOut[slot].data(), frames);
    }

    for (int i = 0; i < frames; i++)
    {
      double pathOut[kNumPaths] = {0.0, 0.0, 0.0};

      for (int path = 0; path < activePaths; path++)
      {
        const auto weights = DspUtils::IRMixWeightsForPath(snapshot.layout, path, irLoaded[0], irLoaded[1], mixes.mono,
                                                           mixes.left, mixes.right, mixes.center);
        double value = 0.0;

        for (int slot = 0; slot < kNumIRSlots; slot++)
        {
          if (!irLoaded[slot])
            continue;

          const double slotGain = (snapshot.irMatch ? snapshot.irGain[slot] : 1.0) *
                                   DspUtils::DbToAmp(reference ? 0.0 : snapshot.irSlotLevelDb[slot]);
          value += weights[static_cast<size_t>(slot)] * slotGain *
                   static_cast<double>(slotOut[slot][static_cast<size_t>(i)]);
        }

        pathOut[path] = value;
      }

      // Fold exactly like ProcessBlock's output stage.
      if (activePaths == 1)
      {
        outL[i] = outR[i] = static_cast<iplug::sample>(pathOut[0]);
      }
      else if (snapshot.layout.ampMode && snapshot.layout.ampCount >= 3)
      {
        const double centerGain = DspUtils::CenterDownmixGain();
        outL[i] = static_cast<iplug::sample>(pathOut[0] + pathOut[1] * centerGain);
        outR[i] = static_cast<iplug::sample>(pathOut[2] + pathOut[1] * centerGain);
      }
      else if (snapshot.layout.ampMode && snapshot.layout.ampCount == 2)
      {
        outL[i] = static_cast<iplug::sample>(pathOut[0]);
        outR[i] = static_cast<iplug::sample>(pathOut[1]);
      }
      else if (snapshot.outputStereo)
      {
        outL[i] = static_cast<iplug::sample>(pathOut[0]);
        outR[i] = static_cast<iplug::sample>(pathOut[1]);
      }
      else
      {
        const double average = (pathOut[0] + pathOut[1]) * 0.5;
        outL[i] = outR[i] = static_cast<iplug::sample>(average);
      }
    }
  };

  const auto resetStage = [&](bool) {
    for (int slot = 0; slot < kNumIRSlots; slot++)
    {
      if (irLoaded[slot])
        chains[slot].Reset(sampleRate, kMatchBlockSize);
    }
  };

  double relativeDb = 0.0;
  const AutoLevel::RenderStatus status = AutoLevel::MeasureSweepStereoRelativeDb(
    sampleRate, kMatchBlockSize, kAutoLevelMaxCorrectionDb, resetStage, processStage, isCancelled, relativeDb);

  if (status == AutoLevel::RenderStatus::Interrupted)
    return false;

  if (status == AutoLevel::RenderStatus::Invalid)
  {
    error = "The shared IR stage's level could not be measured";
    return false;
  }

  // Absolute semantics: the dial lands on the value that restores the stage's
  // default volume (IR OUT 0 dB with IR IN 0 dB, the default blend and 0 dB
  // slot trims), so unchanged settings snap it back to 0.0 dB.
  irOutDbOut = std::clamp(SnapToDialGrid(relativeDb), -24.0, 24.0);
  return true;
}

bool DropbearLoader::MeasureAutoLevelReverb(const AutoLevelSnapshot& snapshot,
                                            const std::function<bool()>& isCancelled, double& reverbOutDbOut,
                                            std::string& error)
{
  const double sampleRate = snapshot.sampleRate > 0.0 ? snapshot.sampleRate : 48000.0;

  if (snapshot.reverbPath.empty())
  {
    error = "No reverb IR is loaded, so the wet send has no level to measure";
    return false;
  }

  // Private copy of the wet path: one convolution chain per stereo pass plus
  // the HP/LP pairs. The output match gain is identical in both passes, so it
  // cancels; the measured difference is the trim and filter colour alone.
  NamChain chains[2];
  std::string stageError;

  for (int pass = 0; pass < 2; pass++)
  {
    if (!chains[pass].StageIR(snapshot.reverbPath.c_str(), sampleRate, kMatchBlockSize, stageError, true))
    {
      error = "The reverb IR could not be loaded for the measurement: " + stageError;
      return false;
    }

    chains[pass].ApplyStaging();
    chains[pass].Reset(sampleRate, kMatchBlockSize);
  }

  ReverbStage monoFilters[2];
  ReverbStage stereoFilters[2][2];

  // Frequencies are constant within a pass; SetFrequencies() early-returns
  // when unchanged, so calling it per block matches the audio path without
  // ever touching the filter state mid-signal.
  const auto setFilterFrequencies = [&](bool reference) {
    const double highPassHz = reference ? ReverbStage::kDefaultHighPassHz : snapshot.reverbHighPassHz;
    const double lowPassHz = reference ? ReverbStage::kDefaultLowPassHz : snapshot.reverbLowPassHz;

    for (auto& filter : monoFilters)
      filter.SetFrequencies(highPassHz, lowPassHz);

    for (auto& row : stereoFilters)
    {
      for (auto& filter : row)
        filter.SetFrequencies(highPassHz, lowPassHz);
    }
  };

  std::vector<iplug::sample> wetPass0L(static_cast<size_t>(kMatchBlockSize), iplug::sample(0));
  std::vector<iplug::sample> wetPass0R(static_cast<size_t>(kMatchBlockSize), iplug::sample(0));
  std::vector<iplug::sample> wetPass1L(static_cast<size_t>(kMatchBlockSize), iplug::sample(0));
  std::vector<iplug::sample> wetPass1R(static_cast<size_t>(kMatchBlockSize), iplug::sample(0));

  // One block of the wet path for independent L/R inputs, writing the wet pair.
  // The true-stereo matrix mirrors ApplyReverbStage(): each pass has its own
  // convolution chain and every HP/LP filter runs exactly once before the four
  // outputs are summed.
  const auto processWet = [&](const iplug::sample* inputL, const iplug::sample* inputR, iplug::sample* outL,
                              iplug::sample* outR, int frames, bool reference) {
    setFilterFrequencies(reference);
    const double trimGain = (snapshot.reverbMatch ? snapshot.reverbGain : 1.0) *
                            DspUtils::DbToAmp(reference ? 0.0 : snapshot.reverbTrimDb);

    if (snapshot.reverbStereo)
    {
      chains[0].ProcessIRToStereo(inputL, wetPass0L.data(), wetPass0R.data(), frames);
      chains[1].ProcessIRToStereo(inputR, wetPass1L.data(), wetPass1R.data(), frames);

      ReverbMix::MixTrueStereoPasses(stereoFilters, wetPass0L.data(), wetPass0R.data(), wetPass1L.data(),
                                     wetPass1R.data(), outL, outR, frames);
    }
    else
    {
      // A mono IR runs one independent chain per output channel, exactly like
      // the audio path's per-channel reverb chains.
      std::copy(inputL, inputL + frames, outL);
      std::copy(inputR, inputR + frames, outR);
      chains[0].ProcessIR(outL, frames);
      chains[1].ProcessIR(outR, frames);
      monoFilters[0].Process(outL, frames);
      monoFilters[1].Process(outR, frames);
    }

    for (int i = 0; i < frames; i++)
    {
      outL[i] = static_cast<iplug::sample>(static_cast<double>(outL[i]) * trimGain);
      outR[i] = static_cast<iplug::sample>(static_cast<double>(outR[i]) * trimGain);
    }
  };

  const auto resetWet = [&](bool reference) {
    chains[0].Reset(sampleRate, kMatchBlockSize);
    chains[1].Reset(sampleRate, kMatchBlockSize);

    for (auto& filter : monoFilters)
      filter.Reset(sampleRate);

    for (auto& row : stereoFilters)
    {
      for (auto& filter : row)
        filter.Reset(sampleRate);
    }

    setFilterFrequencies(reference);
  };

  // Match the reverb matcher's render length so long decays are fully counted.
  std::vector<iplug::sample> currentL;
  std::vector<iplug::sample> currentR;
  std::vector<iplug::sample> referenceL;
  std::vector<iplug::sample> referenceR;

  resetWet(false);

  const AutoLevel::RenderStatus currentStatus = AutoLevel::RenderPinkStereoInputs(
    sampleRate, kMatchBlockSize, ReverbNormalizer::kMaxTailSeconds, ReverbNormalizer::kDefaultReferenceDb,
    true,
    [&](const iplug::sample* inputL, const iplug::sample* inputR, iplug::sample* outL, iplug::sample* outR,
        int frames) { processWet(inputL, inputR, outL, outR, frames, false); },
    isCancelled, currentL, currentR);

  if (currentStatus != AutoLevel::RenderStatus::Ok)
    return false;

  resetWet(true);

  const AutoLevel::RenderStatus referenceStatus = AutoLevel::RenderPinkStereoInputs(
    sampleRate, kMatchBlockSize, ReverbNormalizer::kMaxTailSeconds, ReverbNormalizer::kDefaultReferenceDb,
    true,
    [&](const iplug::sample* inputL, const iplug::sample* inputR, iplug::sample* outL, iplug::sample* outR,
        int frames) { processWet(inputL, inputR, outL, outR, frames, true); },
    isCancelled, referenceL, referenceR);

  if (referenceStatus != AutoLevel::RenderStatus::Ok)
    return false;

  double deltaDb = 0.0;

  if (!AutoLevel::LufsDeltaDb(currentL, currentR, referenceL, referenceR, sampleRate, deltaDb))
  {
    error = "The reverb wet level could not be measured with these filter settings";
    return false;
  }

  // Absolute semantics: the dial lands on the value that restores the wet
  // send's default volume (REVERB OUT 0 dB with IR TRIM 0 dB and fully open
  // filters), so unchanged settings snap it back to 0.0 dB.
  reverbOutDbOut = std::clamp(SnapToDialGrid(std::clamp(deltaDb, -kAutoLevelMaxCorrectionDb,
                                                      kAutoLevelMaxCorrectionDb)),
                              -60.0, 12.0);
  return true;
}

bool DropbearLoader::MeasureAutoLevelMaster(const AutoLevelSnapshot& snapshot,
                                            const std::function<bool()>& isCancelled, double& outputDbOut,
                                            std::string& error)
{
  const double sampleRate = snapshot.sampleRate > 0.0 ? snapshot.sampleRate : 48000.0;
  const DspUtils::RoutingLayout& layout = snapshot.layout;
  const int activeBlocks = layout.activeBlocks;
  const int activePaths = layout.activePaths;
  const bool ampMulti = layout.ampMode && layout.ampCount >= 2;
  const bool postFilter = snapshot.postFilter && layout.useCrossover;

  // Private copies of the whole chain. Every active path owns independent
  // model, EQ, splitter and IR state, just like ProcessBlock(); sharing state
  // would interleave the decorrelated L/R signals through one processor and
  // measure a chain that does not exist in the audio path. Effect-chain nodes
  // are intentionally not modelled offline.
  NamChain modelChains[kNumBands][kNumPaths];
  ToneEq eqs[kNumBands][kNumPaths];
  BandSplitter splitters[kNumPaths];
  NamChain irChains[kNumIRSlots][kNumPaths];
  DspUtils::DelayLine widenWet[kNumPaths];
  DspUtils::DelayLine widenDry[kNumPaths];
  NamChain reverbChains[2];
  ReverbStage reverbMonoFilters[2];
  ReverbStage reverbStereoFilters[2][2];

  bool hasModel[kNumBands] = {false, false, false};
  std::string stageError;

  for (int b = 0; b < activeBlocks; b++)
  {
    if (snapshot.modelPaths[b].empty())
      continue;

    for (int path = 0; path < activePaths; path++)
    {
      // Multi-amp mode processes block N only on path N; do not load the
      // unused off-diagonal model copies into this offline measurement.
      if (ampMulti && b != path)
        continue;

      if (!modelChains[b][path].StageModel(snapshot.modelPaths[b].c_str(), sampleRate, kMatchBlockSize, stageError))
      {
        error = "This block's NAM model could not be loaded for the measurement: " + stageError;
        return false;
      }

      modelChains[b][path].ApplyStaging();
      modelChains[b][path].SetSlimmableSize(snapshot.lite[b] ? 0.0 : 1.0);
      modelChains[b][path].Reset(sampleRate, kMatchBlockSize);
    }

    hasModel[b] = true;
  }

  const bool irLoaded[kNumIRSlots] = {!snapshot.irPaths[0].empty(), !snapshot.irPaths[1].empty()};
  const bool anyIR = irLoaded[0] || irLoaded[1];

  for (int slot = 0; slot < kNumIRSlots; slot++)
  {
    if (!irLoaded[slot])
      continue;

    for (int path = 0; path < activePaths; path++)
    {
      if (!irChains[slot][path].StageIR(snapshot.irPaths[slot].c_str(), sampleRate, kMatchBlockSize, stageError))
      {
        error = std::string(slot == 0 ? "IR A" : "IR B") +
                " could not be loaded for the measurement: " + stageError;
        return false;
      }

      irChains[slot][path].ApplyStaging();
      irChains[slot][path].Reset(sampleRate, kMatchBlockSize);
    }
  }

  const bool hasReverb = !snapshot.reverbPath.empty();

  if (hasReverb)
  {
    for (int pass = 0; pass < 2; pass++)
    {
      if (!reverbChains[pass].StageIR(snapshot.reverbPath.c_str(), sampleRate, kMatchBlockSize, stageError, true))
      {
        error = "The reverb IR could not be loaded for the measurement: " + stageError;
        return false;
      }

      reverbChains[pass].ApplyStaging();
      reverbChains[pass].Reset(sampleRate, kMatchBlockSize);
    }
  }

  // Mute/solo resolve once, like blockTarget in ProcessBlock.
  bool anySolo = false;

  for (int b = 0; b < activeBlocks; b++)
  {
    if (snapshot.solo[b])
      anySolo = true;
  }

  double blockTarget[kNumBands] = {0.0, 0.0, 0.0};

  for (int b = 0; b < activeBlocks; b++)
    blockTarget[b] = (!snapshot.mute[b] && (!anySolo || snapshot.solo[b])) ? 1.0 : 0.0;

  const auto resetChain = [&]() {
    for (int path = 0; path < activePaths; path++)
    {
      if (layout.useCrossover)
      {
        splitters[path].Reset(sampleRate);
        splitters[path].SetAlignment(snapshot.crossoverAlign);
        splitters[path].SetCrossovers(snapshot.lowSplitHz, snapshot.highSplitHz, true);
        splitters[path].SetSplitMode(snapshot.splitMode);
      }

      for (int b = 0; b < kNumBands; b++)
      {
        if (hasModel[b] && (!ampMulti || b == path))
          modelChains[b][path].Reset(sampleRate, kMatchBlockSize);

        eqs[b][path].Reset(sampleRate);
      }
    }

    for (int slot = 0; slot < kNumIRSlots; slot++)
    {
      if (!irLoaded[slot])
        continue;

      for (int path = 0; path < activePaths; path++)
        irChains[slot][path].Reset(sampleRate, kMatchBlockSize);
    }

    for (int path = 0; path < kNumPaths; path++)
    {
      widenWet[path].Reset(sampleRate);
      widenDry[path].Reset(sampleRate);
    }

    for (int pass = 0; pass < 2; pass++)
    {
      if (hasReverb)
        reverbChains[pass].Reset(sampleRate, kMatchBlockSize);
    }

    for (auto& filter : reverbMonoFilters)
    {
      filter.Reset(sampleRate);
      filter.SetFrequencies(snapshot.reverbHighPassHz, snapshot.reverbLowPassHz);
    }

    for (auto& row : reverbStereoFilters)
    {
      for (auto& filter : row)
      {
        filter.Reset(sampleRate);
        filter.SetFrequencies(snapshot.reverbHighPassHz, snapshot.reverbLowPassHz);
      }
    }
  };

  std::vector<iplug::sample> inputPaths[kNumPaths];
  std::vector<iplug::sample> bandBuffers[kNumBands][kNumPaths];
  std::vector<iplug::sample> mix[kNumPaths];
  std::vector<iplug::sample> dryPaths[kNumPaths];
  std::vector<iplug::sample> irScratch[kNumIRSlots][kNumPaths];
  std::vector<iplug::sample> reverbDry[2];
  std::vector<iplug::sample> reverbStereoWet[2][2];

  for (int path = 0; path < kNumPaths; path++)
  {
    inputPaths[path].assign(static_cast<size_t>(kMatchBlockSize), iplug::sample(0));
    mix[path].assign(static_cast<size_t>(kMatchBlockSize), iplug::sample(0));
    dryPaths[path].assign(static_cast<size_t>(kMatchBlockSize), iplug::sample(0));

    for (int b = 0; b < kNumBands; b++)
      bandBuffers[b][path].assign(static_cast<size_t>(kMatchBlockSize), iplug::sample(0));

    for (int slot = 0; slot < kNumIRSlots; slot++)
      irScratch[slot][path].assign(static_cast<size_t>(kMatchBlockSize), iplug::sample(0));
  }

  for (int ch = 0; ch < 2; ch++)
    reverbDry[ch].assign(static_cast<size_t>(kMatchBlockSize), iplug::sample(0));

  for (auto& row : reverbStereoWet)
  {
    for (auto& wet : row)
      wet.assign(static_cast<size_t>(kMatchBlockSize), iplug::sample(0));
  }

  const bool widenEnabled = !snapshot.inputStereo && snapshot.widenEnable;

  // The full chain for one stereo reference block, folded to the final L/R
  // pair. INPUT and OUTPUT gains are deliberately excluded: the render starts
  // with the post-INPUT signal and the OUTPUT dial cancels exactly the measured
  // post-INPUT chain gain.
  const auto processChain = [&](const iplug::sample* inputL, const iplug::sample* inputR, iplug::sample* outL,
                                iplug::sample* outR, int frames) {
    // Mirror ProcessBlock's host-input routing. Mono mode averages the two
    // inputs and duplicates the result; stereo mode preserves L/R, with a
    // centre average between the outer amps in three-amp mode.
    if (!snapshot.inputStereo)
    {
      for (int i = 0; i < frames; i++)
      {
        const iplug::sample mono = static_cast<iplug::sample>(
          (static_cast<double>(inputL[i]) + static_cast<double>(inputR[i])) * 0.5);

        for (int path = 0; path < activePaths; path++)
          inputPaths[path][static_cast<size_t>(i)] = mono;
      }
    }
    else if (layout.ampMode && layout.ampCount >= 3)
    {
      for (int i = 0; i < frames; i++)
      {
        inputPaths[0][static_cast<size_t>(i)] = inputL[i];
        inputPaths[1][static_cast<size_t>(i)] =
          static_cast<iplug::sample>((static_cast<double>(inputL[i]) + static_cast<double>(inputR[i])) * 0.5);
        inputPaths[2][static_cast<size_t>(i)] = inputR[i];
      }
    }
    else
    {
      std::copy(inputL, inputL + frames, inputPaths[0].begin());
      std::copy(inputR, inputR + frames, inputPaths[1].begin());
    }

    if (layout.useCrossover)
    {
      for (int path = 0; path < activePaths; path++)
      {
        splitters[path].Process(inputPaths[path].data(), bandBuffers[0][path].data(), bandBuffers[1][path].data(),
                                bandBuffers[2][path].data(), frames);
      }
    }
    else if (ampMulti)
    {
      for (int block = 0; block < activeBlocks; block++)
      {
        std::copy(inputPaths[block].begin(), inputPaths[block].begin() + frames, bandBuffers[block][block].begin());
      }
    }
    else
    {
      for (int path = 0; path < activePaths; path++)
      {
        for (int block = 0; block < activeBlocks; block++)
        {
          std::copy(inputPaths[path].begin(), inputPaths[path].begin() + frames, bandBuffers[block][path].begin());
        }
      }
    }

    const auto processBand = [&](int block, int path) {
      iplug::sample* buffer = bandBuffers[block][path].data();

      ScaleBlock(buffer, frames, static_cast<iplug::sample>(DspUtils::DbToAmp(snapshot.driveDb[block])));

      if (hasModel[block])
      {
        modelChains[block][path].ProcessModel(buffer, frames);
        ScaleBlock(buffer, frames, static_cast<iplug::sample>(snapshot.namMatch ? snapshot.namGain[block] : 1.0));

        eqs[block][path].SetGains(snapshot.eqDb[block][0], snapshot.eqDb[block][1], snapshot.eqDb[block][2]);
        eqs[block][path].Process(buffer, frames);
      }

      if (postFilter)
        splitters[path].ProcessPostFilter(block, buffer, buffer, frames);

      ScaleBlock(buffer, frames,
                 static_cast<iplug::sample>(DspUtils::DbToAmp(snapshot.levelDb[block]) * blockTarget[block]));
    };

    if (ampMulti)
    {
      for (int block = 0; block < activeBlocks; block++)
        processBand(block, block);
    }
    else
    {
      for (int path = 0; path < activePaths; path++)
      {
        for (int block = 0; block < activeBlocks; block++)
          processBand(block, path);
      }
    }

    for (int path = 0; path < activePaths; path++)
    {
      std::fill(mix[path].begin(), mix[path].begin() + frames, iplug::sample(0));
      std::fill(dryPaths[path].begin(), dryPaths[path].begin() + frames, iplug::sample(0));

      for (int block = 0; block < activeBlocks; block++)
      {
        if (ampMulti && block != path)
          continue;

        auto& destination = snapshot.irBypass[block] ? dryPaths[path] : mix[path];

        for (int i = 0; i < frames; i++)
          destination[static_cast<size_t>(i)] += bandBuffers[block][path][static_cast<size_t>(i)];
      }
    }

    // Widening tap, immediately before the shared IRs like the audio path.
    for (int path = 0; path < activePaths; path++)
    {
      const double delaySamples = DspUtils::WidenDelaySamplesForPath(layout, snapshot.inputStereo, widenEnabled, path,
                                                                     snapshot.widenMs, sampleRate);

      if (delaySamples > 0.0)
      {
        widenWet[path].Process(mix[path].data(), frames, delaySamples);
        widenDry[path].Process(dryPaths[path].data(), frames, delaySamples);
      }
      else
      {
        widenWet[path].Write(mix[path].data(), frames);
        widenDry[path].Write(dryPaths[path].data(), frames);
      }
    }

    const sample irInGain = static_cast<sample>(DspUtils::DbToAmp(snapshot.irInDb));
    const sample irOutGain = static_cast<sample>(DspUtils::DbToAmp(snapshot.irOutDb));
    const double irSlotGain[kNumIRSlots] = {
      (snapshot.irMatch ? snapshot.irGain[0] : 1.0) * DspUtils::DbToAmp(snapshot.irSlotLevelDb[0]),
      (snapshot.irMatch ? snapshot.irGain[1] : 1.0) * DspUtils::DbToAmp(snapshot.irSlotLevelDb[1]),
    };

    for (int path = 0; path < activePaths; path++)
    {
      if (!anyIR)
        continue;

      ScaleBlock(mix[path].data(), frames, irInGain);

      bool processed[kNumIRSlots] = {false, false};

      for (int slot = 0; slot < kNumIRSlots; slot++)
      {
        if (!irLoaded[slot])
          continue;

        std::copy(mix[path].begin(), mix[path].begin() + frames, irScratch[slot][path].begin());
        irChains[slot][path].ProcessIR(irScratch[slot][path].data(), frames);

        const auto weights = DspUtils::IRMixWeightsForPath(layout, path, irLoaded[0], irLoaded[1],
                                                           snapshot.monoMixPercent, snapshot.leftMixPercent,
                                                           snapshot.rightMixPercent, snapshot.centerMixPercent);
        const double gain = irSlotGain[slot] * weights[static_cast<size_t>(slot)];

        for (int i = 0; i < frames; i++)
          irScratch[slot][path][static_cast<size_t>(i)] *= static_cast<iplug::sample>(gain);

        processed[slot] = true;
      }

      for (int i = 0; i < frames; i++)
      {
        sample sum = static_cast<sample>(0.0);

        for (int slot = 0; slot < kNumIRSlots; slot++)
        {
          if (processed[slot])
            sum += irScratch[slot][path][static_cast<size_t>(i)];
        }

        mix[path][static_cast<size_t>(i)] = sum;
      }

      ScaleBlock(mix[path].data(), frames, irOutGain);
    }

    // Bypassed blocks rejoin after the IR trims.
    for (int path = 0; path < activePaths; path++)
    {
      for (int i = 0; i < frames; i++)
        mix[path][static_cast<size_t>(i)] += dryPaths[path][static_cast<size_t>(i)];
    }

    // Fold to the final pair exactly like ProcessBlock's output stage, with
    // OUTPUT gain left at unity.
    if (!layout.ampMode || layout.ampCount == 1)
    {
      if (activePaths == 1)
      {
        for (int i = 0; i < frames; i++)
          outL[i] = outR[i] = mix[0][static_cast<size_t>(i)];
      }
      else if (snapshot.outputStereo)
      {
        for (int i = 0; i < frames; i++)
        {
          outL[i] = mix[0][static_cast<size_t>(i)];
          outR[i] = mix[1][static_cast<size_t>(i)];
        }
      }
      else
      {
        for (int i = 0; i < frames; i++)
        {
          const sample average = (mix[0][static_cast<size_t>(i)] + mix[1][static_cast<size_t>(i)]) *
                                 static_cast<sample>(0.5);
          outL[i] = outR[i] = average;
        }
      }
    }
    else if (layout.ampCount == 2)
    {
      for (int i = 0; i < frames; i++)
      {
        outL[i] = mix[0][static_cast<size_t>(i)];
        outR[i] = mix[1][static_cast<size_t>(i)];
      }
    }
    else
    {
      const sample centerGain = static_cast<sample>(DspUtils::CenterDownmixGain());

      for (int i = 0; i < frames; i++)
      {
        outL[i] = static_cast<sample>(mix[0][static_cast<size_t>(i)] + mix[1][static_cast<size_t>(i)] * centerGain);
        outR[i] = static_cast<sample>(mix[2][static_cast<size_t>(i)] + mix[1][static_cast<size_t>(i)] * centerGain);
      }
    }

    // The reverb is the last DSP stage, fed by the folded pair.
    if (hasReverb)
    {
      const double wetGain = (snapshot.reverbMatch ? snapshot.reverbGain : 1.0) *
                             DspUtils::DbToAmp(snapshot.reverbTrimDb) * DspUtils::DbToAmp(snapshot.reverbLevelDb);

      if (snapshot.reverbStereo)
      {
        std::copy(outL, outL + frames, reverbDry[0].begin());
        std::copy(outR, outR + frames, reverbDry[1].begin());

        for (int pass = 0; pass < 2; pass++)
        {
          reverbChains[pass].ProcessIRToStereo(pass == 0 ? reverbDry[0].data() : reverbDry[1].data(),
                                               reverbStereoWet[pass][0].data(), reverbStereoWet[pass][1].data(),
                                               frames);
        }

        ReverbMix::MixTrueStereoPasses(reverbStereoFilters, reverbStereoWet[0][0].data(),
                                       reverbStereoWet[0][1].data(), reverbStereoWet[1][0].data(),
                                       reverbStereoWet[1][1].data(), outL, outR, frames);
      }
      else
      {
        for (int ch = 0; ch < 2; ch++)
        {
          iplug::sample* wet = ch == 0 ? outL : outR;
          std::copy(wet, wet + frames, reverbDry[ch].begin());
          reverbChains[ch].ProcessIR(wet, frames);
          reverbMonoFilters[ch].Process(wet, frames);
        }
      }

      for (int ch = 0; ch < 2; ch++)
      {
        iplug::sample* wet = ch == 0 ? outL : outR;

        for (int i = 0; i < frames; i++)
          wet[i] = static_cast<sample>(static_cast<double>(reverbDry[ch][static_cast<size_t>(i)]) +
                                       static_cast<double>(wet[i]) * wetGain);
      }
    }
  };

  resetChain();

  // Render the chain once, long enough for the reverb tail when one is
  // loaded. The reference is scaled so its peak reaches the IN meter's -12
  // dBFS target: that reproduces material peaking in the meter's ideal band
  // without sampling live input, so the models run at the level such material
  // actually drives them to.
  const double referenceRmsDb =
    AutoLevel::ReferenceRmsForPeakDb(sampleRate, MeterMath::kTargetDb, true, snapshot.inputStereo);

  std::vector<iplug::sample> chainL;
  std::vector<iplug::sample> chainR;

  const AutoLevel::RenderStatus status =
    AutoLevel::RenderPinkStereoInputs(sampleRate, kMatchBlockSize,
                                      hasReverb ? ReverbNormalizer::kMaxTailSeconds : AutoLevel::kSweepTailSeconds,
                                      referenceRmsDb, true, processChain, isCancelled, chainL, chainR);

  if (status != AutoLevel::RenderStatus::Ok)
    return false;

  // Broadband power matching rather than gated loudness: the OUTPUT dial is
  // the meter-facing trim, and the plugin's own matches (NAM sweep, CAB
  // sweep) are RMS-based too. Comparing total response power against the
  // post-INPUT IN-meter reference lands the OUT meters back on the IN level -
  // "-12 dBFS in, -12 dBFS out" - while gated loudness would chase the
  // K-weighted spectral shaping of cabs and EQ instead.
  const auto reference = AutoLevel::MakeStereoReference(sampleRate, referenceRmsDb, true);
  const auto meterReference = AutoLevel::MakeInputMeterReference(reference, snapshot.inputStereo);

  double correctionDb = 0.0;

  if (!AutoLevel::PowerCorrectionDb(chainL, chainR, meterReference.first, meterReference.second, correctionDb))
  {
    error = "The chain's output level could not be measured";
    return false;
  }

  // The chain render includes its own decay tail, so its total energy is the
  // complete response to the reference block, exactly like the sweep-based
  // matches include theirs.
  outputDbOut = std::clamp(SnapToDialGrid(correctionDb), GainRange::kMinDb, GainRange::kMaxDb);
  return true;
}

void DropbearLoader::FlushAutoLevelResults()
{
  for (int slot = 0; slot < kNumAutoLevelSlots; slot++)
  {
    if (!mAutoLevelResultReady[slot].exchange(false, std::memory_order_acq_rel))
      continue;

    const double valueDb = mAutoLevelResultDb[slot].load(std::memory_order_acquire);

    // The FX-chain slot has no parameter: its gain lives on the chain itself.
    if (slot == kAutoSlotChainOut)
    {
      SetFxChainOutputGain(mAutoLevelChainScope, mAutoLevelChainBand, valueDb);
      continue;
    }

    const int paramIdx = AutoLevelParamForSlot(slot);

    // SetParameterValue skips no-op writes; only real moves mark the preset.
    if (std::fabs(GetParam(paramIdx)->Value() - valueDb) >= 1e-9)
    {
      SetParameterValue(paramIdx, valueDb);
      // SetParameterValue only informs the host, so the bound knob and its
      // value readout would keep drawing the old value. Push the new value
      // into every control tied to the parameter.
      SendParameterValueFromDelegate(paramIdx, valueDb, false);
      MarkPresetDirty();
    }
  }
}

void DropbearLoader::UpdateAutoLevelButtonStates()
{
  IGraphics* pGraphics = GetUI();

  if (pGraphics == nullptr)
    return;

  const bool ampMode = GetParam(kAmpModeEnabled)->Value() > 0.5;
  const int ampCount = std::clamp(static_cast<int>(std::lround(GetParam(kAmpCount)->Value())), 0, 2);
  const int splitMode = std::clamp(static_cast<int>(std::lround(GetParam(kSplitMode)->Value())), 0, 2);

  const bool anyIR = mSharedIRChains[0][0].GetStatus().hasIR || mSharedIRChains[1][0].GetStatus().hasIR;
  const bool hasReverb = mReverbIRChains[0].GetStatus().hasIR;

  for (int slot = 0; slot < kNumAutoLevelSlots; slot++)
  {
    auto* pButton = mAutoLevelButtons[slot];

    if (pButton == nullptr)
      continue;

    bool available = true;

    if (slot < kNumBands)
    {
      // The render uses the block's published match gain, so wait for its
      // own measurement to settle first.
      available = IsBlockActive(slot, ampMode, ampCount, splitMode) && !mMatchPending[slot].load();
    }
    else if (slot == kAutoSlotIROut)
    {
      available = anyIR && !mIRMatchPending[0].load() && !mIRMatchPending[1].load();
    }
    else if (slot == kAutoSlotReverbOut)
    {
      available = hasReverb && !mIRMatchPending[kReverbIRSlot].load();
    }
    else if (slot == kAutoSlotChainOut)
    {
      available = mFxChainPopup != nullptr && mFxBoard != nullptr && !mFxChainPopup->IsHidden();
    }
    else
    {
      // The whole-chain render folds in every published gain, so it waits for
      // all pending model/IR measurements.
      for (int b = 0; b < kNumBands && available; b++)
        available = !mMatchPending[b].load();

      for (int s = 0; s < kNumIRFiles && available; s++)
        available = !mIRMatchPending[s].load();
    }

    const bool pending = mAutoLevelPending[slot].load();

    pButton->SetDisabled(!available || pending);
    pButton->SetColor(pending ? kPrimaryAccentColor : kButtonOffColor);
  }
}

int DropbearLoader::AutoLevelParamForSlot(int slot) const
{
  if (slot >= 0 && slot < kNumBands)
    return kLevelParams[slot];

  if (slot == kAutoSlotIROut)
    return kSharedIROut;

  if (slot == kAutoSlotReverbOut)
    return kReverbLevelDb;

  // kAutoSlotChainOut is handled directly in FlushAutoLevelResults(); the
  // remaining slot is the master OUTPUT.
  return kOutputGain;
}

bool DropbearLoader::SerializeState(IByteChunk& chunk) const
{
  return WriteState(chunk);
}

bool DropbearLoader::SerializePresetState(IByteChunk& chunk, const std::string& /* folder */,
                                       const std::string& /* name */) const
{
  // Preset identity comes from the file path, not from the state chunk.
  return WriteState(chunk);
}

bool DropbearLoader::WriteState(IByteChunk& chunk) const
{
  std::array<double, StateFormat::kNumParams> values{};
  for (int i = 0; i < StateFormat::kNumParams; i++)
    values[static_cast<size_t>(i)] = GetParam(i)->Value();

  std::array<std::string, StateFormat::kNumModelPaths> modelPaths;
  std::array<std::string, StateFormat::kNumIRPaths> irPaths;

  {
    std::lock_guard<std::mutex> lock(mPathMutex);

    for (int b = 0; b < kNumBands; b++)
      modelPaths[static_cast<size_t>(b)] = mModelPaths[b].Get() != nullptr ? mModelPaths[b].Get() : "";

    for (int slot = 0; slot < kNumIRFiles; slot++)
      irPaths[static_cast<size_t>(slot)] = mSharedIRPaths[slot].Get() != nullptr ? mSharedIRPaths[slot].Get() : "";
  }

  // Copy only the serializable description, not the runtime DSP instances:
  // EffectChain's copy assignment would rebuild effects (an allocation) on
  // whichever thread the host calls SerializeState() from.
  StateFormat::ChainSet chains;
  const auto copyDescription = [](EffectChain& dst, const EffectChain& src) {
    dst.enabled = src.enabled;
    dst.outputGainDb = src.outputGainDb;
    dst.nodes = src.nodes;
  };
  for (int path = 0; path < 3; path++)
  {
    copyDescription(chains.globalPre[path], mGlobalPre[path]);
    copyDescription(chains.globalPost[path], mGlobalPost[path]);
  }
  for (int b = 0; b < 3; b++)
    for (int path = 0; path < 3; path++)
    {
      copyDescription(chains.blockPre[b][path], mBlockPre[b][path]);
      copyDescription(chains.blockPost[b][path], mBlockPost[b][path]);
    }

  return StateFormat::WriteState(chunk, values.data(), modelPaths, irPaths, chains);
}

int DropbearLoader::UnserializeState(const IByteChunk& chunk, int startPos)
{
  IByteChunk mutableChunk;
  mutableChunk.PutBytes(chunk.GetData(), chunk.Size());
  std::array<double, StateFormat::kNumParams> values{};
  std::array<std::string, StateFormat::kNumModelPaths> modelPaths;
  std::array<std::string, StateFormat::kNumIRPaths> irPaths;
  StateFormat::ChainSet chains;
  const int endPos = StateFormat::ReadState(mutableChunk, startPos, values.data(), modelPaths, irPaths, chains);

  if (endPos < 0)
    return -1;

  const PresetDirtySuppression suppress(*this);

  for (int i = 0; i < StateFormat::kNumParams; i++)
    GetParam(i)->Set(values[static_cast<size_t>(i)]);

  // apply chains (each path owns independent DSP instances)
  const double sr = mSampleRate.load(std::memory_order_acquire);
  const auto applyDescription = [&](EffectChain& dst, const EffectChain& src) {
    dst.enabled = src.enabled;
    dst.outputGainDb = src.outputGainDb;
    dst.nodes = src.nodes;
    dst.SyncNodesToRuntime(sr);
  };
  for (int path = 0; path < 3; path++)
  {
    applyDescription(mGlobalPre[path], chains.globalPre[path]);
    applyDescription(mGlobalPost[path], chains.globalPost[path]);
  }
  for (int b = 0; b < 3; b++)
    for (int path = 0; path < 3; path++)
    {
      applyDescription(mBlockPre[b][path], chains.blockPre[b][path]);
      applyDescription(mBlockPost[b][path], chains.blockPost[b][path]);
    }

  mNeedsConvolutionIRRefresh.store(true, std::memory_order_release);

  const bool ampMode = GetParam(kAmpModeEnabled)->Value() > 0.5;
  const int ampCount = std::clamp(static_cast<int>(std::lround(GetParam(kAmpCount)->Value())), 0, 2);
  const bool inputStereo = GetParam(kInputStereoMode)->Value() > 0.5;
  bool outputStereo = GetParam(kOutputStereoMode)->Value() > 0.5;

  mOutputLockedByAmpMode = DspUtils::EnforceAmpModeRoutingInvariant(ampMode, ampCount, outputStereo);
  if (mOutputLockedByAmpMode)
    SetParameterValue(kOutputStereoMode, 1.0);
  mOutputLockedByInputStereo = DspUtils::EnforceStereoRoutingInvariant(inputStereo, outputStereo);
  if (mOutputLockedByInputStereo)
    SetParameterValue(kOutputStereoMode, 1.0);
  ApplyAmpMixDefaultsIfNeeded();

  OnParamReset(kPresetRecall);
  mNeedsRoutingReset.store(true, std::memory_order_release);

  for (int b = 0; b < kNumBands; b++)
  {
    ClearModel(b);
    const std::string& pathm = modelPaths[static_cast<size_t>(b)];
    if (!pathm.empty())
      StageFile(b, pathm.c_str());
  }

  for (int slot = 0; slot < kNumIRFiles; slot++)
  {
    const std::string& pathir = irPaths[static_cast<size_t>(slot)];
    if (slot < kNumIRSlots)
    {
      ClearSharedIR(slot);
      if (!pathir.empty())
        StageSharedIR(slot, pathir.c_str());
    }
    else
    {
      ClearReverbIR();
      if (!pathir.empty())
        StageReverbIR(pathir.c_str());
    }
  }

  mNeedsLabelUpdate.store(true);

  {
    std::lock_guard<std::mutex> lock(mPresetStateMutex);
    mPresetFolder.clear();
    mPresetName.clear();
    mPresetBrowserFolder.clear();
  }

  SetPresetBaseline();
  mNeedsPresetUiUpdate.store(true, std::memory_order_release);

  return endPos;
}
