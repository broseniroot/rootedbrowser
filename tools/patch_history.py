import io, sys

def patch(path, pairs):
    src = io.open(path, encoding='utf-8').read()
    for old, new in pairs:
        if old not in src:
            print("MISS in", path, ":", old[:60].replace('\n', ' '))
        src = src.replace(old, new)
    io.open(path, 'w', encoding='utf-8').write(src)
    print("patched", path)

# ---------- shell.cc ----------
c = io.open('shell.cc', encoding='utf-8').read()

c = c.replace("""bool ContentClient::OnBeforeBrowse(CefRefPtr<CefBrowser>,
                                   CefRefPtr<CefFrame> frame,
                                   CefRefPtr<CefRequest>,
                                   bool,
                                   bool is_redirect) {
  CEF_REQUIRE_UI_THREAD();
  // Server redirects (DDG's &ia=web, google's sca_esv) ALSO pass through
  // here with is_redirect=true; arming on them re-recorded restored tabs
  // on every session restore and duplicated search-result visits. Arm on
  // real navigations only.
  if (!is_redirect && frame && frame->IsMain()) {
    shell_->OnNavStarted(tab_id_);
  }
  return false;
}""",
"""bool ContentClient::OnBeforeBrowse(CefRefPtr<CefBrowser>,
                                   CefRefPtr<CefFrame> frame,
                                   CefRefPtr<CefRequest> request,
                                   bool,
                                   bool) {
  CEF_REQUIRE_UI_THREAD();
  // Chromium-style: snapshot every main-frame navigation hop. The LAST hop
  // before load end carries the chain verdict (CHAIN_END / redirect flags),
  // and the visit is recorded once from that snapshot (see OnLoading).
  if (frame && frame->IsMain()) {
    shell_->OnNavStarted(tab_id_, request->GetURL().ToString(),
                         static_cast<uint32_t>(request->GetTransitionType()));
  }
  return false;
}

void ContentClient::OnLoadError(CefRefPtr<CefBrowser> browser,
                                CefRefPtr<CefFrame> frame,
                                ErrorCode error_code,
                                const CefString& error_text,
                                bool aborted) {
  CEF_REQUIRE_UI_THREAD();
  if (frame && frame->IsMain() && !aborted) {
    shell_->OnNavFailed(tab_id_);
  }
}""")

c = c.replace("""void RootedShell::OnNavStarted(int64_t id) {
  TabIt it = Find(id);
  if (it == tabs_.end()) {
    return;
  }
  it->pending_record = true;
  HideMenu();  // navigating away closes the floating menu
}""",
"""void RootedShell::OnNavStarted(int64_t id, const std::string& url,
                               uint32_t transition) {
  TabIt it = Find(id);
  if (it == tabs_.end()) {
    return;
  }
  it->nav_url = url;
  it->nav_transition = transition;
  it->nav_failed = false;
  HideMenu();  // navigating away closes the floating menu
}

void RootedShell::OnNavFailed(int64_t id) {
  TabIt it = Find(id);
  if (it != tabs_.end()) {
    it->nav_failed = true;
  }
}""")

c = c.replace("""  it->loading = loading;
  it->can_back = can_back;
  it->can_forward = can_forward;
  SendTabsState();
}""",
"""  it->loading = loading;
  it->can_back = can_back;
  it->can_forward = can_forward;
  if (!loading && !it->seed) {
    // A load just settled: record ONE visit, Chromium-style. Redirect hops
    // that are not the chain end are merged into the chain, not recorded.
    const uint32_t t = it->nav_transition;
    const bool redirect_hop =
        (t & TT_IS_REDIRECT_MASK) && !(t & TT_CHAIN_END_FLAG);
    if (!it->nav_failed && !it->nav_url.empty() &&
        it->nav_url.rfind("rooted://", 0) != 0 &&
        it->url != it->hist_url && !redirect_hop) {
      it->hist_url = it->url;
      RootedStorage::AddVisit(it->url, it->title, it->fav);
    }
    it->nav_failed = false;
  }
  if (it->seed && !loading) {
    // Restored tab's first load settled: baseline, no visit recorded.
    it->seed = false;
    it->hist_url = it->url;
  }
  SendTabsState();
}""")

