{ Setup side: install modes (INSTALLER-PLAN §3), pages (§4, §7), checks before
  copying (§8.1–8.4), the atomic commit and the first-run handoff. }

const
  ikFresh = 0;      { no record of an installation }
  ikUpgrade = 1;    { older version installed }
  ikSame = 2;       { same version: Repair / Modify / Uninstall }
  ikDowngrade = 3;  { newer version installed: explicit only }
  maRepair = 0;
  maModify = 1;
  maUninstall = 2;

var
  InstallKind: Integer;
  PrevDir, PrevVersion: String;
  BrokenRecord: Boolean;        { record exists, rooted.exe does not }
  OtherModeDir: String;         { installed in the other mode (HKCU vs HKLM) }
  ProfileFound: Boolean;
  ProfileNewer: Boolean;        { schema newer than this build understands }
  ProfileBackupName: String;
  CustomizeCheck: TNewCheckBox;
  MaintenancePage: TInputOptionWizardPage;
  ProfilePage: TInputOptionWizardPage;
  ImportPage: TInputOptionWizardPage;
  ImportIds: TArrayOfString;
  QuitWithoutPrompt: Boolean;
  CommitDone: Boolean;
  CommitFailed: Boolean;
  CommitError: String;
  AppDirUsed: String;
  WasRunning: Boolean;
  RepairDiffers: Integer;

function IsUpdateMode: Boolean;
begin
  Result := HasParam('/UPDATE');
end;

function Maintenance: Boolean;
begin
  Result := InstallKind = ikSame;
end;

function MaintenanceAction: Integer;
begin
  Result := -1;
  if Maintenance and (MaintenancePage <> nil) then Result := MaintenancePage.SelectedValueIndex;
end;

{ Fresh profile ⇒ the browser offers the import on first run. }
function ProfileWillBeClean: Boolean;
begin
  Result := (not ProfileFound) or ((ProfilePage <> nil) and (ProfilePage.SelectedValueIndex = 1));
end;

function ReadRecord(Root: Integer; var Dir, Version: String): Boolean;
begin
  Dir := '';
  Version := '';
  Result := RegQueryStringValue(Root, UninstallKey, 'Inno Setup: App Path', Dir);
  if Result then RegQueryStringValue(Root, UninstallKey, 'DisplayVersion', Version);
end;

function InitializeSetup: Boolean;
var
  OtherRoot: Integer;
  OtherVer: String;
  Cmp: Integer;
begin
  Result := True;
  InstallKind := ikFresh;
  if ReadRecord(HKA, PrevDir, PrevVersion) then
  begin
    Cmp := CompareVersions(PrevVersion, AppVersionStr);
    if Cmp < 0 then InstallKind := ikUpgrade
    else if Cmp = 0 then InstallKind := ikSame
    else InstallKind := ikDowngrade;
    BrokenRecord := not FileExists(AddBackslash(PrevDir) + AppExeName);
    Log(Format('installed: %s in %s (kind %d, broken %d)', [PrevVersion, PrevDir, InstallKind, Ord(BrokenRecord)]));
  end;
  if IsAdminInstallMode then OtherRoot := HKCU else OtherRoot := HKLM;
  if ReadRecord(OtherRoot, OtherModeDir, OtherVer) then
    Log('also installed in the other mode: ' + OtherModeDir)
  else
    OtherModeDir := '';

  if IsUpdateMode and (InstallKind = ikFresh) then
  begin
    Log('/UPDATE: ROOTED is not installed in this mode, nothing to update');
    Result := False;
    Exit;
  end;

  if InstallKind = ikDowngrade then
  begin
    if WizardSilent then
    begin
      if not HasParam('/ALLOWDOWNGRADE') then
      begin
        Log('newer version installed; pass /ALLOWDOWNGRADE to replace it');
        Result := False;
        Exit;
      end;
    end
    else if SuppressibleMsgBox(FmtMessage(CustomMessage('DowngradeWarn'), [PrevVersion, AppVersionStr]),
      mbError, MB_YESNO or MB_DEFBUTTON2, IDNO) <> IDYES then
    begin
      Result := False;
      Exit;
    end;
  end;

  if (InstallKind = ikFresh) and (OtherModeDir <> '') and not WizardSilent then
    SuppressibleMsgBox(FmtMessage(CustomMessage('OtherModeInstalled'), [OtherModeDir]), mbInformation, MB_OK, IDOK);

  ProfileFound := ProfileExists;
  ProfileNewer := ProfileFound and (ProfileSchemaOnDisk > ProfileSchema);
  if ProfileFound then
    Log(Format('profile found: %s (schema %d, last version %s)', [ProfileDir, ProfileSchemaOnDisk, ProfileLastVersion]));
