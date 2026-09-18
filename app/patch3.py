import pathlib, sys

ROOT = pathlib.Path('/data/proj/app')
applied = 0


def sub(rel, old, new, count=1):
    global applied
    p = ROOT / rel
    s = p.read_text(encoding='utf-8')
    n = s.count(old)
    if n != count:
        sys.exit('ANCHOR MISS %s: expected %d got %d\n---\n%s' % (rel, count, n, old[:300]))
    p.write_text(s.replace(old, new), encoding='utf-8')
    applied += 1


# ---------------------------------------------------------------- session sheet
# The sheet fills its clipped native window again: no theme-coloured bleed box
# behind the card, and the renderer paints the same radius the region clips.
sub('src/shell.cc',
    'RootedUnclipPopupWindow(session_browser_->GetHost()->GetWindowHandle())',
    'RootedClipPopupWindow(session_browser_->GetHost()->GetWindowHandle())')
sub('src/shell.cc',
    'RootedUnclipPopupWindow(hwnd);::ShowWindow(hwnd,session_ready_?SW_SHOWNOACTIVATE:SW_HIDE);',
    'RootedClipPopupWindow(hwnd);::ShowWindow(hwnd,session_ready_?SW_SHOWNOACTIVATE:SW_HIDE);')
sub('src/shell.cc',
    'void RootedUnclipPopupWindow(HWND hwnd) {\n  if(!hwnd||!::IsWindow(hwnd))return;::SetWindowRgn(hwnd,nullptr,TRUE);\n}\n',
    '')
sub('src/shell.cc',
    '''  // 14px of the box is bleed the page paints in the theme background so the
  // sheet's rounded card is anti-aliased by the renderer, not cut by a region.
  const int w=(std::min)(::MulDiv(444,dpi,96),(std::max)(280,static_cast<int>(rc.right)-24));
  const int h=::MulDiv(244,dpi,96);const int margin=::MulDiv(7,dpi,96);''',
    '''  // The sheet fills its window: the page paints the same 16px radius the window
  // region clips, so the corners match every other popup surface.
  const int w=(std::min)(::MulDiv(430,dpi,96),(std::max)(280,static_cast<int>(rc.right)-24));
  const int h=::MulDiv(230,dpi,96);const int margin=::MulDiv(14,dpi,96);''')

sub('ui-source/common.css',
    '''/* Round 8.9.3: the restore sheet draws its own anti-aliased card inside an
   unclipped native window, so edges stay smooth even without a background. */
body[data-page="session"]{border-radius:0;overflow:hidden;background:var(--bg);border:0;padding:7px;box-sizing:border-box}''',
    '''/* Round 8.9.4: the restore sheet fills its clipped window and paints the same
   16px radius, so no square backdrop shows and the edges stay smooth. */
body[data-page="session"]{border-radius:16px;overflow:hidden;background:var(--dialog);border:1px solid var(--line);padding:0;box-sizing:border-box}''')
sub('ui-source/common.css',
    '''body[data-page="session"] .popup-body{border-radius:16px;overflow:hidden;background:var(--dialog);border:1px solid var(--line);box-shadow:0 18px 48px #0006}
body[data-page="session"] #rooted-design-background{top:7px;right:7px;bottom:7px;left:7px;border-radius:16px;overflow:hidden}''',
    '''body[data-page="session"] .popup-body{border-radius:inherit;overflow:hidden;background:transparent;border:0;box-shadow:none}
body[data-page="session"] #rooted-design-background{top:0;right:0;bottom:0;left:0;border-radius:inherit;overflow:hidden}''')
sub('ui-source/common.css',
    'body.session-sheet{border-radius:0;box-shadow:none;background:var(--bg)}',
    'body.session-sheet{border-radius:16px;box-shadow:none;background:var(--dialog)}')

