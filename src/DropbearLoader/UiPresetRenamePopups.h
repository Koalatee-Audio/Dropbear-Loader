#pragma once

// Rename dialogs for presets, folders and new folders.

#include "IconsFontRemix.h"
#include "PresetManager.h"
#include "UiButtons.h"
#include "UiModal.h"
#include "UiPresetControls.h"
#include "UiStyle.h"

class PresetRenamePopupControl final : public ModalPopupControl
{
public:
  enum class Target
  {
    Preset,
    Folder
  };

  struct Actions
  {
    /** folder + oldName locate the target; newName is typed by the user. */
    std::function<void(Target, const std::string&, const std::string&, const std::string&)> onRename;
    std::function<void()> onCancel;
  };

  PresetRenamePopupControl(const IRECT& bounds, const IRECT& panelBounds, Actions actions)
  : ModalPopupControl(bounds, panelBounds)
  , mActions(std::move(actions))
  {
    mFolderText.Set("Folder: All Presets");
    SetIgnoreMouse(false);
    mAttachFunc = [this, panelBounds](IContainerBase*, const IRECT&) { Build(panelBounds); };
  }

  void SetPreset(const std::string& folder, const std::string& name)
  {
    mTarget = Target::Preset;
    mFolder = folder;
    mOriginalName = name;

    mFolderText.Set("Folder: ");
    mFolderText.Append(folder.empty() ? "All Presets" : folder.c_str());

    if (mNameEntry)
    {
      mNameEntry->SetText(name.c_str());
      mNameEntry->SetPlaceholder("Preset name");
    }

    UpdateRenameAvailability();
    SetDirty(false);
  }

  void SetFolder(const std::string& folder)
  {
    mTarget = Target::Folder;
    mFolder = folder;
    mOriginalName = folder;

    mFolderText.Set("Current name: ");
    mFolderText.Append(folder.c_str());

    if (mNameEntry)
    {
      mNameEntry->SetText(folder.c_str());
      mNameEntry->SetPlaceholder("Folder name");
    }

    UpdateRenameAvailability();
    SetDirty(false);
  }

  Target Kind() const { return mTarget; }

  void GetTarget(std::string& folder, std::string& originalName) const
  {
    folder = mFolder;
    originalName = mOriginalName;
  }

  void Draw(IGraphics& g) override
  {
    DrawChrome(g);

    const IText title(UiFont::kPopupTitle, EAlign::Center, COLOR_WHITE);
    g.DrawText(title, mTarget == Target::Folder ? "RENAME FOLDER" : "RENAME PRESET",
               IRECT(mPanelBounds.L + 8.f, mPanelBounds.T + 10.f, mPanelBounds.R - 44.f, mPanelBounds.T + 36.f));

    const IText hint(UiFont::kFlag, kPresetSecondaryTextColor, nullptr, EAlign::Near, EVAlign::Middle);

    if (mError.GetLength() > 0)
      g.DrawText(hint.WithFGColor(IColor(255, 235, 120, 90)), FitPresetText(g, mError.Get(), hint, mNameLabel.W()).Get(),
                 mNameLabel);
    else
      g.DrawText(hint, mTarget == Target::Folder ? "New folder name" : "New name", mNameLabel);

    g.DrawText(hint, mFolderText.Get(), mFolderLabel);
  }

  void OnMouseDown(float x, float y, const IMouseMod& mod) override
  {
    mPressOutside = mod.L && mRECT.Contains(x, y) && !mPanelBounds.Contains(x, y);
  }

  void OnMouseUp(float x, float y, const IMouseMod& mod) override
  {
    if (!mPressOutside)
      return;

    mPressOutside = false;

    if (mRECT.Contains(x, y) && !mPanelBounds.Contains(x, y))
      Cancel();
  }