end;

procedure InitializeWizard;
var
  I, Def: Integer;
  Wanted, DefId, Prompt: String;
begin
  { Welcome text per mode. }
  if InstallKind = ikUpgrade then
    WizardForm.WelcomeLabel2.Caption := FmtMessage(CustomMessage('WelcomeUpgrade'), [PrevVersion, AppVersionStr])
  else if InstallKind = ikSame then
    WizardForm.WelcomeLabel2.Caption := FmtMessage(CustomMessage('WelcomeSame'), [AppVersionStr])
  else if InstallKind = ikDowngrade then
    WizardForm.WelcomeLabel2.Caption := FmtMessage(CustomMessage('WelcomeDowngrade'), [PrevVersion, AppVersionStr])
  else
    WizardForm.WelcomeLabel2.Caption := CustomMessage('WelcomeFresh');

  CustomizeCheck := TNewCheckBox.Create(WizardForm);
  CustomizeCheck.Parent := WizardForm.WelcomePage;
  CustomizeCheck.Left := WizardForm.WelcomeLabel2.Left;
  CustomizeCheck.Width := WizardForm.WelcomeLabel2.Width;
  CustomizeCheck.Height := ScaleY(20);
  CustomizeCheck.Top := WizardForm.WelcomePage.Height - CustomizeCheck.Height - ScaleY(16);
  CustomizeCheck.Caption := CustomMessage('Customize');
  CustomizeCheck.Visible := not Maintenance;

  MaintenancePage := CreateInputOptionPage(wpWelcome, CustomMessage('MaintTitle'),
    FmtMessage(CustomMessage('MaintSubtitle'), [AppVersionStr]), CustomMessage('MaintPrompt'), True, False);
  MaintenancePage.Add(CustomMessage('MaintRepair'));
  MaintenancePage.Add(CustomMessage('MaintModify'));
  MaintenancePage.Add(CustomMessage('MaintUninstall'));
  MaintenancePage.SelectedValueIndex := maRepair;
  if BrokenRecord then MaintenancePage.SubCaptionLabel.Caption := CustomMessage('MaintBroken');

  { The whole prompt is passed at creation so the option list is laid out below it. }
  Prompt := FmtMessage(CustomMessage('ProfilePrompt'), [ProfileDir]);
  if ProfileNewer then
    Prompt := Prompt + #13#10#13#10 + FmtMessage(CustomMessage('ProfileNewer'), [ProfileLastVersion]);
  Prompt := Prompt + #13#10#13#10 + CustomMessage('DpapiHint');
  ProfilePage := CreateInputOptionPage(MaintenancePage.ID, CustomMessage('ProfileTitle'),
    CustomMessage('ProfileSubtitle'), Prompt, True, False);
  ProfilePage.Add(CustomMessage('ProfileContinue'));
  ProfilePage.Add(CustomMessage('ProfileClean'));
  if ProfileNewer then
    ProfilePage.SelectedValueIndex := 1
  else
    ProfilePage.SelectedValueIndex := 0;
  Wanted := Lowercase(ParamValue('/PROFILE'));
  if Wanted = 'clean' then ProfilePage.SelectedValueIndex := 1
  else if Wanted = 'reuse' then ProfilePage.SelectedValueIndex := 0;

  ImportPage := CreateInputOptionPage(ProfilePage.ID, CustomMessage('ImportTitle'),
    CustomMessage('ImportSubtitle'), CustomMessage('ImportPrompt'), True, False);
  ImportIds := DetectBrowsers;
  DefId := DefaultBrowserId;
  Def := GetArrayLength(ImportIds);  { «don't import» }
  for I := 0 to GetArrayLength(ImportIds) - 1 do
  begin
    ImportPage.Add(BrowserTitle(ImportIds[I]));
    if ImportIds[I] = DefId then Def := I;
  end;
  if (Def = GetArrayLength(ImportIds)) and (GetArrayLength(ImportIds) > 0) then Def := 0;
  ImportPage.Add(CustomMessage('ImportNone'));
  Wanted := Lowercase(ParamValue('/IMPORT'));
  if Wanted = 'none' then Def := GetArrayLength(ImportIds)
  else if Wanted <> '' then
    for I := 0 to GetArrayLength(ImportIds) - 1 do
      if ImportIds[I] = Wanted then Def := I;
  ImportPage.SelectedValueIndex := Def;
end;

function SelectedImportId: String;
begin
  Result := '';
  if (ImportPage <> nil) and (ImportPage.SelectedValueIndex >= 0) and
     (ImportPage.SelectedValueIndex < GetArrayLength(ImportIds)) then
    Result := ImportIds[ImportPage.SelectedValueIndex];
end;

function ShouldSkipPage(PageID: Integer): Boolean;
var
  Custom: Boolean;
begin
  Result := False;
  Custom := (CustomizeCheck <> nil) and CustomizeCheck.Checked;
  if PageID = MaintenancePage.ID then
    Result := not Maintenance
  else if PageID = ProfilePage.ID then
    Result := (InstallKind <> ikFresh) or not ProfileFound
  else if PageID = ImportPage.ID then
    Result := (InstallKind <> ikFresh) or not ProfileWillBeClean or (GetArrayLength(ImportIds) = 0)
  else if PageID = wpSelectDir then
    Result := (InstallKind <> ikFresh) or not Custom
  else if PageID = wpSelectTasks then
  begin
    if Maintenance then Result := MaintenanceAction <> maModify
    else Result := not Custom;
  end;
end;

{ Uninstall chosen on the maintenance page. }
function StartUninstall: Boolean;
var
  Unins: String;
  Code: Integer;
begin
  Result := False;
  Unins := '';
  RegQueryStringValue(HKA, UninstallKey, 'UninstallString', Unins);
  Unins := RemoveQuotes(Unins);
  if (Unins <> '') and FileExists(Unins) then
  begin
    Result := Exec(Unins, '', '', SW_SHOWNORMAL, ewNoWait, Code);
    if not Result then SuppressibleMsgBox(SysErrorMessage(Code), mbError, MB_OK, IDOK);
    Exit;
  end;
  { Broken record without an uninstaller: only registry and shortcuts. }
  if SuppressibleMsgBox(CustomMessage('BrokenCleanupAsk'), mbConfirmation, MB_YESNO, IDNO) <> IDYES then Exit;
  RemoveOurShortcuts(AddBackslash(PrevDir) + AppExeName, False);
  RemoveInstallRegistration(False);
  SuppressibleMsgBox(CustomMessage('BrokenCleanupDone'), mbInformation, MB_OK, IDOK);
  Result := True;
end;

function NextButtonClick(CurPageID: Integer): Boolean;
var
  Dir, Before, Reason: String;
begin
  Result := True;
  if (CurPageID = MaintenancePage.ID) and (MaintenanceAction = maUninstall) then
  begin
    Result := False;
    if StartUninstall then
    begin
      QuitWithoutPrompt := True;
      WizardForm.Close;
    end;
  end
  else if CurPageID = wpSelectDir then
  begin
    Dir := WizardForm.DirEdit.Text;
    Before := NormPath(Dir);
    Reason := CheckInstallDir(Dir, True);
    if Reason <> '' then
    begin
      SuppressibleMsgBox(DirReasonText(Reason), mbError, MB_OK, IDOK);
      Result := False;
    end
    else if PathKey(Dir) <> PathKey(Before) then
    begin
      WizardForm.DirEdit.Text := Dir;
      if not WizardSilent then
        SuppressibleMsgBox(FmtMessage(CustomMessage('DirAdjusted'), [Before, Dir]), mbInformation, MB_OK, IDOK);
    end;
  end;
end;

procedure CancelButtonClick(CurPageID: Integer; var Cancel, Confirm: Boolean);
begin
  if QuitWithoutPrompt then Confirm := False;
end;

function UpdateReadyMemo(Space, NewLine, MemoUserInfoInfo, MemoDirInfo, MemoTypeInfo,
  MemoComponentsInfo, MemoGroupInfo, MemoTasksInfo: String): String;
begin
  Result := '';
  if Maintenance then
  begin
    if MaintenanceAction = maRepair then Result := CustomMessage('MaintRepair') + NewLine + NewLine
    else Result := CustomMessage('MaintModify') + NewLine + NewLine;
  end
  else if InstallKind = ikUpgrade then
    Result := FmtMessage(CustomMessage('ReadyUpgrade'), [PrevVersion, AppVersionStr]) + NewLine + NewLine;
  Result := Result + MemoDirInfo + NewLine;
  if MemoTasksInfo <> '' then Result := Result + NewLine + MemoTasksInfo + NewLine;
  if InstallKind = ikFresh then
  begin
    Result := Result + NewLine + CustomMessage('ReadyData') + NewLine + Space;
    if not ProfileFound then Result := Result + CustomMessage('ReadyDataNew')
    else if ProfileWillBeClean then Result := Result + CustomMessage('ReadyDataClean')
    else Result := Result + FmtMessage(CustomMessage('ReadyDataReuse'), [ProfileDir]);
    if ProfileWillBeClean and (SelectedImportId <> '') then
      Result := Result + NewLine + Space + FmtMessage(CustomMessage('ReadyImport'), [BrowserTitle(SelectedImportId)]);
    Result := Result + NewLine;
  end;
end;

{ Removes a leftover pending/backup folder of an interrupted run. }
procedure ClearWorkDir(const Dir: String);
begin
  if DirExists(Dir) and not IsReparse(Dir) and IsWithin(Dir, AppDirUsed) then
  begin
    Log('removing leftover ' + Dir);
    DeleteTreeNoFollow(Dir, False);
  end;
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  Dir, Reason: String;
begin
  Result := '';
  Dir := WizardDirValue;
  if InstallKind = ikFresh then
  begin
    { Silent installs (/DIR=) never saw the folder page: same rules here. }
    Reason := CheckInstallDir(Dir, True);
    if Reason <> '' then begin Result := DirReasonText(Reason) + #13#10 + Dir; Exit; end;
    if PathKey(Dir) <> PathKey(WizardDirValue) then
    begin
      Log('install folder adjusted: ' + WizardDirValue + ' -> ' + Dir);
      WizardForm.DirEdit.Text := Dir;
    end;
  end
  else
  begin
    { An installed copy is updated/repaired in place; /DIR= elsewhere would
      leave two half-registered copies. }
    if PathKey(Dir) <> PathKey(PrevDir) then
    begin
      Result := FmtMessage(CustomMessage('InstalledElsewhere'), [PrevDir, Dir]);
      Log('refused: already installed in ' + PrevDir);
      Exit;
    end;
    if IsReparse(Dir) then
    begin
      Result := DirReasonText('reparse_point') + #13#10 + Dir;
      Exit;
    end;
  end;
  AppDirUsed := Dir;
  Log('install folder: ' + Dir);

  WasRunning := GetArrayLength(OurProcesses(Dir)) > 0;
  if not EnsureClosed(Dir, not WizardSilent) then
  begin
    Result := CustomMessage('CloseRootedFailed');
    Exit;
  end;

  if (InstallKind = ikFresh) and ProfileFound and ProfileWillBeClean then
  begin
    if not BackupProfile(ProfileBackupName) then
    begin
      Result := FmtMessage(CustomMessage('ProfileBackupFailed'), [ProfileDir]);
      Exit;
    end;
  end;
end;

procedure MoveOrFail(const Src, Dst: String);
begin
  ForceDirectories(ExtractFileDir(Dst));
  if not RenameFile(Src, Dst) then
    RaiseException(FmtMessage(CustomMessage('CommitMoveFailed'), [Src, Dst]));
end;

{ AfterInstall of the last [Files] entry. All new files are already in
  <app>\.rooted-pending; swap them in, keeping the old ones in .rooted-backup
  until everything succeeded (§8.4). Any failure restores the old version.
  Inno does not abort on an exception in AfterInstall, so the caller turns a
  failure into CommitFailed: every [Icons]/[Registry]/[Run] entry has
  Check: CommitOk, ssPostInstall undoes the uninstall record, exit code 9. }
procedure DoCommit;
var
  App, Pending, Backup, Rel, Dst, Src, Id: String;
  M, NewM, OldM: TManifest;
  I, Moved: Integer;
  HadOld: array of Boolean;
  Dirs: TStringList;
  OldOk: Boolean;
begin
  App := ExpandConstant('{app}');
  Pending := AddBackslash(App) + PendingName;
  Backup := AddBackslash(App) + BackupName;
  if not LoadManifest(ExpandConstant('{tmp}\install-manifest.txt'), M) or (M.Count = 0) then
    RaiseException(CustomMessage('CommitMissingManifest'));

  NewM.Count := 0;
  SetArrayLength(NewM.Paths, M.Count);
  SetArrayLength(NewM.Hashes, M.Count);
  SetArrayLength(NewM.Sizes, M.Count);
  for I := 0 to M.Count - 1 do
    if EntrySelected(M.Paths[I]) then
    begin
      NewM.Paths[NewM.Count] := M.Paths[I];
      NewM.Hashes[NewM.Count] := M.Hashes[I];
      NewM.Sizes[NewM.Count] := M.Sizes[I];
      NewM.Count := NewM.Count + 1;
    end;
  SetArrayLength(NewM.Paths, NewM.Count);
  SetArrayLength(NewM.Hashes, NewM.Count);
  SetArrayLength(NewM.Sizes, NewM.Count);

  { Verify the extracted set before touching the working installation. }
  for I := 0 to NewM.Count - 1 do
  begin
    Src := AddBackslash(Pending) + NewM.Paths[I];
    if not FileExists(Src) then RaiseException(FmtMessage(CustomMessage('CommitMissingFile'), [NewM.Paths[I]]));
  end;

  OldOk := FileExists(AddBackslash(App) + 'installer\install-manifest.txt') and MarkerMatches(App);
  if OldOk then LoadManifest(AddBackslash(App) + 'installer\install-manifest.txt', OldM)
  else OldM.Count := 0;

  { Repair: count damaged/changed files (SHA-256 against the manifest). }
  RepairDiffers := 0;
  if MaintenanceAction = maRepair then
    for I := 0 to NewM.Count - 1 do
    begin
      Dst := AddBackslash(App) + NewM.Paths[I];
      if not FileExists(Dst) then RepairDiffers := RepairDiffers + 1
      else if Lowercase(GetSHA256OfFile(Dst)) <> NewM.Hashes[I] then
      begin
        RepairDiffers := RepairDiffers + 1;
        Log('repair: damaged ' + NewM.Paths[I]);
      end;
    end;

  ClearWorkDir(Backup);
  SetArrayLength(HadOld, NewM.Count);
  Moved := 0;
  try
    for I := 0 to NewM.Count - 1 do
    begin
      Rel := NewM.Paths[I];
      Dst := AddBackslash(App) + Rel;
      if IsReparse(ExtractFileDir(Dst)) or IsReparse(Dst) then
        RaiseException(FmtMessage(CustomMessage('CommitLink'), [Rel]));
      HadOld[I] := FileExists(Dst);
      if HadOld[I] then MoveOrFail(Dst, AddBackslash(Backup) + Rel);
      Moved := I + 1;
      MoveOrFail(AddBackslash(Pending) + Rel, Dst);
    end;
  except
    Log('commit failed: ' + GetExceptionMessage + ' — rolling back');
    for I := Moved - 1 downto 0 do
    begin
      Rel := NewM.Paths[I];
      Dst := AddBackslash(App) + Rel;
      if FileExists(Dst) and not FileExists(AddBackslash(Pending) + Rel) then
        RenameFile(Dst, AddBackslash(Pending) + Rel);
      if HadOld[I] then RenameFile(AddBackslash(Backup) + Rel, Dst);
    end;
    { Only empty folders go; a file that could not be restored stays in
      .rooted-backup (logged) rather than being lost. }
    RemoveEmptyTree(Backup);
    if DirExists(Backup) then Log('WARNING: some old files remain in ' + Backup);
    RaiseException(GetExceptionMessage);
  end;
  CommitDone := True;

  { Old version's files that are no longer part of the set (removed in this
    version, or a component switched off in «Modify»). }
  Dirs := TStringList.Create;
  try
    for I := 0 to OldM.Count - 1 do
      if not ManifestHas(NewM, OldM.Paths[I]) then
        RemoveEntry(App, OldM.Paths[I], False, Dirs);
    RemoveEmptyDirs(Dirs, False);
  finally
    Dirs.Free;
  end;
  ClearWorkDir(Backup);
  ClearWorkDir(Pending);

  ForceDirectories(AddBackslash(App) + 'installer');
  if not SaveManifest(AddBackslash(App) + 'installer\install-manifest.txt', NewM) then
    if not SaveManifest(AddBackslash(App) + 'installer\install-manifest.txt', NewM) then
      Log('CRITICAL: cannot write install manifest — uninstall will keep program files');
  Id := '';
  if OldOk then Id := MarkerValue(App, 'install');
  if Id = '' then Id := NewInstallId;
  WriteMarker(App, Id);
  RegWriteStringValue(HKA, 'Software\Rooted\Install', 'InstallGuid', Id);
  Log(Format('committed %d files (repair: %d differed)', [NewM.Count, RepairDiffers]));
