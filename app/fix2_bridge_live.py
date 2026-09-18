#!/usr/bin/env python3
# r8945 patch 2:
#  (a) window.cefQuery exists in every frame (kills "cefQuery is not defined"
#      spam on ordinary pages); the shell-side security gate still rejects
#      every command except media reports from untrusted frames.
#  (b) module mounts / module design overrides are re-applied live on every
#      settings broadcast, so ui.mount / ui.update / ui.unmount take effect
#      without reloading the page.
import sys

# ------------------------------------------------------------------ (a)
P = 'src/rooted_app.h'
s = open(P, encoding='utf-8').read()
old = ('    if(RootedTrustedPage(frame->GetURL().ToString())) '
       'render_router_->OnContextCreated(browser, frame, context);')
new = ('    // window.cefQuery must exist in EVERY context: renderer-side scripts we\n'
       '    // inject (media reporter) run on ordinary web pages too, and a missing\n'
       '    // binding raised "Uncaught ReferenceError: cefQuery is not defined" on\n'
       '    // every non-rooted tab. Authorization stays where it belongs: the\n'
       '    // browser-side gate in UiCommandHandler::OnQuery only accepts commands\n'
       '    // from RootedTrustedPage() frames (media reports excepted).\n'
       '    render_router_->OnContextCreated(browser, frame, context);')
assert s.count(old) == 1, 'anchor: OnContextCreated router registration'
s = s.replace(old, new)
open(P, 'w', encoding='utf-8').write(s)
print('patched', P)

# ------------------------------------------------------------------ (b)
P = 'src/shell.cc'
s = open(P, encoding='utf-8').read()
old = 's->SyncErrorOverlay();s->Layout();RootedRefreshDevTools(s);}'
new = ('for(auto b:{s->ui_browser_,s->menu_browser_,s->ai_browser_,s->downloads_browser_,s->shields_browser_})'
       'if(b&&b->GetMainFrame())RootedModuleV2InjectFrame(b->GetMainFrame());'
       'for(const auto& tab:s->tabs_)if(tab.browser&&RootedTrustedPage(tab.url)&&tab.browser->GetMainFrame())'
       'RootedModuleV2InjectFrame(tab.browser->GetMainFrame());'
       's->SyncErrorOverlay();s->Layout();RootedRefreshDevTools(s);}')
assert s.count(old) == 1, 'anchor: SettingsChanged tail'
s = s.replace(old, new)
open(P, 'w', encoding='utf-8').write(s)
print('patched', P)
