#pragma once

// Library browser/manager popup: filters, search, item list and file actions.

#include <algorithm>
#include <cctype>
#include <functional>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

#include "IconsFontRemix.h"
#include "PresetList.h"
#include "UiButtons.h"
#include "UiModal.h"
#include "UiPresetControls.h"
#include "UiStyle.h"

class LibraryBrowserPopupControl final : public ModalPopupControl
{
public:
  struct Item
  {
    std::string hash;
    std::string name;
    std::string detail;
    bool favourite = false;
    bool isModel = false;
    bool isReverbIr = false;
  };

  struct Actions
  {
    std::function<void(bool reverbIr)> onImportFiles;
    std::function<void(bool reverbIr)> onImportFolder;
    std::function<void()> onRescan;
    std::function<void()> onCancelImport;
    std::function<void()> onChooseRoot;
    std::function<void(const std::string& hash, const std::string& name)> onRename;    std::function<void(const std::string& hash)> onFavourite;
    std::function<void(const std::string& hash)> onCategory;
    std::function<void(const std::string& hash)> onReveal;
    std::function<void(const std::string& hash)> onDelete;
  };

  LibraryBrowserPopupControl(const IRECT& bounds, const IRECT& panelBounds, Actions actions)
  : ModalPopupControl(bounds, panelBounds)
  , mActions(std::move(actions))
  {
    SetIgnoreMouse(false);
    mAttachFunc = [this, panelBounds](IContainerBase*, const IRECT&) { Build(panelBounds); };
  }

  void SetItems(std::vector<Item> items)
  {
    mItems = std::move(items);
    RebuildVisible();
  }

  void SetProgress(bool busy, std::size_t done, std::size_t total, const std::string& status)
  {
    mBusy = busy;
    mProgressDone = done;
    mProgressTotal = total;
    mStatus = status;
    UpdateButtonState();
    SetDirty(false);
  }

  void Open()
  {
    Hide(false);
    mFirst = 0;
    UpdateButtonState();
    SetDirty(false);
  }

  /** Manage mode: import/rename/tag/delete/rescan. */
  void SetManageMode()
  {
    mMode = Mode::Manage;
    mTitle = "LIBRARY";
    mAllowModels = true;
    mAllowIRs = true;
    mIrRoleFiltered = false;
    mReverbIRsOnly = false;
    mPickHandler = nullptr;
    mBrowseHandler = nullptr;
    UpdateMode();
  }

  /** Pick mode: single click returns the chosen hash through onPick. */
  void SetPickMode(bool allowModels,
                   bool allowIRs,
                   bool reverbIRsOnly,
                   const char* title,
                   std::function<void(const std::string&)> onPick,
                   std::function<void()> onBrowse)
  {
    mMode = Mode::Pick;
    mAllowModels = allowModels;
    mAllowIRs = allowIRs;
    mIrRoleFiltered = allowIRs;
    mReverbIRsOnly = reverbIRsOnly;
    mTitle = title != nullptr ? title : "SELECT FILE";
    mPickHandler = std::move(onPick);
    mBrowseHandler = std::move(onBrowse);
    mFilter = Filter::All;
    mSearch.clear();
    mFirst = 0;
    UpdateMode();
  }

  void Draw(IGraphics& g) override
  {
    DrawChrome(g);

    const IText title(UiFont::kPopupTitle, EAlign::Center, COLOR_WHITE);
    g.DrawText(title, mTitle.c_str(), IRECT(mPanelBounds.L + 8.f, mPanelBounds.T + 10.f, mPanelBounds.R - 44.f,
                                            mPanelBounds.T + 38.f));

    const IText headerText(UiFont::kFlag, kPresetSecondaryTextColor, nullptr, EAlign::Near, EVAlign::Middle);
    g.DrawText(headerText, "FILTER", IRECT(mFilterList.L + 8.f, mFilterList.T - 18.f, mFilterList.R, mFilterList.T));
    g.DrawText(headerText, "FILES", IRECT(mList.L + 8.f, mList.T - 18.f, mList.R, mList.T));

    DrawFilterList(g);
    DrawItemList(g);

    const IText statusText(UiFont::kFlag, kPresetSecondaryTextColor, nullptr, EAlign::Near, EVAlign::Middle);
    g.DrawText(statusText, mStatus.c_str(), mStatusRect);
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

    if (PresetScrollbarRect(mList).Contains(x, y))
    {
      mScrollDrag.Begin(PresetScrollDragTarget::Presets, y, mList, mFirst, kRows, mVisible.size());

      if (!PresetScrollbarThumbRect(mList, mFirst, kRows, mVisible.size()).Contains(x, y))
        mFirst = FirstForScrollbarY(y, mList, kRows, mVisible.size());

      SetDirty(false);
      return;
    }

    const int filterRow = FilterRowAt(x, y);

    if (filterRow >= 0 && filterRow < static_cast<int>(mActiveFilters.size()))
    {
      mRowPress.action = RowAction::Filter;
      mRowPress.row = filterRow;
      SetDirty(false);
      return;
    }

    const int itemRow = ItemRowAt(x, y);

    if (itemRow >= 0)
    {
      mRowPress.action = RowAction::Item;
      mRowPress.row = itemRow;
    }

    SetDirty(false);
  }

