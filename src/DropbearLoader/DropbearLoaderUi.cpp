// Editor layout, controls and shared UI helpers.

#include "DropbearLoader.h"
#include "DropbearLoaderInternal.h"

#include "UiControls.h"

#include "BpmControl.h"
#include "FxChainGainControl.h"
#include "FxPedalBoardControl.h"
#include "FxPedalModel.h"
#include "IconsFontaudio.h"
#include "IconsFontRemix.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <utility>
#include <vector>

namespace
{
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
constexpr float kCabRoomGap = 12.f;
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
} // namespace

const char* DropbearLoader::BlockHeaderTitle(int block, bool ampMode, int ampCountIndex, int splitMode) const
{
  if (!IsBlockActive(block, ampMode, ampCountIndex, splitMode))
    return "DISABLED";

  return BlockTitle(block, ampMode, ampCountIndex, splitMode);
}

WDL_String DropbearLoader::NamPopupTitle(int block, bool ampMode, int ampCountIndex, int splitMode) const
{
  WDL_String title;
  title.SetFormatted(64, "%s NAM SETTINGS", BlockTitle(block, ampMode, ampCountIndex, splitMode));
  return title;
}

// Keeps a variable number of mix knobs inside the fixed three-slot mix area.
// With three visible knobs this matches SmallKnobCell(); with two, the pair is
// centred around the same point the single global MIX knob occupies.
IRECT DropbearLoader::CenteredSmallKnobCell(const IRECT& area, int index, int visible, int slots) const
{
  constexpr float gap = 6.f;
  const float slotWidth = (area.W() - gap * (slots - 1)) / slots;
  const float groupWidth = visible * slotWidth + gap * (visible - 1);
  const float left = area.L + (area.W() - groupWidth) * 0.5f + index * (slotWidth + gap);
  return IRECT(left, area.T, left + slotWidth, area.B).GetPadded(-2.f);
}


// ---------------------------------------------------------------------------
// Editor layout builders
// ---------------------------------------------------------------------------

DropbearLoader::EditorRects::EditorRects(IGraphics& g, const IRECT& editorBounds, int initialSplitMode,
                                        bool initialAmpMode, int initialAmpCount)
: bounds(editorBounds)
  , inner(bounds.GetPadded(-kMargin))
  , presetHeader(bounds.L, bounds.T, bounds.R, bounds.T + kPresetHeaderHeight)
  , globalHeaderArea(inner.L, presetHeader.B + 8.f, inner.R, presetHeader.B + 8.f + kAmpsHeaderHeight)
  , globalRow(inner.L, globalHeaderArea.B + 4.f, inner.R, globalHeaderArea.B + 4.f + kGlobalRowHeight)
  , ampsHeaderArea(inner.L, globalRow.B + 8.f, inner.R, globalRow.B + 8.f + kAmpsHeaderHeight)
  , bandsArea(inner.L, ampsHeaderArea.B + 4.f, inner.R, ampsHeaderArea.B + 4.f + kBandsRowHeight)
  , cabRoomHeaderArea(inner.L, bandsArea.B + 8.f, inner.R, bandsArea.B + 8.f + kCabRoomHeaderHeight)
  , cabRoomRow(inner.L, cabRoomHeaderArea.B + 4.f, inner.R, cabRoomHeaderArea.B + 4.f + kCabRoomRowHeight)
  , cabPanel(cabRoomRow.L, cabRoomRow.T, cabRoomRow.L + (cabRoomRow.W() - kCabRoomGap) * (2.f / 3.f), cabRoomRow.B)
  , roomPanel(cabPanel.R + kCabRoomGap, cabRoomRow.T, cabRoomRow.R, cabRoomRow.B)
  , footer(bounds.L, bounds.B - kFooterHeight, bounds.R, bounds.B)
  , splitMode(initialSplitMode)
  , ampMode(initialAmpMode)
  , ampCount(initialAmpCount)
{
  const float footerButtonTop = footer.T + kFooterButtonInset;
  const float footerButtonBottom = footer.B - kFooterButtonInset;

  footerStatus = IRECT(footer.L + kFooterSidePadding, footerButtonTop,
                       footer.L + kFooterSidePadding + kFooterStatusWidth, footerButtonBottom);

  constexpr float kFooterGroupGap = 8.f;
  constexpr float kFooterBpmWidth = 64.f;
  footerBpm = IRECT(footer.R - kFooterSidePadding - kFooterBpmWidth, footerButtonTop,
                    footer.R - kFooterSidePadding, footerButtonBottom);

  const char* const matchLabels[] = {"NAM", "CAB", "REVERB"};
  const float footerMatchWidth = FooterLabelWidth(g, kFlagText, "OUTPUT MATCH") +
                                 FooterSegmentWidth(g, kFlagText, matchLabels, 3) * 3.f;
  const float matchRight = footerBpm.L - kFooterGroupGap;
  const float matchLeftLimit = footerStatus.R + kFooterGroupGap;
  const float matchWidth = std::max(0.f, std::min(footerMatchWidth, matchRight - matchLeftLimit));
  footerRight = IRECT(matchRight - matchWidth, footerButtonTop, matchRight, footerButtonBottom);
}

