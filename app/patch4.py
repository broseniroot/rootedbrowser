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


# =============================================================== suggestion click
# The suggestion card is a separate native child window. Pressing it moves native
# focus, the chrome page blurs and hides the popup, and the window is gone before
# a "click" event can fire - so only Enter ever worked. Commit on press instead,
# and let both the native layer and the chrome page honour a press that arrives
# while the popup is already closing.

sub('ui-source/omnibox-popup.js',
    "  let model=null,signature='',frame=0;",
    "  let model=null,signature='',frame=0,pressed=-1;")
sub('ui-source/omnibox-popup.js',
    "      signature=next;list.replaceChildren();",
    "      signature=next;pressed=-1;list.replaceChildren();")
sub('ui-source/omnibox-popup.js',
    "        el.addEventListener('pointerdown',event=>event.preventDefault());\n"
    "        el.addEventListener('click',event=>choose(i,event));el.addEventListener('auxclick',event=>{if(event.button===1)choose(i,event);});",
    "        // Pressing this window takes native focus, which hides the popup before\n"
    "        // a click can be delivered: commit on press and ignore the later click.\n"
    "        el.addEventListener('pointerdown',event=>{if(event.button!==0&&event.button!==1){event.preventDefault();return;}pressed=i;choose(i,event);});\n"
    "        el.addEventListener('click',event=>{if(pressed===i){pressed=-1;event.preventDefault();return;}choose(i,event);});\n"
    "        el.addEventListener('auxclick',event=>{if(event.button!==1)return;if(pressed===i){pressed=-1;event.preventDefault();return;}choose(i,event);});")
sub('ui-source/omnibox-popup.js',
    "else if(detail?.type==='omniboxHidden'){model=null;signature='';list.replaceChildren();}",
    "else if(detail?.type==='omniboxHidden'){model=null;signature='';pressed=-1;list.replaceChildren();}")

# --- native: keep the dismissed model for a moment so a press still resolves.
sub('src/omnibox.cc',
    'struct State {',
    '// A press inside the suggestion window blurs the omnibox, so the hide request\n'
    '// and the press race each other. The dismissed model stays resolvable for this\n'
    '// long, which is far below any human double-click follow-up.\n'
    'constexpr ULONGLONG kChooseGraceMs=700;\n'
    'struct State {')
sub('src/omnibox.cc',
    '  int64_t tab_id=0;\n',
    '  int64_t tab_id=0,pending_tab=0;\n'
    '  CefRefPtr<CefDictionaryValue> pending;\n'
    '  int pending_id=0;\n'
    '  ULONGLONG pending_at=0;\n')
sub('src/omnibox.cc',
    '  const int dismissed=s->model_id;\n'
    '  s->visible=false;s->model=nullptr;++s->model_id;CancelNetwork(s);Animate(s,0,immediate);',
    '  const int dismissed=s->model_id;\n'
    '  // Hand the rows to the grace slot before dropping them: a pointer press that\n'
    '  // caused this hide is still on its way from the suggestion window.\n'
    '  if(s->visible&&s->model){s->pending=s->model;s->pending_id=dismissed;s->pending_tab=s->tab_id;s->pending_at=GetTickCount64();}\n'
    '  s->visible=false;s->model=nullptr;++s->model_id;CancelNetwork(s);Animate(s,0,immediate);')
sub('src/omnibox.cc',
    '      auto rows=s->model?s->model->GetList("rows"):nullptr;const int index=d->GetInt("index");\n'
    '      if(!s->visible||d->GetInt("model")!=s->model_id||s->tab_id!=shell->ActiveId()||!rows||index<0||static_cast<size_t>(index)>=rows->GetSize()||GetAncestor(GetForegroundWindow(),GA_ROOT)!=shell->NativeWindow()){cb->Success("{}");return true;}\n'
    '      auto e=CefDictionaryValue::Create();e->SetString("type",command=="omniboxChoose"?"omniboxChoose":"omniboxHover");e->SetInt("model",s->model_id);e->SetInt("index",index);e->SetBool("newTab",d->GetBool("newTab"));shell->ChromeEvent(Json(e));',
    '      const int index=d->GetInt("index"),wanted=d->GetInt("model");\n'
    '      const bool live=s->visible&&wanted==s->model_id;\n'
    '      // Only a choose may use the grace slot; hovering a closing card is noise.\n'
    '      const bool graced=!live&&command=="omniboxChoose"&&s->pending&&wanted==s->pending_id&&GetTickCount64()-s->pending_at<=kChooseGraceMs;\n'
    '      auto model=live?s->model:(graced?s->pending:nullptr);\n'
    '      auto rows=model?model->GetList("rows"):nullptr;\n'
    '      if(!rows||(live?s->tab_id:s->pending_tab)!=shell->ActiveId()||index<0||static_cast<size_t>(index)>=rows->GetSize()||GetAncestor(GetForegroundWindow(),GA_ROOT)!=shell->NativeWindow()){cb->Success("{}");return true;}\n'
    '      if(graced)s->pending=nullptr;\n'
    '      auto e=CefDictionaryValue::Create();e->SetString("type",command=="omniboxChoose"?"omniboxChoose":"omniboxHover");e->SetInt("model",wanted);e->SetInt("index",index);e->SetBool("newTab",d->GetBool("newTab"));shell->ChromeEvent(Json(e));')

