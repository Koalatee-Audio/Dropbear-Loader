#pragma once

// Modal settings popup container.
// Split out of the former monolithic UiControls.h; UiControls.h includes
// every UI header as an umbrella.

#include "UiStyle.h"

class SettingsPopupControl final : public IContainerBase
{
public:
  SettingsPopupControl(const IRECT& bounds, const IRECT& panelBounds, const char* title, AttachFunc attachFunc)
  : IContainerBase(bounds)
  , mPanelBounds(panelBounds)
  {
    SetIgnoreMouse(false);
    mAttachFunc = std::move(attachFunc);
    mTitle.Set(title);
  }

  /** Keeps the dialog heading in sync with a band whose routing label changed. */
  void SetTitle(const char* title)
  {
    mTitle.Set(title);
    SetDirty(false);
  }

  /** Reserve more of the header's right side for extra controls (FX OUT + magic). */
  void SetTitleRightInset(float inset)
  {
    mTitleRightInset = inset;
    SetDirty(false);
  }

  /** Header title alignment; defaults to centred for the other popups. */
  void SetTitleAlign(EAlign align)
  {
    mTitleAlign = align;
    SetDirty(false);
  }

  /** Left inset of the title; match the popup's content inset when needed. */
  void SetTitleLeftInset(float inset)
  {
    mTitleLeftInset = inset;
    SetDirty(false);
  }

  void Draw(IGraphics& g) override
  {
    g.FillRect(IColor(150, 8, 10, 14), mRECT);
    g.FillRoundRect(IColor(255, 38, 41, 48), mPanelBounds, 8.f);
    g.DrawRoundRect(IColor(255, 96, 104, 122), mPanelBounds, 8.f, nullptr, 1.f);

    const IText title(UiFont::kPopupTitle, mTitleAlign, COLOR_WHITE);
    g.DrawText(title, mTitle.Get(), IRECT(mPanelBounds.L + mTitleLeftInset, mPanelBounds.T + 10.f,
                                          mPanelBounds.R - mTitleRightInset, mPanelBounds.T + 38.f));
  }

  void OnMouseDown(float x, float y, const IMouseMod& mod) override
  {
    mPressOutside = mod.L && !mPanelBounds.Contains(x, y) && mRECT.Contains(x, y);
  }

  void OnMouseUp(float x, float y, const IMouseMod& mod) override
  {
    if (!mPressOutside)
      return;

    mPressOutside = false;

    if (mRECT.Contains(x, y) && !mPanelBounds.Contains(x, y))
      Hide(true);
  }

  void OnMouseOut() override
  {
    IControl::OnMouseOut();
    mPressOutside = false;
  }

private:
  IRECT mPanelBounds;
  WDL_String mTitle;
  float mTitleRightInset = 44.f;
  float mTitleLeftInset = 8.f;
  EAlign mTitleAlign = EAlign::Center;
  bool mPressOutside = false;
};
