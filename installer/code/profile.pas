{ User data folder %LOCALAPPDATA%\Rooted (INSTALLER-PLAN §3, §4). The browser
  creates it and writes .rooted-profile; the installer only detects it, renames
  it to Rooted.backup-YYYYMMDD-HHMM («clean profile») or — on explicit request
  during uninstall — deletes it without following junctions/symlinks. }

function ProfileDir: String;
begin
  Result := ExpandConstant('{localappdata}\') + ProductDir;
end;

function ProfileMarker: String;
begin
  Result := ProfileDir + '\.rooted-profile';
end;

{ A real ROOTED profile: our marker, or (profiles older than stage 1) files
  only ROOTED writes there. Never a link. }
function ProfileExists: Boolean;
var
  D: String;
begin
  D := ProfileDir;
  Result := DirExists(D) and not IsReparse(D) and
    (FileExists(D + '\.rooted-profile') or FileExists(D + '\mcp.dat') or
     FileExists(D + '\session.json') or FileExists(D + '\Local State'));
end;

{ "schema":N from .rooted-profile, 0 when unknown. }
function ProfileSchemaOnDisk: Integer;
var
  S: AnsiString;
  Body: String;
  P, I: Integer;
  Num: String;
begin
  Result := 0;
  if not LoadStringFromFile(ProfileMarker, S) then Exit;
  Body := String(S);
  P := Pos('"schema":', Body);
  if P = 0 then Exit;
  Num := '';
  I := P + 9;
  while (I <= Length(Body)) and (Body[I] = ' ') do I := I + 1;
  while (I <= Length(Body)) and (Body[I] >= '0') and (Body[I] <= '9') do
  begin
    Num := Num + Body[I];
    I := I + 1;
  end;
  Result := StrToIntDef(Num, 0);
end;

function ProfileLastVersion: String;
var
  S: AnsiString;
  Body: String;
  P, I: Integer;
begin
  Result := '';
  if not LoadStringFromFile(ProfileMarker, S) then Exit;
  Body := String(S);
  P := Pos('"lastVersion":"', Body);
  if P = 0 then Exit;
  I := P + 15;
  while (I <= Length(Body)) and (Body[I] <> '"') do
  begin
    Result := Result + Body[I];
    I := I + 1;
  end;
end;

{ Size of a tree without entering links. }
function TreeSize(const Dir: String): Int64;
var
  FR: TFindRec;
  Full: String;
begin
  Result := 0;
  if FindFirst(AddBackslash(Dir) + '*', FR) then
  try
    repeat
      if (FR.Name = '.') or (FR.Name = '..') then Continue;
      Full := AddBackslash(Dir) + FR.Name;
      if (FR.Attributes and FILE_ATTRIBUTE_REPARSE) <> 0 then Continue;
      if (FR.Attributes and FILE_ATTRIBUTE_DIRECTORY) <> 0 then
        Result := Result + TreeSize(Full)
      else
        Result := Result + (Int64(FR.SizeHigh) * 4294967296) + FR.SizeLow;
    until not FindNext(FR);
  finally
    FindClose(FR);
  end;
end;

{ Deletes Dir's contents and Dir itself. A junction/symlink inside is removed
  as a link only — what it points to is never touched. Returns False if
  something could not be deleted (it stays). }
function DeleteTreeNoFollow(const Dir: String; DryRun: Boolean): Boolean;
var
  FR: TFindRec;
  Full: String;
begin
  Result := True;
  if IsReparse(Dir) then
  begin
    if DryRun then Journal('would remove link: ' + Dir)
    else if not RemoveDir(Dir) and not DeleteFile(Dir) then begin Result := False; Journal('link not removed: ' + Dir); end;
    Exit;
  end;
  if FindFirst(AddBackslash(Dir) + '*', FR) then
  try
    repeat
      if (FR.Name = '.') or (FR.Name = '..') then Continue;
      Full := AddBackslash(Dir) + FR.Name;
      if (FR.Attributes and FILE_ATTRIBUTE_REPARSE) <> 0 then
      begin
        if DryRun then Journal('would remove link: ' + Full)
        else if not RemoveDir(Full) and not DeleteFile(Full) then
        begin
          Result := False;
          Journal('link not removed: ' + Full);
        end;
      end
      else if (FR.Attributes and FILE_ATTRIBUTE_DIRECTORY) <> 0 then
      begin
        if not DeleteTreeNoFollow(Full, DryRun) then Result := False;
      end
      else if not DryRun then
      begin
        if not DeleteFile(Full) then
        begin
          SetFileAttributesW(Full, FILE_ATTRIBUTE_NORMAL);
          if not DeleteFile(Full) then begin Result := False; Journal('not deleted (in use?): ' + Full); end;
        end;
      end;
    until not FindNext(FR);
  finally
    FindClose(FR);
  end;
  if DryRun then Journal('would delete folder: ' + Dir)
  else if not RemoveDir(Dir) then Result := False;
end;

{ Removes Dir and its sub-folders only where they are empty; files stay. }
procedure RemoveEmptyTree(const Dir: String);
var
  FR: TFindRec;
begin
  if not DirExists(Dir) or IsReparse(Dir) then Exit;
  if FindFirst(AddBackslash(Dir) + '*', FR) then
  try
    repeat
      if (FR.Name <> '.') and (FR.Name <> '..') and ((FR.Attributes and FILE_ATTRIBUTE_DIRECTORY) <> 0) and
         ((FR.Attributes and FILE_ATTRIBUTE_REPARSE) = 0) then
        RemoveEmptyTree(AddBackslash(Dir) + FR.Name);
    until not FindNext(FR);
  finally
    FindClose(FR);
  end;
  RemoveDir(Dir);
end;

{ §4: only a folder carrying the browser's marker, never a link. }
function DeleteProfile(DryRun: Boolean): Boolean;
begin
  Result := False;
  if not DirExists(ProfileDir) then begin Result := True; Exit; end;
  if IsReparse(ProfileDir) or not FileExists(ProfileMarker) then
  begin
    Journal('profile kept: no .rooted-profile marker or folder is a link: ' + ProfileDir);
    Exit;
  end;
  Journal('deleting user data: ' + ProfileDir);
  Result := DeleteTreeNoFollow(ProfileDir, DryRun);
end;

{ «Start with a clean profile»: rename, never delete. Returns the new name. }
function BackupProfile(var NewName: String): Boolean;
var
  Base: String;
  N: Integer;
begin
  Base := ProfileDir + '.backup-' + GetDateTimeString('yyyymmdd-hhnn', #0, #0);
  NewName := Base;
  N := 2;
  while PathExists(NewName) do
  begin
    NewName := Base + '-' + IntToStr(N);
    N := N + 1;
  end;
  Result := RenameFile(ProfileDir, NewName);
  if Result then Log('profile backed up: ' + NewName)
  else Log('profile backup failed: ' + ProfileDir);
end;

{ ---- other browsers (first-run import offer; the browser imports itself).
  Ids match RootedConsumeSetupHandoff; the set is what import_wizard.cc
  ScanProfiles can read (no Yandex there yet). }
const
  BrowserIds = 'chrome,edge,brave,opera,vivaldi,firefox';

function BrowserTitle(const Id: String): String;
begin
  if Id = 'chrome' then Result := 'Google Chrome'
  else if Id = 'edge' then Result := 'Microsoft Edge'
  else if Id = 'brave' then Result := 'Brave'
  else if Id = 'opera' then Result := 'Opera'
  else if Id = 'vivaldi' then Result := 'Vivaldi'
  else if Id = 'firefox' then Result := 'Mozilla Firefox'
  else Result := Id;
end;

function BrowserDataDir(const Id: String): String;
begin
  if Id = 'chrome' then Result := ExpandConstant('{localappdata}\Google\Chrome\User Data')
  else if Id = 'edge' then Result := ExpandConstant('{localappdata}\Microsoft\Edge\User Data')
  else if Id = 'brave' then Result := ExpandConstant('{localappdata}\BraveSoftware\Brave-Browser\User Data')
  else if Id = 'opera' then Result := ExpandConstant('{userappdata}\Opera Software\Opera Stable')
  else if Id = 'vivaldi' then Result := ExpandConstant('{localappdata}\Vivaldi\User Data')
  else if Id = 'firefox' then Result := ExpandConstant('{userappdata}\Mozilla\Firefox\Profiles')
  else Result := '';
end;

{ Installed browsers that have data to import, in BrowserIds order. }
function DetectBrowsers: TArrayOfString;
var
  Ids: TArrayOfString;
  I, N: Integer;
begin
  Ids := SplitString(BrowserIds, ',');
  SetArrayLength(Result, 0);
  N := 0;
  for I := 0 to GetArrayLength(Ids) - 1 do
    if DirExists(BrowserDataDir(Ids[I])) then
    begin
      SetArrayLength(Result, N + 1);
      Result[N] := Ids[I];
      N := N + 1;
    end;
end;

{ Current default browser, read-only (UserChoice is never written). }
function DefaultBrowserId: String;
var
  ProgId: String;
begin
  Result := '';
  if not RegQueryStringValue(HKCU, 'Software\Microsoft\Windows\Shell\Associations\UrlAssociations\https\UserChoice',
    'ProgId', ProgId) then Exit;
  ProgId := Lowercase(ProgId);
  if Pos('chromehtml', ProgId) = 1 then Result := 'chrome'
  else if Pos('msedgehtm', ProgId) = 1 then Result := 'edge'
  else if Pos('bravehtml', ProgId) = 1 then Result := 'brave'
  else if Pos('opera', ProgId) = 1 then Result := 'opera'
  else if Pos('vivaldi', ProgId) = 1 then Result := 'vivaldi'
  else if Pos('firefox', ProgId) = 1 then Result := 'firefox';
end;
