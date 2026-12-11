#pragma once

// Library browser/manager popup: search, filter dropdowns, item list and actions.

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdlib>
#include <functional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "IconsFontaudio.h"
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
    UpdateFilterGroups();
    RebuildVisible();
  }

  void SetProgress(bool busy, std::size_t done, std::size_t total, const std::string& status)
  {
    (void)done;
    (void)total;
    mBusy = busy;
    mStatus = status;
    UpdateBarButtons();
    SetDirty(false);
  }

  void Open()
  {
    Hide(false);
    mFirst = 0;
    UpdateBarButtons();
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
    for (auto& group : mFilterGroups)
      group.selected.clear();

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
    DrawDropdown(g);

    const IText statusText(UiFont::kSmallLabel, kPresetSecondaryTextColor, nullptr, EAlign::Near, EVAlign::Middle);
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

    // An open dropdown owns the next click.
    if (mOpenDropdown >= 0)
    {
      FilterGroupState& group = mFilterGroups[static_cast<std::size_t>(mOpenDropdown)];
      const IRECT rect = DropdownRect(group);

      if (rect.Contains(x, y))
      {
        const int row = static_cast<int>((y - (rect.T + 5.f)) / kDropdownRowHeight);

        if (row == 0)
        {
          group.selected.clear();
        }
        else if (row > 0 && row <= static_cast<int>(group.values.size()))
        {
          const std::string& value = group.values[static_cast<std::size_t>(row - 1)];

          if (group.selected.count(value) != 0)
            group.selected.erase(value);
          else
            group.selected.insert(value);
        }

        RefreshFilterLabels();
        RebuildVisible();
        SetDirty(false);
        return;
      }

      mOpenDropdown = -1;
      SetDirty(false);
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

    mRowPress = RowHitAt(x, y);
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

    const RowPress released = RowHitAt(x, y);

    if (!mRECT.Contains(x, y) || released.action != press.action || released.row != press.row)
    {
      SetDirty(false);
      return;
    }

    switch (press.action)
    {
      case RowAction::Select:
        mSelectedHash = press.hash;

        if (mMode == Mode::Pick)
        {
          Hide(true);

          if (mPickHandler)
            mPickHandler(mSelectedHash);
        }
        break;
      case RowAction::Favourite:
        if (mActions.onFavourite)
          mActions.onFavourite(press.hash);
        break;
      case RowAction::Rename:
        BeginRename(press.hash, press.row);
        break;
      case RowAction::Details:
        if (mActions.onDetails)
          mActions.onDetails(press.hash);
        break;
      case RowAction::Delete:
        if (mActions.onDelete)
          mActions.onDelete(press.hash);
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

  void OnMouseWheel(float x, float y, const IMouseMod&, float d) override
  {
    if (!mList.Contains(x, y) || mOpenDropdown >= 0)
      return;

    mFirst = PresetList::ClampFirst(mFirst + PresetList::RowsForWheel(d, mWheelAccumulator), kRows,
                                   mVisible.size());
    SetDirty(false);
  }

  void OnTextEntryCompletion(const char* str, int valIdx) override
  {
    if (valIdx != kRenameEntryIndex || mRenameHash.empty())
      return;

    const std::string name = str != nullptr ? str : "";

    if (!name.empty() && mActions.onRename)
      mActions.onRename(mRenameHash, name);

    mRenameHash.clear();
  }

private:
  enum class Mode
  {
    Manage,
    Pick
  };

  enum class FilterGroup
  {
    Kind,
    Instrument,
    ModelType,
    Gear,
    Tone
  };

  static constexpr int kFilterGroupCount = 5;

  struct FilterGroupState
  {
    const char* prefix = "";
    std::vector<std::string> values;
    std::set<std::string> selected;
    ActionButtonControl* button = nullptr;
    IRECT buttonRect;
    bool visible = true;
  };

  enum class RowAction
  {
    None,
    Select,
    Favourite,
    Rename,
    Details,
    Delete
  };

  struct RowPress
  {
    RowAction action = RowAction::None;
    int row = -1;
    std::string hash;

    void Clear()
    {
      action = RowAction::None;
      row = -1;
      hash.clear();
    }
  };

  static constexpr int kRows = 28;
  static constexpr float kRowHeight = 22.f;
  static constexpr float kDropdownRowHeight = 20.f;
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

  static std::string KindLabel(const std::string& value)
  {
    if (value == "nam")
      return "NAM Models";
    if (value == "cab")
      return "Cab IRs";
    if (value == "reverb")
      return "Reverb IRs";
    if (value == "fav")
      return "Favourites";
    return "All";
  }

  static std::string FilterValueLabel(FilterGroup group, const std::string& value)
  {
    if (value.empty())
      return "All";

    if (group == FilterGroup::Kind)
      return KindLabel(value);

    return PrettyTag(value);
  }

  static const char* GroupPrefix(FilterGroup group)
  {
    switch (group)
    {
      case FilterGroup::Kind: return "KIND";
      case FilterGroup::Instrument: return "INST";
      case FilterGroup::ModelType: return "TYPE";
      case FilterGroup::Gear: return "GEAR";
      case FilterGroup::Tone: return "TONE";
    }

    return "";
  }

  std::array<FilterGroupState, kFilterGroupCount> mFilterGroups;

  void InitFilterGroups()
  {
    for (int i = 0; i < kFilterGroupCount; i++)
      mFilterGroups[static_cast<std::size_t>(i)].prefix = GroupPrefix(static_cast<FilterGroup>(i));
  }

  bool ItemAllowedByPicker(const Item& item) const
  {
    if (item.isModel && !mAllowModels)
      return false;

    if (!item.isModel && !mAllowIRs)
      return false;

    if (!item.isModel && mIrRoleFiltered && item.isReverbIr != mReverbIRsOnly)
      return false;

    return true;
  }

  void UpdateFilterGroups()
  {
    const bool manage = mMode == Mode::Manage;

    // Which groups make sense for the current context? In pick mode the main
    // UI already decided the kind/role, so unrelated filters are hidden.
    const bool showKind = manage;
    const bool showInstrument = manage || (mAllowIRs && !mReverbIRsOnly) || mAllowModels;
    const bool showModel = manage || mAllowModels;

    std::array<std::set<std::string>, kFilterGroupCount> available;

    if (showKind)
      available[0] = {"nam", "cab", "reverb", "fav"};

    for (const auto& item : mItems)
    {
      if (!ItemAllowedByPicker(item))
        continue;

      if (showInstrument && !item.instrument.empty())
        available[1].insert(item.instrument);

      if (showModel)
      {
        if (!item.modelType.empty())
          available[2].insert(item.modelType);

        if (!item.gearType.empty())
          available[3].insert(item.gearType);

        if (!item.toneType.empty())
          available[4].insert(item.toneType);
      }
    }

    for (int i = 0; i < kFilterGroupCount; i++)
    {
      FilterGroupState& group = mFilterGroups[static_cast<std::size_t>(i)];
      const bool contextVisible = i == 0 ? showKind : (i == 1 ? showInstrument : showModel);

      group.values.assign(available[static_cast<std::size_t>(i)].begin(),
                          available[static_cast<std::size_t>(i)].end());
      group.visible = contextVisible && (i == 0 || !group.values.empty());

      for (auto it = group.selected.begin(); it != group.selected.end();)
      {
        if (std::find(group.values.begin(), group.values.end(), *it) == group.values.end())
          it = group.selected.erase(it);
        else
          ++it;
      }

      if (!group.visible)
        group.selected.clear();

      if (group.button != nullptr)
        group.button->Hide(!group.visible);
    }

    if (mOpenDropdown >= 0 && !mFilterGroups[static_cast<std::size_t>(mOpenDropdown)].visible)
      mOpenDropdown = -1;

    RefreshFilterLabels();
  }

  void RefreshFilterLabels()
  {
    for (FilterGroupState& group : mFilterGroups)
    {
      if (group.button == nullptr)
        continue;

      std::string value = "All";

      if (!group.selected.empty())
      {
        value = FilterValueLabel(static_cast<FilterGroup>(static_cast<int>(&group - mFilterGroups.data())),
                                 *group.selected.begin());

        if (group.selected.size() > 1)
          value += " +" + std::to_string(group.selected.size() - 1);
      }

      const std::string label = std::string(group.prefix) + ": " + value;
      group.button->SetLabel(label.c_str());
    }
  }

  bool MatchesGroup(FilterGroup group, const Item& item) const
  {
    const FilterGroupState& state = mFilterGroups[static_cast<std::size_t>(group)];

    if (state.selected.empty())
      return true;

    switch (group)
    {
      case FilterGroup::Kind:
        for (const auto& value : state.selected)
        {
          if ((value == "nam" && item.isModel) ||
              (value == "cab" && !item.isModel && !item.isReverbIr) ||
              (value == "reverb" && !item.isModel && item.isReverbIr) ||
              (value == "fav" && item.favourite))
            return true;
        }
        return false;
      case FilterGroup::Instrument: return state.selected.count(item.instrument) > 0;
      case FilterGroup::ModelType: return state.selected.count(item.modelType) > 0;
      case FilterGroup::Gear: return state.selected.count(item.gearType) > 0;
      case FilterGroup::Tone: return state.selected.count(item.toneType) > 0;
    }

    return true;
  }

  bool Matches(const Item& item) const
  {
    if (!ItemAllowedByPicker(item))
      return false;

    for (int i = 0; i < kFilterGroupCount; i++)
    {
      if (!MatchesGroup(static_cast<FilterGroup>(i), item))
        return false;
    }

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
    SetDirty(false);
  }

  void UpdateMode()
  {
    UpdateFilterGroups();
    UpdateBarButtons();
    RebuildVisible();
    SetDirty(false);
  }

  void UpdateBarButtons()
  {
    if (mBarButtons[0] == nullptr)
      return;

    if (mMode == Mode::Manage)
    {
      mBarButtons[0]->SetLabel("IMPORT FILE(S)");
      mBarButtons[1]->SetLabel("IMPORT FOLDER");
      mBarButtons[2]->SetLabel("CHANGE LIBRARY FOLDER");
      mBarButtons[3]->SetLabel(mBusy ? "CANCEL" : "REFRESH");
      mBarButtons[3]->SetDisabled(false);
    }
    else
    {
      mBarButtons[0]->SetLabel("IMPORT FILE(S)");
      mBarButtons[1]->SetLabel("IMPORT FOLDER");
      mBarButtons[2]->SetLabel("BROWSE FILES...");
      mBarButtons[3]->SetLabel("CANCEL");
      mBarButtons[3]->SetDisabled(false);
    }

    mBarButtons[0]->SetDisabled(mBusy);
    mBarButtons[1]->SetDisabled(mBusy);
    mBarButtons[2]->SetDisabled(mBusy && mMode == Mode::Manage);
  }

  void BeginRename(const std::string& hash, int row)
  {
    IGraphics* pGraphics = GetUI();

    if (pGraphics == nullptr || hash.empty() || row < 0)
      return;

    const int index = PresetList::ItemIndex(mFirst, row);

    if (index < 0 || index >= static_cast<int>(mVisible.size()))
      return;

    const Item& item = *mVisible[static_cast<std::size_t>(index)];
    mRenameHash = hash;

    const IText entryText(UiFont::kValue, kTextEntryTextColor, nullptr, EAlign::Near, EVAlign::Middle);
    pGraphics->CreateTextEntry(*this, entryText, ItemRowRect(row), item.name.c_str(), kRenameEntryIndex);
  }

  void Build(const IRECT& panel)
  {
    const float left = panel.L + 18.f;
    const float right = panel.R - 18.f;

    const float headerTop = panel.T + 48.f;
    mSearchRect = IRECT(left, headerTop, right, headerTop + 22.f);
    const IRECT chipRow(left, headerTop + 28.f, right, headerTop + 52.f);
    const float listTop = headerTop + 58.f;
    const float listBottom = listTop + kRows * kRowHeight;

    mList = IRECT(left, listTop, right, listBottom);

    const IRECT barRow(left, listBottom + 10.f, right, listBottom + 34.f);
    mStatusRect = IRECT(left, barRow.B + 4.f, right, barRow.B + 20.f);

    const IText buttonText(UiFont::kFlag, kPresetPrimaryTextColor, nullptr, EAlign::Center);

    auto addButton = [this](const IRECT& bounds, const char* label, const IText& text, IActionFunction action,
                            std::vector<ActionButtonControl*>* group) {
      auto* button = new ActionButtonControl(bounds, std::move(action), label, kPresetButtonOffColor, text);
      AddChildControl(button);

      if (group != nullptr)
        group->push_back(button);

      return button;
    };

    const float chipGap = 8.f;
    const float chipWidth = (chipRow.W() - chipGap * 4.f) / 5.f;

    for (int i = 0; i < kFilterGroupCount; i++)
    {
      const float chipLeft = chipRow.L + static_cast<float>(i) * (chipWidth + chipGap);
      FilterGroupState& group = mFilterGroups[static_cast<std::size_t>(i)];
      group.buttonRect = IRECT(chipLeft, chipRow.T, chipLeft + chipWidth, chipRow.B);
      group.button = addButton(group.buttonRect, "", buttonText, [this, i](IControl*) {
        mOpenDropdown = mOpenDropdown == i ? -1 : i;
        SetDirty(false);
      }, nullptr);
    }

    const float barWidths[4] = {150.f, 150.f, 200.f, 110.f};
    const float barGap = 8.f;
    float barWidth = 0.f;

    for (float width : barWidths)
      barWidth += width;

    barWidth += barGap * 3.f;

    float x = right - barWidth;

    for (int i = 0; i < 4; i++)
    {
      mBarButtons[i] = addButton(IRECT(x, barRow.T, x + barWidths[i], barRow.B), "", buttonText, nullptr, nullptr);
      x += barWidths[i] + barGap;
    }

    mBarButtons[0]->SetActionFunction([this](IControl*) {
      if (mActions.onImportFiles)
        mActions.onImportFiles(mMode == Mode::Pick && mIrRoleFiltered && mReverbIRsOnly);
    });

    mBarButtons[1]->SetActionFunction([this](IControl*) {
      if (mActions.onImportFolder)
        mActions.onImportFolder(mMode == Mode::Pick && mIrRoleFiltered && mReverbIRsOnly);
    });

    mBarButtons[2]->SetActionFunction([this](IControl*) {
      if (mMode == Mode::Pick)
      {
        if (mBrowseHandler)
          mBrowseHandler();
      }
      else if (mActions.onChooseRoot)
      {
        mActions.onChooseRoot();
      }
    });

    mBarButtons[3]->SetActionFunction([this](IControl*) {
      if (mMode == Mode::Pick)
      {
        Hide(true);
      }
      else if (mBusy)
      {
        if (mActions.onCancelImport)
          mActions.onCancelImport();
      }
      else if (mActions.onRescan)
      {
        mActions.onRescan();
      }
    });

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

    InitFilterGroups();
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

  IRECT FavouriteIconRect(int row) const
  {
    const IRECT cell = ItemRowRect(row);
    const float right = cell.R - 14.f;
    return IRECT(right - 78.f, cell.T + 3.f, right - 60.f, cell.B - 3.f);
  }

  IRECT RenameIconRect(int row) const
  {
    const IRECT cell = ItemRowRect(row);
    const float right = cell.R - 14.f;
    return IRECT(right - 58.f, cell.T + 3.f, right - 40.f, cell.B - 3.f);
  }

  IRECT DetailsIconRect(int row) const
  {
    const IRECT cell = ItemRowRect(row);
    const float right = cell.R - 14.f;
    return IRECT(right - 38.f, cell.T + 3.f, right - 20.f, cell.B - 3.f);
  }

  IRECT DeleteIconRect(int row) const
  {
    const IRECT cell = ItemRowRect(row);
    const float right = cell.R - 14.f;
    return IRECT(right - 18.f, cell.T + 3.f, right, cell.B - 3.f);
  }

  RowPress RowHitAt(float x, float y) const
  {
    RowPress press;
    const int row = ItemRowAt(x, y);

    if (row < 0)
      return press;

    const int index = PresetList::ItemIndex(mFirst, row);

    if (index < 0 || index >= static_cast<int>(mVisible.size()))
      return press;

    press.row = row;
    press.hash = mVisible[static_cast<std::size_t>(index)]->hash;

    if (mMode == Mode::Manage)
    {
      if (DeleteIconRect(row).Contains(x, y))
        press.action = RowAction::Delete;
      else if (DetailsIconRect(row).Contains(x, y))
        press.action = RowAction::Details;
      else if (RenameIconRect(row).Contains(x, y))
        press.action = RowAction::Rename;
      else if (FavouriteIconRect(row).Contains(x, y))
        press.action = RowAction::Favourite;
      else
        press.action = RowAction::Select;
    }
    else
    {
      press.action = RowAction::Select;
    }

    return press;
  }

  IRECT DropdownRect(const FilterGroupState& group) const
  {
    const float width = std::max(group.buttonRect.W(), 200.f);
    const float height = 10.f + static_cast<float>(group.values.size() + 1) * kDropdownRowHeight;
    return IRECT(group.buttonRect.L, group.buttonRect.B + 2.f, group.buttonRect.L + width,
                 group.buttonRect.B + 2.f + height);
  }

  void DrawDropdown(IGraphics& g) const
  {
    if (mOpenDropdown < 0)
      return;

    const FilterGroupState& group = mFilterGroups[static_cast<std::size_t>(mOpenDropdown)];
    const IRECT rect = DropdownRect(group);
    g.FillRoundRect(IColor(255, 30, 33, 39), rect, 4.f);
    g.DrawRoundRect(kPresetPanelBorderColor, rect, 4.f, nullptr, 1.f);

    const IText optionText(UiFont::kFlag, kPresetPrimaryTextColor, nullptr, EAlign::Near, EVAlign::Middle);
    const auto groupType = static_cast<FilterGroup>(mOpenDropdown);

    for (int row = 0; row <= static_cast<int>(group.values.size()); row++)
    {
      const IRECT cell(rect.L, rect.T + 5.f + row * kDropdownRowHeight, rect.R,
                       rect.T + 5.f + (row + 1) * kDropdownRowHeight);
      const bool isAll = row == 0;
      const std::string value = isAll ? std::string() : group.values[static_cast<std::size_t>(row - 1)];
      const bool checked = isAll ? group.selected.empty() : group.selected.count(value) != 0;

      const IRECT box(cell.L + 8.f, cell.MH() - 5.f, cell.L + 18.f, cell.MH() + 5.f);

      if (checked)
      {
        g.FillRoundRect(kPrimaryAccentColor, box, 2.f);
        g.DrawLine(COLOR_WHITE, box.L + 2.f, box.MH(), box.MW() - 1.f, box.B - 2.f, nullptr, 1.5f);
        g.DrawLine(COLOR_WHITE, box.MW() - 1.f, box.B - 2.f, box.R - 2.f, box.T + 2.f, nullptr, 1.5f);
      }
      else
      {
        g.DrawRoundRect(kPresetSecondaryTextColor, box, 2.f, nullptr, 1.f);
      }

      g.DrawText(optionText, FilterValueLabel(groupType, value).c_str(),
                 IRECT(box.R + 6.f, cell.T, cell.R - 4.f, cell.B));
    }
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

        const float actionsLeft = mMode == Mode::Manage ? FavouriteIconRect(row).L : contentRight;
        const IRECT detail(actionsLeft - 300.f, cell.T, actionsLeft - 6.f, cell.B);
        const IRECT name(nameLeft, cell.T, detail.L - 6.f, cell.B);
        g.DrawText(rowText, FitPresetText(g, item.name.c_str(), rowText, name.W()).Get(), name);
        g.DrawText(detailText, FitPresetText(g, item.detail.c_str(), detailText, detail.W()).Get(), detail);

        if (mMode == Mode::Manage)
        {
          const IColor iconColor = kPresetSecondaryTextColor;

          if (item.favourite)
            g.FillCircle(kPrimaryAccentColor, FavouriteIconRect(row).MW(), FavouriteIconRect(row).MH(), 5.f);
          else
            g.DrawCircle(iconColor, FavouriteIconRect(row).MW(), FavouriteIconRect(row).MH(), 5.f, nullptr, 1.f);

          PresetIconButtonControl::DrawIcon(g, PresetIcon::Rename, RenameIconRect(row), iconColor);
          PresetIconButtonControl::DrawIcon(g, PresetIcon::Settings, DetailsIconRect(row), iconColor);
          PresetIconButtonControl::DrawIcon(g, PresetIcon::Trash, DeleteIconRect(row), iconColor);
        }
      }
    }

    DrawPresetScrollbar(g, mList, mFirst, kRows, mVisible.size());
  }

  IRECT mSearchRect;
  IRECT mList;
  IRECT mStatusRect;
  Actions mActions;
  std::vector<Item> mItems;
  std::vector<const Item*> mVisible;
  ActionButtonControl* mBarButtons[4] = {nullptr, nullptr, nullptr, nullptr};
  std::function<void(const std::string&)> mPickHandler;
  std::function<void()> mBrowseHandler;
  PresetScrollDragState mScrollDrag;
  RowPress mRowPress;
  Mode mMode = Mode::Manage;
  std::string mTitle = "LIBRARY";
  std::string mSearch;
  std::string mSelectedHash;
  std::string mRenameHash;
  std::string mStatus;
  bool mAllowModels = true;
  bool mAllowIRs = true;
  bool mIrRoleFiltered = false;
  bool mReverbIRsOnly = false;
  bool mBusy = false;
  bool mPressOutside = false;
  float mWheelAccumulator = 0.f;
  int mFirst = 0;
  int mOpenDropdown = -1;
};