void DropbearLoader::AttachEditorChrome(IGraphics* pGraphics)
{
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
  // UI face under that ID before any control is attached (and before any text
  // is measured for the layout).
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
}

void DropbearLoader::BuildHeader(IGraphics* pGraphics, const EditorRects& rects)
{
    // A full-width header strip replaces the old main heading. It uses the
    // rects.footer's dark separation treatment, with the divider along its bottom.
    pGraphics->AttachControl(
      new HeaderBackgroundControl(rects.presetHeader, kFooterBackgroundColor, kFooterBorderColor));

    // Previous / name / next are one segmented group centred on the editor.
    // Every element in the header is centred on the strip's mid-line and uses
    // the shared control height, so the brand, buttons and settings icon line
    // up with the preset selector regardless of the font size.
    const float headerMidY = rects.presetHeader.MH();
    const float stripTop = headerMidY - kControlHeight * 0.5f;
    const float stripBottom = headerMidY + kControlHeight * 0.5f;

    // Brand lockup pinned to the left edge. The preset group stays centred, so
    // the two never collide.
    const IRECT brandBounds(rects.bounds.L + kFooterSidePadding, stripTop,
                            rects.bounds.L + kFooterSidePadding + 210.f, stripBottom);
    pGraphics->AttachControl(new BrandHeaderControl(brandBounds, pGraphics->LoadBitmap(DROPBEAR_LOGO_FN),
                                                    kBrandText, kBrandName));

    const float nameWidth = 280.f;
    const float navWidth = PresetNavControl::kArrowWidth * 2.f + nameWidth;
    const float navLeft = rects.bounds.MW() - navWidth * 0.5f;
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

    // Library manager sits just past the preset actions: it is a user-data
    // view, not a preset operation, so it gets its own gutter.
    const IRECT libraryButton(presetDelete.R + 10.f, iconTop, presetDelete.R + 10.f + 78.f, iconBottom);
    auto* pLibrary = new ActionButtonControl(
      libraryButton, [this](IControl*) { OpenLibrary(); }, "LIBRARY", kPresetButtonOffColor,
      IText(UiFont::kFlag, kPresetPrimaryTextColor, nullptr, EAlign::Center));
    pLibrary->SetTooltip("Browse and manage imported NAM models and IRs");
    pGraphics->AttachControl(pLibrary, kCtrlLibraryButton);

    // Standalone audio settings live at the far right of the header.
    const IRECT appSettings(rects.presetHeader.R - kFooterSidePadding - iconSize, iconTop,
                            rects.presetHeader.R - kFooterSidePadding, iconBottom);
    AttachStandaloneSettingsButton(pGraphics, appSettings);

    mPresetNavControl =
      new PresetNavControl(presetNav, [this](IControl*) { StepPreset(-1); }, [this](IControl*) { OpenPresetManager(); },
                           [this](IControl*) { StepPreset(1); },
                           IText(UiFont::kLabel, kPresetPrimaryTextColor, nullptr, EAlign::Center, EVAlign::Middle),
                           kArrowText.WithSize(UiFont::kArrowCompact));
    mPresetNavControl->SetTooltip("Previous / preset name / next. Click the name to browse and load a preset.");
    pGraphics->AttachControl(mPresetNavControl, kCtrlPresetName);

    // Global settings now live in a dedicated rects.footer below the CAB/ROOM row.

    // Every section opens with a caption strip; GLOBAL matches AMPS / BANDS and
    // the CAB / ROOM captions below so the top row belongs to the same family.
    const IText sectionCaption(UiFont::kFlag, kPresetSecondaryTextColor, nullptr, EAlign::Near, EVAlign::Middle);
    IRECT globalCaptionMeasure;
    pGraphics->MeasureText(sectionCaption, "GLOBAL", globalCaptionMeasure);
    const float globalCaptionRight = rects.globalHeaderArea.L + 2.f + globalCaptionMeasure.W() + 4.f;
    pGraphics->AttachControl(new ITextControl(
      IRECT(rects.globalHeaderArea.L + 2.f, rects.globalHeaderArea.T, globalCaptionRight, rects.globalHeaderArea.B), "GLOBAL",
      sectionCaption, COLOR_TRANSPARENT));

    // ---------------------------------------------------------------------
}