  void OnMouseOut() override
  {
    IControl::OnMouseOut();
    mPressOutside = false;
  }

private:
  void Build(const IRECT& panel)
  {
    const float left = panel.L + 18.f;
    const float right = panel.R - 18.f;
    const IText fieldText(UiFont::kValue, IColor(255, 225, 228, 234), nullptr, EAlign::Near, EVAlign::Middle);

    mNameLabel = IRECT(left + 8.f, panel.T + 50.f, right - 8.f, panel.T + 64.f);
    mNameEntry = new PresetTextEntryControl(IRECT(left, panel.T + 66.f, right, panel.T + 90.f), "", "Preset name",
                                            fieldText, [this](const char*) { UpdateRenameAvailability(); });
    AddChildControl(mNameEntry);

    mFolderLabel = IRECT(left + 8.f, panel.T + 102.f, right - 8.f, panel.T + 120.f);

    const float buttonTop = panel.B - 38.f;
    const float buttonBottom = panel.B - 12.f;
    const float buttonWidth = (right - left - 8.f) * 0.5f;
    const IText buttonText(UiFont::kFlag, kPresetPrimaryTextColor, nullptr, EAlign::Center, EVAlign::Middle);

    mRenameButton = new ActionButtonControl(IRECT(left, buttonTop, left + buttonWidth, buttonBottom),
                                            [this](IControl*) { Rename(); }, "RENAME", kPresetSelectedFillColor,
                                            buttonText);
    AddChildControl(mRenameButton);
    AddChildControl(new ActionButtonControl(
      IRECT(left + buttonWidth + 8.f, buttonTop, right, buttonBottom), [this](IControl*) { Cancel(); }, "CANCEL",
      kPresetButtonOffColor, buttonText));

    AddChildControl(new ActionButtonControl(
      CloseButtonRect(), [this](IControl*) { Cancel(); },
      ICON_RI_CLOSE_FILL, kPresetButtonOffColor, kPresetCloseIconText, false));

    SetEscapeAction([this]() { Cancel(); });
    SetDefaultAction([this]() {
      if (mRenameButton && !mRenameButton->IsDisabled())
        Rename();
    });

    UpdateRenameAvailability();
  }

  void Rename()
  {
    const std::string name = mNameEntry ? mNameEntry->GetText() : "";
    const bool valid = mTarget == Target::Folder ? PresetManager::IsValidFolder(name) : PresetManager::IsValidName(name);

    if (!valid)
    {
      SetError(mTarget == Target::Folder ? "Invalid folder name" : "Invalid preset name");
      return;
    }

    mError.Set("");

    if (mActions.onRename)
      mActions.onRename(mTarget, mFolder, mOriginalName, name);

    Hide(true);
  }

  void Cancel()
  {
    Hide(true);

    if (mActions.onCancel)
      mActions.onCancel();
  }

  void UpdateRenameAvailability()
  {
    mError.Set("");

    if (mRenameButton)
      mRenameButton->SetDisabled(mNameEntry == nullptr || mNameEntry->GetText()[0] == '\0' ||
                                 mOriginalName == mNameEntry->GetText());
  }

  void SetError(const char* message)
  {
    mError.Set(message != nullptr ? message : "");
    SetDirty(false);
  }

  IRECT mNameLabel;
  IRECT mFolderLabel;
  Actions mActions;
  PresetTextEntryControl* mNameEntry = nullptr;
  ActionButtonControl* mRenameButton = nullptr;
  WDL_String mFolderText;
  WDL_String mError;
  std::string mFolder;
  std::string mOriginalName;
  Target mTarget = Target::Preset;
  bool mPressOutside = false;
};
class PresetCreateFolderPopupControl final : public ModalPopupControl
{
public:
  struct Actions
  {
    std::function<void(const std::string&)> onCreate;
    std::function<void()> onCancel;
  };

  PresetCreateFolderPopupControl(const IRECT& bounds, const IRECT& panelBounds, Actions actions)
  : ModalPopupControl(bounds, panelBounds)
  , mActions(std::move(actions))
  {
    SetIgnoreMouse(false);
    mAttachFunc = [this, panelBounds](IContainerBase*, const IRECT&) { Build(panelBounds); };
  }

  void SetName(const char* name)
  {
    if (mNameEntry)
      mNameEntry->SetText(name != nullptr ? name : "");

    UpdateCreateAvailability();
    SetDirty(false);
  }

