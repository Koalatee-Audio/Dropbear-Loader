#pragma once

// Footer tempo (BPM) control.
#include "IControl.h"
#include "UiFont.h"
#include "FxPedalTheme.h"

/**
 * Compact footer tempo control: a Fontaudio metronome glyph followed by a black
 * click-to-edit text box. In plugin builds it shows the DAW BPM and is read-only;
 * in standalone builds clicking the box opens a text entry that writes the kBpm
 * parameter. Future time-based effects read the value through CurrentBpm().
 */
class BpmControl final : public IControl
{
public:
  static constexpr float kIconWidth = 24.f;

  BpmControl(const IRECT& bounds, bool editable, std::function<double()> getBpm,
             std::function<void(double)> setBpm, const IText& text)
  : IControl(bounds)
  , mEditable(editable)
  , mGetBpm(std::move(getBpm))
  , mSetBpm(std::move(setBpm))
  , mText(text)
  , mIconText(UiFont::kFlag, FxBoardColors::kDimText, "Fontaudio", EAlign::Center, EVAlign::Middle)
  {
    mText.mAlign = EAlign::Center;
    mText.mVAlign = EVAlign::Middle;
  }

  // Called from OnIdle(); only repaints when the value actually changes.
  void Tick()
  {
    const double bpm = mGetBpm ? mGetBpm() : 120.0;
    if (std::fabs(bpm - mLastBpm) > 0.01)
    {
      mLastBpm = bpm;
      SetDirty(false);
    }
  }

  void Draw(IGraphics& g) override
  {
    const IBlend* blend = IsDisabled() ? &mBlend : nullptr;
    const IRECT iconRect(mRECT.L, mRECT.T, mRECT.L + kIconWidth, mRECT.B);
    const IRECT fieldRect = FieldRect();

    // The glyph is brighter in standalone builds, where the field is editable.
    const IColor iconColor = mEditable ? FxBoardColors::kText : FxBoardColors::kDimText;
    g.DrawText(mIconText.WithFGColor(iconColor), ICON_FAU_METRONOME, iconRect, blend);

    // Plain black text box, borderless and just wide enough for three digits.
    const IColor kBlack(255, 0, 0, 0);
    g.FillRect(kBlack, fieldRect, blend);

    WDL_String value;
    value.SetFormatted(24, "%.0f", std::clamp(mGetBpm ? mGetBpm() : 120.0, 20.0, 300.0));
    g.DrawText(mText, value.Get(), fieldRect, blend);
  }

  void OnMouseDown(float x, float y, const IMouseMod& mod) override
  {
    mPressed = mod.L && mEditable && !IsDisabled() && FieldRect().Contains(x, y);
    SetDirty(false);
  }

  void OnMouseUp(float x, float y, const IMouseMod& mod) override
  {
    if (!mPressed)
      return;
    mPressed = false;
    if (!mEditable || !FieldRect().Contains(x, y) || IsDisabled())
      return;
    if (IGraphics* pGraphics = GetUI())
    {
      WDL_String current;
      current.SetFormatted(24, "%.0f", std::clamp(mGetBpm ? mGetBpm() : 120.0, 20.0, 300.0));
      const IColor kBlack(255, 0, 0, 0);
      const IText entryText = mText.WithTEColors(kBlack, FxBoardColors::kText);
      pGraphics->CreateTextEntry(*this, entryText, FieldRect(), current.Get());
    }
  }

  void OnMouseOut() override
  {
    IControl::OnMouseOut();
    mPressed = false;
  }

  void OnTextEntryCompletion(const char* str, int valIdx) override
  {
    const double parsed = std::atof(str != nullptr ? str : "");
    const double bpm = std::clamp(parsed > 0.0 ? parsed : 120.0, 20.0, 300.0);
    if (mSetBpm)
      mSetBpm(bpm);
    SetDirty(false);
  }

private:
  IRECT FieldRect() const
  {
    return IRECT(mRECT.L + kIconWidth, mRECT.T, mRECT.R, mRECT.B);
  }

  bool mEditable = false;
  std::function<double()> mGetBpm;
  std::function<void(double)> mSetBpm;
  IText mText;
  IText mIconText;
  double mLastBpm = -1.0;
  bool mPressed = false;
};
