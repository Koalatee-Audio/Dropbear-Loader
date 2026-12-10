#pragma once

// Add-effect picker popup for the FX pedal board.
// Split out of the former monolithic UiControls.h; UiControls.h includes
// every UI header as an umbrella.

#include "UiStyle.h"
#include "UiButtons.h"

class FxEffectPickerPopupControl final : public IContainerBase
{
public:
  struct EffectItem
  {
    std::string label;
    int id = -1; // opaque value handed back to onSelect
  };

  struct Category
  {
    std::string name;
    std::vector<EffectItem> effects; // empty => greyed out in the left column
  };

  struct Actions
  {
    /** id is the EffectItem id; front=true inserts at the chain start. */
    std::function<void(int id, bool front)> onSelect;
  };

  FxEffectPickerPopupControl(const IRECT& bounds, const IRECT& panelBounds, Actions actions)
  : IContainerBase(bounds)
  , mPanelBounds(panelBounds)
  , mActions(std::move(actions))
  {
    SetIgnoreMouse(false);
    mAttachFunc = [this, panelBounds](IContainerBase*, const IRECT&) { Build(panelBounds); };
  }

  void SetCategories(std::vector<Category> categories)
  {
    mCategories = std::move(categories);
    ResetView();
    SetDirty(false);
  }

  /** Opens for a front/end insert, resetting to the first populated category. */
  void Open(bool front)
  {
    mFront = front;
    ResetView();
    Hide(false);
    SetDirty(false);
  }

  void Draw(IGraphics& g) override
  {
    g.FillRect(IColor(150, 8, 10, 14), mRECT);
    g.FillRoundRect(IColor(255, 38, 41, 48), mPanelBounds, 8.f);
    g.DrawRoundRect(IColor(255, 96, 104, 122), mPanelBounds, 8.f, nullptr, 1.f);

    const IText title(UiFont::kPopupTitle, EAlign::Center, COLOR_WHITE);
    g.DrawText(title, "ADD EFFECT", IRECT(mPanelBounds.L + 8.f, mPanelBounds.T + 10.f,
                                          mPanelBounds.R - 44.f, mPanelBounds.T + 36.f));

    const IText headerText(UiFont::kFlag, kPresetSecondaryTextColor, nullptr, EAlign::Near, EVAlign::Middle);
    g.DrawText(headerText, "CATEGORY", mCategoryHeader);
    g.DrawText(headerText, "EFFECT", mEffectHeader);

    DrawCategoryList(g);
    DrawEffectList(g);
  }

  void OnMouseDown(float x, float y, const IMouseMod& mod) override
  {
    mRowPress.Clear();
    mPressOutside = false;
    mScrollDrag.Clear();

    if (!mod.L || !mRECT.Contains(x, y))
      return;

    if (!mPanelBounds.Contains(x, y))
    {
      mPressOutside = true;
      return;
    }

    const std::size_t count = EffectCount();

    // The scrollbar sits inside the effect list, so handle it before rows.
    if (PresetScrollbarRect(mEffectList).Contains(x, y))
    {
      mScrollDrag.Begin(PresetScrollDragTarget::Presets, y, mEffectList, mFirst, kRows, count);

      if (!PresetScrollbarThumbRect(mEffectList, mFirst, kRows, count).Contains(x, y))
        mFirst = FirstForScrollbarY(y, mEffectList, kRows, count);

      SetDirty(false);
      return;
    }

    mRowPress = RowHitAt(x, y);
    SetDirty(false);
  }

  // A single click selects; suppress IControl's default double-click reset.
  void OnMouseDblClick(float, float, const IMouseMod&) override {}

  void OnMouseDrag(float x, float y, float dX, float dY, const IMouseMod& mod) override
  {
    if (mScrollDrag.Apply(y, mFirst, mEffectList, kRows, EffectCount()))
      SetDirty(false);
  }

