#!/usr/bin/env python3
"""Offline regression for reports/BUGS-r8955-owner-2026-09-26.md.

Source-contract checks only: native (MSVC/CEF) behaviour and visuals remain a
manual Windows gate. Each check names the report section it protects.
"""
from __future__ import annotations

from pathlib import Path
import json
import sys

ROOT = Path(__file__).resolve().parents[1]
FAILURES: list[str] = []


def read(rel: str) -> str:
    return (ROOT / rel).read_text(encoding="utf-8")


def check(name: str, ok: bool) -> None:
    print(("PASS " if ok else "FAIL ") + name)
    if not ok:
        FAILURES.append(name)


shell = read("src/shell.cc")
panels = read("src/panels.cc")
ai_cc = read("src/ai.cc")
scheme = read("src/scheme.cc")
ctx = read("src/context_menu.cc")
main = read("src/rooted_main.cc")
cmake = read("CMakeLists.txt")
ai_js = read("ui-source/ai.js")
ai_core = read("ui-source/ai-core.js")
runtime = read("ui-source/agent-runtime.js")
view = read("ui-source/chat-view.js")
common = read("ui-source/common.js")
omnibox = read("ui-source/omnibox.js")
app_js = read("ui-source/app.js")
design_api = read("ui-source/design-api.js")
design_page = read("ui-source/design-page.js")
ai_css = read("ui-source/ai.css")
newtab = read("ui-source/newtab-base.html")
contract = json.loads(read("api/rooted-api.source.json"))

# §1 popups paint their own background, no GDI region corners.
check("§1 no popup window regions", "RootedClipPopupWindow(" not in shell)
# Round 8: the page fills the popup window edge to edge (square child windows since 8.9.9.4).
check("§1 popup pages fill their DWM-rounded window", 'html:has(>body[data-page="downloadsPopup"])' in read("ui-source/common.css") and "RootedPopupRound" in panels)
# §2 chevron flips while the picker is open.
check("§2 chevron rotates on aria-expanded", '[aria-expanded="true"] .chip-chevron' in ai_css)
# §4 range fill follows the value; wheel stepping.
check("§4 range fill variable", "--range-fill" in design_page and "syncRangeFills" in design_page)
check("§4 wheel over slider steps value", "wheel" in design_page)
# §5 toolbar popup hide forces a parent repaint.
check("§5 popup hide repaints parent + DwmFlush", "RootedHideToolbarPopup" in panels and "DwmFlush" in panels)
# §6 first frame uses the cached themed surface.
check("§6 boot surface cached", "RootedBootSurfaceFallback()" in main and "boot-surface.txt" in main)
# §7 clean rooted:// routes.
check("§7 cleanUiUrl exported", "cleanUiUrl" in common and "R.cleanUiUrl" in omnibox)
check("§7 canonical route drops .html", '"providers","providers.html"' in scheme.replace(" ", ""))
# §8 omnibox keeps select-all after the focusing click.
check("§8 omnibox populated flag", "populated" in omnibox and "omniboxPointerFocus" in app_js)
# §9 newtab logo, hint colour, open selected URL.
check("§9 newtab R-logo removed", '<svg class="brand-mark"' not in newtab)
check("§9 hint uses one colour", ".shortcut kbd, .shortcut span { color: var(--muted); }" in newtab)
check("§9 open selected URL in new tab", "OpenSelectionUrl" in ctx and "SelectedWebUrl" in ctx)
# §10 taskbar identity + jump list.
check("§10 AppUserModelID at startup", "RootedJumpListSetAppId();" in main and "SetCurrentProcessExplicitAppUserModelID" in read("src/jumplist.cc"))
check("§10 jump list built", "ICustomDestinationList" in read("src/jumplist.cc") and "src/jumplist.cc" in cmake)
# §11/§13 subagents: per-chat registry, transcript, open state in data.
check("§13 per-chat subagent pool", "function chatPool(target)" in ai_js and "run.pool ||= chatPool(run.chat)" in ai_js)
check("§13 lost tasks are reported honestly", "Задача не пережила перезапуск" in ai_js)
check("§13 askUser wait keeps subagents", "if(!target.waiting)run.pool?.cancelAll();" in ai_js)
check("§11 transcript exposed to the card", "job.transcript=messages" in ai_js and "execute(signal,update,job)" in runtime)
check("§11 open state stored in data", "subagentOpen" in ai_js)
# §12 no duplicate live status in the message header.
check("§12 no '· отвечает' header", "· отвечает" not in view)
# §14: automatic cleanup is task-scoped. Since 8.9.10.1 a direct request
# can target other tabs using explicit IDs and force, subject to the mode.
close_api = next(t for t in contract["aiTools"] if t["name"] == "closeTab")
check("§14 closeTab documents direct requests and mode restrictions",
      all(term in close_api["description"] for term in
          ("direct user request", "tabId", "tabIds", "force:true", "Read-only", "confirmation")))
