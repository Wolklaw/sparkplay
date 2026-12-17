; Inno Setup script for the Spark Play installer. build.ps1 compiles it and passes the version and
; the path of Microsoft's vc_redist.x64.exe.
#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif
#ifndef Redist
  #define Redist "build\downloads\vc_redist.x64.exe"
#endif
; The runtime version Setup carries, read when Setup is compiled: 14.<VMin>.<VRev>
#define VMaj 0
#define VMin 0
#define VRev 0
#define VBld 0
#expr GetVersionComponents(Redist, VMaj, VMin, VRev, VBld)

[Setup]
AppId={{AD832552-09F1-43A3-B114-859CF8ECFAE1}
AppName=Spark Play
AppVersion={#AppVersion}
AppPublisher=Wolklaw
AppPublisherURL=https://github.com/Wolklaw/sparkplay
AppSupportURL=https://github.com/Wolklaw/sparkplay/issues
AppUpdatesURL=https://github.com/Wolklaw/sparkplay/releases
VersionInfoVersion={#AppVersion}.0
VersionInfoCompany=Wolklaw
VersionInfoDescription=Spark Play Setup
; Program Files for everyone by default. The first page offers "just for me" to people without admin rights
DefaultDirName={code:DefaultDir}
DisableProgramGroupPage=yes
PrivilegesRequired=admin
PrivilegesRequiredOverridesAllowed=dialog
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
LicenseFile=LICENSE
SetupIconFile=packaging\icons\spark-play.ico
UninstallDisplayIcon={app}\Spark Play.exe
UninstallDisplayName=Spark Play
WizardStyle=modern dark
Compression=lzma2/max
SolidCompression=yes
OutputDir=dist
OutputBaseFilename=SparkPlay-Setup-{#AppVersion}
; Setup puts the `spark-play` command on PATH
ChangesEnvironment=yes

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Messages]
WelcomeLabel1=Spark Play
WelcomeLabel2=Plays Game Boy, Game Boy Color, Game Boy Advance, 3DS, N64 and GameCube games, with linked Game Boy windows for trading and battles.%n%nThis installs Spark Play {#AppVersion}. Bring your own games.
LicenseLabel=Spark Play is free and open source. Here is its license.
FinishedHeadingLabel=Spark Play is ready
FinishedLabel=Spark Play is installed. Your saves go in %APPDATA%\Spark Play and stay there if you uninstall.

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"

[Files]
Source: "dist\Spark Play\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs
; The `spark-play` command. Only this small folder goes on PATH, so the app's own DLLs never
; shadow another program's
Source: "packaging\windows\spark-play.cmd"; DestDir: "{app}\bin"; Flags: ignoreversion
Source: "LICENSE"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#Redist}"; DestDir: "{tmp}"; Flags: deleteafterinstall; Check: RuntimeMissing

[Icons]
Name: "{autoprograms}\Spark Play"; Filename: "{app}\Spark Play.exe"
Name: "{autodesktop}\Spark Play"; Filename: "{app}\Spark Play.exe"; Tasks: desktopicon

[Run]
Filename: "{app}\Spark Play.exe"; Description: "{cm:LaunchProgram,Spark Play}"; Flags: nowait postinstall skipifsilent runasoriginaluser

[Code]
// {autopf} gave "Program Files (x86)" to people who picked "just for me", which they can't write to
function DefaultDir(Param: String): String;
begin
  if IsAdminInstallMode then
    Result := ExpandConstant('{commonpf64}\Spark Play')
  else
    Result := ExpandConstant('{userpf}\Spark Play');
end;

// Azahar's app (Play Together rooms) needs the Visual C++ 2015-2022 runtime, at least as new as
// the vc_redist.x64.exe Setup carries. GB, GBC, GBA and single-player 3DS don't need it.
function RuntimeMissing: Boolean;
var
  Minor, Bld: Cardinal;
begin
  Result := True;
  if RegQueryDWordValue(HKLM64, 'SOFTWARE\Microsoft\VisualStudio\14.0\VC\Runtimes\x64', 'Minor', Minor) and
     RegQueryDWordValue(HKLM64, 'SOFTWARE\Microsoft\VisualStudio\14.0\VC\Runtimes\x64', 'Bld', Bld) then
  begin
    Result := (Minor < {#VMin}) or ((Minor = {#VMin}) and (Bld < {#VRev}));
  end;
end;

procedure InstallRuntime;
var
  Code: Integer;
begin
  WizardForm.StatusLabel.Caption := 'Installing the Microsoft Visual C++ runtime...';
  WizardForm.FilenameLabel.Caption := '';
  // ShellExec so Windows asks for admin rights in a "just for me" install
  if not ShellExec('', ExpandConstant('{tmp}\vc_redist.x64.exe'), '/install /quiet /norestart', '',
                   SW_HIDE, ewWaitUntilTerminated, Code) or not ((Code = 0) or (Code = 1638) or (Code = 3010)) then
    SuppressibleMsgBox('The Microsoft Visual C++ runtime did not install. Everything works except ' +
                       'Play Together for 3DS games. Install it later from ' +
                       'https://aka.ms/vs/17/release/vc_redist.x64.exe', mbInformation, MB_OK, IDOK);
end;

// PATH for everyone in an install for everyone, the user's own PATH in a "just for me" install
function EnvironmentKey: String;
begin
  if IsAdminInstallMode then
    Result := 'SYSTEM\CurrentControlSet\Control\Session Manager\Environment'
  else
    Result := 'Environment';
end;

function CommandFolder: String;
begin
  Result := ExpandConstant('{app}\bin');
end;

function OnPath(Paths, Folder: String): Boolean;
begin
  Result := Pos(';' + Uppercase(Folder) + ';', ';' + Uppercase(Paths) + ';') > 0;
end;

procedure AddCommandToPath;
var
  Paths: String;
begin
  if not RegQueryStringValue(HKA, EnvironmentKey, 'Path', Paths) then
    Paths := '';
  if OnPath(Paths, CommandFolder) then
    Exit;
  if (Paths <> '') and (Copy(Paths, Length(Paths), 1) <> ';') then
    Paths := Paths + ';';
  RegWriteExpandStringValue(HKA, EnvironmentKey, 'Path', Paths + CommandFolder);
end;

procedure RemoveCommandFromPath;
var
  Paths: String;
  Position: Integer;
begin
  if not RegQueryStringValue(HKA, EnvironmentKey, 'Path', Paths) or not OnPath(Paths, CommandFolder) then
    Exit;
  Paths := ';' + Paths + ';';
  Position := Pos(';' + Uppercase(CommandFolder) + ';', Uppercase(Paths));
  Delete(Paths, Position, Length(CommandFolder) + 1);
  RegWriteExpandStringValue(HKA, EnvironmentKey, 'Path', Copy(Paths, 2, Length(Paths) - 2));
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if CurStep = ssPostInstall then
  begin
    AddCommandToPath;
    if FileExists(ExpandConstant('{tmp}\vc_redist.x64.exe')) then
      InstallRuntime;
  end;
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if CurUninstallStep = usUninstall then
    RemoveCommandFromPath;
end;
