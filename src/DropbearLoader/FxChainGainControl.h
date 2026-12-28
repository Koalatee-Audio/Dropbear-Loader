#pragma once

// FX-chain output volume readout for the pedal-board popup header.
#include "IControl.h"
#include "FxPedalTheme.h"

/**
 * Compact FX-chain output volume readout for the pedal-board popup header.
 * Shows "FX OUT +/-x.x dB"; drag vertically, wheel or click to type a value,
 * double-click resets to 0 dB. The adjacent magic button (an
 * ActionButtonControl) is owned by the popup and fires the auto-level job.
 */
class FxChainGainControl final : public IControl
{
public:
  static constexpr double kMinDb = -24.0;
  static constexpr double kMaxDb = 24.0;

  FxChainGainControl(const IRECT& bounds, std::function<void(double)> onCommit, const IText& text)
  : IControl(bounds)
  , mOnCommit(std::move(onCommit))
  , mText(text)
  {
    mText.mAlign = EAlign::Center;
    mText.mVAlign = EVAlign::Middle;
  }

  /** Update the displayed value without firing the commit callback. */
  void SetDb(double db)
  {
    const double snapped = Snap(std::clamp(db, kMinDb, kMaxDb));
    if (std::fabs(snapped - mDb) < 1e-9)
      return;
    mDb = snapped;
    SetDirty(false);
  }
  double GetDb() const { return mDb; }

  void Draw(IGraphics& g) override
  {
    const IBlend* blend = IsDisabled() ? &mBlend : nullptr;
    g.FillRoundRect(FxBoardColors::kKnob, mRECT, 4.f, blend);
    g.DrawRoundRect(FxBoardColors::kBorder, mRECT, 4.f, nullptr, 1.f);
    WDL_String label;
    label.SetFormatted(32, "FX OUT  %+.1f dB", mDb);
    g.DrawText(mText, label.Get(), mRECT, blend);
  }

  void OnMouseDown(float x, float y, const IMouseMod& mod) override
  {
    mPressed = mod.L && !IsDisabled() && mRECT.Contains(x, y);
    mStartY = y;
    mStartDb = mDb;
    mDragged = false;
    SetDirty(false);
  }

  void OnMouseDrag(float x, float y, float dX, float dY, const IMouseMod& mod) override
  {
    if (!mPressed)
      return;
    if (std::fabs(y - mStartY) > 2.f)
      mDragged = true;
    Commit(Snap(std::clamp(mStartDb - static_cast<double>(y - mStartY) * 0.1, kMinDb, kMaxDb)));
  }

  void OnMouseUp(float x, float y, const IMouseMod& mod) override
  {
    if (!mPressed)
      return;
    mPressed = false;
    if (mDragged || !mRECT.Contains(x, y))
      return;
    if (IGraphics* pGraphics = GetUI())
    {
      WDL_String current;
      current.SetFormatted(24, "%+.1f", mDb);
      const IText entryText = mText.WithTEColors(FxBoardColors::kKnob, FxBoardColors::kText);
      // Inset the entry so its square fill never overlaps the rounded corners.
      pGraphics->CreateTextEntry(*this, entryText, mRECT.GetPadded(-3.f), current.Get());
    }
  }

  void OnMouseWheel(float x, float y, const IMouseMod& mod, float d) override
  {
    if (!mRECT.Contains(x, y) || IsDisabled())
      return;
    Commit(Snap(std::clamp(mDb + static_cast<double>(d) * 0.5, kMinDb, kMaxDb)));
  }

  void OnMouseDblClick(float x, float y, const IMouseMod& mod) override
  {
    if (!mRECT.Contains(x, y) || IsDisabled())
      return;
    Commit(0.0);
  }

  void OnMouseOut() override
  {
    IControl::OnMouseOut();
    mPressed = false;
  }

  void OnTextEntryCompletion(const char* str, int /*valIdx*/) override
  {
    const double parsed = std::atof(str != nullptr ? str : "");
    Commit(Snap(std::clamp(parsed, kMinDb, kMaxDb)));
  }

private:
  static double Snap(double value) { return std::round(value * 10.0) / 10.0; }

  void Commit(double db)
  {
    if (std::fabs(db - mDb) < 1e-9)
      return;
    mDb = db;
    if (mOnCommit)
      mOnCommit(mDb);
    SetDirty(false);
  }

  std::function<void(double)> mOnCommit;
  IText mText;
  double mDb = 0.0;
  double mStartDb = 0.0;
  float mStartY = 0.f;
  bool mPressed = false;
  bool mDragged = false;
};