close_tab = ai_cc.partition('if(op=="closeTab"){')[2].partition('if(op=="keepTab"){')[0]
check("§14 native cleanup respects task ownership",
      'agentTabs[static_cast<int>(id)]=AgentTab{state.chatId,taskKey,' in ai_cc
      and 'if(TaskOwnsTab(t,state.chatId,taskKey))ids.push_back(id)' in close_tab
      and 'it==agentTabs.end()?"not opened by the agent' in close_tab
      and 'it->second.chat!=state.chatId?"opened by another chat' in close_tab)
check("§14 explicit close requests respect read and confirm modes",
      'const bool asked=force&&explicitIds.count(id)' in close_tab
      and 'if(state.mode=="read"){cb->Failure' in close_tab
      and 'if(!closing.empty()&&state.mode=="confirm")' in close_tab
      and 'if(!Confirm(s,preconfirmed,text,' in close_tab)
check("§14 prompt tab hygiene", "гигиена вкладок" in ai_core.casefold()
      and 'closeTab scope:"task"' in ai_core and 'tabId и force:true' in ai_core)
# §15 design never falls back to cached/default once native is known.
check("§15 no default flash mid-session", "nativeRevision >= 0 && ['startup-cache','fallback','cache','storage']" in design_api)
check("§15 apply log", "__rootedDesignLog" in design_api)
# §16 plan status normalisation and progress.
check("§16 plan status synonyms", "in_progress:\"running\"" in ai_js and "completed:\"done\"" in ai_js)
check("§16 plan reminder", "planReminder" in ai_js)
# §19 live activity timer.
check("§19 activity clock", "syncClock()" in view and "setInterval" in view)
# §20 debugger pauses never hang page tools.
check("§20 setSkipAllPauses after Debugger.enable", ai_cc.count("Debugger.setSkipAllPauses") >= 2)
check("§20 explicit timeout reason", "CdpWhy(" in ai_cc)
# §21 AI panel motion without per-tick region erase.
check("§21 no redraw region per tick", "SetWindowRgn(ai_hwnd,region,TRUE)" not in shell and "need_clip" in shell)
# §22 last selected model persists.
check("§22 last model remembered", "rooted.ai.lastModel" in ai_js and "rememberModel(" in ai_js)
# §23 summary note stays inside the running turn.
check("§23 summary is part of the activity row", 'm.event === "summary" && turn !== "start"' in view)

# Round 2 (owner screenshots + §18).
build_py = read("ui-source/build.py")
check("§18 sidebar scroll restored while parsing, after .sidebar-bottom", "</div>'+SIDEBAR_SCROLL+'</aside>'" in build_py)
check("§18 sync sessionStorage restore before native fallback", 'sessionStorage.getItem("rooted.sidebar.scroll")' in common and "} else if (native) json({ cmd: \"sidebarState\" })" in common)
check("§3 sidebar width only on wide layouts", "@media (min-width:701px)" in design_api and "@media (max-width:700px){.sidebar{width:auto" in design_api)
check("§11 expanded plan can be collapsed", ".task-plan" in ai_css and "position:sticky" in ai_css)
check("§2 composer selects flip their chevron", "select[data-open]" in ai_css and "select.dataset.open" in ai_js)
check("§12 empty pending message has no header", "m.incomplete && !m.text" in view)

# Round 3: §15 z-order, §10 jump list, incognito, §17 MCP.
import re as _re
jump = read("src/jumplist.cc")
check("§15 tab surfaces stacked under the AI panel", "void RootedShell::RaiseContent(HWND" in shell and shell.count("RaiseContent(") >= 5 and "SetWindowPos(hwnd, HWND_TOP, 0, 0, 0, 0" not in shell)
check("§10 jump list categories", "Сайты" in jump and "Недавние" in jump and "jumplistRemoved" in jump and "--rooted-private" in jump)
check("§10 second launch opens a tab in the running window", '"tab|"' in main or "tab|" in main)
check("incognito: private request context", "SetIncognito" in shell and "CefRequestContext::CreateContext" in shell and "index.html?private=1" in shell)
check("incognito: private badge", "private-badge" in app_js)
mcp_cc = read("src/mcp.cc")
check("§17 MCP native module built", "src/mcp.cc" in cmake and "RootedMcpQuery" in panels and "RootedMcpQuery" in shell and "RootedMcpShutdown" in main)
check("§17 MCP secrets via DPAPI, masked listing", "secretsSet" in mcp_cc and "mcp.dat" in mcp_cc)
check("§17 MCP consent required for new launch targets", "Нужно явное согласие" in mcp_cc)
check("§17 MCP tools reach the model", "runtime.extraTools" in ai_core and "mcpRuntime()" in ai_js and "mcpSetup" in ai_js)
check("§17 MCP settings page", "mcpSettings" in build_py and (ROOT / "ui-source/mcp-settings.js").exists() and (ROOT / "mcp/zcode-mcp.mjs").exists())

