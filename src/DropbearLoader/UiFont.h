#pragma once

/**
 * Shared typography scale. Keeping one set of sizes makes the editor and every
 * pop-up read at the same weight instead of each control guessing a font size.
 * The default UI font is IBM Plex Sans Medium (see LoadFont in
 * DropbearLoader.cpp): open counters, clear letterforms and a medium stem
 * weight keep these sizes readable at a normal viewing distance.
 */
namespace UiFont
{
constexpr float kMicro = 11.f;      // meter ticks and channel letters
constexpr float kCaption = 12.f;    // status/caption lines under file rows
constexpr float kFlag = 14.f;       // button and segment labels
constexpr float kValue = 15.f;      // knob value readouts
constexpr float kLabel = 16.f;      // knob labels, preset name
constexpr float kButton = 13.f;     // file-row buttons
constexpr float kPopupTitle = 19.f;
constexpr float kHeader = 23.f;
constexpr float kBrand = 17.f;
constexpr float kIcon = 16.f;
constexpr float kArrow = 27.f;
constexpr float kArrowCompact = 24.f; // preset nav arrows, constrained by their button
constexpr float kSmallLabel = 13.f;
constexpr float kSmallValue = 13.f;
} // namespace UiFont
