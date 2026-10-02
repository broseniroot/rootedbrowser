{ install-manifest.txt ("sha256<TAB>size<TAB>relative\path" lines, written by
  tools/stage_installer.py) and the .rooted-install marker: what was installed,
  the atomic commit of pending files, and removal strictly by the manifest. }

type
  TManifest = record
    Paths: TArrayOfString;
    Hashes: TArrayOfString;
    Sizes: TArrayOfString;
    Count: Integer;
  end;

function LoadManifest(const FileName: String; var M: TManifest): Boolean;
var
  Lines, Cols: TArrayOfString;
  I: Integer;
begin
  M.Count := 0;
  SetArrayLength(M.Paths, 0);
  SetArrayLength(M.Hashes, 0);
  SetArrayLength(M.Sizes, 0);
  Result := LoadStringsFromFile(FileName, Lines);
  if not Result then Exit;
  SetArrayLength(M.Paths, GetArrayLength(Lines));
  SetArrayLength(M.Hashes, GetArrayLength(Lines));
  SetArrayLength(M.Sizes, GetArrayLength(Lines));
  for I := 0 to GetArrayLength(Lines) - 1 do
  begin
    if (Lines[I] = '') or (Lines[I][1] = '#') then Continue;
    Cols := SplitString(Lines[I], #9);
    if GetArrayLength(Cols) <> 3 then Continue;
    M.Hashes[M.Count] := Lowercase(Cols[0]);
    M.Sizes[M.Count] := Cols[1];
    M.Paths[M.Count] := Cols[2];
    M.Count := M.Count + 1;
  end;
  SetArrayLength(M.Paths, M.Count);
  SetArrayLength(M.Hashes, M.Count);
  SetArrayLength(M.Sizes, M.Count);
end;

function SaveManifest(const FileName: String; const M: TManifest): Boolean;
var
  Lines: TArrayOfString;
  I: Integer;
begin
  SetArrayLength(Lines, M.Count + 1);
  Lines[0] := '# ROOTED ' + AppVersionStr + ' installed';
  for I := 0 to M.Count - 1 do
    Lines[I + 1] := M.Hashes[I] + #9 + M.Sizes[I] + #9 + M.Paths[I];
  Result := SaveStringsToUTF8FileWithoutBOM(FileName, Lines, False);
end;

function ManifestHas(const M: TManifest; const Rel: String): Boolean;
var
  I: Integer;
begin
  Result := False;
  for I := 0 to M.Count - 1 do
    if CompareText(M.Paths[I], Rel) = 0 then begin Result := True; Exit; end;
end;

{ ---- .rooted-install marker: key=value lines. }
function MarkerValue(const Dir, Key: String): String;
var
  Lines: TArrayOfString;
  I: Integer;
begin
  Result := '';
  if not LoadStringsFromFile(AddBackslash(Dir) + '.rooted-install', Lines) then Exit;
  for I := 0 to GetArrayLength(Lines) - 1 do
    if CompareText(Copy(Lines[I], 1, Length(Key) + 1), Key + '=') = 0 then
      Result := Trim(Copy(Lines[I], Length(Key) + 2, MaxInt));
end;

procedure WriteMarker(const Dir, InstallId: String);
var
  Lines: TArrayOfString;
  Mode: String;
begin
  if IsAdminInstallMode then Mode := 'machine' else Mode := 'user';
  SetArrayLength(Lines, 5);
  Lines[0] := 'product=ROOTED';
  Lines[1] := 'appid={' + AppIdGuid + '}';
  Lines[2] := 'install=' + InstallId;
  Lines[3] := 'version=' + AppVersionStr;
  Lines[4] := 'mode=' + Mode;
  SaveStringsToUTF8FileWithoutBOM(AddBackslash(Dir) + '.rooted-install', Lines, False);
end;

{ §8.7: the marker belongs to THIS product and THIS installation. }
function MarkerMatches(const Dir: String): Boolean;
var
  Registered: String;
begin
  Result := CompareText(MarkerValue(Dir, 'appid'), '{' + AppIdGuid + '}') = 0;
  if not Result then Exit;
  if RegQueryStringValue(HKA, 'Software\Rooted\Install', 'InstallGuid', Registered) and (Registered <> '') then
    Result := CompareText(Registered, MarkerValue(Dir, 'install')) = 0;
end;

{ ---- removal of one manifest entry (§8.5–8.8). }
var
  RebootCleanupCount: Integer;

function DeleteOwnFile(const Full: String; DryRun: Boolean): Boolean;
var
  Key: String;
begin
  Result := True;
  if DryRun then begin Journal('would delete: ' + Full); Exit; end;
  if DeleteFile(Full) then begin Journal('deleted: ' + Full); Exit; end;
  SetFileAttributesW(Full, FILE_ATTRIBUTE_NORMAL);
  if DeleteFile(Full) then begin Journal('deleted: ' + Full); Exit; end;
  Result := False;
  { Locked: remove at the next restart (admin) / next sign-in (per user). }
  if IsAdminInstallMode and MoveFileExDelete(Full, 0, MOVEFILE_DELAY_UNTIL_REBOOT) then
    Journal('in use, deleted after restart: ' + Full)
  else if RebootCleanupCount < 32 then
  begin
    RebootCleanupCount := RebootCleanupCount + 1;
    Key := Format('RootedCleanup%d', [RebootCleanupCount]);
    RegWriteStringValue(HKCU, 'Software\Microsoft\Windows\CurrentVersion\RunOnce', Key,
      ExpandConstant('{cmd}') + ' /d /c del /f /q "' + Full + '"');
    Journal('in use, deleted at next sign-in: ' + Full);
  end
  else
    Journal('in use, NOT deleted: ' + Full);
end;

{ Deletes Rel inside Root if it is safe; logs a skip otherwise. }
function RemoveEntry(const Root, Rel: String; DryRun: Boolean; Dirs: TStringList): Boolean;
var
  Full, Reason, Parent: String;
begin
  Result := False;
  Full := SafeEntryPath(Root, Rel, Reason);
  if Full = '' then begin Journal('skip (' + Reason + '): ' + Rel); Exit; end;
  if not FileExists(Full) then begin Journal('skip (missing): ' + Rel); Exit; end;
  Result := DeleteOwnFile(Full, DryRun);
  Parent := ExtractFileDir(Full);
  while (Parent <> '') and (PathKey(Parent) <> PathKey(Root)) and IsWithin(Parent, Root) do
  begin
    if Dirs.IndexOf(Parent) < 0 then Dirs.Add(Parent);
    Parent := ExtractFileDir(Parent);
  end;
end;

function Depth(const P: String): Integer;
var
  I: Integer;
begin
  Result := 0;
  for I := 1 to Length(P) do if P[I] = '\' then Result := Result + 1;
end;

{ §8.6: empty folders only, deepest first, never through a link. }
procedure RemoveEmptyDirs(Dirs: TStringList; DryRun: Boolean);
var
  I, J, Best: Integer;
  Tmp: String;
begin
  for I := 0 to Dirs.Count - 1 do
  begin
    Best := I;
    for J := I + 1 to Dirs.Count - 1 do
      if Depth(Dirs.Strings[J]) > Depth(Dirs.Strings[Best]) then Best := J;
    if Best <> I then begin Tmp := Dirs.Strings[I]; Dirs.Strings[I] := Dirs.Strings[Best]; Dirs.Strings[Best] := Tmp; end;
  end;
  for I := 0 to Dirs.Count - 1 do
  begin
    if IsReparse(Dirs.Strings[I]) or not DirExists(Dirs.Strings[I]) then Continue;
    if DryRun then
    begin
      Journal('would remove folder if empty: ' + Dirs.Strings[I]);
      Continue;
    end;
    if RemoveDir(Dirs.Strings[I]) then Journal('removed empty folder: ' + Dirs.Strings[I]);
  end;
end;

{ Entry belongs to the selected components (runtime\node, transfer-extension). }
function EntrySelected(const Rel: String): Boolean;
begin
  Result := True;
  if CompareText(Copy(Rel, 1, 13), 'runtime\node\') = 0 then Result := WizardIsTaskSelected('mcpnode');
  if CompareText(Copy(Rel, 1, 19), 'transfer-extension\') = 0 then Result := WizardIsTaskSelected('transferext');
end;
