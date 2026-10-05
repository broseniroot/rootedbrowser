"""Offline source audit for the downloads stall fixes (docs/DOWNLOADS-STALL-ANALYSIS.md).
No native compilation/execution, CEF callbacks or real transfers: Windows build required.
"""
from pathlib import Path
import unittest
ROOT = Path(__file__).resolve().parents[1]
read = lambda p: (ROOT / p).read_text(encoding='utf-8')
PANELS, SHELL, HEADER = read('src/panels.cc'), read('src/shell.cc'), read('src/shell.h')
STORAGE, MAIN, AUTOMATION = read('src/storage.cc'), read('src/rooted_main.cc'), read('src/automation.cc')
UI, BUILD = read('ui-source/downloads.js'), read('ui-source/build.py')


def block(source, start, end):
    a = source.index(start)
    return source[a:source.index(end, a + len(start))]


class DownloadsStall(unittest.TestCase):
    def test_one_registry_per_process_not_per_window(self):  # cause D
        self.assertNotIn('download_client_', HEADER + SHELL + PANELS)
        self.assertIn('static DownloadClient* Get();', HEADER)
        self.assertIn('(DownloadClient::Get()); }', HEADER)
        self.assertIn('static void PushDownloadEvent(', HEADER)
        push = block(SHELL, 'void RootedShell::PushDownloadEvent(', 'void RootedShell::OpenDownload(')
        self.assertIn('ActiveDownloads()', push)

    def test_interrupted_keeps_item_and_reason(self):  # cause B
        updated = block(PANELS, 'void DownloadClient::OnDownloadUpdated(', 'void DownloadClient::Finish(')
        self.assertIn('GetInterruptReason()', updated)
        self.assertIn('const bool done=state=="completed"||state=="cancelled";', updated)
        self.assertIn('if(!done)live[id]=Json(d);else Finish(id,item->GetId());', updated)
        self.assertNotIn('ids.erase', updated)
        self.assertIn('d->SetString("reason",reason)', updated)
        control = block(PANELS, 'bool DownloadClient::Control(', 'bool DownloadClient::Forget(')
        self.assertIn('action!="retry"', control)
        self.assertIn('state!="paused"&&state!="interrupted"', control)

    def test_closed_tab_keeps_source_browser_while_downloading(self):  # cause A
        close = block(SHELL, 'void RootedShell::CloseTab(', 'void RootedShell::ActivateTab(')
        self.assertIn('else if (KeepDownloadSource(browser))', close)
        self.assertLess(close.index('TabPoolEnabled()'), close.index('KeepDownloadSource(browser)'))
        all_ = block(SHELL, 'void RootedShell::CloseAll()', 'void RootedShell::DragWindow()')
        self.assertIn('if (!last_window && KeepDownloadSource(tab.browser)) continue;', all_)
        keep = block(PANELS, 'bool DownloadClient::Keep(', 'void DownloadClient::ReleaseIdle(')
        self.assertIn('SetParent(child,keeper_)', keep)
        self.assertIn('SetAudioMuted(true)', keep)
        self.assertIn('RootedShell::DownloadSourceClosed(browser);', block(SHELL, 'void ContentClient::OnBeforeClose(', 'void ContentClient::OnTitleChange('))
        gone = block(PANELS, 'void DownloadClient::BrowserGone(', 'bool DownloadClient::Control(')
        self.assertIn('"detached"', gone)

    def test_remove_and_clear_use_live_registry(self):  # cause C
        remove = block(STORAGE, 'bool RootedStorage::RemoveDownload(', 'void RootedStorage::ClearDownloads(')
        self.assertNotIn('"progress"', remove)
        self.assertIn('RootedShell::RemoveDownloadRow(', SHELL)
        self.assertIn('RootedShell::RemoveDownloadRow(', AUTOMATION)
        self.assertNotIn('RootedStorage::RemoveDownload(', SHELL + AUTOMATION)
        self.assertIn('RootedShell::ClearDownloadRows(', SHELL)
        self.assertIn('if(downloads->IsActive(id))return -1;', PANELS)

    def test_exit_confirms_cancels_and_second_launch_waits(self):  # point 6
        all_ = block(SHELL, 'void RootedShell::CloseAll()', 'void RootedShell::DragWindow()')
        self.assertLess(all_.index('ShutdownDownloads()'), all_.index('RootedArmExitDeadline()'))
        self.assertIn('L"RootedExiting"', all_)
        self.assertIn('tabs_.size() > 1 || ExitCancelsDownloads()', SHELL)
        self.assertIn('"&downloads="', SHELL)
        self.assertIn('id="downloadsNote" hidden', BUILD)
        self.assertIn('shell->IsClosing()', MAIN)
        self.assertIn('WaitForSingleObject(instance_mutex, 30000)', MAIN)
        self.assertIn('GetPropW(target, L"RootedExiting")', MAIN)

    def test_ui_reasons_watchdog_and_retry(self):  # points 3, 4, 7
        for text in ["expired:'Ссылка истекла'", "d.retry===true", 'STALL_MS=30000', "'Нет ответа · '", "action:'retry'", 'result.active']:
            self.assertIn(text, UI)
        self.assertIn('case 34:case 36:return "expired";', PANELS)

    def test_restart_from_original_address(self):  # refined plan point 3, 6
        control = block(PANELS, 'bool DownloadClient::Control(', 'bool DownloadClient::CanRetry(')
        self.assertIn('Restart(id)', control)
        self.assertIn('RetryStuckDownload', control)
        restart = block(PANELS, 'bool DownloadClient::Restart(', 'bool DownloadClient::Forget(')
        self.assertLess(restart.index('Finish(id,0)'), restart.index('old->Cancel()'))
        self.assertIn('StartDownload(url)', restart)
        before = block(PANELS, 'bool DownloadClient::OnBeforeDownload(', 'void DownloadClient::OnDownloadUpdated(')
        self.assertIn('GetOriginalUrl()', before)
        self.assertIn('restarts_.find(url)', before)
        self.assertIn('!incognito?url:std::string()', before)
        self.assertIn('"url"', STORAGE)
        self.assertIn('\\"retry\\":true', STORAGE)


if __name__ == '__main__':
    unittest.main()
