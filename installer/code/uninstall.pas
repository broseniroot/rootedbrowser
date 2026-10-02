{ Uninstall (INSTALLER-PLAN §4, §8.5–8.13): only manifest files, only our
  shortcuts and registry, user data kept unless explicitly deleted.
  Journal: %TEMP%\RootedUninstall-YYYYMMDD-HHNNSS.log. /DRYRUN only lists. }

var
  UnDryRun: Boolean;
  UnDeleteData: Boolean;
  UnApp: String;

procedure OpenExportClick(Sender: TObject);
var
  Code: Integer;
begin
  { The browser exports bookmarks/passwords itself (Settings). }
  Exec(AddBackslash(UnApp) + AppExeName, '', UnApp, SW_SHOWNORMAL, ewNoWait, Code);
end;

var
  DataKeep, DataDelete: TNewRadioButton;
  DataConfirm: TNewCheckBox;
  DataOk: TNewButton;

procedure DataChoiceChanged(Sender: TObject);
begin
  DataConfirm.Enabled := DataDelete.Checked;
  if not DataDelete.Checked then DataConfirm.Checked := False;
  DataOk.Enabled := DataKeep.Checked or DataConfirm.Checked;
end;

{ §4 page: keep (default) / delete with size, contents, export and a second
  confirmation. Returns False when the user cancelled the uninstall. }
function AskDataChoice: Boolean;
var
  Form: TSetupForm;
  Title, Info: TNewStaticText;
  ExportBtn, CancelBtn: TNewButton;
  W, Y: Integer;
begin
  Form := CreateCustomForm(ScaleX(500), ScaleY(330), False, False);
  try
    Form.Caption := FmtMessage(CustomMessage('UnTitle'), ['{#AppName}']);
    W := Form.ClientWidth - ScaleX(32);
    Title := TNewStaticText.Create(Form);
    Title.Parent := Form;
    Title.Left := ScaleX(16); Title.Top := ScaleY(14); Title.Width := W;
    Title.AutoSize := False; Title.WordWrap := True; Title.Height := ScaleY(34);
    Title.Caption := CustomMessage('UnDataPrompt');

    Y := ScaleY(52);
    DataKeep := TNewRadioButton.Create(Form);
    DataKeep.Parent := Form;
    DataKeep.Left := ScaleX(16); DataKeep.Top := Y; DataKeep.Width := W; DataKeep.Height := ScaleY(20);
    DataKeep.Caption := CustomMessage('UnKeep');
    DataKeep.Checked := True;
    DataKeep.OnClick := @DataChoiceChanged;

    DataDelete := TNewRadioButton.Create(Form);
    DataDelete.Parent := Form;
    DataDelete.Left := ScaleX(16); DataDelete.Top := Y + ScaleY(26); DataDelete.Width := W; DataDelete.Height := ScaleY(20);
    DataDelete.Caption := CustomMessage('UnDelete');
    DataDelete.OnClick := @DataChoiceChanged;

    Info := TNewStaticText.Create(Form);
    Info.Parent := Form;
    Info.Left := ScaleX(36); Info.Top := Y + ScaleY(52); Info.Width := W - ScaleX(20);
    Info.AutoSize := False; Info.WordWrap := True; Info.Height := ScaleY(110);
    Info.Caption := FmtMessage(CustomMessage('UnDeleteInfo'), [ProfileDir, FormatMiB(TreeSize(ProfileDir))]);

    DataConfirm := TNewCheckBox.Create(Form);
    DataConfirm.Parent := Form;
    DataConfirm.Left := ScaleX(36); DataConfirm.Top := Y + ScaleY(168); DataConfirm.Width := W - ScaleX(20);
    DataConfirm.Height := ScaleY(20);
    DataConfirm.Caption := CustomMessage('UnConfirm');
    DataConfirm.Enabled := False;
    DataConfirm.OnClick := @DataChoiceChanged;

    ExportBtn := TNewButton.Create(Form);
    ExportBtn.Parent := Form;
    ExportBtn.Left := ScaleX(16); ExportBtn.Top := Form.ClientHeight - ScaleY(40);
    ExportBtn.Width := ScaleX(200); ExportBtn.Height := ScaleY(26);
    ExportBtn.Caption := CustomMessage('UnExport');
    ExportBtn.OnClick := @OpenExportClick;
    ExportBtn.Enabled := FileExists(AddBackslash(UnApp) + AppExeName);

    DataOk := TNewButton.Create(Form);
    DataOk.Parent := Form;
    DataOk.Width := ScaleX(90); DataOk.Height := ScaleY(26);
    DataOk.Left := Form.ClientWidth - ScaleX(16) - 2 * DataOk.Width - ScaleX(8);
    DataOk.Top := Form.ClientHeight - ScaleY(40);
    DataOk.Caption := SetupMessage(msgButtonNext);
    DataOk.ModalResult := mrOk;
    DataOk.Default := True;

    CancelBtn := TNewButton.Create(Form);
    CancelBtn.Parent := Form;
    CancelBtn.Width := ScaleX(90); CancelBtn.Height := ScaleY(26);
    CancelBtn.Left := Form.ClientWidth - ScaleX(16) - CancelBtn.Width;
    CancelBtn.Top := Form.ClientHeight - ScaleY(40);
    CancelBtn.Caption := SetupMessage(msgButtonCancel);
    CancelBtn.ModalResult := mrCancel;
    CancelBtn.Cancel := True;

    Result := Form.ShowModal = mrOk;
    UnDeleteData := Result and DataDelete.Checked and DataConfirm.Checked;
  finally
    Form.Free;
  end;
