; ROOTED Browser — full offline installer (docs/INSTALLER-PLAN.md, stages 2–7).
;
; Build (Windows, Inno Setup 6.7.3+):
;   python tools\stage_installer.py --build app\build\Release --node-zip node-v24.21.0-win-x64.zip --out dist\stage
;   "%ProgramFiles(x86)%\Inno Setup 6\ISCC.exe" installer\rooted.iss
; Result: dist\RootedSetup-<version>.exe (+ .sha256 by tools\build_installer.ps1).
;
; Everything in the program folder is installed through a pending folder and
; committed by CommitPendingFiles (atomic swap, rollback on error). Removal is
; done by the Pascal code from installer\install-manifest.txt only — Inno's own
; file log is not used for program files (uninsneveruninstall), so nothing
; outside the manifest can ever be deleted.

#ifndef StageDir
  #define StageDir AddBackslash(SourcePath) + "..\dist\stage"
#endif
#ifndef OutputDir
  #define OutputDir AddBackslash(SourcePath) + "..\dist"
#endif
#if !FileExists(StageDir + "\installer\build\defines.iss")
  #error Staging folder not found: run tools\stage_installer.py first (or pass /DStageDir=...)
#endif
#include StageDir + "\installer\build\defines.iss"
; Tests build an "older"/"newer" installer from the same staging folder.
#ifdef AppVersionOverride
  #undef AppVersion
  #define AppVersion AppVersionOverride
#endif

; Permanent identity of the product. Never change: upgrades, the uninstall key
; ({AppIdGuid}_is1) and the .rooted-install marker are bound to it.
#define AppIdGuid "741C8885-F600-4765-9047-06E02EA8C63A"
#define AppExe "rooted.exe"
; Must match app/src/installer_integration.cc and app/src/version.h.
#define ClientKey "Software\Clients\StartMenuInternet\Rooted"
#define ProgIdHtml "RootedHTML"
#define ProgIdUrl "RootedURL"
#define PendingDir ".rooted-pending"

