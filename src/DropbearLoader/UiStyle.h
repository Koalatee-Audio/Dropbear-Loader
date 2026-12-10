#pragma once

// Shared UI palette, text styles and small drawing helpers.
// Split out of the former monolithic UiControls.h; UiControls.h includes
// every UI header as an umbrella.

#include <algorithm>

#include "IControls.h"
#include "UiFont.h"

// Primary accent: the same blue as the centre NAM block header. Shared by the
// gate button and every other action or mode button that used purple.
const IColor kPrimaryAccentColor(255, 52, 72, 96);
const IColor kGateColor = kPrimaryAccentColor;
// Neutral button fill for the preset controls. It intentionally mirrors the
// core editor's kButtonOffColor (DropbearLoaderInternal.h) so these UI headers
// do not have to depend on the plugin core.
const IColor kPresetButtonOffColor(255, 52, 57, 66);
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