end;

procedure ListPlan;
var
  M: TManifest;
  I: Integer;
  Dirs: TStringList;
begin
  Journal('DRY RUN — nothing is deleted');
  if MarkerMatches(UnApp) and LoadManifest(UnApp + '\installer\install-manifest.txt', M) then
  begin
    Dirs := TStringList.Create;
    try
      for I := 0 to M.Count - 1 do RemoveEntry(UnApp, M.Paths[I], True, Dirs);
      RemoveEmptyDirs(Dirs, True);
    finally
      Dirs.Free;
    end;
  end
  else
    Journal('marker/manifest do not match this installation: program files would be kept');
  RemoveOurShortcuts(AddBackslash(UnApp) + AppExeName, True);
  RemoveInstallRegistration(True);
  if UnDeleteData then DeleteProfile(True)
  else Journal('user data kept: ' + ProfileDir);
end;

function InitializeUninstall: Boolean;
begin
  Result := True;
  UnApp := RemoveBackslashUnlessRoot(ExpandConstant('{app}'));
  ExtraLogFile := AddBackslash(GetTempDir) + 'RootedUninstall-' +
    GetDateTimeString('yyyymmdd-hhnnss', #0, #0) + '.log';
  UnDryRun := HasParam('/DRYRUN');
  Journal(Format('ROOTED %s uninstall from %s (dry run: %d)', [AppVersionStr, UnApp, Ord(UnDryRun)]));

  if UninstallSilent then
    UnDeleteData := HasParam('/DELETEPROFILE') and ProfileExists
  else if ProfileExists then
  begin
    if not AskDataChoice then
    begin
      Journal('cancelled by user');
      Result := False;
      Exit;
    end;
  end;
  Journal(Format('delete user data: %d', [Ord(UnDeleteData)]));

  if UnDryRun then
  begin
    ListPlan;
    if not UninstallSilent then
      SuppressibleMsgBox(FmtMessage(CustomMessage('UnDryRunDone'), [ExtraLogFile]), mbInformation, MB_OK, IDOK);
    Result := False;
    Exit;
  end;

  if not EnsureClosed(UnApp, not UninstallSilent) then
  begin
    Journal('ROOTED is still running — uninstall cancelled');
    if not UninstallSilent then SuppressibleMsgBox(CustomMessage('CloseRootedFailed'), mbError, MB_OK, IDOK);
    Result := False;
  end;
end;

procedure RemoveSetupCopy;
var
  F: String;
  I: Integer;
begin
  F := UnApp + '\installer\RootedSetup.exe';
  { The maintenance page started us and may still be closing. }
  for I := 1 to 20 do
  begin
    if not FileExists(F) or DeleteFile(F) then Break;
    Sleep(250);
  end;
  if FileExists(F) then DeleteOwnFile(F, False) else Journal('deleted: ' + F);
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  M: TManifest;
  I, Code: Integer;
  Dirs: TStringList;
  Exe: String;
begin
  if CurUninstallStep = usUninstall then
  begin
    Exe := AddBackslash(UnApp) + AppExeName;
    { Jump list, pinned-item caches, pending first-run handoff. }
    if FileExists(Exe) and not IsReparse(Exe) then
    begin
      if Exec(Exe, '--rooted-uninstall-prepare', UnApp, SW_HIDE, ewWaitUntilTerminated, Code) then
        Journal(Format('rooted.exe --rooted-uninstall-prepare: %d', [Code]));
    end;
    RegDeleteKeyIncludingSubkeys(HKCU, 'Software\Rooted\Setup');
    RemoveOurShortcuts(Exe, False);

    if MarkerMatches(UnApp) and LoadManifest(UnApp + '\installer\install-manifest.txt', M) then
    begin
      Dirs := TStringList.Create;
      try
        for I := 0 to M.Count - 1 do RemoveEntry(UnApp, M.Paths[I], False, Dirs);
        RemoveEmptyDirs(Dirs, False);
      finally
        Dirs.Free;
      end;
      DeleteOwnFile(UnApp + '\installer\install-manifest.txt', False);
      RemoveSetupCopy;
      DeleteOwnFile(UnApp + '\.rooted-install', False);
    end
    else
      Journal('marker .rooted-install missing or foreign: program files are NOT deleted');
    { Browser registration also goes via Inno's log; this is the exact,
      idempotent cleanup for entries a «Modify» may have rewritten. }
    RemoveBrowserRegistration(False);
  end
  else if CurUninstallStep = usPostUninstall then
  begin
    if UnDeleteData then
    begin
      if DeleteProfile(False) then Journal('user data deleted')
      else Journal('user data not (completely) deleted: ' + ProfileDir);
    end
    else
      Journal('user data kept: ' + ProfileDir);
    RegDeleteKeyIfEmpty(HKCU, 'Software\Rooted');
    if DirExists(UnApp) and not DirIsEmpty(UnApp) then
      Journal('install folder kept (contains files that are not ours): ' + UnApp);
    Journal('done');
  end;
end;