  void OnMouseDblClick(float, float, const IMouseMod&) override {}

  void OnMouseDrag(float x, float y, float, float, const IMouseMod&) override
  {
    if (mScrollDrag.Apply(y, mFirst, mList, kRows, mVisible.size()))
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

    if (press.action == RowAction::Filter)
    {
      const int row = FilterRowAt(x, y);

      if (row == press.row)
      {
        mFilter = mActiveFilters[static_cast<std::size_t>(row)];
        mFirst = 0;
        RebuildVisible();
      }
    }
    else if (press.action == RowAction::Item)
    {
      const int row = ItemRowAt(x, y);

      if (row == press.row)
      {
        const int index = PresetList::ItemIndex(mFirst, row);

        if (index >= 0 && index < static_cast<int>(mVisible.size()))
        {
          mSelectedHash = mVisible[static_cast<std::size_t>(index)]->hash;

          if (mMode == Mode::Pick)
          {
            Hide(true);

            if (mPickHandler)
              mPickHandler(mSelectedHash);
          }
        }

        UpdateButtonState();
      }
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

  void OnMouseWheel(float x, float y, const IMouseMod&, float d) override
  {
    if (!mList.Contains(x, y))
      return;

    mFirst = PresetList::ClampFirst(mFirst + PresetList::RowsForWheel(d, mWheelAccumulator), kRows,
                                   mVisible.size());
    SetDirty(false);
  }

  /** Commits the inline rename started by BeginRename(). */
  void OnTextEntryCompletion(const char* str, int valIdx) override
  {
    if (valIdx != kRenameEntryIndex || mSelectedHash.empty())
      return;

    const std::string name = str != nullptr ? str : "";

    if (name.empty())
      return;

    if (mActions.onRename)
      mActions.onRename(mSelectedHash, name);
  }

private:
  enum class Mode
  {
    Manage,
    Pick
  };

  enum class Filter
  {
    All,
    Models,
    IRs,
    Favourites
  };

  enum class RowAction
  {
    None,
    Filter,
    Item
  };

  struct RowPress
  {
    RowAction action = RowAction::None;
    int row = -1;

    void Clear()
    {
      action = RowAction::None;
      row = -1;
    }
  };

  static constexpr int kRows = 8;
  static constexpr float kRowHeight = 22.f;
  static constexpr int kRenameEntryIndex = 1;

  static bool ContainsCaseInsensitive(const std::string& text, const std::string& query)
  {
    if (query.empty())
      return true;

    const auto lower = [](std::string value) {
      std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
      });
      return value;
    };

    return lower(text).find(lower(query)) != std::string::npos;
  }

  static const char* FilterLabel(Filter filter)
  {
    switch (filter)
    {
      case Filter::All: return "All";
      case Filter::Models: return "Models";
      case Filter::IRs: return "IRs";
      case Filter::Favourites: return "Favourites";
    }

    return "";
  }

  std::size_t CountFor(Filter filter) const
  {
    std::size_t count = 0;

    for (const auto& item : mItems)
    {
      if (item.isModel && !mAllowModels)
        continue;

      if (!item.isModel && !mAllowIRs)
        continue;

      if (!item.isModel && mIrRoleFiltered && item.isReverbIr != mReverbIRsOnly)
        continue;

      if (filter == Filter::All ||
          (filter == Filter::Models && item.isModel) ||
          (filter == Filter::IRs && !item.isModel) ||
          (filter == Filter::Favourites && item.favourite))
        ++count;
    }

    return count;
  }