end;

procedure CommitPendingFiles;
begin
  try
    DoCommit;
  except
    CommitFailed := True;
    CommitError := GetExceptionMessage;
    Log('install aborted: ' + CommitError);
    SuppressibleMsgBox(FmtMessage(CustomMessage('CommitFailed'), [CommitError]), mbCriticalError, MB_OK, IDOK);
  end;
end;

function CommitOk: Boolean;
begin
  Result := not CommitFailed;
end;

function GetCustomSetupExitCode: Integer;
begin
  Result := 0;
  if CommitFailed then Result := 9;
end;

{ After a failed commit nothing of this run may stay registered. }
procedure UndoFailedRun;
var
  App: String;
begin
  App := ExpandConstant('{app}');
  if InstallKind = ikFresh then
  begin
    RegDeleteKeyIncludingSubkeys(HKA, UninstallKey);
    DeleteFile(App + '\installer\unins000.exe');
    DeleteFile(App + '\installer\unins000.dat');
    RemoveDir(App + '\installer');
  end
  else
  begin
    RegWriteStringValue(HKA, UninstallKey, 'DisplayVersion', PrevVersion);
    RegWriteStringValue(HKA, UninstallKey, 'DisplayName', '{#AppName}');
  end;
  WizardForm.FinishedHeadingLabel.Caption := SetupMessage(msgErrorTitle);
  WizardForm.FinishedLabel.Caption := FmtMessage(CustomMessage('CommitFailed'), [CommitError]);
