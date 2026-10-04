{ Closing ROOTED before files are replaced or removed (INSTALLER-PLAN §3, §8.9).
  Only processes whose executable lies inside the install folder are touched:
  rooted.exe, rooted_module_host.exe, rooted_codec_host.exe and the bundled
  node.exe (MCP servers).
  First a graceful WM_CLOSE to our windows, then — after a wait — forced
  termination of exactly those PIDs. }

type
  TPidList = array of DWORD;

{ PIDs of our processes, through WMI (Win32_Process.ExecutablePath). }
function QueryWmi(const Root: String; var Pids: TPidList): Boolean;
var
  Locator, Service, Items, Item: Variant;
  I, N: Integer;
  ExePath: String;
begin
  Result := False;
  SetArrayLength(Pids, 0);
  try
    Locator := CreateOleObject('WbemScripting.SWbemLocator');
    Service := Locator.ConnectServer('.', 'root\CIMV2');
    Items := Service.ExecQuery('SELECT ProcessId, ExecutablePath FROM Win32_Process WHERE ' +
      'Name = ''rooted.exe'' OR Name = ''rooted_module_host.exe'' OR ' +
      'Name = ''rooted_codec_host.exe'' OR Name = ''node.exe''');
    N := 0;
    for I := 0 to Items.Count - 1 do
    begin
      Item := Items.ItemIndex(I);
      ExePath := '';
      if not VarIsNull(Item.ExecutablePath) then ExePath := Item.ExecutablePath;
      if (ExePath <> '') and IsWithin(ExePath, Root) then
      begin
        SetArrayLength(Pids, N + 1);
        Pids[N] := Item.ProcessId;
        N := N + 1;
      end;
    end;
    Result := True;
  except
    Log('WMI process query failed: ' + GetExceptionMessage);
  end;
end;

{ Fallback without WMI: PowerShell Get-Process (path from the process image). }
function QueryPowerShell(const Root: String; var Pids: TPidList): Boolean;
var
  OutFile, Cmd: String;
  Lines: TArrayOfString;
  I, N, Code: Integer;
begin
  Result := False;
  SetArrayLength(Pids, 0);
  OutFile := ExpandConstant('{tmp}\rooted-pids.txt');
  if IsUninstaller then OutFile := AddBackslash(GetTempDir) + 'rooted-pids.txt';
  DeleteFile(OutFile);
  Cmd := '-NoProfile -NonInteractive -ExecutionPolicy Bypass -Command "' +
    '$r=[IO.Path]::GetFullPath(''' + Root + ''').TrimEnd(''\'')+''\''; ' +
    'Get-Process rooted,rooted_module_host,rooted_codec_host,node -ErrorAction SilentlyContinue | ' +
    'Where-Object { $_.Path -and $_.Path.StartsWith($r, [StringComparison]::OrdinalIgnoreCase) } | ' +
    'ForEach-Object { $_.Id } | Set-Content -Encoding ascii ''' + OutFile + '''"';
  if Exec('powershell.exe', Cmd, '', SW_HIDE, ewWaitUntilTerminated, Code) and (Code = 0) then
  begin
    Result := True;
    if LoadStringsFromFile(OutFile, Lines) then
    begin
      N := 0;
      for I := 0 to GetArrayLength(Lines) - 1 do
        if StrToIntDef(Trim(Lines[I]), 0) > 0 then
        begin
          SetArrayLength(Pids, N + 1);
          Pids[N] := StrToIntDef(Trim(Lines[I]), 0);
          N := N + 1;
        end;
    end;
  end;
  DeleteFile(OutFile);
end;

function OurProcesses(const Root: String): TPidList;
begin
  if not QueryWmi(Root, Result) then
    QueryPowerShell(Root, Result);
end;

function PidInList(Pid: DWORD; const Pids: TPidList): Boolean;
var
  I: Integer;
begin
  Result := False;
  for I := 0 to GetArrayLength(Pids) - 1 do
    if Pids[I] = Pid then begin Result := True; Exit; end;
end;

{ WM_CLOSE to every ROOTED window that belongs to one of Pids. }
procedure CloseOurWindows(const Pids: TPidList);
var
  Wnd: HWND;
  Pid: DWORD;
  Guard: Integer;
begin
  Wnd := 0;
  Guard := 0;
  repeat
    Wnd := FindWindowExW(0, Wnd, 'RootedMainWindow', 0);
    if Wnd <> 0 then
    begin
      Pid := 0;
      GetWindowThreadProcessId(Wnd, Pid);
      if PidInList(Pid, Pids) then
      begin
        Journal(Format('graceful close: window %d of pid %d', [Wnd, Pid]));
        PostMessage(Wnd, WM_CLOSE, 0, 0);
      end;
    end;
    Guard := Guard + 1;
  until (Wnd = 0) or (Guard > 64);
end;

procedure KillPids(const Pids: TPidList);
var
  I, Code: Integer;
begin
  for I := 0 to GetArrayLength(Pids) - 1 do
  begin
    Journal(Format('terminate pid %d', [Pids[I]]));
    Exec(ExpandConstant('{sys}\taskkill.exe'), Format('/F /PID %d', [Pids[I]]), '', SW_HIDE,
      ewWaitUntilTerminated, Code);
  end;
end;

function WaitGone(const Root: String; Seconds: Integer): Boolean;
var
  T: Integer;
begin
  Result := False;
  for T := 1 to Seconds * 4 do
  begin
    if GetArrayLength(OurProcesses(Root)) = 0 then begin Result := True; Exit; end;
    Sleep(250);
  end;
end;

{ True when nothing from Root is running any more. Interactive callers are
  asked before closing and before forcing; silent ones close, then force. }
function EnsureClosed(const Root: String; Interactive: Boolean): Boolean;
var
  Pids: TPidList;
begin
  Result := True;
  if (Root = '') or not DirExists(Root) then Exit;
  Pids := OurProcesses(Root);
  if GetArrayLength(Pids) = 0 then Exit;
  Journal(Format('%d ROOTED process(es) running from %s', [GetArrayLength(Pids), Root]));
  if Interactive and (MsgBox(CustomMessage('CloseRootedAsk'), mbConfirmation, MB_OKCANCEL) <> IDOK) then
  begin
    Result := False;
    Exit;
  end;
  CloseOurWindows(Pids);
  if WaitGone(Root, 15) then Exit;
  Pids := OurProcesses(Root);
  if Interactive and (MsgBox(CustomMessage('CloseRootedForce'), mbConfirmation, MB_YESNO) <> IDYES) then
  begin
    Result := False;
    Exit;
  end;
  KillPids(Pids);
  Result := WaitGone(Root, 10);
  if not Result then Journal('processes still running after termination');
end;