  void RebuildVisible()
  {
    mVisible.clear();

    for (const auto& item : mItems)
    {
      if (item.isModel && !mAllowModels)
        continue;

      if (!item.isModel && !mAllowIRs)
        continue;

      if (!item.isModel && mIrRoleFiltered && item.isReverbIr != mReverbIRsOnly)
        continue;

      const bool matchesFilter =
        mFilter == Filter::All ||
        (mFilter == Filter::Models && item.isModel) ||
        (mFilter == Filter::IRs && !item.isModel) ||
        (mFilter == Filter::Favourites && item.favourite);

      if (matchesFilter && ContainsCaseInsensitive(item.name, mSearch))
        mVisible.push_back(&item);
    }

    const bool selectionVisible =
      std::any_of(mVisible.begin(), mVisible.end(), [this](const Item* item) {
        return item->hash == mSelectedHash;
      });

    if (!selectionVisible)
      mSelectedHash.clear();

    mFirst = PresetList::ClampFirst(mFirst, kRows, mVisible.size());
    UpdateButtonState();
    SetDirty(false);
  }

  const Item* SelectedItem() const
  {
    for (const Item* item : mVisible)
    {
      if (item->hash == mSelectedHash)
        return item;
    }

    return nullptr;
  }

  void UpdateMode()
  {
    mActiveFilters.clear();
    mActiveFilters.push_back(Filter::All);

    if (mAllowModels)
      mActiveFilters.push_back(Filter::Models);

    if (mAllowIRs)
      mActiveFilters.push_back(Filter::IRs);

    mActiveFilters.push_back(Filter::Favourites);

    if (std::find(mActiveFilters.begin(), mActiveFilters.end(), mFilter) == mActiveFilters.end())
      mFilter = Filter::All;

    for (ActionButtonControl* button : mSelectionButtons)
      if (button != nullptr)
        button->Hide(mMode != Mode::Manage);

    for (ActionButtonControl* button : mPickButtons)
      if (button != nullptr)
        button->Hide(mMode != Mode::Pick);

    RebuildVisible();
    SetDirty(false);
  }

  void UpdateButtonState()
  {
    const bool hasSelection = SelectedItem() != nullptr;
    const bool canStartJob = !mBusy;

    for (ActionButtonControl* button : mSelectionButtons)
      if (button != nullptr)
        button->SetDisabled(!hasSelection);

    for (ActionButtonControl* button : mImportButtons)
      if (button != nullptr)
        button->SetDisabled(!canStartJob);

    if (mRescanButton != nullptr)
    {
      // Stays enabled during a job: it turns into CANCEL.
      mRescanButton->SetDisabled(false);
      mRescanButton->SetLabel(mBusy ? "CANCEL" : "RESCAN");
    }
  }

  void BeginRename()
  {
    const Item* item = SelectedItem();
    IGraphics* pGraphics = GetUI();

    if (item == nullptr || pGraphics == nullptr)
      return;

    int row = -1;

    for (int i = 0; i < kRows; i++)
    {
      const int index = PresetList::ItemIndex(mFirst, i);

      if (index >= 0 && index < static_cast<int>(mVisible.size()) &&
          mVisible[static_cast<std::size_t>(index)]->hash == item->hash)
      {
        row = i;
        break;
      }
    }

    if (row < 0)
      return;

    const IText entryText(UiFont::kValue, kTextEntryTextColor, nullptr, EAlign::Near, EVAlign::Middle);
    pGraphics->CreateTextEntry(*this, entryText, ItemRowRect(row), item->name.c_str(), kRenameEntryIndex);
  }

