#pragma once

#include <algorithm>
#include <functional>
#include <utility>
#include <vector>

#include "IControls.h"

class ModalStack;

/** Standard close-button rect inside a modal panel header. */
inline iplug::igraphics::IRECT ModalCloseButtonRect(const iplug::igraphics::IRECT& panelBounds)
{
  return iplug::igraphics::IRECT(panelBounds.R - 36.f, panelBounds.T + 8.f, panelBounds.R - 12.f, panelBounds.T + 32.f);
}

/**
 * Shared chrome for modal popup layers: dim backdrop, inset panel, border and
 * one close-button position. Derived popups draw their content on top and use
 * CloseButtonRect() instead of re-deriving the geometry.
 */
class ModalPopupControl : public iplug::igraphics::IContainerBase
{
public:
  ModalPopupControl(const iplug::igraphics::IRECT& bounds, const iplug::igraphics::IRECT& panelBounds)
  : iplug::igraphics::IContainerBase(bounds)
  , mPanelBounds(panelBounds)
  {
  }

  /** The standard close button rect inside the panel header. */
  iplug::igraphics::IRECT CloseButtonRect() const { return ModalCloseButtonRect(mPanelBounds); }

  /** Optional Escape / Return actions, supplied by the popup's owner. */
  void SetEscapeAction(std::function<void()> action) { mEscapeAction = std::move(action); }
  void SetDefaultAction(std::function<void()> action) { mDefaultAction = std::move(action); }

  /** The stack that owns this popup's show/hide ordering. */
  void SetModalStack(ModalStack* stack) { mStack = stack; }

  /** Returns true when this modal consumed the key. */
  bool HandleKey(const iplug::IKeyPress& key)
  {
    if (key.VK == iplug::kVK_ESCAPE)
    {
      mFocusIndex = -1;
      if (mEscapeAction)
        mEscapeAction();
      else
        Hide(true);
      return true;
    }

    if (key.VK == iplug::kVK_TAB)
    {
      MoveFocus(key.S ? -1 : 1);
      return true;
    }

    if (key.VK == iplug::kVK_RETURN)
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
  void Hide(bool hide) override;

protected:
  void DrawChrome(iplug::igraphics::IGraphics& g)
  {
    g.FillRect(iplug::igraphics::IColor(150, 8, 10, 14), mRECT);
    g.FillRoundRect(iplug::igraphics::IColor(255, 38, 41, 48), mPanelBounds, 8.f);
    g.DrawRoundRect(iplug::igraphics::IColor(255, 96, 104, 122), mPanelBounds, 8.f, nullptr, 1.f);

    // Children draw after the container, so the ring sits just outside the
    // focused child's rect to stay visible.
    if (iplug::igraphics::IControl* pChild = FocusedChild())
    {
      const iplug::igraphics::IColor ring(255, 236, 238, 242);
      g.DrawRoundRect(ring, pChild->GetRECT().GetPadded(2.f), 4.f, nullptr, 2.f);
    }
  }

  iplug::igraphics::IRECT mPanelBounds;

private:
  iplug::igraphics::IControl* FocusedChild()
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
      iplug::igraphics::IControl* pChild = GetChild(index);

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
    iplug::igraphics::IControl* pChild = FocusedChild();
    if (pChild == nullptr || pChild->IsHidden() || pChild->IsDisabled())
      return false;

    const iplug::igraphics::IRECT rect = pChild->GetRECT();
    const iplug::igraphics::IMouseMod mod(true, false);
    pChild->OnMouseDown(rect.MW(), rect.MH(), mod);
    pChild->OnMouseUp(rect.MW(), rect.MH(), mod);
    return true;
  }

  std::function<void()> mEscapeAction;
  std::function<void()> mDefaultAction;
  ModalStack* mStack = nullptr;
  int mFocusIndex = -1;
};

/**
 * Owns the modal layer as a stack. Only the top popup is visible; opening a
 * popup hides the one underneath, and closing the top restores it. Popups
 * report their own show/hide through ModalPopupControl::Hide, so close
 * buttons, Escape handling and direct Hide() calls all unwind consistently.
 */
class ModalStack
{
public:
  void Open(ModalPopupControl* modal)
  {
    if (modal != nullptr)
      modal->Hide(false);
  }

  void Close(ModalPopupControl* modal)
  {
    if (modal != nullptr)
      modal->Hide(true);
  }

  void Toggle(ModalPopupControl* modal)
  {
    if (modal == nullptr)
      return;

    if (IsOpen(modal))
      Close(modal);
    else
      Open(modal);
  }

  void CloseAll()
  {
    if (mStack.empty())
      return;

    mSyncing = true;

    for (auto it = mStack.rbegin(); it != mStack.rend(); ++it)
      (*it)->Hide(true);

    mStack.clear();
    mSyncing = false;
  }

  /** Forgets the open modals without touching them (editor rebuild). */
  void Clear()
  {
    mStack.clear();
    mSyncing = false;
  }

  ModalPopupControl* Top() const { return mStack.empty() ? nullptr : mStack.back(); }

  bool IsOpen(const ModalPopupControl* modal) const
  {
    return std::find(mStack.begin(), mStack.end(), modal) != mStack.end();
  }

private:
  friend class ModalPopupControl;

  void OnVisibilityChanged(ModalPopupControl* modal, bool hide)
  {
    if (mSyncing)
      return;

    if (hide)
    {
      const auto it = std::find(mStack.begin(), mStack.end(), modal);

      if (it == mStack.end())
        return;

      mSyncing = true;

      // Anything above the closing modal belongs to it; drop it too.
      for (auto above = it + 1; above != mStack.end(); ++above)
        (*above)->Hide(true);

      mStack.erase(it, mStack.end());
      mSyncing = false;
      ShowTop();
      return;
    }

    // A modal being shown goes on top of whatever is already open.
    if (!mStack.empty() && mStack.back() == modal)
      return;

    const auto existing = std::find(mStack.begin(), mStack.end(), modal);

    if (existing != mStack.end())
      mStack.erase(existing);

    mSyncing = true;

    if (!mStack.empty())
      mStack.back()->Hide(true);

    mStack.push_back(modal);
    mSyncing = false;
  }

  void ShowTop()
  {
    if (mStack.empty())
      return;

    ModalPopupControl* top = mStack.back();

    if (top->IsHidden())
    {
      mSyncing = true;
      top->Hide(false);
      mSyncing = false;
    }
  }

  std::vector<ModalPopupControl*> mStack;
  bool mSyncing = false;
};

inline void ModalPopupControl::Hide(bool hide)
{
  if (!hide)
    mFocusIndex = -1;

  iplug::igraphics::IContainerBase::Hide(hide);

  if (mStack != nullptr)
    mStack->OnVisibilityChanged(this, hide);
}