c = c.replace("""  it->url = url;
  if (it->browser) {
    it->pending_record = true;  // explicit user jump: record on commit
    it->browser->GetMainFrame()->LoadURL(url);
    FocusContent();
  }
  SendTabsState();""",
"""  it->url = url;
  if (it->browser) {
    it->browser->GetMainFrame()->LoadURL(url);
    FocusContent();
  }
  SendTabsState();""")

# Drop the old commit-time recording block inside OnUrl.
start = c.find("  it->url = std::move(url);")
old_block_start = c.find("void RootedShell::OnUrl(int64_t id, std::string url) {")
new_onurl = """void RootedShell::OnUrl(int64_t id, std::string url) {
  TabIt it = Find(id);
  if (it == tabs_.end()) {
    return;
  }
  it->url = std::move(url);
  SendTabsState();
}
"""
end = c.find("\n}\n", old_block_start)
c = c[:old_block_start] + new_onurl + c[end + 3:]

# OnTitle: refresh title of the recorded entry (no dates/counts).
c = c.replace("""  it->title = std::move(title);
  // History was already recorded at commit (OnUrl). Title churn here only
  // refreshes the stored entry — never dates, never counts.
  if (!it->seed && !it->url.empty() && it->url.rfind("rooted://", 0) != 0 &&
      it->url == it->hist_url) {
    RootedStorage::UpdateVisitMeta(it->url, it->title, it->fav);
  }
  SendTabsState();""",
"""  it->title = std::move(title);
  // History was recorded at load end (OnLoading). Title churn here only
  // refreshes the stored entry — never dates, never counts.
  if (!it->seed && !it->url.empty() && it->url.rfind("rooted://", 0) != 0 &&
      it->url == it->hist_url) {
    RootedStorage::UpdateVisitMeta(it->url, it->title, it->fav);
  }
  SendTabsState();""")
io.open('shell.cc', 'w', encoding='utf-8').write(c)

# ---------- shell.h ----------
h = io.open('shell.h', encoding='utf-8').read()
h = h.replace("""    std::string hist_url;  // last URL recorded into history for this tab
    bool seed = false;     // restored from session: first load is not a visit
    bool pending_record = false;  // nav in flight: record at commit (OnUrl)""",
"""    std::string hist_url;  // last URL recorded into history for this tab
    bool seed = false;     // restored from session: first load is not a visit
    // In-flight navigation snapshot (per OnBeforeBrowse hop; the LAST hop
    // before load end carries the chain verdict flags).
    std::string nav_url;
    uint32_t nav_transition = 0;
    bool nav_failed = false;""")
h = h.replace("""  // Main-frame navigation started: mark the tab so the visit is recorded at
  // commit (OnUrl) — fast, and redirects/title churn never inflate.
  void OnNavStarted(int64_t id);""",
"""  // Main-frame navigation hop: store snapshot; visit recorded at load end.
  void OnNavStarted(int64_t id, const std::string& url, uint32_t transition);
  void OnNavFailed(int64_t id);""")
h = h.replace("""  void OnLoadEnd(CefRefPtr<CefBrowser> browser,
                 CefRefPtr<CefFrame> frame,
                 int http_status_code) override;

  bool OnProcessMessageReceived(CefRefPtr<CefBrowser> browser,
                                CefRefPtr<CefFrame> frame,
                                CefProcessId source_process,
                                CefRefPtr<CefProcessMessage> message) override;

 private:
  RootedShell* shell_;

  IMPLEMENT_REFCOUNTING(ContentClient);""",
"""  void OnLoadEnd(CefRefPtr<CefBrowser> browser,
                 CefRefPtr<CefFrame> frame,
                 int http_status_code) override;
  void OnLoadError(CefRefPtr<CefBrowser> browser,
                   CefRefPtr<CefFrame> frame,
                   ErrorCode error_code,
                   const CefString& error_text,
                   bool aborted) override;

  bool OnProcessMessageReceived(CefRefPtr<CefBrowser> browser,
                                CefRefPtr<CefFrame> frame,
                                CefProcessId source_process,
                                CefRefPtr<CefProcessMessage> message) override;

 private:
  RootedShell* shell_;

  IMPLEMENT_REFCOUNTING(ContentClient);""")
io.open('shell.h', 'w', encoding='utf-8').write(h)
print("ALL DONE")
