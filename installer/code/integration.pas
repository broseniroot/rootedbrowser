{ Shortcuts and Windows registration owned by ROOTED (INSTALLER-PLAN §7, §8.10–8.11).
  Removal is always exact: only .lnk files whose target is OUR rooted.exe, only
  our keys and our values; UserChoice is never read for writing or touched. }

function ShortcutTarget(const Lnk: String): String;
var
  Shell, Link: Variant;
begin
  Result := '';
  try
    Shell := CreateOleObject('WScript.Shell');
    Link := Shell.CreateShortcut(Lnk);
    Result := Link.TargetPath;
  except
    Log('cannot read shortcut ' + Lnk + ': ' + GetExceptionMessage);
  end;
end;

function IsOurShortcut(const Lnk, Exe: String): Boolean;
begin
  Result := FileExists(Lnk) and not IsReparse(Lnk) and (PathKey(ShortcutTarget(Lnk)) = PathKey(Exe));
end;

{ Every *.lnk directly inside Dir that points to Exe. }
procedure RemoveShortcutsIn(const Dir, Exe: String; DryRun: Boolean);
var
  FR: TFindRec;
  Lnk: String;
begin
  if (Dir = '') or not DirExists(Dir) or IsReparse(Dir) then Exit;
  if FindFirst(AddBackslash(Dir) + '*.lnk', FR) then
  try
    repeat
      Lnk := AddBackslash(Dir) + FR.Name;
      if IsOurShortcut(Lnk, Exe) then
      begin
        if DryRun then Journal('would delete shortcut: ' + Lnk)
        else if DeleteFile(Lnk) then Journal('deleted shortcut: ' + Lnk)
        else Journal('shortcut not deleted: ' + Lnk);
      end;
    until not FindNext(FR);
  finally
    FindClose(FR);
  end;
end;

function ConstOrEmpty(const C: String): String;
begin
  try
    Result := ExpandConstant(C);
  except
    Result := '';
  end;
end;

{ Start menu (installer's and the one the browser itself may create),
  desktops, pinned taskbar. }
procedure RemoveOurShortcuts(const Exe: String; DryRun: Boolean);
begin
  RemoveShortcutsIn(ConstOrEmpty('{userprograms}'), Exe, DryRun);
  RemoveShortcutsIn(ConstOrEmpty('{userdesktop}'), Exe, DryRun);
  RemoveShortcutsIn(ConstOrEmpty('{userappdata}\Microsoft\Internet Explorer\Quick Launch'), Exe, DryRun);
  RemoveShortcutsIn(ConstOrEmpty('{userappdata}\Microsoft\Internet Explorer\Quick Launch\User Pinned\TaskBar'), Exe, DryRun);
  RemoveShortcutsIn(ConstOrEmpty('{userappdata}\Microsoft\Internet Explorer\Quick Launch\User Pinned\StartMenu'), Exe, DryRun);
  if IsAdminInstallMode then
  begin
    RemoveShortcutsIn(ConstOrEmpty('{commonprograms}'), Exe, DryRun);
    RemoveShortcutsIn(ConstOrEmpty('{commondesktop}'), Exe, DryRun);
  end;
end;

procedure RemoveDesktopShortcut(const Exe: String);
var
  Lnk: String;
begin
  Lnk := ExpandConstant('{autodesktop}\Rooted.lnk');
  if IsOurShortcut(Lnk, Exe) and DeleteFile(Lnk) then Log('desktop shortcut removed: ' + Lnk);
end;

procedure DeleteKeyLogged(const Key: String; DryRun: Boolean);
begin
  if not RegKeyExists(HKA, Key) then Exit;
  if DryRun then begin Journal('would delete registry key: ' + Key); Exit; end;
  if RegDeleteKeyIncludingSubkeys(HKA, Key) then Journal('deleted registry key: ' + Key);
end;

procedure DeleteValueLogged(const Key, Name: String; DryRun: Boolean);
begin
  if not RegValueExists(HKA, Key, Name) then Exit;
  if DryRun then begin Journal('would delete registry value: ' + Key + '\' + Name); Exit; end;
  if RegDeleteValue(HKA, Key, Name) then Journal('deleted registry value: ' + Key + '\' + Name);
end;

{ StartMenuInternet\Rooted, our ProgIDs, our value in RegisteredApplications
  and in OpenWithProgids of each extension — nothing else. }
procedure RemoveBrowserRegistration(DryRun: Boolean);
var
  Exts: TArrayOfString;
  I: Integer;
  Key: String;
begin
  DeleteKeyLogged(ClientKey, DryRun);
  DeleteKeyLogged('Software\Classes\' + ProgIdHtml, DryRun);
  DeleteKeyLogged('Software\Classes\' + ProgIdUrl, DryRun);
  DeleteValueLogged('Software\RegisteredApplications', RegisteredAppName, DryRun);
  Exts := SplitString(AssocExts, ',');
  for I := 0 to GetArrayLength(Exts) - 1 do
  begin
    Key := 'Software\Classes\' + Exts[I] + '\OpenWithProgids';
    DeleteValueLogged(Key, ProgIdHtml, DryRun);
  end;
end;

{ Registry of a broken record (files gone, uninstaller missing). }
procedure RemoveInstallRegistration(DryRun: Boolean);
begin
  RemoveBrowserRegistration(DryRun);
  DeleteKeyLogged('Software\Microsoft\Windows\CurrentVersion\App Paths\' + AppExeName, DryRun);
  DeleteKeyLogged('Software\Rooted\Install', DryRun);
  DeleteKeyLogged(UninstallKey, DryRun);
  if not DryRun then RegDeleteKeyIfEmpty(HKA, 'Software\Rooted');
end;