# ------------------------------------------------------- omnibox completion gate
# Real browsers complete from the first character; only secrets, hosts, paths and
# long identifiers stay on the device.
sub('src/omnibox_policy.h',
    'if(q.size()<2 || q.size()>320 || q.rfind("? ",0)==0)return false;',
    'if(q.empty() || q.size()>320 || q.rfind("? ",0)==0)return false;')
sub('ui-source/omnibox-core.js',
    "return q.length >= 2 && q.length <= 160",
    "return q.length >= 1 && q.length <= 160")

# A second keyless source for engines that answer nothing for numbers/one letter.
sub('src/omnibox_policy.h',
    'inline bool OmniboxSuggestionsEnabled(',
    '''// DuckDuckGo and Brave return nothing for numeric or single-letter queries, so
// one keyless fallback source is tried before the row set stays local. No keys,
// no accounts, no paid endpoints: the chain never repeats the same host.
inline std::string OmniboxSuggestFallbackEndpoint(const std::string& engine) {
  if(engine=="google")return "https://duckduckgo.com/ac/?q=";
  return "https://suggestqueries.google.com/complete/search?client=firefox&q=";
}

inline bool OmniboxSuggestionsEnabled(''')
sub('src/omnibox.cc',
    '''  const std::string base=rooted::OmniboxSuggestEndpoint(engine);
  if(base.empty()){cb->Success("{\\"items\\":[],\\"status\\":\\"unsupported\\"}");return;}
  const std::string key=engine+"\\n"+q;const auto now=GetTickCount64();''',
    '''  const bool fallback=d->GetBool("fallback");
  const std::string base=fallback?rooted::OmniboxSuggestFallbackEndpoint(engine):rooted::OmniboxSuggestEndpoint(engine);
  if(base.empty()){cb->Success("{\\"items\\":[],\\"status\\":\\"unsupported\\"}");return;}
  const std::string key=engine+(fallback?"\\nfallback\\n":"\\n")+q;const auto now=GetTickCount64();''')

# ------------------------------------------------- omnibox row label and refocus
sub('ui-source/omnibox-popup.js',
    "suggestion:['search','\u041f\u043e\u0434\u0441\u043a\u0430\u0437\u043a\u0430']",
    "suggestion:['search','\u041f\u043e\u0438\u0441\u043a']")
sub('ui-source/omnibox-core.js',
    "name+' \u00b7 \u043f\u043e\u0438\u0441\u043a\u043e\u0432\u0430\u044f \u043f\u043e\u0434\u0441\u043a\u0430\u0437\u043a\u0430'",
    "name+' \u00b7 \u043f\u043e\u0438\u0441\u043a'")
# Returning to a box that already holds a query must query completions again.
sub('ui-source/omnibox.js',
    "input.addEventListener('focus',()=>{++actionEpoch;editing=true;typed=false;",
    "input.addEventListener('focus',()=>{++actionEpoch;editing=true;typed=!!input.value;")
sub('ui-source/omnibox.js',
    '''    timer=setTimeout(async()=>{
      try {
        const result=await rpc({cmd:'omniboxRemote',text:q});
        if(seq!==sequence||!editing||input.value!==q||composing||escapeClosed)return;
        remote=Array.isArray(result.items)?result.items:[];status=result.status||'unavailable';rank();schedulePresent();
      }catch(_){if(seq===sequence&&editing){status='unavailable';schedulePresent();}}
    },170);''',
    '''    timer=setTimeout(async()=>{
      const live=()=>seq===sequence&&editing&&input.value===q&&!composing&&!escapeClosed;
      try {
        let result=await rpc({cmd:'omniboxRemote',text:q});
        if(!live())return;
        let items=Array.isArray(result.items)?result.items:[];
        // Some engines answer nothing for numbers or one letter: ask the shared
        // keyless fallback once before the row set stays local.
        if(!items.length&&['empty','unavailable'].includes(result.status)){
          const second=await rpc({cmd:'omniboxRemote',text:q,fallback:true});
          if(!live())return;
          if(Array.isArray(second.items)&&second.items.length){result=second;items=second.items;}
        }
        remote=items;status=result.status||'unavailable';rank();schedulePresent();
      }catch(_){if(seq===sequence&&editing){status='unavailable';schedulePresent();}}
    },120);''')