# --- chrome page: honour a press for the model that was just dismissed.
sub('ui-source/omnibox.js',
    "  let engine='ddg',online=false,editing=false,open=false,composing=false,locked=false,typed=false;",
    "  let engine='ddg',online=false,editing=false,open=false,composing=false,locked=false,typed=false;\n"
    "  // Rows of the model dismissed last, kept for a pointer press in flight.\n"
    "  let pending=null;")
sub('ui-source/omnibox.js',
    "  function close(immediate=true,notify=true){\n"
    "    open=false;rows=[];selected=0;locked=false;escapeClosed=true;++job;++sequence;clearTimeout(timer);a11y();live.textContent='';",
    "  function close(immediate=true,notify=true){\n"
    "    // Clicking a row blurs the input, which lands here before the choose event\n"
    "    // arrives: keep the dismissed rows so the click still opens its target.\n"
    "    if(open&&rows.length)pending={model,rows,at:Date.now()};\n"
    "    open=false;rows=[];selected=0;locked=false;escapeClosed=true;++job;++sequence;clearTimeout(timer);a11y();live.textContent='';")
sub('ui-source/omnibox.js',
    "    }else if(ev.type==='omniboxChoose'&&open&&ev.model===model){choose(rows[ev.index],ev.newTab);}",
    "    }else if(ev.type==='omniboxChoose'){\n"
    "      const fresh=open&&ev.model===model,graced=!fresh&&pending&&ev.model===pending.model&&Date.now()-pending.at<2000;\n"
    "      const source=fresh?rows:graced?pending.rows:null;\n"
    "      if(source&&source[ev.index]){if(graced)pending=null;choose(source[ev.index],ev.newTab);}\n"
    "    }")
sub('ui-source/omnibox.js',
    "  input.addEventListener('focus',()=>{++actionEpoch;editing=true;",
    "  input.addEventListener('focus',()=>{++actionEpoch;pending=null;editing=true;")

# ============================================================== link destinations
# Chromium routes opens that need no window handle (plain link clicks with
# rel=noopener, ctrl/middle/shift clicks) through OnOpenURLFromTab, and opens that
# the page can script (window.open, target=_blank with an opener) through
# OnBeforePopup. That handler was missing, so CEF's Alloy default decided the
# surface and ordinary clicks ended up in another tab.
sub('src/shell.h',
    '''  bool OnBeforeBrowse(CefRefPtr<CefBrowser> browser,
                      CefRefPtr<CefFrame> frame,
                      CefRefPtr<CefRequest> request,
                      bool user_gesture,
                      bool is_redirect) override;''',
    '''  bool OnBeforeBrowse(CefRefPtr<CefBrowser> browser,
                      CefRefPtr<CefFrame> frame,
                      CefRefPtr<CefRequest> request,
                      bool user_gesture,
                      bool is_redirect) override;

  // CefRequestHandler: opens that no script can reference (link clicks with
  // rel=noopener, ctrl/middle/shift clicks). An ordinary click stays in the
  // current tab here; only an explicit gesture creates a tab.
  bool OnOpenURLFromTab(CefRefPtr<CefBrowser> browser,
                        CefRefPtr<CefFrame> frame,
                        const CefString& target_url,
                        CefRequestHandler::WindowOpenDisposition target_disposition,
                        bool user_gesture) override;''')

sub('src/shell.cc',
    '''bool ContentClient::OnBeforeBrowse(CefRefPtr<CefBrowser> browser,''',
    '''bool ContentClient::OnOpenURLFromTab(CefRefPtr<CefBrowser> browser,
                                     CefRefPtr<CefFrame> frame,
                                     const CefString& target_url,
                                     CefRequestHandler::WindowOpenDisposition target_disposition,
                                     bool user_gesture) {
  CEF_REQUIRE_UI_THREAD();
  const std::string url = target_url.ToString();
  if (RootedIsExternalProtocol(url)) {
    RootedRequestExternalProtocol(shell_->NativeWindow(), tab_id_, browser, frame, url, user_gesture);
    return true;
  }
  if (url.empty()) return false;
  // Nothing that arrives here can be scripted by the opener, so the disposition
  // alone decides the surface.
  switch (target_disposition) {
    case CEF_WOD_NEW_BACKGROUND_TAB:
      // Ctrl+click and middle click: the user asked for a background tab.
      shell_->NewTab(url, false);
      return true;
    case CEF_WOD_NEW_WINDOW:
    case CEF_WOD_NEW_POPUP:
      // Shift+click and popup-shaped opens: ROOTED has one window, so a
      // foreground tab is the closest match to Chromium's new window.
      shell_->NewTab(url, true);
      return true;
    case CEF_WOD_NEW_FOREGROUND_TAB:
      // An ordinary link click (target=_blank with rel=noopener and friends).
      // Chromium spawns a tab, but no script can reach it, so the click behaves
      // like any other link and navigates the tab the user is looking at.
      if (browser && browser->GetMainFrame()) browser->GetMainFrame()->LoadURL(url);
      return true;
    default:
      // CURRENT_TAB, SINGLETON_TAB, SWITCH_TO_TAB, downloads: let CEF proceed.
      return false;
  }
}

bool ContentClient::OnBeforeBrowse(CefRefPtr<CefBrowser> browser,''')

# window.open without a user gesture is exactly what Chrome's popup blocker
# stops. Keep the window alive (sites must not see "popups blocked") but never
# let it steal the tab the user is reading.
sub('src/shell.cc',
    '''  const bool foreground = target_disposition != CEF_WOD_NEW_BACKGROUND_TAB;''',
    '''  const bool foreground = target_disposition != CEF_WOD_NEW_BACKGROUND_TAB && user_gesture;''')

print('patch4 applied:', applied, 'edits')