# Round 4 (owner feedback on round 3), restored after a stale-tree push reverted it.
check("r4 MCP has its own settings category", "('s-mcp','MCP-серверы'" in build_py and "data-snav-jump" in read("ui-source/pages.js"))
check("r4 no inner focus box in search fields", ".search-field input:focus,.search-field input:focus-visible{box-shadow:none!important" in read("ui-source/common.css"))
check("r4 private window has no extra omnibox outline", 'html[data-private="1"] #url-wrap' not in read("ui-source/chrome.css"))
check("r4 jump list builds with this SDK (KF_FLAG_DEFAULT, AUMID defined)", "KF_FLAG_DEFAULT" in jump and "KF_CREATE" not in jump and "const wchar_t kRootedAppUserModelId[]" in jump and "kRootedAppUserModelId[] =" not in read("src/jumplist.h"))

check("r5 MCP early exit reports exit code, stderr and log", "err_done" in mcp_cc and "GetExitCodeProcess" in mcp_cc and "stderr.log" in mcp_cc)

cv6 = read("ui-source/chat-view.js")
ds6 = read("src/desktop_services.cc")
ai6 = read("ui-source/ai.js")
check("r6 tool groups titled by kind (MCP/files/bg)", "toolKindTitle" in cv6 and "MCP_TITLES" in cv6)
check("r6 QR login waits for status and closes", "mcpLoginFlow" in ai6 and "MCP_LOGIN" in ai6 and "telegram-status" in ai6)
check("r6 files and archives via native mcpFiles", "FilesCommand" in mcp_cc and '"mcpFiles"' in mcp_cc and "archiveExtract" in mcp_cc and "fileArchive" in ai6)
check("r6 background tasks managed from chat", all(k in ai6 for k in ("bgTaskCreate", "bgTaskList", "bgTaskUpdate", "bgTaskStop", "bgRender")))
check("r6 background alerts to Telegram/Discord", "RootedNotifyBackground" in ds6 and '"mcpNotify"' in mcp_cc)
check("r6 MCP confirmations go to remote channels", "mcpRemoteAsk" in ai6 and "mcpRemoteAnswer" in ai6)

ext9 = read("src/module_ext.cc")
shields9 = read("src/shields.cc")
shell9 = read("src/shell.cc")
host9 = read("src/module_host_main.cc")
mods9 = read("src/modules.cc")
names9 = {m["name"] for m in contract["methods"]}
check("§9 page activity observation (click/input/submit/resource/mutation)", {"page.observe", "page.unobserve", "page.observers"} <= names9 and "modulePageEvent" in shell9 and "RootedModuleExtResource" in shields9 and "__rootedObsSet" in ext9)
check("§9 response substitution (hooks respond)", "respond" in next(m for m in contract["methods"] if m["name"] == "hooks.register")["params"]["properties"]["action"]["enum"] and "GetResourceHandler" in shields9 and "CefStreamResourceHandler" in ext9)
check("§9 blocker override by module", "shields.override" in names9 and shields9.count("RootedModuleExtShieldsDecision") == 2)
check("§9 popup interception", "popups.intercept" in names9 and shell9.count("RootedModuleExtPopupDecision") == 2)
check("§9 cookie change watch + remote notify", {"cookies.watch", "notify.remote"} <= names9 and "VisitUrlCookies" in ext9 and "RootedNotifyBackground" in ext9)
check("§9 owner-scoped events reach only the owning module", "targetModule" in host9 and "targetModule" in ext9)
check("§9 consent lists dangerous permissions and warns about internet access", "DangerousPermissionsText" in mods9 and "имеет доступ в интернет" in mods9)
check("§9 new source built", "src/module_ext.cc" in cmake)