# ------------------------------------------------------------------- AI tool path
# An empty allowlist means the request carried no tools: never fabricate a call.
sub('ui-source/ai-core.js',
    'const accepts = name => !!name && (!names || !names.size || names.has(name));',
    'const accepts = name => !!name && (!names || names.has(name));')
sub('ui-source/ai-core.js',
    '"AVAILABLE_AI_TOOLS: " + allowed.map(t => t.name).join(", ") +',
    '''"AVAILABLE_AI_TOOLS: " +
      (allowed.length
        ? allowed.map((t) => t.name).join(", ")
        : "none. Tool calling is disabled by this model profile: answer in plain text and never print tool-call markup.") +''')
# Custom/unknown model profiles support function calling by default; a manual
# profile can still switch it off.
sub('ui-source/model-catalog.js',
    '''      context: 262144,
      maxOutput: 128000,
      tools: false,''',
    '''      context: 262144,
      maxOutput: 128000,
      tools: true,''')

sub('ui-source/ai.js',
    '''          const salvaged = C.recoverCalls(
            answer.text,
            (typeof run !== "undefined" && run && run.allowedTools) || null,
          );
          if (salvaged.calls.length) {
            answer = { ...answer, text: salvaged.text, calls: salvaged.calls };
            assistant.formatRecovered = true;
          }''',
    '''          const offered =
            run && run.allowedTools instanceof Set ? run.allowedTools : null;
          const salvaged =
            offered && offered.size
              ? C.recoverCalls(answer.text, offered)
              : { text: answer.text, calls: [] };
          if (salvaged.calls.length) {
            // Recovered ids were never issued by the provider, so the raw
            // provider turn must not be replayed: the wire layer rebuilds the
            // assistant turn from these calls and the ids stay consistent.
            answer = {
              ...answer,
              text: salvaged.text,
              calls: salvaged.calls,
              output: undefined,
            };
            assistant.formatRecovered = true;
          } else if (!offered || !offered.size) {
            answer = {
              ...answer,
              text:
                (answer.text || "") +
                "\\n\\n_\u0417\u0430\u043f\u0440\u043e\u0441 \u0443\u0448\u0451\u043b \u0431\u0435\u0437 \u0438\u043d\u0441\u0442\u0440\u0443\u043c\u0435\u043d\u0442\u043e\u0432: \u043f\u0440\u043e\u0444\u0438\u043b\u044c \u044d\u0442\u043e\u0439 \u043c\u043e\u0434\u0435\u043b\u0438 \u043e\u0442\u043a\u043b\u044e\u0447\u0438\u043b \u0432\u044b\u0437\u043e\u0432 \u0438\u043d\u0441\u0442\u0440\u0443\u043c\u0435\u043d\u0442\u043e\u0432, \u043f\u043e\u044d\u0442\u043e\u043c\u0443 \u0432\u044b\u0437\u043e\u0432 \u0438\u0437 \u0442\u0435\u043a\u0441\u0442\u0430 \u043d\u0435 \u0432\u044b\u043f\u043e\u043b\u043d\u0435\u043d. \u0412\u043a\u043b\u044e\u0447\u0438\u0442\u0435 \u0438\u043d\u0441\u0442\u0440\u0443\u043c\u0435\u043d\u0442\u044b \u0432 \u043d\u0430\u0441\u0442\u0440\u043e\u0439\u043a\u0430\u0445 \u043c\u043e\u0434\u0435\u043b\u0438 \u0438\u043b\u0438 \u0432\u044b\u0431\u0435\u0440\u0438\u0442\u0435 \u0434\u0440\u0443\u0433\u0443\u044e._",
            };
          }''')