  void OnMouseUp(float x, float y, const IMouseMod& mod) override
  {
    mScrollDrag.Clear();

    const RowPress press = mRowPress;
    mRowPress.Clear();
    const bool pressedOutside = mPressOutside;
    mPressOutside = false;

    if (press.action == RowAction::None)
    {
      if (pressedOutside && mRECT.Contains(x, y) && !mPanelBounds.Contains(x, y))
        Hide(true);
      SetDirty(false);
      return;
    }

    if (!mRECT.Contains(x, y) || !mPanelBounds.Contains(x, y))
    {
      SetDirty(false);
      return;
    }

    // Only a release on the same row that was pressed may act.
    const RowPress released = RowHitAt(x, y);
    if (released.action != press.action || released.row != press.row)
    {
      SetDirty(false);
      return;
    }

    switch (press.action)
    {
      case RowAction::Category:
        mSelected = press.row;
        mFirst = 0;
        break;
      case RowAction::Effect:
        // Hide first, then let the caller add the pedal to the board beneath.
        Hide(true);
        if (mActions.onSelect)
          mActions.onSelect(press.id, mFront);
        break;
      default:
        break;
    }

    SetDirty(false);
  }

  void OnMouseOut() override
  {
    IContainerBase::OnMouseOut();
    mRowPress.Clear();
    mScrollDrag.Clear();
    mPressOutside = false;
  }

  void OnMouseWheel(float x, float y, const IMouseMod& mod, float d) override
  {
    if (!mEffectList.Contains(x, y))
      return;

    mFirst = PresetList::ClampFirst(mFirst + PresetList::RowsForWheel(d, mWheelAccumulator), kRows, EffectCount());
    SetDirty(false);
  }

private:
  static constexpr int kRows = 9;
  static constexpr float kRowHeight = 22.f;

  enum class RowAction
  {
    None,
    Category,
    Effect
  };

  struct RowPress
  {
    RowAction action = RowAction::None;
    int row = -1; // category index, or visible effect row
    int id = -1;  // EffectItem id (Effect action only)

    void Clear()
    {
      action = RowAction::None;
      row = -1;
      id = -1;
    }
  };

  void ResetView()
  {
    mFirst = 0;
    mSelected = -1;
    for (int i = 0; i < static_cast<int>(mCategories.size()); i++)
      if (!mCategories[static_cast<size_t>(i)].effects.empty())
      {
        mSelected = i;
        break;
      }
    if (mSelected < 0 && !mCategories.empty())
      mSelected = 0;
    mRowPress.Clear();
    mScrollDrag.Clear();
    mPressOutside = false;
    mWheelAccumulator = 0.f;
  }

  const std::vector<EffectItem>& SelectedEffects() const
  {
    static const std::vector<EffectItem> empty;
    if (mSelected < 0 || mSelected >= static_cast<int>(mCategories.size()))
      return empty;
    return mCategories[static_cast<size_t>(mSelected)].effects;
  }

  std::size_t EffectCount() const { return SelectedEffects().size(); }

  IRECT CategoryRowRect(int row) const
  {
    return IRECT(mCategoryList.L, mCategoryList.T + static_cast<float>(row) * kRowHeight,
                 mCategoryList.R, mCategoryList.T + static_cast<float>(row + 1) * kRowHeight);
  }

  int CategoryRowAt(float x, float y) const
  {
    if (!mCategoryList.Contains(x, y))
      return -1;

    return PresetList::RowForY(y, mCategoryList.T, kRowHeight, 0, kRows,
                               static_cast<std::size_t>(mCategories.size()));
  }

  RowPress RowHitAt(float x, float y) const
  {
    RowPress press;

    if (!mPanelBounds.Contains(x, y))
      return press;

    const int categoryRow = CategoryRowAt(x, y);
    if (categoryRow >= 0)
    {
      // Empty categories are present but disabled: greying them is the whole
      // feedback, so a click does not select them.
      if (mCategories[static_cast<size_t>(categoryRow)].effects.empty())
        return press;
      press.action = RowAction::Category;
      press.row = categoryRow;
      return press;
    }

    // The scrollbar gutter is not a selectable row.
    if (PresetScrollbarRect(mEffectList).Contains(x, y))
      return press;

    const std::size_t count = EffectCount();
    const int effectRow = PresetList::RowForY(y, mEffectList.T, kRowHeight, mFirst, kRows, count);
    if (effectRow < 0)
      return press;

    const int index = PresetList::ItemIndex(mFirst, effectRow);
    const std::vector<EffectItem>& items = SelectedEffects();
    if (index < 0 || index >= static_cast<int>(items.size()))
      return press;

    press.action = RowAction::Effect;
    press.row = effectRow;
    press.id = items[static_cast<size_t>(index)].id;
    return press;
  }

