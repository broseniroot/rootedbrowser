"""Offline lifecycle regression: explicit SOURCE audits and independent MODEL.
No native compilation/execution, CEF callbacks, windows, or external apps.
"""
from pathlib import Path
import unittest
ROOT = Path(__file__).resolve().parents[1]
SHELL = (ROOT/'src/shell.cc').read_text(encoding='utf-8')
HEADER = (ROOT/'src/shell.h').read_text(encoding='utf-8')
EXTERNAL = (ROOT/'src/external_protocol.cc').read_text(encoding='utf-8')


def block(source, start, end):
    a = source.index(start)
    return source[a:source.index(end, a + len(start))]


class SourceContracts(unittest.TestCase):
    def test_last_window_uses_logically_live_shells_not_delayed_hwnd_count(self):
        close = block(SHELL, 'void RootedShell::CloseAll()', 'void RootedShell::DragWindow()')
        primary = block(SHELL, 'RootedShell* RootedShell::Primary()', 'int RootedShell::TabIdForBrowser')
        self.assertIn('!shell->closing_', primary)
        self.assertLess(close.index('closing_ = true'), close.index('Primary() == nullptr'))
        self.assertIn('const bool last_window = (Primary() == nullptr)', close)
        self.assertNotIn('g_aliveWindows == 1', close)
        self.assertIn('if(g_pendingImports==0)RootedArmExitDeadline()', close)

    def test_import_drain_arms_deadline_after_final_callback_without_live_shell(self):
        done = block(SHELL, 'void RootedShell::NoteImportFinished()', 'void RootedShell::CloseAllWindows()')
        self.assertIn('if (g_pendingImports > 0) --g_pendingImports', done)
        self.assertIn('if (g_pendingImports == 0 && !Primary()) RootedArmExitDeadline()', done)
        self.assertIn('QuitIfIdle()', done)
        for start, end in [('static void NoteBrowserClosed()', 'static void NoteWindowClosed()'),
                           ('static void QuitIfIdle()', '// Emergency exit valve')]:
            code = block(HEADER, start, end)
            self.assertIn('g_aliveWindows <= 0 && g_aliveBrowsers <= 0 && g_pendingImports == 0', code)

    def test_cancelled_import_keeps_operation_until_completion_but_detaches_callback(self):
        for start, end in [('void UiCommandHandler::OnQueryCanceled(', 'void UiCommandHandler::CancelBrowserImports('),
                           ('void UiCommandHandler::CancelBrowserImports(', 'void UiCommandHandler::CancelAllImports('),
                           ('void UiCommandHandler::CancelAllImports()', 'bool UiCommandHandler::HandleImport(')]:
            code = block(SHELL, start, end)
            self.assertIn('callback = nullptr', code)
            self.assertIn('RootedImportCancel(', code)
            self.assertNotIn('NoteImportFinished', code)
            self.assertNotIn('queries.erase', code)

    def test_import_completion_is_single_use_without_shell_capture(self):
        code = block(SHELL, 'bool UiCommandHandler::HandleImport(', 'bool UiCommandHandler::OnQuery(')
        self.assertIn('[state, entry, key, importing]', code)
        self.assertIn('if (entry->completed) return', code)
        self.assertIn('entry->completed = true', code)
        self.assertIn('if (!state->closing && reply) reply->Success(report)', code)
        self.assertNotIn('importStatusLegacy', SHELL)
        self.assertLess(code.index('NoteImportStarted()'), code.index('entry->operation = importing'))

    def test_close_wipes_passwords_and_removes_telegram_before_async_browser_close(self):
        code = block(SHELL, 'void RootedShell::CloseAll()', 'void RootedShell::DragWindow()')
        first_close = code.index('CloseBrowser(true)')
        self.assertLess(code.index('RootedPasswordManagerCancelForBrowser'), first_close)
        self.assertLess(code.index('RootedTelegramWindowClosed(main_window_)'), first_close)
        self.assertLess(code.index('RootedExternalProtocolForgetWindow'), first_close)
        self.assertLess(code.index('CancelAllImports'), first_close)

    def test_tab_transfer_and_parking_cancel_sensitive_operations(self):
        transfer = block(SHELL, 'void RootedShell::MoveTabOut(', 'void RootedShell::')
        # Find the full method by the next declaration (not C++ execution).
        self.assertIn('RootedPasswordManagerCancelForBrowser', transfer)
        self.assertIn('CancelBrowserImports', transfer)
        self.assertIn('RootedExternalProtocolInvalidate', transfer)
        close = block(SHELL, 'void RootedShell::CloseTab(', 'void RootedShell::')
        self.assertIn('RootedPasswordManagerCancelForBrowser', close)
        self.assertIn('CancelBrowserImports', close)

    def test_external_navigation_has_real_gesture_parameter_and_cancels_password_offer(self):
        browse = block(SHELL, 'bool ContentClient::OnBeforeBrowse(', 'void ContentClient::OnRenderProcessTerminated(')
        self.assertIn('bool user_gesture', browse)
        external = browse[browse.index('if (request && RootedIsExternalProtocol'):browse.index('shell_->BeforeContentBrowse')]
        self.assertLess(external.index('RootedPasswordManagerCancelForBrowser'), external.index('return true'))
        self.assertIn('user_gesture)', external)
        self.assertIn('RootedExternalProtocolRegisterWindow(main_window_)', SHELL)

    def test_external_prompt_revalidates_after_modal_and_before_shell_execute(self):
        code = block(EXTERNAL, 'void ConfirmLaunch(', 'class ProtocolHandler')
        confirmed = code.index('if (answer != IDYES || !CurrentSource(source, state)) return')
        self.assertLess(confirmed, code.index('ShellExecuteExW'))
        self.assertIn('current_app.executable != app.executable', code)
        self.assertIn('info.lpParameters = nullptr', code)
        self.assertIn('found->second != state || state->epoch != source.epoch', EXTERNAL)
        self.assertIn('allow_os_execution = false', EXTERNAL)