# Round 8 (owner).
jump8 = read("src/jumplist.cc"); ai8 = read("ui-source/ai.js"); rt8 = read("ui-source/ai-runtime.js"); omni8 = read("ui-source/omnibox.js")
check("r8 jump list: custom icon, two tasks, Сайты/Недавние", "g_rootedTaskIconPath" in jump8 and "Новое приватное окно" in jump8 and "BookmarksJson" in jump8 and "HistoryJson" in jump8)
check("r8 Steam MCP: local server + guarded game close", (ROOT / "mcp" / "steam-mcp.mjs").exists() and "steam_close_game" in read("mcp/steam-mcp.mjs") and "steamapps" in read("mcp/steam-mcp.mjs") and "steam-mcp.mjs" in read("src/mcp.cc"))
check("r8 bookmarks bar wheel scroll", "bookmark" in read("ui-source/app.js").lower() and "wheel" in read("ui-source/app.js"))
check("r8 chats run concurrently (per-chat runs, per-call native binding)", "runs = new Map()" in ai8 and "waiters.get(target)" in ai8 and "pump(target = chat)" in ai8 and 'chatId: run.chat.id' in ai8 and '(cmd=="aiTool"||cmd=="aiCheckpoint")&&d->HasKey("chatId")' in read("src/ai.cc"))
check("r8 sensitive-content auto-retry clears paused notices", "sensitiveDelays" in rt8 and "sensitive content" in rt8 and '"err:"+(item.resumeUser||item.id)' in ai8)
check("r8 model menu item removed", 'id="modelOptions"' not in read("ui-source/ai.html"))
check("r8 search suggestions survive typing", "keepPrefix(remote)" in omni8 and "remoteSeq" in omni8)
# 8.9.9.4 (owner): the popups are square child windows again (DWM-rounded owned
# windows appeared before the browser on start/restore); still no region.
check("8.9.9.4 popups are square child windows, no region", "RootedPopupWindowInfo(wi,main_window_,DownloadsRect()" in panels and "RootedPopupWindowInfo(window_info, main_window_, rect, true)" in shell and "wi.SetAsChild(owner,client)" in panels and "SetAsPopup" not in panels and "SetWindowRgn" not in panels.split("void RootedPopupPlace")[0])
check("r8 Brave-like downloads popup with native file icons", "Последние скачанные файлы" in read("ui-source/downloads-popup.html") and "Все скачанные файлы" in read("ui-source/downloads-popup.html") and "downloadIcon" in read("ui-source/downloads.js") and "RootedFileIconDataUri" in shell and "SHGetFileInfoW" in read("src/import_wizard.cc"))
check("r8 settings gates ignore #section fragments (MCP user-only bug)", 'find_first_of("#?")' in shell and 'if(cmd.rfind("mcp",0)==0){\n    const std::string url=page_url();' in shell)

check("r8 AI panel MCP commands reach the panel dispatcher (not the settings gate)", 'if(cmd.rfind("mcp",0)==0&&shell_->IsAI(browser))return shell_->HandlePanelCommand(' in shell and 'if(cmd.rfind("mcp",0)==0)return RootedMcpQuery(cmd,d,cb,true,false);' in panels)

css8 = read("ui-source/common.css")
check("r8 no white press flash: no :active transforms, no native drag image on internal pages", ".nav-link:active{transform" not in css8 and ".button:active:not(:disabled),.quiet-button:active:not(:disabled),.icon-button:active:not(:disabled){transform" not in css8 and "-webkit-user-drag:none" in css8 and 'addEventListener("dragstart"' in read("ui-source/common.js") and ".submit:active { transform" not in read("ui-source/newtab-base.html"))

cjs8 = read("ui-source/common.js"); art8 = read("ui-source/agent-runtime.js")
check("r8 hotfix 4: narrow settings chip row scrolls with wheel/drag", 'nav.addEventListener("wheel"' in cjs8 and "nav.scrollLeft += delta * unit" in cjs8 and "setPointerCapture" in cjs8)
check("r8 hotfix 4: finished/stopped sub-agents leave the live box", "SUBAGENT_LINGER" in ai8 and "job.endedAt ||= Date.now()" in art8 and "job.endedAt=Date.now()" in art8)

