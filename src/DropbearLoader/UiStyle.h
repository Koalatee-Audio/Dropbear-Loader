#pragma once

// Shared UI palette, text styles and small drawing helpers.
// Split out of the former monolithic UiControls.h; UiControls.h includes
// every UI header as an umbrella.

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
#include "UiFont.h"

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


/** Remembers which thumb was grabbed and where, so dragging does not jump. */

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

/** Compact parameter-bound toggle used for GATE/MUTE/SOLO/LITE. */

/**
 * Parameter-bound routing toggle that swaps a Fontaudio mono/stereo glyph and a
 * short caption. Used under the INPUT and OUTPUT knobs, where a text-only flag
 * would be too wide for the compact global row.
 */

/**
 * Connected OUTPUT / widening split button. It owns three linked parameters:
 * output mono/stereo, widen enable and the click-to-edit widening delay. The
 * three segments share rounded outside corners and square inner edges, like
 * the other split buttons. The delay segment takes the primary accent while
 * widening is active.
 */

/**
 * Footer control for the crossover method. "BAND SPLIT" is drawn as plain white
 * text before the button strip; the strip itself only contains BW2/LR2/LR4.
 * BAND LIMIT lives in the right-hand global group, so this strip can be
 * disabled as a unit in AMP mode without dimming those other settings.
 */

/**
 * Right-hand footer group: three independent global gain-match toggles.
 * "OUTPUT MATCH" is drawn as plain white text before the button strip, like the
 * BAND SPLIT group; the strip itself only contains NAM/CAB/REVERB.
 */

/**
 * Flat momentary button for file actions (loading/clearing models and IRs).
 * Mirrors FlagButtonControl so action buttons and toggles share one readable
 * dark style instead of the default light-grey IVButtonControl fill.
 */

/**
 * Compact enable button for an optional effect stage. The left segment is the
 * parameter-bound on/off toggle; the narrow right segment shows a settings
 * glyph from Remix Icon and asks the host UI to open that stage's settings.
 * The glyph is dimmed and inert while the stage is off, while the label stays
 * live so it can be switched on. Keeping both actions in one control avoids
 * adding another button to an already crowded panel.
 */

/**
 * Modal-style settings layer shared by the compressor and NAM settings pop-ups.
 * The container covers the whole editor so a click outside the inset panel
 * dismisses it, while nested controls stay above the panel in draw order.
 * Hide() propagates to the child controls via IContainerBase.
 */

/**
 * Small icon button used by the preset strip and its pop-ups. Header actions
 * use the Remix Icon font already bundled for the footer; popup plus/folder
 * marks stay vector so no new font or asset is needed.
 */


/**
 * Small stepper split control: [<] VALUE [>], used for indexed mode/subdivision steps.
 */

/**
 * Centre of the preset header. The previous arrow, single-row name and next
 * arrow are one segmented control, matching the split buttons elsewhere. The
 * name itself opens the browser popup, so there is no duplicate caret.
 */

/** Free-text box used for preset/folder names. */

/**
 * Preset dropdown. It is a browser with row actions: click a preset to load it
 * and close the browser, use the pencil/trash to rename or delete it, and do
 * the same on folder rows. All Presets is the first list item and the last item
 * opens a new-folder dialog. Save/Save As/Delete stay in the header strip too.
 */

/**
 * Two-column effect picker, shown as an extra modal above the FX pedal board.
 * Left: every category, always present and never scrolled (empty categories
 * are dimmed). Right: the selected category's effects, scrollable. Reuses the
 * preset browser's list and scrollbar helpers so both dialogs feel the same.
 */

/**
 * Compact Save As dialog: one name field, a Folder label and a pick-list of
 * existing folders whose highlighted row is the selection. Folders cannot be
 * created here, so there is no free-text folder entry. Both entry points save
 * the current settings and activate the result; the caller decides whether to
 * start from an empty name.
 */

/**
 * Rename dialog opened from a pencil icon in the preset browser. It changes
 * only the name: for a preset it rewrites the file identity, and for a folder
 * it rewrites the folder stored in every contained preset. Settings stay put.
 */

/**
 * Dialog opened by the last item in the folder list. It uses the same compact
 * layout as the rename dialog but asks only for the new folder name.
 */