class LifecycleModel:
    """Independent contract model. Does not purport to execute shell.cc."""
    def __init__(self, windows, browsers, imports=0):
        self.closing = [False] * windows
        self.hwnds, self.browsers, self.imports = windows, browsers, imports
        self.shutdowns = 0
        self.armed = False

    def close(self, i):
        if self.closing[i]: return
        self.closing[i] = True
        if all(self.closing):
            self.shutdowns += 1
            self.armed = self.imports == 0

    def finish_import(self):
        if self.imports > 0: self.imports -= 1
        if self.imports == 0 and all(self.closing): self.armed = True

    def can_quit(self):
        return self.hwnds <= 0 and self.browsers <= 0 and self.imports == 0


class ModelContracts(unittest.TestCase):
    def test_rapid_multiwindow_close_before_any_hwnd_callback_still_shutdowns_once(self):
        for count in range(1, 9):
            model = LifecycleModel(count, count * 3)
            for i in range(count):
                model.close(i)
                self.assertEqual(model.shutdowns, int(i == count - 1))
            self.assertEqual(model.hwnds, count)
            self.assertTrue(model.armed)
            model.close(0)
            self.assertEqual(model.shutdowns, 1)
            self.assertFalse(model.can_quit())

    def test_imports_can_finish_before_or_after_browser_teardown_without_early_exit(self):
        for imports_first in (False, True):
            model = LifecycleModel(2, 5, 2)
            model.close(0); model.close(1)
            self.assertFalse(model.armed)
            if not imports_first: model.hwnds = model.browsers = 0
            self.assertFalse(model.can_quit())
            model.finish_import(); self.assertFalse(model.armed)
            model.finish_import(); self.assertTrue(model.armed)
            if imports_first:
                self.assertFalse(model.can_quit())
                model.hwnds = model.browsers = 0
            self.assertTrue(model.can_quit())

    def test_import_completion_in_a_live_window_does_not_arm_exit_watchdog(self):
        model = LifecycleModel(2, 5, 1)
        model.close(0); model.finish_import()
        self.assertFalse(model.armed); self.assertFalse(model.can_quit())


if __name__ == '__main__':
    print('SOURCE contracts + independent lifecycle MODEL; native behavior not executed.', flush=True)
    unittest.main(verbosity=2)