# Round 8 hotfix 5.
mcp5 = read("src/mcp.cc"); mset5 = read("ui-source/mcp-settings.js"); sh5 = read("src/shell.cc"); dz5 = read("src/design.cc")
dp5 = read("ui-source/design-page.js"); dl5 = read("ui-source/downloads.js"); sch5 = read("src/scheme.cc"); b5 = read("ui-source/build.py")
check("r8 hotfix 5: plan card lingers then leaves (no stuck plan)", "PLAN_LINGER" in ai8 and "planEndedAt" in ai8 and "planVisible" in ai8)
check("r8 hotfix 5: sub-agent card shows the task message from ROOTED AI", "subagent-message" in ai8 and "Сообщение от ROOTED AI" in ai8)
check("r8 hotfix 5: MCP multi-account (settings + AI switch when allowed)", all(x in mcp5 for x in ('"mcpAccounts"', '"mcpAccountSave"', '"mcpAccountUse"', '"mcpServerOptions"', "aiSwitch", "activeAccount")) and "mcpSwitchAccount" in ai8 and "accountsBlock" in mset5)
check("r8 hotfix 5: bottom tabs layout native + API", '"bottom"' in dz5 and "ContentRect()" in sh5 and "PlaceOmniboxAbove" in read("src/omnibox_policy.h") and '"bottom"' in read("ui-source/design-api.js"))
check("r8 hotfix 5: downloads page uses popup-style rows", "dl-row" in dl5 and "dl-day" in dl5)
check("r8 hotfix 5: rich presets use layouts and bundled media", all(x in dp5 for x in ('tabsPosition:"left"', 'tabsPosition:"right"', 'tabsPosition:"bottom"', "rooted://app/bg-nebula.webm", "rooted://app/bg-dunes.svg")) and '"/bg-nebula.webm"' in sch5 and '"video/webm"' in sch5 and "b64decode" in b5)

# Round 8 hotfix 6: extra MCP accounts inherit shared app-level fields.
tg6 = mcp5[mcp5.index('{"id":"telegram"'):mcp5.index('{"id":"discord"')]
check("r8 hotfix 6: Telegram api_id/api_hash are shared app credentials", tg6.count('"shared":true') == 2 and '"accountHint"' in tg6 and '"key":"password2fa"' in tg6 and '"required":true,"shared":true' in tg6)
check("r8 hotfix 6: extra account save skips inherited required fields", "PrimaryHas(server, f)" in mcp5 and "&& !inherited" in mcp5 and "FieldsOf(server)" in mcp5)
check("r8 hotfix 6: runtime overlay inherits shared fields from the primary account", 'f->GetBool("shared") && PrimaryHas(server, f)' in mcp5 and "acc_secrets" in mcp5)
check("r8 hotfix 6: account form hides inherited fields under an optional block", "mcp-account-shared" in mset5 and "берутся из основного аккаунта" in mset5 and "preset.accountHint" in mset5)
# Round 8 hotfix 7: QR sign-in in settings, Steam key per account, session bar.
mcp7 = read("src/mcp.cc"); mset7 = read("ui-source/mcp-settings.js"); sh7 = read("src/shell.cc")
check("r8 hotfix 7: Telegram QR sign-in right in MCP settings (mcpLogin)", '"mcpLogin"' in mcp7 and '"loginStatus":"telegram-status"' in mcp7 and "loginPanel(" in mset7 and 'call("mcpLogin"' in mset7)
check("r8 hotfix 7: Steam Web API key is a visible per-account field", '"key":"apiKey","label":"Steam Web API key","secret":true,"env":"STEAM_API_KEY"}' in mcp7)
check("r8 hotfix 7: session bar follows live theme changes", "s->PushEventTo(s->session_browser_,e)" in sh7)
check("r8 hotfix 7: session bar is a DWM-rounded popup, new icon", "RootedPopupWindowInfo(wi,main_window_,rect,false)" in sh7 and "RootedPopupRound(browser->GetHost()->GetWindowHandle());::ShowWindow" in sh7 and "ic('session-tabs')" in read("ui-source/build.py") and '"session-tabs"' in read("ui-source/common.js"))
# Tab icons of rooted:// pages: line SVG from the shared icon set, no emoji.
app8 = read("ui-source/app.js"); com8 = read("ui-source/common.js"); css8 = read("ui-source/chrome.css")
check("tabs: rooted:// pages get their section SVG icon", "function systemPageIcon(url)" in app8 and "window.RootedUI.icon(systemIcon)" in app8 and 'fav.className = systemIcon ? "fav fav-system" : "fav"' in app8 and ".fav.fav-system svg" in css8)
check("tabs: every system page maps to a defined icon", all(("\n    "+n+":") in com8 or ('"'+n+'":') in com8 or ("\n    "+n+": ") in com8 for n in ["settings","history","bookmark","downloads","shield","palette","automation","modules","import","keyboard","key","sparkle","newtab","archive","warning"]))
import re as _re
check("tabs: no emoji in tab icon map", not _re.search("[\U0001F300-\U0001FAFF\u2600-\u27BF]", app8[app8.index("SYSTEM_PAGE_ICONS"):app8.index("function systemPageIcon")]))

if FAILURES:
    print(f"{len(FAILURES)} failure(s)")
    sys.exit(1)
print("BUGS-r8955 offline contract: PASS")