end;

procedure WriteHandoff;
var
  Key: String;
begin
  Key := 'Software\Rooted\Setup';
  RegWriteDWordValue(HKCU, Key, 'Pending', 1);
  if ProfileWillBeClean then
  begin
    RegWriteDWordValue(HKCU, Key, 'ProfileReused', 0);
    RegWriteStringValue(HKCU, Key, 'ImportFrom', SelectedImportId);
    if WizardIsTaskSelected('transferext') then RegWriteDWordValue(HKCU, Key, 'TransferExtension', 1)
    else RegWriteDWordValue(HKCU, Key, 'TransferExtension', 0);
  end
  else
  begin
    RegWriteDWordValue(HKCU, Key, 'ProfileReused', 1);
    RegWriteDWordValue(HKCU, Key, 'TransferExtension', 0);
  end;
  Log('first-run handoff written');
end;

{ «Prepare MCP servers now»: fill the npx cache of the profile. No network —
  the step just fails quietly. }
procedure PrefetchMcp;
var
  App, Npm, Cache, Cmd, Done: String;
  Pkgs: TArrayOfString;
  I, Code: Integer;
  Started: DWORD;
begin
  App := ExpandConstant('{app}');
  Npm := App + '\runtime\node\npm.cmd';
  if not FileExists(Npm) then Exit;
  if not LoadStringsFromFile(App + '\installer\mcp-packages.txt', Pkgs) then Exit;
  Cache := ProfileDir + '\mcp\npm-cache';
  ForceDirectories(Cache);
  for I := 0 to GetArrayLength(Pkgs) - 1 do
  begin
    if Trim(Pkgs[I]) = '' then Continue;
    WizardForm.StatusLabel.Caption := FmtMessage(CustomMessage('PrefetchStatus'), [Trim(Pkgs[I])]);
    { The wizard keeps pumping messages while npm runs (window stays movable):
      the command writes a marker file when it ends, we poll for it. }
    Done := Cache + '\.rooted-prefetch-' + IntToStr(I) + '.done';
    DeleteFile(Done);
    Cmd := '/d /s /c "set "PATH=' + App + '\runtime\node;%PATH%" && set "npm_config_cache=' + Cache +
      '" && "' + Npm + '" exec --yes --package=' + Trim(Pkgs[I]) +
      ' --fetch-timeout=30000 --fetch-retries=1 -- node -e 0 & type nul > "' + Done + '""';
    if ExecAsOriginalUser(ExpandConstant('{cmd}'), Cmd, App, SW_HIDE, ewNoWait, Code) then
    begin
      Started := GetTickCount;
      while (not FileExists(Done)) and (GetTickCount - Started < 180000) do
      begin
        PumpMessages;
        Sleep(50);
      end;
      if FileExists(Done) then
        Log(Format('MCP prefetch %s: finished', [Trim(Pkgs[I])]))
      else
        Log(Format('MCP prefetch %s: timeout, continuing', [Trim(Pkgs[I])]));
      DeleteFile(Done);
    end
    else
      Log('MCP prefetch could not start');
  end;
