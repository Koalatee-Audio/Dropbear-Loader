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
  RemoveUserData: Boolean;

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
  { Skip the VST3 folder page when the user is not installing the plugin. }
  Result := (PageID = Vst3DirPage.ID) and (not WizardIsTaskSelected('installvst3'));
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

function InitializeUninstall(): Boolean;
begin
  Result := True;
  RemoveUserData := False;

  { Presets, settings and the default library live in %LOCALAPPDATA%\Dropbear
    Loader and are created by the app at runtime, so Inno Setup does not track
    them. Offer to remove them explicitly; default to keeping them. }
  if MsgBox('Also remove Dropbear Loader presets, settings and the imported library for the current user?' + #13#10 + #13#10 +
            'This deletes %LOCALAPPDATA%\Dropbear Loader and the default data folder in Documents, and cannot be undone.' + #13#10 +
            'A library stored in another folder is kept.',
            mbConfirmation, MB_YESNO or MB_DEFBUTTON2) = IDYES then
    RemoveUserData := True;
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if (CurUninstallStep = usPostUninstall) and RemoveUserData then
  begin
    DelTree(ExpandConstant('{localappdata}\Dropbear Loader'), True, True, True);
    DelTree(ExpandConstant('{userdocs}\Dropbear Loader'), True, True, True);
  end;
end;