  void Draw(IGraphics& g) override
  {
    DrawChrome(g);

    const IText title(UiFont::kPopupTitle, EAlign::Center, COLOR_WHITE);
    g.DrawText(title, "NEW FOLDER", IRECT(mPanelBounds.L + 8.f, mPanelBounds.T + 10.f, mPanelBounds.R - 44.f,
                                          mPanelBounds.T + 36.f));

    const IText hint(UiFont::kFlag, kPresetSecondaryTextColor, nullptr, EAlign::Near, EVAlign::Middle);

    if (mError.GetLength() > 0)
      g.DrawText(hint.WithFGColor(IColor(255, 235, 120, 90)), FitPresetText(g, mError.Get(), hint, mNameLabel.W()).Get(),
                 mNameLabel);
    else
      g.DrawText(hint, "Folder name", mNameLabel);
  }

  void OnMouseDown(float x, float y, const IMouseMod& mod) override
  {
    mPressOutside = mod.L && mRECT.Contains(x, y) && !mPanelBounds.Contains(x, y);
  }

  void OnMouseUp(float x, float y, const IMouseMod& mod) override
  {
    if (!mPressOutside)
      return;

    mPressOutside = false;

    if (mRECT.Contains(x, y) && !mPanelBounds.Contains(x, y))
      Cancel();
  }

  void OnMouseOut() override
  {
    IControl::OnMouseOut();
    mPressOutside = false;
  }

private:
  void Build(const IRECT& panel)
  {
    const float left = panel.L + 18.f;
    const float right = panel.R - 18.f;
    const IText fieldText(UiFont::kValue, IColor(255, 225, 228, 234), nullptr, EAlign::Near, EVAlign::Middle);

    mNameLabel = IRECT(left + 8.f, panel.T + 50.f, right - 8.f, panel.T + 64.f);
    mNameEntry = new PresetTextEntryControl(IRECT(left, panel.T + 66.f, right, panel.T + 90.f), "", "Folder name",
                                            fieldText, [this](const char*) { UpdateCreateAvailability(); });
    AddChildControl(mNameEntry);

    const float buttonTop = panel.B - 38.f;
    const float buttonBottom = panel.B - 12.f;
    const float buttonWidth = (right - left - 8.f) * 0.5f;
    const IText buttonText(UiFont::kFlag, kPresetPrimaryTextColor, nullptr, EAlign::Center, EVAlign::Middle);

    mCreateButton = new ActionButtonControl(IRECT(left, buttonTop, left + buttonWidth, buttonBottom),
                                            [this](IControl*) { Create(); }, "CREATE", kPresetSelectedFillColor,
                                            buttonText);
    AddChildControl(mCreateButton);
    AddChildControl(new ActionButtonControl(
      IRECT(left + buttonWidth + 8.f, buttonTop, right, buttonBottom), [this](IControl*) { Cancel(); }, "CANCEL",
      kPresetButtonOffColor, buttonText));

    AddChildControl(new ActionButtonControl(
      CloseButtonRect(), [this](IControl*) { Cancel(); },
      ICON_RI_CLOSE_FILL, kPresetButtonOffColor, kPresetCloseIconText, false));

    SetEscapeAction([this]() { Cancel(); });
    SetDefaultAction([this]() {
      if (mCreateButton && !mCreateButton->IsDisabled())
        Create();
    });

    UpdateCreateAvailability();
  }

  void Create()
  {
    const std::string name = mNameEntry ? mNameEntry->GetText() : "";

    if (!PresetManager::IsValidFolder(name))
    {
      SetError("Invalid folder name");
      return;
    }

    mError.Set("");

    if (mActions.onCreate)
      mActions.onCreate(name);

    Hide(true);
  }

  void Cancel()
  {
    Hide(true);

    if (mActions.onCancel)
      mActions.onCancel();
  }

  void UpdateCreateAvailability()
  {
    mError.Set("");

    if (mCreateButton)
      mCreateButton->SetDisabled(mNameEntry == nullptr || mNameEntry->GetText()[0] == '\0');
  }

  void SetError(const char* message)
  {
    mError.Set(message != nullptr ? message : "");
    SetDirty(false);
  }

  IRECT mNameLabel;
  Actions mActions;
  PresetTextEntryControl* mNameEntry = nullptr;
  ActionButtonControl* mCreateButton = nullptr;
  WDL_String mError;
  bool mPressOutside = false;
};