  void Build(const IRECT& panel)
  {
    const float left = panel.L + 18.f;
    const float right = panel.R - 18.f;
    const float gap = 16.f;
    const float categoryWidth = (right - left - gap) * 0.40f;
    const float effectLeft = left + categoryWidth + gap;

    const float headerTop = panel.T + 48.f;
    const float listTop = headerTop + 18.f;
    const float listBottom = listTop + kRows * kRowHeight;

    mCategoryHeader = IRECT(left + 8.f, headerTop, left + categoryWidth - 16.f, headerTop + 16.f);
    mEffectHeader = IRECT(effectLeft + 8.f, headerTop, right - 16.f, headerTop + 16.f);
    mCategoryList = IRECT(left, listTop, left + categoryWidth, listBottom);
    mEffectList = IRECT(effectLeft, listTop, right, listBottom);

    // Same close control as the presets browser.
    AddChildControl(new ActionButtonControl(
      IRECT(panel.R - 36.f, panel.T + 8.f, panel.R - 12.f, panel.T + 32.f),
      [this](IControl*) { Hide(true); }, ICON_RI_CLOSE_FILL, kPresetButtonOffColor,
      kPresetCloseIconText, false));
  }

  void DrawCategoryList(IGraphics& g) const
  {
    const IColor emptyColor(255, 112, 120, 134);
    const IText rowText(UiFont::kValue, kPresetPrimaryTextColor, nullptr, EAlign::Near, EVAlign::Middle);
    const IText emptyText(UiFont::kValue, emptyColor, nullptr, EAlign::Near, EVAlign::Middle);

    for (int row = 0; row < kRows && row < static_cast<int>(mCategories.size()); row++)
    {
      const Category& category = mCategories[static_cast<size_t>(row)];
      const IRECT cell = CategoryRowRect(row);

      if (row == mSelected)
        g.FillRoundRect(kPresetSelectedFillColor, IRECT(cell.L, cell.T + 1.f, cell.R - 2.f, cell.B - 1.f), 3.f);

      const bool empty = category.effects.empty();
      const IText& text = empty ? emptyText : rowText;
      const IRECT label(cell.L + 10.f, cell.T, cell.R - 6.f, cell.B);
      g.DrawText(text, FitPresetText(g, category.name.c_str(), text, label.W()).Get(), label);
    }
  }

  void DrawEffectList(IGraphics& g) const
  {
    const std::vector<EffectItem>& items = SelectedEffects();
    const IText rowText(UiFont::kValue, kPresetPrimaryTextColor, nullptr, EAlign::Near, EVAlign::Middle);

    if (items.empty())
    {
      const IText hint(UiFont::kFlag, kPresetSecondaryTextColor, nullptr, EAlign::Center, EVAlign::Middle);
      g.DrawText(hint, "(no effects in this category yet)", mEffectList);
    }
    else
    {
      for (int row = 0; row < kRows; row++)
      {
        const int index = PresetList::ItemIndex(mFirst, row);
        if (index < 0 || index >= static_cast<int>(items.size()))
          continue;

        const IRECT cell(mEffectList.L, mEffectList.T + row * kRowHeight,
                         mEffectList.R, mEffectList.T + (row + 1) * kRowHeight);

        if (mRowPress.action == RowAction::Effect && mRowPress.row == row)
          g.FillRoundRect(kPresetQuietRowFillColor, IRECT(cell.L, cell.T + 1.f, cell.R - 14.f, cell.B - 1.f), 3.f);

        const IRECT label(cell.L + 10.f, cell.T, cell.R - 16.f, cell.B);
        const EffectItem& item = items[static_cast<size_t>(index)];
        g.DrawText(rowText, FitPresetText(g, item.label.c_str(), rowText, label.W()).Get(), label);
      }
    }

    // Full-height thumb even when everything fits, like the presets browser.
    DrawPresetScrollbar(g, mEffectList, mFirst, kRows, items.size());
  }

  IRECT mPanelBounds;
  IRECT mCategoryHeader;
  IRECT mEffectHeader;
  IRECT mCategoryList;
  IRECT mEffectList;
  Actions mActions;
  std::vector<Category> mCategories;
  PresetScrollDragState mScrollDrag;
  RowPress mRowPress;
  bool mFront = false;
  bool mPressOutside = false;
  float mWheelAccumulator = 0.f;
  int mSelected = -1;
  int mFirst = 0;
};
