{ Shared helpers: Win32 imports, logging, strings, versions. }

const
  FILE_ATTRIBUTE_REPARSE = $400;
  INVALID_ATTRIBUTES = $FFFFFFFF;
  MOVEFILE_DELAY_UNTIL_REBOOT = $4;
  DRIVE_REMOTE = 4;
  WM_CLOSE = $0010;

function GetFileAttributesW(lpFileName: String): DWORD;
  external 'GetFileAttributesW@kernel32.dll stdcall';
function SetFileAttributesW(lpFileName: String; dwFileAttributes: DWORD): Boolean;
  external 'SetFileAttributesW@kernel32.dll stdcall';
function MoveFileExDelete(lpExistingFileName: String; lpNewFileName: Longint; dwFlags: DWORD): Boolean;
  external 'MoveFileExW@kernel32.dll stdcall';
function GetDriveTypeW(lpRootPathName: String): UINT;
  external 'GetDriveTypeW@kernel32.dll stdcall';
function FindWindowExW(hWndParent, hWndChildAfter: HWND; lpszClass: String; lpszWindow: Longint): HWND;
  external 'FindWindowExW@user32.dll stdcall';
function GetWindowThreadProcessId(hWnd: HWND; var lpdwProcessId: DWORD): DWORD;
  external 'GetWindowThreadProcessId@user32.dll stdcall';
function GetTickCount: DWORD;
  external 'GetTickCount@kernel32.dll stdcall';

var
  ExtraLogFile: String;   { uninstall journal (%TEMP%\RootedUninstall-*.log) }

procedure Journal(const S: String);
begin
  Log(S);
  if ExtraLogFile <> '' then
    SaveStringToFile(ExtraLogFile, GetDateTimeString('hh:nn:ss', #0, ':') + '  ' + S + #13#10, True);
end;

function HasParam(const Name: String): Boolean;
var
  I: Integer;
begin
  Result := False;
  for I := 1 to ParamCount do
    if CompareText(ParamStr(I), Name) = 0 then
    begin
      Result := True;
      Exit;
    end;
end;

{ /NAME=value from the command line, '' when absent. }
function ParamValue(const Name: String): String;
var
  I: Integer;
  P: String;
begin
  Result := '';
  for I := 1 to ParamCount do
  begin
    P := ParamStr(I);
    if CompareText(Copy(P, 1, Length(Name) + 1), Name + '=') = 0 then
      Result := Copy(P, Length(Name) + 2, MaxInt);
  end;
end;

function Attr(const Path: String): DWORD;
begin
  Result := GetFileAttributesW(Path);
end;

function PathExists(const Path: String): Boolean;
begin
  Result := Attr(Path) <> INVALID_ATTRIBUTES;
end;

function IsReparse(const Path: String): Boolean;
var
  A: DWORD;
begin
  A := Attr(Path);
  Result := (A <> INVALID_ATTRIBUTES) and ((A and FILE_ATTRIBUTE_REPARSE) <> 0);
end;

function IsDirectory(const Path: String): Boolean;
var
  A: DWORD;
begin
  A := Attr(Path);
  Result := (A <> INVALID_ATTRIBUTES) and ((A and FILE_ATTRIBUTE_DIRECTORY) <> 0);
end;

{ Splits S on Sep (single char). }
function SplitString(const S: String; Sep: Char): TArrayOfString;
var
  I, N, Start: Integer;
begin
  SetArrayLength(Result, 0);
  N := 0;
  Start := 1;
  for I := 1 to Length(S) + 1 do
    if (I > Length(S)) or (S[I] = Sep) then
    begin
      SetArrayLength(Result, N + 1);
      Result[N] := Copy(S, Start, I - Start);
      N := N + 1;
      Start := I + 1;
    end;
end;

{ Dotted numeric versions: -1 if A < B, 0 if equal, 1 if A > B. }
function CompareVersions(const A, B: String): Integer;
var
  PA, PB: TArrayOfString;
  I, NA, NB, Count: Integer;
begin
  PA := SplitString(A, '.');
  PB := SplitString(B, '.');
  Count := GetArrayLength(PA);
  if GetArrayLength(PB) > Count then Count := GetArrayLength(PB);
  Result := 0;
  for I := 0 to Count - 1 do
  begin
    NA := 0; NB := 0;
    if I < GetArrayLength(PA) then NA := StrToIntDef(PA[I], 0);
    if I < GetArrayLength(PB) then NB := StrToIntDef(PB[I], 0);
    if NA < NB then begin Result := -1; Exit; end;
    if NA > NB then begin Result := 1; Exit; end;
  end;
end;

function UninstallKey: String;
begin
  Result := 'Software\Microsoft\Windows\CurrentVersion\Uninstall\{' + AppIdGuid + '}_is1';
end;

{ Random identifier of one installation (stored in .rooted-install + registry). }
function NewInstallId: String;
begin
  Result := Format('%.8x-%.4x-%.4x-%.4x-%.8x%.4x', [Random($7FFFFFFF), Random($FFFF), Random($FFFF),
    Random($FFFF), GetTickCount, Random($FFFF)]);
end;

function FormatMiB(Bytes: Int64): String;
begin
  Result := Format('%d', [Bytes div 1048576]);
  if Bytes < 1048576 then Result := '< 1';
end;
