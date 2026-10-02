{ Path-safety rules of INSTALLER-PLAN §8 (rules 1–3, 5–7).
  Reference implementation and tests: tools/installer_paths.py,
  app/tests/installer_stage1_offline.py, app/tests/installer_iss_offline.py. }

const
  ProductDir = 'Rooted';

function NormPath(const P: String): String;
var
  S: String;
begin
  S := Trim(P);
  StringChangeEx(S, '/', '\', True);
  if (Length(S) >= 2) and (S[1] = '"') and (S[Length(S)] = '"') then
    S := Copy(S, 2, Length(S) - 2);
  { ExpandFileName resolves "..": only call it on drive-absolute paths. }
  if (Length(S) >= 2) and (S[2] = ':') then
  begin
    if Length(S) = 2 then S := S + '\';
    S := ExpandFileName(S);
  end;
  Result := RemoveBackslashUnlessRoot(S);
end;

function PathKey(const P: String): String;
begin
  Result := Lowercase(NormPath(P));
end;

{ Child is Parent or inside it (case-insensitive, after normalisation). }
function IsWithin(const Child, Parent: String): Boolean;
var
  C, P: String;
begin
  C := PathKey(Child);
  P := PathKey(Parent);
  if (C = '') or (P = '') then begin Result := False; Exit; end;
  Result := (C = P) or (Pos(AddBackslash(P), C) = 1);
end;

function IsDriveRoot(const P: String): Boolean;
var
  S: String;
begin
  S := NormPath(P);
  Result := (Length(S) <= 3) and (Length(S) >= 2) and (S[2] = ':');
end;

function HasInvalidChars(const P: String): Boolean;
var
  I: Integer;
  Rest: String;
begin
  Rest := Copy(P, 3, MaxInt);
  Result := False;
  for I := 1 to Length(Rest) do
    if Pos(Rest[I], '<>:"|?*') > 0 then begin Result := True; Exit; end;
  for I := 1 to Length(P) do
    if Ord(P[I]) < 32 then begin Result := True; Exit; end;
end;

function DirIsEmpty(const Dir: String): Boolean;
var
  FR: TFindRec;
begin
  Result := True;
  if FindFirst(AddBackslash(Dir) + '*', FR) then
  try
    repeat
      if (FR.Name <> '.') and (FR.Name <> '..') then begin Result := False; Exit; end;
    until not FindNext(FR);
  finally
    FindClose(FR);
  end;
end;

function DownloadsDir: String;
begin
  Result := ExpandConstant('{%USERPROFILE}\Downloads');
end;

{ Folders that may not BE the install dir (but may contain it). }
function ExactForbidden(const P: String): Boolean;
var
  K: String;
  L: TArrayOfString;
  I: Integer;
begin
  SetArrayLength(L, 12);
  L[0] := ExtractFileDir(ExpandConstant('{%USERPROFILE}'));
  L[1] := ExpandConstant('{%USERPROFILE}');
  L[2] := ExpandConstant('{localappdata}');
  L[3] := ExpandConstant('{userappdata}');
  L[4] := ExpandConstant('{commonappdata}');
  L[5] := ExpandConstant('{commonpf32}');
  L[6] := ExpandConstant('{commonpf64}');
  L[7] := ExpandConstant('{%OneDrive|}');
  L[8] := ExpandConstant('{%OneDriveConsumer|}');
  L[9] := ExpandConstant('{%OneDriveCommercial|}');
  L[10] := ExpandConstant('{userpf}');
  L[11] := ExpandConstant('{%PUBLIC|}');
  K := PathKey(P);
  Result := False;
  for I := 0 to GetArrayLength(L) - 1 do
    if (L[I] <> '') and (K = PathKey(L[I])) then begin Result := True; Exit; end;
end;

{ Folders the install dir may be neither equal to nor inside. }
function TreeForbidden(const P: String): Boolean;
var
  L: TArrayOfString;
  I: Integer;
begin
  SetArrayLength(L, 8);
  L[0] := ExpandConstant('{win}');
  L[1] := ExpandConstant('{userdesktop}');
  L[2] := ExpandConstant('{commondesktop}');
  L[3] := ExpandConstant('{userdocs}');
  L[4] := ExpandConstant('{commondocs}');
  L[5] := DownloadsDir;
  L[6] := ExpandConstant('{localappdata}\') + ProductDir;
  L[7] := ExpandConstant('{userappdata}\Microsoft');
  Result := False;
  for I := 0 to GetArrayLength(L) - 1 do
    if (L[I] <> '') and IsWithin(P, L[I]) then begin Result := True; Exit; end;
end;

function HasInstallMarker(const Dir: String): Boolean;
begin
  Result := FileExists(AddBackslash(Dir) + '.rooted-install');
end;

function IsForeignFolder(const Dir: String): Boolean;
begin
  Result := DirExists(Dir) and not DirIsEmpty(Dir) and not HasInstallMarker(Dir) and
    (CompareText(ExtractFileName(Dir), ProductDir) <> 0);
end;

{ §8 rules 1–3. Returns '' when allowed (Path may be adjusted to Path\Rooted),
  otherwise a reason id (same ids as installer_paths.check_install_dir). }
function CheckInstallDir(var Path: String; AllowAdjust: Boolean): String;
var
  Raw, Probe, Parent: String;
begin
  Result := '';
  if Trim(Path) = '' then begin Result := 'empty'; Exit; end;
  Raw := Trim(Path);
  if (Copy(Raw, 1, 2) = '\\') or (Copy(Raw, 1, 2) = '//') then begin Result := 'network_path'; Exit; end;
  if not ((Length(Raw) >= 2) and (Raw[2] = ':')) then begin Result := 'not_absolute'; Exit; end;
  Raw := NormPath(Raw);
  if HasInvalidChars(Raw) then begin Result := 'invalid_characters'; Exit; end;
  if GetDriveTypeW(Copy(Raw, 1, 2) + '\') = DRIVE_REMOTE then begin Result := 'network_path'; Exit; end;
  { Rule 2: a non-empty foreign folder (no .rooted-install) gets \Rooted.
    A folder already named Rooted is ours (e.g. user files left after an
    uninstall) and is used as is. }
  if AllowAdjust and IsForeignFolder(Raw) then
  begin
    Raw := AddBackslash(Raw) + ProductDir;
    Path := Raw;
  end;
  if IsDriveRoot(Raw) then begin Result := 'drive_root'; Exit; end;
  if ExactForbidden(Raw) then begin Result := 'system_folder'; Exit; end;
  if TreeForbidden(Raw) then begin Result := 'protected_tree'; Exit; end;
  if IsWithin(ExpandConstant('{localappdata}\') + ProductDir, Raw) then begin Result := 'contains_profile'; Exit; end;
  if (not AllowAdjust) and IsForeignFolder(Raw) then
  begin
    Result := 'foreign_folder';
    Exit;
  end;
  { Rule 3: neither the folder nor any existing ancestor is a junction/link. }
  Probe := Raw;
  while True do
  begin
    if PathExists(Probe) and IsReparse(Probe) then begin Result := 'reparse_point'; Exit; end;
    Parent := ExtractFileDir(Probe);
    if (Parent = '') or (Lowercase(Parent) = Lowercase(Probe)) then Break;
    Probe := Parent;
  end;
  Path := Raw;
end;

function DirReasonText(const Reason: String): String;
begin
  if Reason = 'drive_root' then Result := CustomMessage('DirDriveRoot')
  else if Reason = 'system_folder' then Result := CustomMessage('DirSystem')
  else if Reason = 'protected_tree' then Result := CustomMessage('DirProtected')
  else if Reason = 'contains_profile' then Result := CustomMessage('DirProtected')
  else if Reason = 'network_path' then Result := CustomMessage('DirNetwork')
  else if Reason = 'reparse_point' then Result := CustomMessage('DirReparse')
  else if Reason = 'foreign_folder' then Result := CustomMessage('DirForeign')
  else Result := CustomMessage('DirInvalid');
end;

{ Manifest entry -> absolute path inside Root, or '' if the entry is unsafe
  (absolute, drive, "..", leading slash). Rule 7 for one entry. }
function SafeEntryPath(const Root, Rel: String; var Reason: String): String;
var
  Parts: TArrayOfString;
  I: Integer;
  Full, Probe: String;
begin
  Result := '';
  Reason := '';
  if (Rel = '') or (Pos(':', Rel) > 0) or (Rel[1] = '\') or (Rel[1] = '/') then
  begin
    Reason := 'absolute_entry';
    Exit;
  end;
  Parts := SplitString(Rel, '\');
  for I := 0 to GetArrayLength(Parts) - 1 do
    if (Parts[I] = '..') or (Parts[I] = '.') or (Parts[I] = '') or (Pos('/', Parts[I]) > 0) then
    begin
      Reason := 'outside_install_dir';
      Exit;
    end;
  Full := AddBackslash(Root) + Rel;
  if (not IsWithin(Full, Root)) or (PathKey(Full) = PathKey(Root)) then
  begin
    Reason := 'outside_install_dir';
    Exit;
  end;
  { Never follow links: the entry itself and every folder up to Root. }
  Probe := Full;
  while PathKey(Probe) <> PathKey(Root) do
  begin
    if IsReparse(Probe) then begin Reason := 'reparse_point'; Exit; end;
    Probe := ExtractFileDir(Probe);
    if Probe = '' then begin Reason := 'outside_install_dir'; Exit; end;
  end;
  Result := Full;
end;