  void Build(const IRECT& panel)
  {
    const float left = panel.L + 18.f;
    const float right = panel.R - 18.f;
    const float gap = 16.f;
    const float filterWidth = 150.f;
    const float listLeft = left + filterWidth + gap;

    const float headerTop = panel.T + 48.f;
    mSearchRect = IRECT(listLeft, headerTop, right, headerTop + 22.f);
    const float listTop = headerTop + 28.f;
    const float listBottom = listTop + kRows * kRowHeight;

    mFilterList = IRECT(left, listTop, left + filterWidth, listTop + 4.f * kRowHeight);
    mList = IRECT(listLeft, listTop, right, listBottom);

    const IRECT importRow(listLeft, listBottom + 8.f, right, listBottom + 8.f + 24.f);
    const IRECT itemRow(listLeft, listBottom + 36.f, right, listBottom + 36.f + 24.f);
    mStatusRect = IRECT(left, itemRow.B + 4.f, right, panel.B - 8.f);

    const IText buttonText(UiFont::kFlag, kPresetPrimaryTextColor, nullptr, EAlign::Center);

    auto addButton = [this, &buttonText](const IRECT& bounds, const char* label, IActionFunction action,
                                        std::vector<ActionButtonControl*>* group) {
      auto* button = new ActionButtonControl(bounds, std::move(action), label, kPresetButtonOffColor, buttonText);
      AddChildControl(button);

      if (group != nullptr)
        group->push_back(button);

      return button;
    };

    float x = importRow.L;
    addButton(IRECT(x, importRow.T, x + 130.f, importRow.B), "IMPORT FILES",
              [this](IControl*) {
                if (mActions.onImportFiles)
                  mActions.onImportFiles(mMode == Mode::Pick && mIrRoleFiltered && mReverbIRsOnly);
              },
              &mImportButtons);
    x += 138.f;
    addButton(IRECT(x, importRow.T, x + 140.f, importRow.B), "IMPORT FOLDER",
              [this](IControl*) {
                if (mActions.onImportFolder)
                  mActions.onImportFolder(mMode == Mode::Pick && mIrRoleFiltered && mReverbIRsOnly);
              },
              &mImportButtons);
    x += 148.f;
    mRescanButton = addButton(IRECT(x, importRow.T, x + 100.f, importRow.B), "RESCAN",
                              [this](IControl*) {
                                if (mBusy)
                                {
                                  if (mActions.onCancelImport)
                                    mActions.onCancelImport();
                                }
                                else if (mActions.onRescan)
                                {
                                  mActions.onRescan();
                                }
                              },
                              nullptr);

    x = itemRow.L;
    addButton(IRECT(x, itemRow.T, x + 80.f, itemRow.B), "RENAME",
              [this](IControl*) { BeginRename(); }, &mSelectionButtons);
    x += 88.f;
    addButton(IRECT(x, itemRow.T, x + 64.f, itemRow.B), "FAV",
              [this](IControl*) {
                if (!mSelectedHash.empty() && mActions.onFavourite)
                  mActions.onFavourite(mSelectedHash);
              },
              &mSelectionButtons);
    x += 72.f;
    addButton(IRECT(x, itemRow.T, x + 64.f, itemRow.B), "TAG",
              [this](IControl*) {
                if (!mSelectedHash.empty() && mActions.onCategory)
                  mActions.onCategory(mSelectedHash);
              },
              &mSelectionButtons);
    x += 72.f;
    addButton(IRECT(x, itemRow.T, x + 80.f, itemRow.B), "REVEAL",
              [this](IControl*) {
                if (!mSelectedHash.empty() && mActions.onReveal)
                  mActions.onReveal(mSelectedHash);
              },
              &mSelectionButtons);
    x += 88.f;
    addButton(IRECT(x, itemRow.T, x + 80.f, itemRow.B), "DELETE",
              [this](IControl*) {
                if (!mSelectedHash.empty() && mActions.onDelete)
                  mActions.onDelete(mSelectedHash);
              },
              &mSelectionButtons);

    x = itemRow.L;
    addButton(IRECT(x, itemRow.T, x + 160.f, itemRow.B), "BROWSE FILES...",
              [this](IControl*) {
                if (mBrowseHandler)
                  mBrowseHandler();
              },
              &mPickButtons);
    x += 168.f;
    addButton(IRECT(x, itemRow.T, x + 90.f, itemRow.B), "CANCEL",
              [this](IControl*) { Hide(true); }, &mPickButtons);

    // Root configuration lives here until the app has a general settings UI.
    addButton(IRECT(left, mFilterList.B + 8.f, left + filterWidth, mFilterList.B + 32.f), "SET FOLDER",
              [this](IControl*) {
                if (mActions.onChooseRoot)
                  mActions.onChooseRoot();
              },
              &mImportButtons);

    AddChildControl(new PresetTextEntryControl(
      mSearchRect, "", "Search name...",
      IText(UiFont::kValue, kPresetPrimaryTextColor, nullptr, EAlign::Near),
      [this](const char* text) {
        mSearch = text != nullptr ? text : "";
        mFirst = 0;
        RebuildVisible();
      }));

    AddChildControl(new ActionButtonControl(
      CloseButtonRect(), [this](IControl*) { Hide(true); }, ICON_RI_CLOSE_FILL, kPresetButtonOffColor,
      kPresetCloseIconText, false));

    UpdateMode();
  }

  IRECT FilterRowRect(int row) const
  {
    return IRECT(mFilterList.L, mFilterList.T + row * kRowHeight, mFilterList.R,
                 mFilterList.T + (row + 1) * kRowHeight);
  }

  IRECT ItemRowRect(int row) const
  {
    return IRECT(mList.L, mList.T + row * kRowHeight, mList.R, mList.T + (row + 1) * kRowHeight);
  }

  int FilterRowAt(float x, float y) const
  {
    if (!mFilterList.Contains(x, y))
      return -1;

    return static_cast<int>((y - mFilterList.T) / kRowHeight);
  }

