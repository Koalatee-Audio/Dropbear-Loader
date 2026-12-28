#pragma once

// Modal settings popup container.
// Split out of the former monolithic UiControls.h; UiControls.h includes
// every UI header as an umbrella.

#include "UiStyle.h"
#include "UiModal.h"

class SettingsPopupControl final : public ModalPopupControl
{
public:
  SettingsPopupControl(const iplug::igraphics::IRECT& bounds, const iplug::igraphics::IRECT& panelBounds, const char* title, AttachFunc attachFunc)
  : ModalPopupControl(bounds, panelBounds)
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
  void SetTitleAlign(iplug::igraphics::EAlign align)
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

  void Draw(iplug::igraphics::IGraphics& g) override
  {
    DrawChrome(g);

    const iplug::igraphics::IText title(UiFont::kPopupTitle, mTitleAlign, iplug::igraphics::COLOR_WHITE);
    g.DrawText(title, mTitle.Get(), iplug::igraphics::IRECT(mPanelBounds.L + mTitleLeftInset, mPanelBounds.T + 10.f,
                                          mPanelBounds.R - mTitleRightInset, mPanelBounds.T + 38.f));
  }

  void OnMouseDown(float x, float y, const iplug::igraphics::IMouseMod& mod) override
  {
    mPressOutside = mod.L && !mPanelBounds.Contains(x, y) && mRECT.Contains(x, y);
  }

  void OnMouseUp(float x, float y, const iplug::igraphics::IMouseMod& mod) override
  {
    if (!mPressOutside)
      return;

    mPressOutside = false;

    if (mRECT.Contains(x, y) && !mPanelBounds.Contains(x, y))
      Hide(true);
  }

  void OnMouseOut() override
  {
    iplug::igraphics::IControl::OnMouseOut();
    mPressOutside = false;
  }

private:
  WDL_String mTitle;
  float mTitleRightInset = 44.f;
  float mTitleLeftInset = 8.f;
  iplug::igraphics::EAlign mTitleAlign = iplug::igraphics::EAlign::Center;
  bool mPressOutside = false;
};