[Setup]
AppId={{{#AppIdGuid}}
AppName={#AppName}
AppVersion={#AppVersion}
AppVerName={#AppName} {#AppVersion}
AppPublisher={#AppPublisher}
AppCopyright={#AppPublisher}
VersionInfoVersion={#AppVersion}
VersionInfoProductName={#AppName}
VersionInfoDescription={#AppName} Setup
VersionInfoCompany={#AppPublisher}
; «Только для меня» by default (no admin): %LOCALAPPDATA%\Programs\Rooted, HKCU.
; «Для всех» on request (UAC): C:\Program Files\Rooted, HKLM.
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog commandline
UsePreviousPrivileges=yes
DefaultDirName={autopf}\Rooted
UsePreviousAppDir=yes
AppendDefaultDirName=yes
DirExistsWarning=no
DisableDirPage=auto
DisableProgramGroupPage=yes
DisableWelcomePage=no
DisableReadyPage=no
UsePreviousTasks=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
; CEF 144 needs Windows 10 1809+.
MinVersion=10.0.17763
OutputDir={#OutputDir}
OutputBaseFilename=RootedSetup-{#AppVersion}
SetupIconFile={#StageDir}\rooted-logo.ico
UninstallDisplayIcon={app}\rooted-logo.ico
UninstallDisplayName={#AppName}
UninstallFilesDir={app}\installer
WizardStyle=modern dark
#if FileExists(StageDir + "\installer\build\wizard-image.bmp")
WizardImageFile={#StageDir}\installer\build\wizard-image.bmp
WizardSmallImageFile={#StageDir}\installer\build\wizard-small.bmp
#endif
Compression=lzma2/max
SolidCompression=yes
LZMAUseSeparateProcess=yes
; Running browsers are closed by our own code (only processes from {app}).
CloseApplications=no
RestartApplications=no
ChangesAssociations=yes
SetupLogging=yes
; Interactive setup: prompt even when Windows has a matching language.
; Fresh installations start with the first entry below. Upgrades remember
; the previous installer language. Browser language is a separate preference.
ShowLanguageDialog=yes
LanguageDetectionMethod=none
UsePreviousLanguage=yes
SetupMutex=RootedSetupMutex,Global\RootedSetupMutex
TimeStampsInUTC=yes
; No code signing yet (INSTALLER-PLAN §9). Enable SignTool here when a
; certificate exists; tools/build_installer.ps1 has the matching switch.

[Languages]
Name: "en"; MessagesFile: "compiler:Default.isl,lang\en.isl"
Name: "ru"; MessagesFile: "compiler:Languages\Russian.isl,lang\ru.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:TaskDesktopIcon}"; GroupDescription: "{cm:GroupShortcuts}"
Name: "browser"; Description: "{cm:TaskRegisterBrowser}"; GroupDescription: "{cm:GroupBrowser}"
Name: "browser\defaults"; Description: "{cm:TaskOpenDefaults}"
Name: "mcpnode"; Description: "{cm:TaskMcpNode}"; GroupDescription: "{cm:GroupComponents}"
Name: "mcpnode\prefetch"; Description: "{cm:TaskMcpPrefetch}"; Flags: unchecked
Name: "transferext"; Description: "{cm:TaskTransferExt}"; GroupDescription: "{cm:GroupComponents}"

[Files]
; Program files go to {app}\.rooted-pending first; CommitPendingFiles swaps them in.
Source: "{#StageDir}\*"; DestDir: "{app}\{#PendingDir}"; \
  Excludes: "\.rooted-stage,\installer\build,\installer\install-manifest.json,\installer\install-manifest.txt,\runtime\node,\transfer-extension"; \
  Flags: ignoreversion recursesubdirs createallsubdirs uninsneveruninstall
Source: "{#StageDir}\runtime\node\*"; DestDir: "{app}\{#PendingDir}\runtime\node"; Tasks: mcpnode; \
  Flags: ignoreversion recursesubdirs createallsubdirs uninsneveruninstall
Source: "{#StageDir}\transfer-extension\*"; DestDir: "{app}\{#PendingDir}\transfer-extension"; Tasks: transferext; \
  Flags: ignoreversion recursesubdirs createallsubdirs uninsneveruninstall
; Must stay the LAST entry: its AfterInstall commits everything above.
Source: "{#StageDir}\installer\install-manifest.txt"; DestDir: "{tmp}"; Flags: deleteafterinstall; \
  AfterInstall: CommitPendingFiles

[Icons]
; Removed by uninstall.pas only if the .lnk still points to our rooted.exe.
; Same AppUserModelID as the running browser (jump list, pinned button), custom logo.
Name: "{autoprograms}\Rooted"; Filename: "{app}\{#AppExe}"; WorkingDir: "{app}"; \
  IconFilename: "{app}\rooted-logo.ico"; Comment: "{cm:ShortcutComment}"; AppUserModelID: "{#AppUserModelId}"; Flags: uninsneveruninstall; Check: CommitOk
Name: "{autodesktop}\Rooted"; Filename: "{app}\{#AppExe}"; WorkingDir: "{app}"; \
  IconFilename: "{app}\rooted-logo.ico"; Comment: "{cm:ShortcutComment}"; AppUserModelID: "{#AppUserModelId}"; Tasks: desktopicon; Flags: uninsneveruninstall; Check: CommitOk

[Registry]
; Our own key (install identity; the browser reads Setup once on first run).
Root: HKA; Subkey: "Software\Rooted"; Flags: uninsdeletekeyifempty; Check: CommitOk
Root: HKA; Subkey: "Software\Rooted\Install"; Flags: uninsdeletekey; Check: CommitOk
Root: HKA; Subkey: "Software\Rooted\Install"; ValueType: string; ValueName: "InstallDir"; ValueData: "{app}"; Check: CommitOk
Root: HKA; Subkey: "Software\Rooted\Install"; ValueType: string; ValueName: "Version"; ValueData: "{#AppVersion}"; Check: CommitOk
; App Paths: «Выполнить → rooted», and other browsers' importers find our icon.
Root: HKA; Subkey: "Software\Microsoft\Windows\CurrentVersion\App Paths\{#AppExe}"; ValueType: string; ValueName: ""; ValueData: "{app}\{#AppExe}"; Flags: uninsdeletekey; Check: CommitOk
Root: HKA; Subkey: "Software\Microsoft\Windows\CurrentVersion\App Paths\{#AppExe}"; ValueType: string; ValueName: "Path"; ValueData: "{app}"; Check: CommitOk

; ---- Browser registration (INSTALLER-PLAN §7.3). Windows does not allow
; switching the default browser silently (UserChoice is hash-protected and
; never touched here): we register ROOTED and open «Default apps» on its page.
Root: HKA; Subkey: "{#ClientKey}"; ValueType: string; ValueName: ""; ValueData: "{#AppName}"; Tasks: browser; Flags: uninsdeletekey; Check: CommitOk
Root: HKA; Subkey: "{#ClientKey}\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{app}\rooted-logo.ico,0"; Tasks: browser; Check: CommitOk
Root: HKA; Subkey: "{#ClientKey}\shell\open\command"; ValueType: string; ValueName: ""; ValueData: """{app}\{#AppExe}"""; Tasks: browser; Check: CommitOk
Root: HKA; Subkey: "{#ClientKey}\Capabilities"; ValueType: string; ValueName: "ApplicationName"; ValueData: "{#AppName}"; Tasks: browser; Check: CommitOk
Root: HKA; Subkey: "{#ClientKey}\Capabilities"; ValueType: string; ValueName: "ApplicationDescription"; ValueData: "{cm:AppDescription}"; Tasks: browser; Check: CommitOk
Root: HKA; Subkey: "{#ClientKey}\Capabilities"; ValueType: string; ValueName: "ApplicationIcon"; ValueData: "{app}\rooted-logo.ico,0"; Tasks: browser; Check: CommitOk
Root: HKA; Subkey: "{#ClientKey}\Capabilities\StartMenu"; ValueType: string; ValueName: "StartMenuInternet"; ValueData: "Rooted"; Tasks: browser; Check: CommitOk
Root: HKA; Subkey: "{#ClientKey}\Capabilities\URLAssociations"; ValueType: string; ValueName: "http"; ValueData: "{#ProgIdUrl}"; Tasks: browser; Check: CommitOk
Root: HKA; Subkey: "{#ClientKey}\Capabilities\URLAssociations"; ValueType: string; ValueName: "https"; ValueData: "{#ProgIdUrl}"; Tasks: browser; Check: CommitOk
#define Assoc(Ext) \
  "Root: HKA; Subkey: """ + ClientKey + "\Capabilities\FileAssociations""; ValueType: string; ValueName: """ + Ext + """; ValueData: """ + ProgIdHtml + """; Tasks: browser; Check: CommitOk" + NewLine + \
  "Root: HKA; Subkey: ""Software\Classes\" + Ext + "\OpenWithProgids""; ValueType: string; ValueName: """ + ProgIdHtml + """; ValueData: """"; Tasks: browser; Flags: uninsdeletevalue; Check: CommitOk" + NewLine
#emit Assoc(".htm")
#emit Assoc(".html")
#emit Assoc(".shtml")
#emit Assoc(".xht")
#emit Assoc(".xhtml")
#emit Assoc(".pdf")
#emit Assoc(".svg")
#emit Assoc(".webp")
; Value name = ROOTED_REGISTERED_APP_NAME (ms-settings:defaultapps?registeredAppUser=).
Root: HKA; Subkey: "Software\RegisteredApplications"; ValueType: string; ValueName: "{#RegisteredAppName}"; ValueData: "{#ClientKey}\Capabilities"; Tasks: browser; Flags: uninsdeletevalue; Check: CommitOk
; ProgIDs: `rooted.exe -- "%1"` (installer_integration.cc turns a local path into file:///).
#define ProgId(Id, Desc, IsUrl) \
  "Root: HKA; Subkey: ""Software\Classes\" + Id + """; ValueType: string; ValueName: """"; ValueData: """ + Desc + """; Tasks: browser; Flags: uninsdeletekey; Check: CommitOk" + NewLine + \
  (IsUrl ? "Root: HKA; Subkey: ""Software\Classes\" + Id + """; ValueType: string; ValueName: ""URL Protocol""; ValueData: """"; Tasks: browser; Check: CommitOk" + NewLine : "") + \
  "Root: HKA; Subkey: ""Software\Classes\" + Id + """; ValueType: string; ValueName: ""AppUserModelID""; ValueData: """ + AppUserModelId + """; Tasks: browser; Check: CommitOk" + NewLine + \
  "Root: HKA; Subkey: ""Software\Classes\" + Id + "\Application""; ValueType: string; ValueName: ""ApplicationName""; ValueData: """ + AppName + """; Tasks: browser; Check: CommitOk" + NewLine + \
  "Root: HKA; Subkey: ""Software\Classes\" + Id + "\Application""; ValueType: string; ValueName: ""ApplicationIcon""; ValueData: ""{app}\rooted-logo.ico,0""; Tasks: browser; Check: CommitOk" + NewLine + \
  "Root: HKA; Subkey: ""Software\Classes\" + Id + "\Application""; ValueType: string; ValueName: ""AppUserModelID""; ValueData: """ + AppUserModelId + """; Tasks: browser; Check: CommitOk" + NewLine + \
  "Root: HKA; Subkey: ""Software\Classes\" + Id + "\DefaultIcon""; ValueType: string; ValueName: """"; ValueData: ""{app}\rooted-logo.ico,0""; Tasks: browser; Check: CommitOk" + NewLine + \
  "Root: HKA; Subkey: ""Software\Classes\" + Id + "\shell\open\command""; ValueType: string; ValueName: """"; ValueData: """"""{app}\" + AppExe + """"" -- """"%1""""""; Tasks: browser; Check: CommitOk" + NewLine
#emit ProgId(ProgIdHtml, "ROOTED HTML Document", 0)
#emit ProgId(ProgIdUrl, "ROOTED URL", 1)

[Run]
Filename: "{app}\{#AppExe}"; Description: "{cm:LaunchRooted}"; Flags: nowait postinstall skipifsilent runasoriginaluser; Check: CommitOk
Filename: "ms-settings:defaultapps?registeredAppUser={#RegisteredAppName}"; Description: "{cm:OpenDefaultsNow}"; \
  Tasks: browser\defaults; Flags: shellexec nowait postinstall skipifsilent runasoriginaluser; Check: CommitOk

[UninstallDelete]
Type: dirifempty; Name: "{app}\installer"
Type: dirifempty; Name: "{app}"

[Code]
const
  AppIdGuid = '{#AppIdGuid}';
  AppVersionStr = '{#AppVersion}';
  ProfileSchema = {#ProfileSchema};
  ClientKey = '{#ClientKey}';
  ProgIdHtml = '{#ProgIdHtml}';
  ProgIdUrl = '{#ProgIdUrl}';
  RegisteredAppName = '{#RegisteredAppName}';
  PendingName = '{#PendingDir}';
  BackupName = '.rooted-backup';
  AppExeName = '{#AppExe}';
  AssocExts = '.htm,.html,.shtml,.xht,.xhtml,.pdf,.svg,.webp';

#include "code\common.pas"
#include "code\paths.pas"
#include "code\processes.pas"
#include "code\manifest.pas"
#include "code\profile.pas"
#include "code\integration.pas"
#include "code\setup.pas"
#include "code\uninstall.pas"
