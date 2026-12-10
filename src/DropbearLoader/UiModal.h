#pragma once

#include <functional>
#include <utility>

#include "IControls.h"

/** Standard close-button rect inside a modal panel header. */
inline IRECT ModalCloseButtonRect(const IRECT& panelBounds)
{
  return IRECT(panelBounds.R - 36.f, panelBounds.T + 8.f, panelBounds.R - 12.f, panelBounds.T + 32.f);
}

/**
 * Shared chrome for modal popup layers: dim backdrop, inset panel, border and
 * one close-button position. Derived popups draw their content on top and use
 * CloseButtonRect() instead of re-deriving the geometry.
 */
class ModalPopupControl : public IContainerBase
{
public:
  ModalPopupControl(const IRECT& bounds, const IRECT& panelBounds)
  : IContainerBase(bounds)
  , mPanelBounds(panelBounds)
  {
  }

  /** The standard close button rect inside the panel header. */
  IRECT CloseButtonRect() const { return ModalCloseButtonRect(mPanelBounds); }

  /** Optional Escape / Return actions, supplied by the popup's owner. */
  void SetEscapeAction(std::function<void()> action) { mEscapeAction = std::move(action); }
  void SetDefaultAction(std::function<void()> action) { mDefaultAction = std::move(action); }

  /** Returns true when this modal consumed the key. */
  bool HandleKey(const IKeyPress& key)
  {
    if (key.VK == kVK_ESCAPE)
    {
      if (mEscapeAction)
        mEscapeAction();
      else
        Hide(true);
      return true;
    }

    if (key.VK == kVK_RETURN && mDefaultAction)
    {
      mDefaultAction();
      return true;
    }

    return false;
  }

protected:
  void DrawChrome(IGraphics& g)
  {
    g.FillRect(IColor(150, 8, 10, 14), mRECT);
    g.FillRoundRect(IColor(255, 38, 41, 48), mPanelBounds, 8.f);
    g.DrawRoundRect(IColor(255, 96, 104, 122), mPanelBounds, 8.f, nullptr, 1.f);
  }

  IRECT mPanelBounds;

private:
  std::function<void()> mEscapeAction;
  std::function<void()> mDefaultAction;
};
