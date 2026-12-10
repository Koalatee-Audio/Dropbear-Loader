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
      mFocusIndex = -1;
      if (mEscapeAction)
        mEscapeAction();
      else
        Hide(true);
      return true;
    }

    if (key.VK == kVK_TAB)
    {
      MoveFocus(key.S ? -1 : 1);
      return true;
    }

    if (key.VK == kVK_RETURN)
    {
      if (ActivateFocused())
        return true;

      if (mDefaultAction)
      {
        mDefaultAction();
        return true;
      }
    }

    return false;
  }

  /** Focusing starts fresh every time the modal is shown. */
  void Hide(bool hide) override
  {
    if (!hide)
      mFocusIndex = -1;

    IContainerBase::Hide(hide);
  }

protected:
  void DrawChrome(IGraphics& g)
  {
    g.FillRect(IColor(150, 8, 10, 14), mRECT);
    g.FillRoundRect(IColor(255, 38, 41, 48), mPanelBounds, 8.f);
    g.DrawRoundRect(IColor(255, 96, 104, 122), mPanelBounds, 8.f, nullptr, 1.f);

    // Children draw after the container, so the ring sits just outside the
    // focused child's rect to stay visible.
    if (IControl* pChild = FocusedChild())
    {
      const IColor ring(255, 236, 238, 242);
      g.DrawRoundRect(ring, pChild->GetRECT().GetPadded(2.f), 4.f, nullptr, 2.f);
    }
  }

  IRECT mPanelBounds;

private:
  IControl* FocusedChild()
  {
    if (mFocusIndex < 0 || mFocusIndex >= NChildren())
      return nullptr;

    return GetChild(mFocusIndex);
  }

  void MoveFocus(int direction)
  {
    const int count = NChildren();
    if (count <= 0)
      return;

    int index = mFocusIndex;
    for (int step = 0; step < count; step++)
    {
      index = (index + direction + count) % count;
      IControl* pChild = GetChild(index);

      if (pChild != nullptr && !pChild->IsHidden() && !pChild->IsDisabled())
      {
        mFocusIndex = index;
        SetDirty(false);
        return;
      }
    }
  }

  // Keyboard activation drives the control's own press/release handling.
  bool ActivateFocused()
  {
    IControl* pChild = FocusedChild();
    if (pChild == nullptr || pChild->IsHidden() || pChild->IsDisabled())
      return false;

    const IRECT rect = pChild->GetRECT();
    const IMouseMod mod(true, false);
    pChild->OnMouseDown(rect.MW(), rect.MH(), mod);
    pChild->OnMouseUp(rect.MW(), rect.MH(), mod);
    return true;
  }

  std::function<void()> mEscapeAction;
  std::function<void()> mDefaultAction;
  int mFocusIndex = -1;
};
