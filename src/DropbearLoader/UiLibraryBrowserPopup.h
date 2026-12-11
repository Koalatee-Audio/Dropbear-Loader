#pragma once

// Library browser/manager popup: search, filter chips, item list and actions.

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
    std::string instrument;
    std::string modelType;
    std::string gearType;
    std::string toneType;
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
    std::function<void(const std::string& hash, const std::string& name)> onRename;
    std::function<void(const std::string& hash)> onFavourite;
    std::function<void(const std::string& hash)> onDetails;
    std::function<void(const std::string& hash)> onReveal;
    std::function<void(const std::string& hash)> onDelete;
  };

  LibraryBrowserPopupControl(const IRECT& bounds, const IRECT& panelBounds, Actions actions)
  : ModalPopupControl(bounds, panelBounds)
  , mActions(std::move(actions))
  {
    SetIgnoreMouse(false);
    InitChips();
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
    mStatus = status;
    UpdateActionButtons();
    SetDirty(false);
  }

  void Open()
  {
    Hide(false);
    mFirst = 0;
    UpdateActionButtons();
    SetDirty(false);
  }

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

    // A filter from the previous view must never hide the files this picker
    // exists to show.
    mSearch.clear();
    mKindFilter.clear();
    mInstrumentFilter.clear();
    mModelTypeFilter.clear();
    mGearFilter.clear();
    mToneFilter.clear();
    mFirst = 0;
    UpdateMode();
  }

  void Draw(IGraphics& g) override
  {
    DrawChrome(g);

    const IText title(UiFont::kPopupTitle, EAlign::Center, COLOR_WHITE);
    g.DrawText(title, mTitle.c_str(),
               IRECT(mPanelBounds.L + 8.f, mPanelBounds.T + 10.f, mPanelBounds.R - 44.f, mPanelBounds.T + 38.f));

    DrawItemList(g);

    const IText statusText(UiFont::kSmallLabel, kPresetSecondaryTextColor, nullptr, EAlign::Near, EVAlign::Middle);
    g.DrawText(statusText, mStatus.c_str(), mStatusRect);
  }

  void OnMouseDown(float x, float y, const IMouseMod& mod) override
  {
    mRowPress = -1;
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

    mRowPress = ItemRowAt(x, y);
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

    const int press = mRowPress;
    mRowPress = -1;
    const bool pressedOutside = mPressOutside;
    mPressOutside = false;

    if (press < 0)
    {
      if (pressedOutside && mRECT.Contains(x, y) && !mPanelBounds.Contains(x, y))
        Hide(true);

      SetDirty(false);
      return;
    }

    if (!mRECT.Contains(x, y) || !mPanelBounds.Contains(x, y) || ItemRowAt(x, y) != press)
    {
      SetDirty(false);
      return;
    }

    const int index = PresetList::ItemIndex(mFirst, press);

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

    UpdateActionButtons();
    SetDirty(false);
  }

  void OnMouseOut() override
  {
    IContainerBase::OnMouseOut();
    mRowPress = -1;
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

  struct FilterChip
  {
    ActionButtonControl* button = nullptr;
    std::string prefix;
    std::vector<std::string> values;
    std::string* value = nullptr;
  };

  static constexpr int kRows = 26;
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

  static std::string PrettyTag(std::string value)
  {
    std::replace(value.begin(), value.end(), '_', ' ');
    return value;
  }

  void InitChips()
  {
    mChips = {
      {nullptr, "KIND", {"", "model", "ir", "fav"}, &mKindFilter},
      {nullptr, "INST", {"", "Guitar", "Bass", "Other"}, &mInstrumentFilter},
      {nullptr, "TYPE", {"", "Head", "Full Rig"}, &mModelTypeFilter},
      {nullptr, "GEAR", {"", "amp", "pedal", "pedal_amp", "amp_cab", "amp_pedal_cab", "preamp", "studio"}, &mGearFilter},
      {nullptr, "TONE", {"", "clean", "overdrive", "crunch", "hi_gain", "fuzz"}, &mToneFilter},
    };
  }

  void CycleChip(std::size_t index)
  {
    if (index >= mChips.size())
      return;

    FilterChip& chip = mChips[index];
    const auto it = std::find(chip.values.begin(), chip.values.end(), *chip.value);
    const std::size_t next =
      (it == chip.values.end() || std::next(it) == chip.values.end()) ? 0 : static_cast<std::size_t>(std::distance(chip.values.begin(), it)) + 1;

    *chip.value = chip.values[next];
    mFirst = 0;
    RefreshChipLabels();
    RebuildVisible();
  }

  void RefreshChipLabels()
  {
    for (FilterChip& chip : mChips)
    {
      if (chip.button == nullptr)
        continue;

      const std::string label =
        chip.prefix + ": " + (chip.value->empty() ? "All" : PrettyTag(*chip.value));
      chip.button->SetLabel(label.c_str());
    }
  }

  void UpdateChips()
  {
    const bool manage = mMode == Mode::Manage;
    const bool modelFields = manage || mAllowModels;
    const bool instrumentField = manage || (mAllowIRs && !mReverbIRsOnly) || mAllowModels;
    const bool roleField = manage || mAllowIRs;

    const bool visible[5] = {manage, instrumentField, modelFields, modelFields, modelFields};

    for (std::size_t i = 0; i < mChips.size(); i++)
    {
      if (mChips[i].button != nullptr)
        mChips[i].button->Hide(!visible[i]);

      if (!visible[i])
        mChips[i].value->clear();
    }

    (void)roleField;
    RefreshChipLabels();
  }

  bool Matches(const Item& item) const
  {
    // The picker's own restrictions come first: no stale filter may bypass them.
    if (item.isModel && !mAllowModels)
      return false;

    if (!item.isModel && !mAllowIRs)
      return false;

    if (!item.isModel && mIrRoleFiltered && item.isReverbIr != mReverbIRsOnly)
      return false;

    if (mKindFilter == "model" && !item.isModel)
      return false;

    if (mKindFilter == "ir" && item.isModel)
      return false;

    if (mKindFilter == "fav" && !item.favourite)
      return false;

    if (!mInstrumentFilter.empty() && item.instrument != mInstrumentFilter)
      return false;

    if (!mModelTypeFilter.empty() && item.modelType != mModelTypeFilter)
      return false;

    if (!mGearFilter.empty() && item.gearType != mGearFilter)
      return false;

    if (!mToneFilter.empty() && item.toneType != mToneFilter)
      return false;

    return ContainsCaseInsensitive(item.name, mSearch);
  }

  void RebuildVisible()
  {
    mVisible.clear();

    for (const auto& item : mItems)
    {
      if (Matches(item))
        mVisible.push_back(&item);
    }

    const bool selectionVisible = std::any_of(mVisible.begin(), mVisible.end(), [this](const Item* item) {
      return item->hash == mSelectedHash;
    });

    if (!selectionVisible)
      mSelectedHash.clear();

    mFirst = PresetList::ClampFirst(mFirst, kRows, mVisible.size());
    UpdateActionButtons();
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
    UpdateChips();
    UpdateActionButtons();
    RebuildVisible();
    SetDirty(false);
  }

  void UpdateActionButtons()
  {
    const bool hasSelection = SelectedItem() != nullptr;

    if (mMode == Mode::Manage)
    {
      static const char* kLabels[5] = {"RENAME", "FAV", "DETAILS", "REVEAL", "DELETE"};

      for (int i = 0; i < 5; i++)
      {
        if (mActionButtons[i] == nullptr)
          continue;

        mActionButtons[i]->SetLabel(kLabels[i]);
        mActionButtons[i]->Hide(false);
        mActionButtons[i]->SetDisabled(!hasSelection);
      }
    }
    else
    {
      if (mActionButtons[0] != nullptr)
      {
        mActionButtons[0]->SetLabel("BROWSE FILES...");
        mActionButtons[0]->Hide(false);
        mActionButtons[0]->SetDisabled(false);
      }

      if (mActionButtons[1] != nullptr)
      {
        mActionButtons[1]->SetLabel("CANCEL");
        mActionButtons[1]->Hide(false);
        mActionButtons[1]->SetDisabled(false);
      }

      for (int i = 2; i < 5; i++)
      {
        if (mActionButtons[i] != nullptr)
          mActionButtons[i]->Hide(true);
      }
    }

    if (mRescanButton != nullptr)
    {
      mRescanButton->SetDisabled(false);
      mRescanButton->SetLabel(mBusy ? "CANCEL" : "RESCAN");
    }

    for (ActionButtonControl* button : mImportButtons)
    {
      if (button != nullptr)
        button->SetDisabled(mBusy);
    }

    // RESCAN stays enabled while busy: it becomes CANCEL.
    if (mRescanButton != nullptr)
      mRescanButton->SetDisabled(false);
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

    const float headerTop = panel.T + 48.f;
    mSearchRect = IRECT(left, headerTop, right, headerTop + 22.f);
    mChipRow = IRECT(left, headerTop + 28.f, right, headerTop + 52.f);
    const float listTop = headerTop + 58.f;
    const float listBottom = listTop + kRows * kRowHeight;

    mList = IRECT(left, listTop, right, listBottom);

    const IRECT importRow(left, listBottom + 8.f, right, listBottom + 32.f);
    const IRECT actionRow(left, listBottom + 38.f, right, listBottom + 62.f);
    mStatusRect = IRECT(left, actionRow.B + 4.f, right, actionRow.B + 20.f);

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
    x += 108.f;
    addButton(IRECT(x, importRow.T, x + 110.f, importRow.B), "SET FOLDER",
              [this](IControl*) {
                if (mActions.onChooseRoot)
                  mActions.onChooseRoot();
              },
              &mImportButtons);

    const float actionWidths[5] = {150.f, 90.f, 90.f, 80.f, 80.f};
    x = actionRow.L;

    for (int i = 0; i < 5; i++)
    {
      mActionButtons[i] = addButton(IRECT(x, actionRow.T, x + actionWidths[i], actionRow.B), "", nullptr, nullptr);
      x += actionWidths[i] + 8.f;
    }

    mActionButtons[0]->SetActionFunction([this](IControl*) {
      if (mMode == Mode::Pick)
      {
        if (mBrowseHandler)
          mBrowseHandler();
      }
      else
      {
        BeginRename();
      }
    });

    mActionButtons[1]->SetActionFunction([this](IControl*) {
      if (mMode == Mode::Pick)
        Hide(true);
      else if (!mSelectedHash.empty() && mActions.onFavourite)
        mActions.onFavourite(mSelectedHash);
    });

    mActionButtons[2]->SetActionFunction([this](IControl*) {
      if (mMode == Mode::Manage && !mSelectedHash.empty() && mActions.onDetails)
        mActions.onDetails(mSelectedHash);
    });

    mActionButtons[3]->SetActionFunction([this](IControl*) {
      if (mMode == Mode::Manage && !mSelectedHash.empty() && mActions.onReveal)
        mActions.onReveal(mSelectedHash);
    });

    mActionButtons[4]->SetActionFunction([this](IControl*) {
      if (mMode == Mode::Manage && !mSelectedHash.empty() && mActions.onDelete)
        mActions.onDelete(mSelectedHash);
    });

    const float chipGap = 8.f;
    const float chipWidth = (mChipRow.W() - chipGap * 4.f) / 5.f;

    for (std::size_t i = 0; i < mChips.size(); i++)
    {
      const float chipLeft = mChipRow.L + static_cast<float>(i) * (chipWidth + chipGap);
      mChips[i].button =
        addButton(IRECT(chipLeft, mChipRow.T, chipLeft + chipWidth, mChipRow.B), "", [this, i](IControl*) {
          CycleChip(i);
        }, nullptr);
    }

    AddChildControl(new PresetTextEntryControl(
      mSearchRect, "", "Search name...",
      IText(UiFont::kValue, kPresetPrimaryTextColor, nullptr, EAlign::Near),
      [this](const char* text) {
        mSearch = text != nullptr ? text : "";
        mFirst = 0;
        RebuildVisible();
      }));

    AddChildControl(new ActionButtonControl(CloseButtonRect(), [this](IControl*) { Hide(true); },
                                            ICON_RI_CLOSE_FILL, kPresetButtonOffColor, kPresetCloseIconText,
                                            false));

    UpdateMode();
  }

  IRECT ItemRowRect(int row) const
  {
    return IRECT(mList.L, mList.T + row * kRowHeight, mList.R, mList.T + (row + 1) * kRowHeight);
  }

  int ItemRowAt(float x, float y) const
  {
    if (PresetScrollbarRect(mList).Contains(x, y) || !mList.Contains(x, y))
      return -1;

    const int row = static_cast<int>((y - mList.T) / kRowHeight);
    return row >= 0 && row < kRows ? row : -1;
  }

  void DrawItemList(IGraphics& g) const
  {
    const IText rowText(UiFont::kValue, kPresetPrimaryTextColor, nullptr, EAlign::Near, EVAlign::Middle);
    const IText detailText(UiFont::kFlag, kPresetSecondaryTextColor, nullptr, EAlign::Far, EVAlign::Middle);

    if (mVisible.empty())
    {
      const IText hint(UiFont::kFlag, kPresetSecondaryTextColor, nullptr, EAlign::Center, EVAlign::Middle);
      g.DrawText(hint, "No files match - import files or clear a filter", mList);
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
        // Reserve the scrollbar gutter so rows never draw under the thumb.
        const float contentRight = cell.R - 16.f;

        if (selected)
          g.FillRoundRect(kPresetSelectedFillColor, IRECT(cell.L, cell.T + 1.f, contentRight, cell.B - 1.f), 3.f);

        float nameLeft = cell.L + 10.f;

        if (item.favourite)
        {
          g.FillCircle(kPrimaryAccentColor, cell.L + 5.f, cell.MH(), 2.5f);
          nameLeft += 4.f;
        }

        const IRECT detail(contentRight - 300.f, cell.T, contentRight - 4.f, cell.B);
        const IRECT name(nameLeft, cell.T, detail.L - 6.f, cell.B);
        g.DrawText(rowText, FitPresetText(g, item.name.c_str(), rowText, name.W()).Get(), name);
        g.DrawText(detailText, FitPresetText(g, item.detail.c_str(), detailText, detail.W()).Get(), detail);
      }
    }

    DrawPresetScrollbar(g, mList, mFirst, kRows, mVisible.size());
  }

  IRECT mSearchRect;
  IRECT mChipRow;
  IRECT mList;
  IRECT mStatusRect;
  Actions mActions;
  std::vector<Item> mItems;
  std::vector<const Item*> mVisible;
  std::vector<FilterChip> mChips;
  std::vector<ActionButtonControl*> mImportButtons;
  ActionButtonControl* mActionButtons[5] = {nullptr, nullptr, nullptr, nullptr, nullptr};
  ActionButtonControl* mRescanButton = nullptr;
  std::function<void(const std::string&)> mPickHandler;
  std::function<void()> mBrowseHandler;
  PresetScrollDragState mScrollDrag;
  Mode mMode = Mode::Manage;
  std::string mTitle = "LIBRARY";
  std::string mSearch;
  std::string mSelectedHash;
  std::string mStatus;
  std::string mKindFilter;
  std::string mInstrumentFilter;
  std::string mModelTypeFilter;
  std::string mGearFilter;
  std::string mToneFilter;
  bool mAllowModels = true;
  bool mAllowIRs = true;
  bool mIrRoleFiltered = false;
  bool mReverbIRsOnly = false;
  bool mBusy = false;
  bool mPressOutside = false;
  float mWheelAccumulator = 0.f;
  int mRowPress = -1;
  int mFirst = 0;
};