  int ItemRowAt(float x, float y) const
  {
    if (PresetScrollbarRect(mList).Contains(x, y) || !mList.Contains(x, y))
      return -1;

    const int row = static_cast<int>((y - mList.T) / kRowHeight);
    return row >= 0 && row < kRows ? row : -1;
  }

  void DrawFilterList(IGraphics& g) const
  {
    const IText rowText(UiFont::kValue, kPresetPrimaryTextColor, nullptr, EAlign::Near, EVAlign::Middle);

    for (std::size_t i = 0; i < mActiveFilters.size(); i++)
    {
      const Filter filter = mActiveFilters[i];
      const IRECT cell = FilterRowRect(static_cast<int>(i));
      const bool selected = filter == mFilter;

      if (selected)
        g.FillRoundRect(kPresetSelectedFillColor, IRECT(cell.L, cell.T + 1.f, cell.R - 2.f, cell.B - 1.f), 3.f);

      const std::string label =
        std::string(FilterLabel(filter)) + " (" + std::to_string(CountFor(filter)) + ")";
      const IRECT text(cell.L + 10.f, cell.T, cell.R - 6.f, cell.B);
      g.DrawText(rowText, FitPresetText(g, label.c_str(), rowText, text.W()).Get(), text);
    }
  }

  void DrawItemList(IGraphics& g) const
  {
    const IText rowText(UiFont::kValue, kPresetPrimaryTextColor, nullptr, EAlign::Near, EVAlign::Middle);
    const IText detailText(UiFont::kFlag, kPresetSecondaryTextColor, nullptr, EAlign::Far, EVAlign::Middle);

    if (mVisible.empty())
    {
      const IText hint(UiFont::kFlag, kPresetSecondaryTextColor, nullptr, EAlign::Center, EVAlign::Middle);
      g.DrawText(hint, "No files here yet - use IMPORT FILES or IMPORT FOLDER", mList);
    }
    else
    {
      for (int row = 0; row < kRows; row++)
      {
        const int index = PresetList::ItemIndex(mFirst, row);

        if (index < 0 || index >= static_cast<int>(mVisible.size()))
          continue;

        const Item& item = *mVisible[static_cast<std::size_t>(index)];
        const IRECT cell = ItemRowRect(row);
        const bool selected = item.hash == mSelectedHash;

        if (selected)
          g.FillRoundRect(kPresetSelectedFillColor, IRECT(cell.L, cell.T + 1.f, cell.R - 14.f, cell.B - 1.f), 3.f);

        float nameLeft = cell.L + 10.f;

        if (item.favourite)
        {
          g.FillCircle(kPrimaryAccentColor, cell.L + 5.f, cell.MH(), 2.5f);
          nameLeft += 4.f;
        }

        const IRECT detail(cell.R - 132.f, cell.T, cell.R - 8.f, cell.B);
        const IRECT name(nameLeft, cell.T, detail.L - 6.f, cell.B);
        g.DrawText(rowText, FitPresetText(g, item.name.c_str(), rowText, name.W()).Get(), name);
        g.DrawText(detailText, FitPresetText(g, item.detail.c_str(), detailText, detail.W()).Get(), detail);
      }
    }

    DrawPresetScrollbar(g, mList, mFirst, kRows, mVisible.size());
  }

  IRECT mSearchRect;
  IRECT mFilterList;
  IRECT mList;
  IRECT mStatusRect;
  Actions mActions;
  std::vector<Item> mItems;
  std::vector<const Item*> mVisible;
  std::vector<ActionButtonControl*> mImportButtons;
  std::vector<ActionButtonControl*> mSelectionButtons;
  std::vector<ActionButtonControl*> mPickButtons;
  std::vector<Filter> mActiveFilters;
  std::function<void(const std::string&)> mPickHandler;
  std::function<void()> mBrowseHandler;
  ActionButtonControl* mRescanButton = nullptr;
  PresetScrollDragState mScrollDrag;
  RowPress mRowPress;
  Mode mMode = Mode::Manage;
  Filter mFilter = Filter::All;
  std::string mTitle = "LIBRARY";
  std::string mSearch;
  std::string mSelectedHash;
  std::string mStatus;
  std::size_t mProgressDone = 0;
  std::size_t mProgressTotal = 0;
  bool mAllowModels = true;
  bool mAllowIRs = true;
  bool mIrRoleFiltered = false;
  bool mReverbIRsOnly = false;
  bool mBusy = false;
  bool mPressOutside = false;
  float mWheelAccumulator = 0.f;
  int mFirst = 0;
};