sub('ui-source/ai.js',
    '        assistant.output = answer.output;',
    '        assistant.output = assistant.formatRecovered ? undefined : answer.output;')
sub('ui-source/ai.js',
    '''        assistant.blocks =
          p.kind === "anthropic" ? answer.assistant.content : undefined;''',
    '''        assistant.blocks =
          p.kind === "anthropic" && !assistant.formatRecovered
            ? answer.assistant.content
            : undefined;''')
sub('ui-source/ai.js',
    '        assistant.reasoning_content = answer.assistant.reasoning_content;',
    '''        assistant.reasoning_content = assistant.formatRecovered
          ? undefined
          : answer.assistant.reasoning_content;''')

# ------------------------------------------------------------------------- tests
sub('tests/ai_dsml_offline.mjs',
    'if (failures) {',
    '''test("a request without tools recovers nothing", () => {
  const out = C.recoverCalls(deepseek, new Set());
  assert.equal(out.calls.length, 0);
  assert.equal(out.recovered, false);
  assert.equal(out.text, deepseek);
});

if (failures) {''')

sub('tests/omnibox_core_offline.mjs',
    r"assert.equal(C.remoteAllowed('\u043f\u043e\u0433\u043e\u0434\u0430 \u0437\u0430\u0432\u0442\u0440\u0430'),true);});",
    r"""assert.equal(C.remoteAllowed('\u043f\u043e\u0433\u043e\u0434\u0430 \u0437\u0430\u0432\u0442\u0440\u0430'),true);});
test('single letters and status codes reach completions like real browsers',()=>{for(const s of ['\u043e','x','403','40x','\u043a\u0442\u043e'])assert.equal(C.remoteAllowed(s),true,s);assert.equal(C.remoteAllowed('1234567'),false);});""")

sub('tests/omnibox_policy_offline.cc',
    'for(const auto& s:{"weather tomorrow","\u043f\u043e\u0433\u043e\u0434\u0430 \u0437\u0430\u0432\u0442\u0440\u0430","hello world"})assert(OmniboxRemoteAllowed(s));',
    '''for(const auto& s:{"weather tomorrow","\u043f\u043e\u0433\u043e\u0434\u0430 \u0437\u0430\u0432\u0442\u0440\u0430","hello world","\u043e","x","403"})assert(OmniboxRemoteAllowed(s));
 assert(!OmniboxSuggestFallbackEndpoint("ddg").empty()&&OmniboxSuggestFallbackEndpoint("ddg")!=OmniboxSuggestEndpoint("ddg"));
 assert(!OmniboxSuggestFallbackEndpoint("google").empty()&&OmniboxSuggestFallbackEndpoint("google")!=OmniboxSuggestEndpoint("google"));
 assert(OmniboxSuggestFallbackEndpoint("ddg").rfind("https://",0)==0&&OmniboxSuggestFallbackEndpoint("google").rfind("https://",0)==0);''')

# tidy any double blank line left where the helper was removed
p = ROOT / 'src/shell.cc'
s = p.read_text(encoding='utf-8')
while '\n\n\n' in s:
    s = s.replace('\n\n\n', '\n\n')
p.write_text(s, encoding='utf-8')

for rel in ['src/desktop_services.h', 'src/shell.h']:
    p = ROOT / rel
    s = p.read_text(encoding='utf-8')
    if 'RootedUnclipPopupWindow' in s:
        p.write_text('\n'.join(l for l in s.split('\n') if 'RootedUnclipPopupWindow' not in l), encoding='utf-8')
        print('removed stale declaration from', rel)

print('patch3 applied:', applied, 'edits')
print('--- shell.cc 40-58 ---')
print('\n'.join(('%4d %s' % (i + 40, l)) for i, l in enumerate((ROOT / 'src/shell.cc').read_text(encoding='utf-8').split('\n')[39:58])))