void DropbearLoader::BuildGlobalRow(IGraphics* pGraphics, const EditorRects& rects)
{
    // Global row: input meter, main knobs, output meter
    // ---------------------------------------------------------------------
    const float meterWidth = 54.f;
    // Meters run down to the same baseline as the gate/routing buttons.
    const float topButtonBottom = rects.globalRow.B - 10.f;
    const float meterHeight = topButtonBottom - rects.globalRow.T;
    const float knobAreaHeight = meterHeight - 34.f;
    constexpr float kBottomButtonHeight = kControlHeight;
    const IVStyle meterStyle = kControlStyle.WithShowLabel(true).WithShowValue(false);

    // Leave a gutter beside each meter for its dB scale numbers.
    const IRECT inputMeterArea(rects.globalRow.L, rects.globalRow.T,
                               rects.globalRow.L + kMeterScaleWidth + meterWidth, rects.globalRow.T + meterHeight);
    const IRECT outputMeterArea(rects.globalRow.R - kMeterScaleWidth - meterWidth, rects.globalRow.T,
                                rects.globalRow.R, rects.globalRow.T + meterHeight);

    auto* pInputMeter = new GainMeterControl(inputMeterArea, "IN", meterStyle, MeterScaleSide::Left);
    pInputMeter->SetTooltip("Signal sent to the models: after the gate and the global INPUT knob. The red strip and "
                            "per-channel LED latch peaks at or above 0 dBFS for 1.5 s.");
    pGraphics->AttachControl(pInputMeter, kCtrlInputMeter);

    auto* pOutputMeter = new GainMeterControl(outputMeterArea, "OUT", meterStyle, MeterScaleSide::Right);
    pOutputMeter->SetTooltip("Final level after OUTPUT gain and reverb. The red strip and per-channel LED latch "
                             "peaks at or above 0 dBFS for 1.5 s.");
    pGraphics->AttachControl(pOutputMeter, kCtrlOutputMeter);

    const IRECT knobArea(inputMeterArea.R + 18.f, rects.globalRow.T, outputMeterArea.L - 18.f,
                         rects.globalRow.T + knobAreaHeight);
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
    mSplitModeControl->Hide(rects.ampMode);
    pGraphics->AttachControl(mSplitModeControl);

    mAmpCountControl =
      new OuterRoundedTabSwitchControl(countRect, kAmpCount, {"1 AMP", "2 AMPS", "3 AMPS"}, "", kTabStyle);
    mAmpCountControl->SetTooltip("AMP mode: route full range to one, two or three parallel NAM blocks. Two amps use "
                                 "left/right outputs; three amps fold the centre into both.");
    mAmpCountControl->Hide(!rects.ampMode);
    pGraphics->AttachControl(mAmpCountControl);

    // ---------------------------------------------------------------------
}

