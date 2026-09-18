"""Production C++ parser fixture + explicit source contracts, not Windows/CEF execution."""
from pathlib import Path
import os
import shutil
import subprocess
import tempfile
import unittest
ROOT = Path(__file__).resolve().parents[1]
NATIVE = (ROOT/'src/import_wizard.cc').read_text()
SHELL = (ROOT/'src/shell.cc').read_text()

def section(text, start, end):
    a=text.index(start); return text[a:text.index(end,a+len(start))]

class HtmlImportContracts(unittest.TestCase):
    def test_production_parser(self):
        compiler=os.environ.get('CXX') or shutil.which('g++') or shutil.which('clang++')
        self.assertTrue(compiler, 'A host C++17 compiler is required for this offline fixture')
        with tempfile.TemporaryDirectory() as tmp:
            binary=Path(tmp)/'bookmark-test'
            subprocess.run([compiler,'-std=c++17','-Wall','-Wextra','-Werror','-pedantic',str(ROOT/'tests/bookmark_html_offline.cc'),'-o',str(binary)],check=True,timeout=60)
            subprocess.run([str(binary)],check=True,timeout=30)

    def test_modal_rechecks_before_read_and_uses_com_owners(self):
        code=NATIVE[NATIVE.index('RootedImportHandle RootedImportBookmarksHtml('):]
        self.assertIn('ComOwner<IFileOpenDialog>',code)
        self.assertIn('ComOwner<IShellItem>',code)
        self.assertIn('DialogPath path',code)
        self.assertLess(code.index('dialog.ptr->Show(owner)'),code.index('FAILED(shown) || !current()'))
        self.assertLess(code.index('FAILED(shown) || !current()'),code.index('&HtmlOnWorker'))
        self.assertNotIn('AddImportedBookmark',code)
        self.assertNotIn('std::ifstream',code)
        self.assertIn('TID_FILE_USER_BLOCKING',code)

    def test_html_shares_cancel_drain_and_query_ownership(self):
        code=section(SHELL,'bool UiCommandHandler::HandleImport(', 'bool UiCommandHandler::OnQuery(')
        self.assertLess(code.index('NoteImportStarted()'),code.index('RootedImportBookmarksHtml(owner'))
        self.assertIn('const bool importing = cmd != "importScan"',code)
        self.assertIn('state->closing || !entry->callback',code)
        self.assertIn('live != expected_shell',code)
        self.assertIn('active_browser->IsSame(browser)',code)
        self.assertIn('top->GetIdentifier() == frame_id',code)
        self.assertIn('if (importing && !state->closing && entry->callback)',code)
        after=code[code.index('entry->operation = cmd == "importBookmarksHtml" ? RootedImportBookmarksHtml(owner'):]
        self.assertNotIn('shell_->',after)
        self.assertNotIn('imports_->',after)

    def test_selection_types_checked_before_string_access(self):
        code=section(NATIVE,'RootedImportHandle RootedImportRun(', 'void RootedImportCancel(')
        for name in ['ids','requestedTypes']:
            self.assertLess(code.index(name+'->GetType(i)'),code.index(name+'->GetString(i)'))

    def test_worker_bounds_and_validates_without_storage(self):
        code=section(NATIVE,'void HtmlOnWorker(', '\n}\n\nRootedImportHandle RootedImportScanJson')
        for marker in ['rooted::ReadBookmarkHtml','run->cancelled.load()','CefParseURL','parts.host','parts.username','parts.password','&PreparedOnUI']:
            self.assertIn(marker,code)
        self.assertNotIn('RootedStorage::',code)
        self.assertNotIn('std::regex',NATIVE)

if __name__=='__main__': unittest.main(verbosity=2)
