; Dropbear Loader Inno Setup installer (Windows x64)
; Build with: iscc /DMyAppVersion=0.6.0 installer\DropbearLoader.iss

#ifndef MyAppVersion
#define MyAppVersion "0.0.0"
#endif

#define MyAppName "Dropbear Loader"
#define MyAppPublisher "Koalatee Audio"
#define MyAppURL "https://github.com/Koalatee-Audio/Dropbear-Loader"
#define MyAppExeName "DropbearLoader.exe"
#define MyVst3Name "DropbearLoader.vst3"
#define MyAppId "{D8C8A6A4-4A2E-4F6A-9E4D-5D3E2F1A0B9C}"

[Setup]
AppId={{#MyAppId}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppVerName={#MyAppName} {#MyAppVersion}
AppPublisher={#MyAppPublisher}
AppPublisherURL={#MyAppURL}
AppSupportURL={#MyAppURL}
AppUpdatesURL={#MyAppURL}/releases
DefaultDirName={autopf}\{#MyAppName}
DefaultGroupName={#MyAppName}
DisableProgramGroupPage=yes
DisableDirPage=no
LicenseFile=..\LICENSE
OutputDir=..\build\installer
OutputBaseFilename=DropbearLoader-{#MyAppVersion}-win-x64-setup
Compression=lzma
SolidCompression=yes
WizardStyle=modern dynamic
ArchitecturesInstallIn64BitMode=x64compatible
ArchitecturesAllowed=x64compatible
PrivilegesRequired=admin
UninstallDisplayIcon={app}\{#MyAppExeName}
SetupIconFile=..\src\DropbearLoader\resources\dropbear-badge.ico

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked
Name: "installvst3"; Description: "Install VST3 plugin"; GroupDescription: "Plugin formats:"

[Files]
Source: "..\build\out\{#MyAppExeName}"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\build\out\{#MyVst3Name}\*"; DestDir: "{code:GetVst3Dir}\{#MyVst3Name}"; Flags: ignoreversion recursesubdirs createallsubdirs; Tasks: installvst3
Source: "..\LICENSE"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\THIRD_PARTY_NOTICES.md"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\LICENSES\*"; DestDir: "{app}\LICENSES"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{autoprograms}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"
Name: "{autodesktop}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"; Tasks: desktopicon

[Run]
Filename: "{app}\{#MyAppExeName}"; Description: "{cm:LaunchProgram,{#StringChange(MyAppName, '&', '&&')}}"; Flags: nowait postinstall skipifsilent

[Code]
var
  Vst3DirPage: TInputDirWizardPage;
  DataDirPage: TInputDirWizardPage;

  { Uninstall choices, filled in by the custom prompt. }
  RemoveSettings: Boolean;
  RemovePresets: Boolean;
  RemoveLibrary: Boolean;
  DataRootPath: String;
  SettingsFilePath: String;
  UninstallForm: TSetupForm;
  SettingsCheckBox: TNewCheckBox;
  PresetsCheckBox: TNewCheckBox;
  LibraryCheckBox: TNewCheckBox;
  WarningLabel: TNewStaticText;

procedure InitializeWizard;
begin
  { The app folder uses Inno Setup's standard "Select Destination Location"
    page. This extra page lets the user pick where the VST3 bundle goes. }
  Vst3DirPage := CreateInputDirPage(wpSelectTasks,
    'VST3 Plugin Location',
    'Where should the VST3 plugin be installed?',
    'Setup will install ' + '{#MyVst3Name}' + ' in the folder below.' + #13#10 +
    'To install the plugin somewhere else, click Browse and choose another folder.',
    False, '');
  Vst3DirPage.Add('VST3 folder:');
  Vst3DirPage.Values[0] := ExpandConstant('{commoncf64}\VST3');

  { Presets and imported NAM/IR files live together in one user data folder.
    The app reads it from %LOCALAPPDATA%\Dropbear Loader\settings.json; the
    library browser can change it later. }
  DataDirPage := CreateInputDirPage(Vst3DirPage.ID,
    'Data Location',
    'Where should Dropbear Loader keep presets and imported files?',
    'Presets, NAM models and IRs are stored together in this folder.' + #13#10 +
    'You can change this later from the library browser.',
    False, '');
  DataDirPage.Add('Data folder:');
  DataDirPage.Values[0] := ExpandConstant('{userdocs}\Dropbear Loader');
end;

function ShouldSkipPage(PageID: Integer): Boolean;
begin
  if PageID = Vst3DirPage.ID then
    { Skip the VST3 folder page when the user is not installing the plugin. }
    Result := not WizardIsTaskSelected('installvst3')
  else if Assigned(DataDirPage) and (PageID = DataDirPage.ID) then
    { An existing settings file already decides the data root; the page would
      be ignored, so do not show it. }
    Result := FileExists(ExpandConstant('{localappdata}\Dropbear Loader\settings.json'))
  else
    Result := False;
end;

function GetVst3Dir(Param: String): String;
begin
  Result := Vst3DirPage.Values[0];
end;

function JsonEscape(const Value: String): String;
var
  I: Integer;
begin
  Result := '';
  for I := 1 to Length(Value) do
  begin
    if Value[I] = '\' then
      Result := Result + '\\'
    else if Value[I] = '"' then
      Result := Result + '\"'
    else
      Result := Result + Value[I];
  end;
end;

procedure CurStepChanged(CurStep: TSetupStep);
var
  SettingsDir: String;
  SettingsFile: String;
begin
  if CurStep = ssPostInstall then
  begin
    SettingsDir := ExpandConstant('{localappdata}\Dropbear Loader');
    SettingsFile := SettingsDir + '\settings.json';

    { Keep an existing configuration: it may already point at a moved library. }
    if not FileExists(SettingsFile) then
    begin
      ForceDirectories(SettingsDir);
      SaveStringToFile(SettingsFile,
        '{"schemaVersion": 1, "dataRoot": "' + JsonEscape(DataDirPage.Values[0]) +
        '", "lastImportDir": ""}',
        False);
    end;
  end;
end;

function JsonUnescape(const Value: String): String;
var
  I: Integer;
begin
  Result := '';
  I := 1;

  while I <= Length(Value) do
  begin
    if (Value[I] = '\') and (I < Length(Value)) then
      I := I + 1;

    Result := Result + Value[I];
    I := I + 1;
  end;
end;

{ The app stores the data root in settings.json. Read it with a tiny string
  parser: Pascal Script has no JSON library, and only dataRoot is needed. }
function ReadDataRoot(): String;
var
  Lines: TArrayOfString;
  I, P, Quote: Integer;
  Line, Raw: String;
begin
  Result := ExpandConstant('{userdocs}\Dropbear Loader');

  if not FileExists(SettingsFilePath) then
    Exit;

  if not LoadStringsFromFile(SettingsFilePath, Lines) then
    Exit;

  for I := 0 to GetArrayLength(Lines) - 1 do
  begin
    Line := Lines[I];
    P := Pos('"dataRoot"', Line);

    if P = 0 then
      Continue;

    Quote := P + Length('"dataRoot"');

    while (Quote <= Length(Line)) and (Line[Quote] <> '"') do
      Quote := Quote + 1;

    if Quote > Length(Line) then
      Exit;

    Quote := Quote + 1;
    Raw := '';

    while Quote <= Length(Line) do
    begin
      if Line[Quote] = '"' then
        Break;

      if (Line[Quote] = '\') and (Quote < Length(Line)) then
      begin
        Quote := Quote + 1;
        Raw := Raw + '\' + Line[Quote];
      end
      else
        Raw := Raw + Line[Quote];

      Quote := Quote + 1;
    end;

    Result := JsonUnescape(Raw);
    Exit;
  end;
end;

function MakeUninstallCheckBox(const Caption: String; Top: Integer): TNewCheckBox;
begin
  Result := TNewCheckBox.Create(UninstallForm);
  Result.Parent := UninstallForm;
  Result.Left := ScaleX(16);
  Result.Top := ScaleY(Top);
  Result.Width := ScaleX(608);
  Result.Height := ScaleY(18);
  Result.Caption := Caption;
  Result.Checked := False;
end;

procedure UpdateUninstallChoices(Sender: TObject);
begin
  if not Assigned(WarningLabel) then
    Exit;

  WarningLabel.Caption := '';

  if LibraryCheckBox.Checked and (not PresetsCheckBox.Checked) then
    WarningLabel.Caption :=
      'The library is removed, but presets that reference it stay and will lose their files.' + #13#10;

  if SettingsCheckBox.Checked and (not (PresetsCheckBox.Checked and LibraryCheckBox.Checked)) then
    WarningLabel.Caption :=
      WarningLabel.Caption + 'The saved location of the remaining data will be forgotten.';
end;

function InitializeUninstall(): Boolean;
var
  InfoLabel: TNewStaticText;
  OkButton, CancelButton: TNewButton;
begin
  Result := True;
  RemoveSettings := False;
  RemovePresets := False;
  RemoveLibrary := False;

  { Silent uninstalls keep user data, matching the previous default. }
  if UninstallSilent then
    Exit;

  SettingsFilePath := ExpandConstant('{localappdata}\Dropbear Loader\settings.json');
  DataRootPath := ReadDataRoot();

  UninstallForm := CreateCustomForm(640, 300, True, True);
  UninstallForm.Caption := 'Remove Dropbear Loader data';

  InfoLabel := TNewStaticText.Create(UninstallForm);
  InfoLabel.Parent := UninstallForm;
  InfoLabel.Left := ScaleX(16);
  InfoLabel.Top := ScaleY(12);
  InfoLabel.Width := ScaleX(608);
  InfoLabel.AutoSize := False;
  InfoLabel.Caption :=
    'Dropbear Loader will be removed.' + #13#10 +
    'Do you also want to remove user data? Unchecked items are kept.';

  SettingsCheckBox := MakeUninstallCheckBox('Settings - ' + SettingsFilePath, 52);
  SettingsCheckBox.Checked := True;
  SettingsCheckBox.OnClick := @UpdateUninstallChoices;

  PresetsCheckBox := MakeUninstallCheckBox('Presets - ' + DataRootPath + '\Presets', 80);
  PresetsCheckBox.OnClick := @UpdateUninstallChoices;

  LibraryCheckBox := MakeUninstallCheckBox(
    'Library (models, IRs and library.json) - ' + DataRootPath, 108);
  LibraryCheckBox.OnClick := @UpdateUninstallChoices;

  WarningLabel := TNewStaticText.Create(UninstallForm);
  WarningLabel.Parent := UninstallForm;
  WarningLabel.Left := ScaleX(16);
  WarningLabel.Top := ScaleY(142);
  WarningLabel.Width := ScaleX(608);
  WarningLabel.Height := ScaleY(56);
  WarningLabel.AutoSize := False;
  WarningLabel.Caption := '';

  OkButton := TNewButton.Create(UninstallForm);
  OkButton.Parent := UninstallForm;
  OkButton.Caption := 'Remove';
  OkButton.ModalResult := mrOk;
  OkButton.Default := True;
  OkButton.Left := ScaleX(446);
  OkButton.Top := ScaleY(266);
  OkButton.Width := ScaleX(80);
  OkButton.Height := ScaleY(25);

  CancelButton := TNewButton.Create(UninstallForm);
  CancelButton.Parent := UninstallForm;
  CancelButton.Caption := 'Keep data';
  CancelButton.ModalResult := mrCancel;
  CancelButton.Cancel := True;
  CancelButton.Left := ScaleX(534);
  CancelButton.Top := ScaleY(266);
  CancelButton.Width := ScaleX(90);
  CancelButton.Height := ScaleY(25);

  { Cancel or the window close button means "keep data", not "abort the
    uninstall": the application files are removed either way. }
  if UninstallForm.ShowModal() = mrOk then
  begin
    RemoveSettings := SettingsCheckBox.Checked;
    RemovePresets := PresetsCheckBox.Checked;
    RemoveLibrary := LibraryCheckBox.Checked;
  end;

  SettingsCheckBox := nil;
  PresetsCheckBox := nil;
  LibraryCheckBox := nil;
  WarningLabel := nil;
  UninstallForm.Free();
  UninstallForm := nil;
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if CurUninstallStep <> usPostUninstall then
    Exit;

  { Delete only the known entries, never the whole data root: it is a
    user-chosen folder that may contain unrelated files. }
  if RemoveLibrary then
  begin
    DelTree(DataRootPath + '\Models', True, True, True);
    DelTree(DataRootPath + '\Cab IRs', True, True, True);
    DelTree(DataRootPath + '\Reverb IRs', True, True, True);
    DeleteFile(DataRootPath + '\library.json');
  end;

  if RemovePresets then
    DelTree(DataRootPath + '\Presets', True, True, True);

  if RemoveSettings then
  begin
    DeleteFile(SettingsFilePath);
    RemoveDir(ExpandConstant('{localappdata}\Dropbear Loader'));
  end;

  { Non-recursive on purpose: only an empty folder is removed, so a root the
    user shares with other files is never deleted. }
  RemoveDir(DataRootPath);
end;