void DropbearLoader::BuildBandPanels(IGraphics* pGraphics, const EditorRects& rects)
{
  const IText sectionCaption(UiFont::kFlag, kPresetSecondaryTextColor, nullptr, EAlign::Near, EVAlign::Middle);
    // Band panels
    // ---------------------------------------------------------------------

    // CAB (2/3) and ROOM (1/3) panels. Defined here so the header captions can
    // line up with their sections.

    // Labelled section strips. PRE FX / POST FX sit immediately after the
    // AMPS / BANDS caption and use the shared control height; CABS and ROOM
    // each caption their own panel below.
    IRECT ampsCaptionMeasure;
    IRECT cabCaptionMeasure;
    IRECT roomCaptionMeasure;
    pGraphics->MeasureText(sectionCaption, "AMPS / BANDS", ampsCaptionMeasure);
    pGraphics->MeasureText(sectionCaption, "CABS", cabCaptionMeasure);
    pGraphics->MeasureText(sectionCaption, "ROOM", roomCaptionMeasure);

    const float ampsCaptionRight = rects.ampsHeaderArea.L + 2.f + ampsCaptionMeasure.W() + 4.f;
    const float cabCaptionRight = rects.cabRoomHeaderArea.L + 2.f + cabCaptionMeasure.W() + 4.f;
    const float roomCaptionRight = rects.roomPanel.L + 2.f + roomCaptionMeasure.W() + 4.f;
    pGraphics->AttachControl(new ITextControl(
      IRECT(rects.ampsHeaderArea.L + 2.f, rects.ampsHeaderArea.T, ampsCaptionRight, rects.ampsHeaderArea.B),
      "AMPS / BANDS", sectionCaption, COLOR_TRANSPARENT));
    pGraphics->AttachControl(new ITextControl(
      IRECT(rects.cabRoomHeaderArea.L + 2.f, rects.cabRoomHeaderArea.T, cabCaptionRight, rects.cabRoomHeaderArea.B),
      "CABS", sectionCaption, COLOR_TRANSPARENT));
    pGraphics->AttachControl(new ITextControl(
      IRECT(rects.roomPanel.L + 2.f, rects.cabRoomHeaderArea.T, roomCaptionRight, rects.cabRoomHeaderArea.B),
      "ROOM", sectionCaption, COLOR_TRANSPARENT));

    constexpr float kSectionFxWidth = 96.f;
    constexpr float kSectionFxGap = 6.f;
    const float sectionButtonInset = (kAmpsHeaderHeight - kControlHeight) * 0.5f;
    const float preFxLeft = ampsCaptionRight + 12.f;
    const IRECT preFxRect(preFxLeft, rects.ampsHeaderArea.T + sectionButtonInset,
                          preFxLeft + kSectionFxWidth, rects.ampsHeaderArea.T + sectionButtonInset + kControlHeight);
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
    // (they shape the bands), not in the rects.footer.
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
      // controls in this header instead of the rects.footer.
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
      // only the vertical inset remains, so rects.inner control spacing is unchanged.
      const IRECT panel = ColumnRect(rects.bandsArea, b, 3, 14.f).GetPadded(0.f, -4.f, 0.f, -4.f);

      pGraphics->AttachControl(new RoundedPanelControl(panel, kPanelColor, kPanelBorderColor));

      const IRECT header(panel.L + 8.f, panel.T + 6.f, panel.R - 8.f, panel.T + 38.f);
      const bool initialActive = IsBlockActive(b, rects.ampMode, rects.ampCount, rects.splitMode);
      const IText headerText = initialActive ? kHeaderText : kHeaderText.WithFGColor(kDisabledHeaderColor);
      const IColor headerBackground = initialActive ? kBandColors[b] : kDisabledHeaderBackgroundColor;
      pGraphics->AttachControl(
        new BandHeaderControl(header, BlockHeaderTitle(b, rects.ampMode, rects.ampCount, rects.splitMode),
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
}

void DropbearLoader::BuildCabRoom(IGraphics* pGraphics, const EditorRects& rects)
{
  const IText sectionCaption(UiFont::kFlag, kPresetSecondaryTextColor, nullptr, EAlign::Near, EVAlign::Middle);
    // CAB + ROOM: cabinet IRs (2/3) beside the final reverb (1/3); the panel
    // rects are defined with the header captions above.
    // ---------------------------------------------------------------------
    pGraphics->AttachControl(new RoundedPanelControl(rects.cabPanel, kPanelColor, kPanelBorderColor));
    pGraphics->AttachControl(new RoundedPanelControl(rects.roomPanel, kPanelColor, kPanelBorderColor));

    // CAB: three full-size dials on the left, two stacked IR loaders on the right.
    const IRECT cabInner = rects.cabPanel.GetPadded(-10.f);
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
    const IRECT roomInner = rects.roomPanel.GetPadded(-10.f);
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
}

void DropbearLoader::BuildFooter(IGraphics* pGraphics, const EditorRects& rects)
{
    // rects.footer: full-width strip | status | band split methods | global settings
    // ---------------------------------------------------------------------
    pGraphics->AttachControl(new FooterBackgroundControl(rects.footer, kFooterBackgroundColor, kFooterBorderColor));


    auto* pStatus = new StatusIconsControl(rects.footerStatus);
    AttachStatusControl(pGraphics, pStatus);

    auto* pMatchControl = new FooterMatchControl(rects.footerRight, kNamGainMatch, kIRGainMatch, kReverbMatchEnable,
                                                 kFlagText, kPostFilterColor, kButtonOffColor);
    pMatchControl->SetTooltip(
      "OUTPUT MATCH has three independent switches: NAM measures each model once, CAB measures cabinet IRs A/B once "
      "for unity output, and REVERB measures the final reverb IR to a calibrated ambience level.");
    pGraphics->AttachControl(pMatchControl, kCtrlFooterMatch);

}

void DropbearLoader::BuildPopupLayers(IGraphics* pGraphics, const EditorRects& rects)
{
    // Settings layers are attached last so they draw above every panel.
    // Old comp popups removed (the Compressor effect now lives in FX chains)

    for (int b = 0; b < kNumBands; b++)
    {
      const IRECT panel(rects.bounds.MW() - 260.f, rects.bounds.MH() - 140.f,
                        rects.bounds.MW() + 260.f, rects.bounds.MH() + 140.f);

      const WDL_String title = NamPopupTitle(b, rects.ampMode, rects.ampCount, rects.splitMode);

      auto* pPopup = new SettingsPopupControl(
        rects.bounds, panel, title.Get(), [this, b, panel](IContainerBase* pContainer, const IRECT&) {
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
      const IRECT panel(rects.bounds.MW() - 400.f, rects.bounds.MH() - 225.f, rects.bounds.MW() + 400.f, rects.bounds.MH() + 225.f);
      auto* pPopup = new SettingsPopupControl(rects.bounds, panel, "FX PEDAL BOARD",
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
          mFxBoard->SetDisplayNameResolver([this](const std::string& path) { return FileDisplayName(path.c_str()); });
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

    // rects.footer tempo control at the far right, after OUTPUT MATCH: metronome icon
    // plus a black text box. Plugin builds show the DAW BPM read-only; standalone
    // builds let you edit kBpm by clicking the box.
    {
      const IRECT bpmRect = rects.footerBpm;
      const bool editable = BpmIsEditable();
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
      const IRECT panel(rects.bounds.MW() - 300.f, rects.bounds.MH() - 111.f, rects.bounds.MW() + 300.f, rects.bounds.MH() + 111.f);

      auto* pPopup = new SettingsPopupControl(
        rects.bounds, panel, "NOISE GATE", [this, panel](IContainerBase* pContainer, const IRECT&) {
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
      const IRECT panel(rects.bounds.MW() - 310.f, rects.bounds.MH() - 140.f, rects.bounds.MW() + 310.f, rects.bounds.MH() + 140.f);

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

      mPresetPopup = new PresetManagerPopupControl(rects.bounds, panel, std::move(actions));
      pGraphics->AttachControl(mPresetPopup, kCtrlPresetManager);
      mPresetPopup->Hide(true);
      UpdatePresetManagerLists();
    }

    // Library manager: same modal layer family as the preset browser. It can
    // use most of the editor because the filter columns and list need room.
    {
      const IRECT panel = rects.bounds.GetPadded(-24.f);

      LibraryBrowserPopupControl::Actions actions;
      actions.onImportFiles = [this](bool reverbIr) { ImportLibraryFiles(reverbIr); };
      actions.onImportFolder = [this](bool reverbIr) { ImportLibraryFolder(reverbIr); };
      actions.onRescan = [this]() { RescanLibrary(); };
      actions.onCancelImport = [this]() { CancelLibraryImport(); };
      actions.onChooseRoot = [this]() { ChooseLibraryFolder(); };
      actions.onRename = [this](const std::string& hash, const std::string& name) {
        RenameLibraryItem(hash, name);
      };
      actions.onFavourite = [this](const std::string& hash) { ToggleLibraryFavourite(hash); };
      actions.onDetails = [this](const std::string& hash) { OpenLibraryDetails(hash); };
      actions.onReveal = [this](const std::string& hash) { RevealLibraryItem(hash); };
      actions.onDelete = [this](const std::string& hash) { DeleteLibraryItem(hash); };

      mLibraryPopup = new LibraryBrowserPopupControl(rects.bounds, panel, std::move(actions));
      pGraphics->AttachControl(mLibraryPopup, kCtrlLibraryManager);
      mLibraryPopup->Hide(true);
    }

    // Item details editor: attached after the browser so it draws above it.
    {
      const IRECT panel(rects.bounds.MW() - 360.f, rects.bounds.MH() - 260.f,
                        rects.bounds.MW() + 360.f, rects.bounds.MH() + 260.f);

      LibraryDetailsPopupControl::Actions actions;
      actions.onChanged = [this](const std::string& hash, LibraryDetailsPopupControl::Field field,
                                 const std::string& value) {
        switch (field)
        {
          case LibraryDetailsPopupControl::Field::Instrument: SetLibraryInstrument(hash, value); break;
          case LibraryDetailsPopupControl::Field::ModelType: SetLibraryModelType(hash, value); break;
          case LibraryDetailsPopupControl::Field::Gear: SetLibraryGear(hash, value); break;
          case LibraryDetailsPopupControl::Field::Tone: SetLibraryTone(hash, value); break;
          case LibraryDetailsPopupControl::Field::Role: SetLibraryIrRole(hash, value); break;
        }
      };

      actions.onImport = [this](const LibraryDetailsPopupControl::Values& values, bool reverbIr) {
        ApplyLibraryImport(values.instrument, values.modelType, values.gear, values.tone, reverbIr);
      };

      mLibraryDetailsPopup = new LibraryDetailsPopupControl(rects.bounds, panel, std::move(actions));
      pGraphics->AttachControl(mLibraryDetailsPopup, kCtrlLibraryDetails);
      mLibraryDetailsPopup->Hide(true);
    }

    {
      const IRECT panel(rects.bounds.MW() - 260.f, rects.bounds.MH() - 156.f, rects.bounds.MW() + 260.f, rects.bounds.MH() + 156.f);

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

      mSaveCopyPopup = new PresetSaveCopyPopupControl(rects.bounds, panel, std::move(actions));
      pGraphics->AttachControl(mSaveCopyPopup, kCtrlPresetSaveCopy);
      mSaveCopyPopup->Hide(true);
    }

    {
      const IRECT panel(rects.bounds.MW() - 220.f, rects.bounds.MH() - 88.f, rects.bounds.MW() + 220.f, rects.bounds.MH() + 88.f);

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

      mRenamePopup = new PresetRenamePopupControl(rects.bounds, panel, std::move(actions));
      pGraphics->AttachControl(mRenamePopup, kCtrlPresetRename);
      mRenamePopup->Hide(true);
    }

    {
      const IRECT panel(rects.bounds.MW() - 220.f, rects.bounds.MH() - 70.f, rects.bounds.MW() + 220.f, rects.bounds.MH() + 70.f);

      PresetCreateFolderPopupControl::Actions actions;

      actions.onCreate = [this](const std::string& folder) { CreatePresetFolder(folder); };

      actions.onCancel = [this]() { mNeedsPresetUiUpdate.store(true, std::memory_order_release); };

      mCreateFolderPopup = new PresetCreateFolderPopupControl(rects.bounds, panel, std::move(actions));
      pGraphics->AttachControl(mCreateFolderPopup, kCtrlPresetCreateFolder);
      mCreateFolderPopup->Hide(true);
    }

    // ADD EFFECT picker: an extra modal above the FX pedal board, laid out like
    // the presets browser (fixed category column + scrollable effect column).
    // Attached last so its dim backdrop covers the editor and the pedal board.
    {
      const IRECT panel(rects.bounds.MW() - 310.f, rects.bounds.MH() - 140.f,
                        rects.bounds.MW() + 310.f, rects.bounds.MH() + 140.f);

      FxEffectPickerPopupControl::Actions actions;
      actions.onSelect = [this](int id, bool front) {
        const auto& available = AvailableEffects();
        if (mFxBoard && id >= 0 && id < static_cast<int>(available.size()))
          mFxBoard->AddEffect(available[static_cast<size_t>(id)], front);
      };

      mFxAddPopup = new FxEffectPickerPopupControl(rects.bounds, panel, std::move(actions));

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

}

