#pragma once

// Shared UI palette, text styles and small drawing helpers.
// Split out of the former monolithic UiControls.h; UiControls.h includes
// every UI header as an umbrella.

#include <algorithm>

#include "IControls.h"
#include "UiFont.h"

// Shared text-entry look for iPlug's drawn text-entry control: a dark
// panel-like surface with light text, matching the rest of the plugin.
const IColor kTextEntryFillColor(255, 38, 41, 48);
const IColor kTextEntryTextColor(255, 225, 228, 234);
// Neutral button fill shared by the editor chrome and the offline match UI.
const IColor kButtonOffColor(255, 52, 57, 66);
// Primary accent: the same blue as the centre NAM block header. Shared by the
// gate button and every other action or mode button that used purple.
const IColor kPrimaryAccentColor(255, 52, 72, 96);
const IColor kGateColor = kPrimaryAccentColor;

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


// Neutral button fill for the preset controls; the same token as the editor.
const IColor kPresetButtonOffColor = kButtonOffColor;
// Exactly the same fill as the disabled POST COMP settings segment, used for
// the All Presets and new-folder rows so they read as quiet list items.
const IColor kPresetQuietRowFillColor = kPresetButtonOffColor;
// Shared 1 px frame around dark panels and popups.
const IColor kPanelBorderColor(190, 12, 14, 18);
const IColor kPresetPanelBorderColor = kPanelBorderColor;
// Blue is used only as a fill/border here. Text on the dark panel stays bright
// neutral, including on selected rows, so it never has to fight a low-contrast
// blue-on-dark foreground.
const IColor kPresetSelectedFillColor(255, 52, 72, 96);
const IColor kPresetDangerFillColor(255, 104, 56, 60);
const IColor kPresetPrimaryTextColor(255, 242, 244, 248);
const IColor kPresetSecondaryTextColor(255, 178, 186, 198);
const IColor kPresetDisabledTextColor(255, 120, 126, 136);
const IText kPresetCloseIconText(UiFont::kIcon, kPresetPrimaryTextColor, "RemixIcon", EAlign::Center, EVAlign::Middle);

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

const IVStyle kControlStyle = DEFAULT_STYLE.WithLabelText(kLabelText)
                                .WithValueText(WithTextEntryColors(kValueText))
                                .WithDrawShadows(false)
                                .WithColor(kX1, kKnobTrackColor);

const IVStyle kSmallControlStyle = kControlStyle
                                     .WithLabelText(IText(UiFont::kSmallLabel, EVAlign::Top,
                                                          IColor(255, 214, 219, 228)))
                                     .WithValueText(WithTextEntryColors(
                                       IText(UiFont::kSmallValue, EVAlign::Bottom, kTextEntryTextColor)));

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