end;

procedure CurStepChanged(CurStep: TSetupStep);
var
  App, SetupCopy, Exe: String;
  Code: Integer;
begin
  if CurStep = ssInstall then
  begin
    AppDirUsed := ExpandConstant('{app}');
    ClearWorkDir(AddBackslash(AppDirUsed) + PendingName);
  end
  else if (CurStep = ssPostInstall) and CommitFailed then
    UndoFailedRun
  else if CurStep = ssPostInstall then
  begin
    App := ExpandConstant('{app}');
    Exe := AddBackslash(App) + AppExeName;
    { Copy of this installer: «Modify» in Apps & features opens it. }
    SetupCopy := App + '\installer\RootedSetup.exe';
    if PathKey(ExpandConstant('{srcexe}')) <> PathKey(SetupCopy) then
      if not CopyFile(ExpandConstant('{srcexe}'), SetupCopy, False) then Log('cannot copy installer to ' + SetupCopy);
    if FileExists(SetupCopy) then
    begin
      RegWriteStringValue(HKA, UninstallKey, 'ModifyPath', '"' + SetupCopy + '"');
      RegWriteDWordValue(HKA, UninstallKey, 'NoModify', 0);
      RegWriteDWordValue(HKA, UninstallKey, 'NoRepair', 0);
    end;
    { «Modify» with a task switched off: Inno itself never undoes a task. }
    if not WizardIsTaskSelected('desktopicon') then RemoveDesktopShortcut(Exe);
    if not WizardIsTaskSelected('browser') then RemoveBrowserRegistration(False);
    if InstallKind = ikFresh then WriteHandoff;
    if WizardIsTaskSelected('mcpnode\prefetch') then PrefetchMcp;
    if IsUpdateMode and WasRunning then
      ExecAsOriginalUser(Exe, '', App, SW_SHOWNORMAL, ewNoWait, Code);
  end;
end;

procedure DeinitializeSetup;
begin
  { Cancelled or failed before/while committing: the pending copy is ours. }
  if (AppDirUsed <> '') and not CommitDone then
  begin
    ClearWorkDir(AddBackslash(AppDirUsed) + PendingName);
    if DirExists(AppDirUsed) and DirIsEmpty(AppDirUsed) and not IsReparse(AppDirUsed) then RemoveDir(AppDirUsed);
  end;
end;
