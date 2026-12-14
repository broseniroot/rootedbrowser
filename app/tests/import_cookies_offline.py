"""Offline importer regression checks; no native build, browser, network or profiles.

StaticNativeAssertions inspect C++ source ONLY, not compiled/native behavior.
FixtureSemantics exercise an independent Python contract model with synthetic
SQLite data and supplied authenticated plaintext (NOT AES/DPAPI execution).
UIUnitTests execute only the IMPORT section in Node with stub DOM/bridge objects.
Only the WAL fixture creates disposable files, all inside TemporaryDirectory.
"""
from __future__ import annotations

import hashlib
import json
import os
from pathlib import Path
import shutil
import sqlite3
import subprocess
import tempfile
import unittest

APP = Path(__file__).resolve().parents[1]
NATIVE = (APP / "src/import_wizard.cc").read_text(encoding="utf-8")
HEADER = (APP / "src/import_wizard.h").read_text(encoding="utf-8")
PAGES = (APP / "ui-source/pages.js").read_text(encoding="utf-8")
IMPORT = PAGES[PAGES.index('if(page==="import"){'):PAGES.index('if(page==="hotkeys"){')]
# Portable, still offline. ROOTED_NODE may point to an owner's managed runtime.
NODE = Path(os.environ.get("ROOTED_NODE") or shutil.which("node") or "node-not-found")
EPOCH_US = 11644473600000000


def section(start, end):
    return NATIVE[NATIVE.index(start):NATIVE.index(end, NATIVE.index(start))]


class StaticNativeAssertions(unittest.TestCase):
    """STATIC NATIVE ASSERTIONS: source contracts, never native execution."""

    def test_aes_returns_exact_authenticated_plaintext_including_empty(self):
        code = section("bool AesGcm(", "enum class SecretResult")
        self.assertIn("out->assign(reinterpret_cast<const char*>(plain.data()), got)", code)
        self.assertIn("got == cipherSize", code)
        self.assertIn("(std::max)(cipherSize, 1UL)", code)
        self.assertNotIn("skip", code)
        self.assertNotIn("erase(", code)
        self.assertNotIn("CookieHostDigest", code)
        self.assertIn("BCryptDecrypt", code)

    def test_host_digest_is_cookie_only_and_version_gated(self):
        code = section("void ReadCookies(", "void CollectBookmarks(")
        self.assertIn("CookieVersion(db)", code)
        self.assertIn("if (size > 0)", code)
        self.assertIn("version >= 24 && !CookieHostDigest(cookie.domain, &cookie.value)", code)
        self.assertNotIn("value.empty()", code)
        digest = section("bool CookieHostDigest(", "int CookieVersion(")
        self.assertIn("BCRYPT_SHA256_ALGORITHM", digest)
        self.assertIn("value->size() < 32", digest)
        self.assertIn("difference |= digest[i]", digest)
        self.assertIn("if (ok) value->erase(0, 32)", digest)
        password = section("void ReadPasswords(", "std::shared_ptr<Prepared> Prepare(")
        self.assertNotIn("CookieHostDigest", password)
        self.assertNotIn("erase(", password)

    def test_v20_is_distinct_and_never_reads_a_key(self):
        code = section("  SecretResult Read(", "bool CookieHostDigest(")
        self.assertLess(code.index('"v20"'), code.index("ChromiumKey"))
        self.assertIn("SecretResult::UnsupportedV20", code)
        for counter in ("unsupportedCookies", "unsupportedPasswords", "decryptErrorsCookies", "decryptErrorsPasswords", "dbErrors"):
            self.assertIn("COUNT(" + counter + ")", NATIVE)
        self.assertIn("catch (const DbError& error)", NATIVE)

    def test_database_snapshot_handles_wal_without_raw_sidecar_copy(self):
        code = section("struct Snapshot", "struct Statement")
        self.assertIn("SQLITE_OPEN_READONLY", code)
        self.assertIn('DB().open(":memory:"', code)
        self.assertIn('DB().backup_init(copy.ptr, "main", source.ptr, "main")', code)
        self.assertIn("DB().backup_step(backup, -1)", code)
        self.assertIn("step != SQLITE_DONE || finish != SQLITE_OK", code)
        self.assertNotIn("copy_file", NATIVE)
        self.assertNotIn("CopyDb", NATIVE)
        scalar = section("long long Scalar(", "void ScannedOnUI(")
        self.assertNotIn("return 0", scalar)
        self.assertIn("throw DbError", scalar)
        self.assertIn('item->SetNull(type)', NATIVE)
        self.assertIn('if (result != SQLITE_DONE) throw DbError("database_step_failed")', NATIVE)

    def test_cookie_scope_flags_and_isolation_are_explicit(self):
        reader = section("void ReadCookies(", "void CollectBookmarks(")
        for field in ("is_persistent", "has_expires", "isSession", "is_secure", "is_httponly", "samesite", "rawSameSite", "originAttributes", "top_frame_site_key", "partition_key", "has_cross_site_ancestor", "isPartitionedAttributeSet"):
            self.assertIn('"' + field + '"', reader)
        self.assertIn("++result.counts.skippedIsolationCookies", reader)
        self.assertIn("expiry * 1000000 + kEpochMicros", reader)
        self.assertIn("cookie.expires <= NowMicros()", reader)
        self.assertIn('domainCookie ? source.domain : ""', NATIVE)
        self.assertIn("cookie.has_expires = source.persistent", NATIVE)
        self.assertIn("cookie.expires.val = source.expires", NATIVE)
        for enum in ("UNSPECIFIED", "NO_RESTRICTION", "LAX_MODE", "STRICT_MODE"):
            self.assertIn("CEF_COOKIE_SAME_SITE_" + enum, NATIVE)

    def test_counts_wait_for_setcookie_callback_then_flush_callback(self):
        self.assertIn("class CookieCallback final : public CefSetCookieCallback", NATIVE)
        self.assertIn("if (called_.exchange(true)) return", NATIVE)
        self.assertIn("CefPostTask(TID_UI, base::BindOnce(&CookieCompleted, run_, success))", NATIVE)
        self.assertEqual(NATIVE.count("++run->counts.cookies;"), 1)
        callback = section("void CookieCompleted(", "class CookieCallback")
        self.assertIn("if (success) ++run->counts.cookies", callback)
        self.assertIn("else ++run->counts.rejectedCookies", callback)
        self.assertIn("else callback->OnComplete(false)", NATIVE)
        flush = section("void FlushAndFinish(", "void ApplyNext(const RootedImportHandle& run) {")
        self.assertIn("run->counts.cookiesPending", flush)
        self.assertIn("FlushStore(new FlushCallback(run))", flush)
        self.assertIn("run->flushFailed = true", flush)
        self.assertIn("run->cookiesFlushed = true; Finish(run)", NATIVE)
        finish = section("void Finish(", "void ApplyNext(const RootedImportHandle& run);")
        self.assertIn("if (run->completed) return", finish)
        self.assertIn("std::move(run->completion)", finish)
        self.assertLess(finish.index("run->completed = true"), finish.index("completion(Json"))

    def test_async_snapshot_cancel_and_password_store_contract(self):
        entry = section("RootedImportHandle RootedImportRun(", "void RootedImportCancel(")
        self.assertIn("selected.push_back(*found)", entry)
        self.assertIn("selectedIds.insert(id).second", entry)
        self.assertIn("unknown_or_stale_profile", entry)
        self.assertIn("import_already_running", entry)
        self.assertIn("TID_FILE_USER_BLOCKING", entry)
        self.assertIn("std::move(selected), std::move(types)", entry)
        self.assertNotIn("ReadJson", entry)
        self.assertNotIn("Snapshot(", entry)
        self.assertNotIn("ScanProfiles", entry)
        self.assertIn("if (RootedStorage::StoreImportedPasswords(batch.json)) run->counts.passwords += batch.count", NATIVE)
        self.assertIn("++run->counts.passwordStoreErrors", NATIVE)
        self.assertIn("if (run->cancelled.load()) { FlushAndFinish(run); return; }", NATIVE)
        self.assertIn("cancelledAtCompletion", NATIVE)
        for name in ("RootedImportHandle", "RootedImportCompletion", "RootedImportCancel", "RootedImportReport", "OnQueryCanceled"):
            self.assertIn(name, HEADER)
        self.assertNotIn("std::string RootedImportRun(", HEADER)


class UnsupportedV20(Exception):
    pass


class DecryptFailure(Exception):
    pass


def fixture_secret(blob, plaintexts):
    """Test seam: plaintexts were already authenticated; this is NOT decryption."""
    if blob.startswith(b"v20"):
        raise UnsupportedV20
    if blob not in plaintexts:
        raise DecryptFailure
    return plaintexts[blob]


def fixture_payload(version, host, value, blob, plaintexts):
    if not blob:
        return value
    plain = fixture_secret(blob, plaintexts)
    if version >= 24:
        if len(plain) < 32 or plain[:32] != hashlib.sha256(host.encode()).digest():
            raise DecryptFailure
        plain = plain[32:]
    return plain


def fixture_scope(row, firefox=False, now=EPOCH_US + 100000000):
    isolated = ("originAttributes", "top_frame_site_key", "partition_key", "partitionKey", "is_partitioned", "isPartitioned", "isPartitionedAttributeSet", "has_cross_site_ancestor", "inBrowserElement", "appId", "is_same_party")
    if any(row.get(field) for field in isolated):
        return "isolated"
    domain = row["host"]
    expiry = row["expiry"]
    persistent = not row.get("isSession", expiry == 0) if firefox else bool(row.get("is_persistent", row.get("has_expires", expiry != 0)))
    if not firefox and "has_expires" in row and bool(row["has_expires"]) != persistent:
        return "invalid"
    expires = (expiry * 1000000 + EPOCH_US if firefox else expiry) if persistent else 0
    if persistent and expires <= now:
        return "expired"
    return dict(domain=domain if domain.startswith(".") else "", host=domain.lstrip("."),
                path=row["path"], secure=row["secure"], httpOnly=row["httpOnly"],
                sameSite=row.get("rawSameSite", row.get("sameSite", -1)),
                has_expires=persistent, expires=expires)


class CompletionFixture:
    """Independent callback-order model; does NOT execute CEF/native code."""
    def __init__(self):
        self.accepted = self.rejected = self.queued = self.pending = self.finished = 0
        self.cancelled = self.flush_started = self.flushed = self.flush_failed = False
        self.seen = set()

    def submit(self, key, scheduled=True):
        if self.cancelled:
            return False
        self.pending += 1
        if scheduled:
            self.queued += 1
        else:
            self.callback(key, False)
        return True

    def callback(self, key, accepted):
        if key in self.seen or self.finished:
            return
        self.seen.add(key)
        self.pending -= 1
        self.accepted += bool(accepted)
        self.rejected += not accepted

    def finish_submissions(self, flush_scheduled=True):
        if self.pending or self.finished or self.flush_started:
            return
        if not self.queued:
            self.finished = 1
        else:
            self.flush_started = True
            if not flush_scheduled:
                self.flush_failed = True
                self.finished = 1

    def flush_callback(self):
        if self.finished:
            return
        self.flushed = True
        self.finished = 1


class FixtureSemantics(unittest.TestCase):
    """FIXTURE SEMANTICS: Python contract model and synthetic SQLite only."""

    def test_exact_password_and_old_cookie_bytes(self):
        raw = bytes(range(32)) + b"password-tail"
        self.assertEqual(fixture_secret(b"v10-password", {b"v10-password": raw}), raw)
        self.assertEqual(fixture_payload(23, ".fixture.test", b"", b"v11-old", {b"v11-old": raw}), raw)
        self.assertEqual(fixture_secret(b"v10-empty", {b"v10-empty": b""}), b"")

    def test_v24_digest_empty_value_and_host_binding(self):
        host = ".fixture.test"
        digest = hashlib.sha256(host.encode()).digest()
        for value in (b"", b"value", bytes(range(50))):
            with self.subTest(value=value):
                self.assertEqual(fixture_payload(24, host, b"", b"v10-cookie", {b"v10-cookie": digest + value}), value)
        for invalid in (digest[:31], b"x" * 32, hashlib.sha256(b"fixture.test").digest() + b"tail"):
            with self.assertRaises(DecryptFailure):
                fixture_payload(24, host, b"", b"v10-cookie", {b"v10-cookie": invalid})
        self.assertEqual(fixture_payload(25, host, b"", b"", {}), b"")
        self.assertEqual(fixture_payload(25, host, b"plain", b"", {}), b"plain")

    def test_v20_not_conflated_with_failed_decryption(self):
        with self.assertRaises(UnsupportedV20):
            fixture_payload(24, "fixture.test", b"stale", b"v20", {})
        with self.assertRaises(DecryptFailure):
            fixture_payload(24, "fixture.test", b"", b"v10-bad-tag", {})
        with self.assertRaises(sqlite3.DatabaseError):
            with sqlite3.connect(":memory:") as db:
                db.execute("SELECT value FROM missing_cookies")

    def test_scope_expiry_session_and_same_site(self):
        base = dict(host="fixture.test", expiry=EPOCH_US + 999000000, is_persistent=1,
                    has_expires=1, path="/private", secure=True, httpOnly=True, sameSite=2)
        result = fixture_scope(base)
        self.assertEqual(result["domain"], "")
        self.assertEqual(result["path"], "/private")
        self.assertEqual(result["expires"], base["expiry"])
        self.assertTrue(result["secure"] and result["httpOnly"])
        self.assertEqual(fixture_scope(dict(base, host=".fixture.test"))["domain"], ".fixture.test")
        for mode in (-1, 0, 1, 2):
            self.assertEqual(fixture_scope(dict(base, sameSite=mode))["sameSite"], mode)
        session = fixture_scope(dict(base, is_persistent=0, has_expires=0))
        self.assertFalse(session["has_expires"])
        self.assertEqual(session["expires"], 0)
        self.assertEqual(fixture_scope(dict(base, has_expires=0)), "invalid")
        self.assertEqual(fixture_scope(dict(base, expiry=EPOCH_US + 1)), "expired")
        firefox = dict(base, expiry=999, isSession=0, rawSameSite=1)
        self.assertEqual(fixture_scope(firefox, firefox=True)["expires"], EPOCH_US + 999000000)
        self.assertEqual(fixture_scope(firefox, firefox=True)["sameSite"], 1)
        self.assertFalse(fixture_scope(dict(firefox, isSession=1), firefox=True)["has_expires"])

    def test_partition_container_scopes_are_not_flattened(self):
        base = dict(host="fixture.test", expiry=0, path="/", secure=True, httpOnly=False)
        for field, value in (("originAttributes", "^userContextId=3"), ("originAttributes", "^privateBrowsingId=1"),
                             ("top_frame_site_key", "https://top.test"), ("partition_key", "key"),
                             ("is_partitioned", 1), ("isPartitionedAttributeSet", 1), ("has_cross_site_ancestor", 1),
                             ("inBrowserElement", 1), ("appId", 2), ("is_same_party", 1)):
            with self.subTest(field=field):
                self.assertEqual(fixture_scope(dict(base, **{field: value})), "isolated")

    def test_synthetic_sqlite_v24_rows_and_missing_metadata(self):
        with sqlite3.connect(":memory:") as db:
            db.executescript("CREATE TABLE meta(key TEXT, value TEXT); INSERT INTO meta VALUES('version','24');"
                             "CREATE TABLE cookies(host_key TEXT,name TEXT,value BLOB,encrypted_value BLOB);")
            host = ".fixture.test"
            plaintexts = {b"v10-valid": hashlib.sha256(host.encode()).digest()}
            db.executemany("INSERT INTO cookies VALUES(?,?,?,?)", [(host, "empty", b"", b"v10-valid"), (host, "plain", b"", b"")])
            version = int(db.execute("SELECT value FROM meta WHERE key='version'").fetchone()[0])
            values = [fixture_payload(version, h, v, b, plaintexts) for h, _, v, b in db.execute("SELECT * FROM cookies")]
            self.assertEqual(values, [b"", b""])
            db.execute("DROP TABLE meta")
            with self.assertRaises(sqlite3.DatabaseError):
                db.execute("SELECT value FROM meta WHERE key='version'")

    def test_synthetic_wal_backup_reads_committed_not_uncommitted_rows(self):
        with tempfile.TemporaryDirectory(prefix="import-offline-fixture-") as folder:
            source = Path(folder) / "synthetic.sqlite"
            writer = sqlite3.connect(source)
            reader = snapshot = None
            try:
                self.assertEqual(writer.execute("PRAGMA journal_mode=WAL").fetchone()[0], "wal")
                writer.execute("PRAGMA wal_autocheckpoint=0")
                writer.execute("CREATE TABLE cookies(value TEXT)"); writer.commit()
                writer.execute("INSERT INTO cookies VALUES('committed-in-wal')"); writer.commit()
                self.assertTrue(Path(str(source) + "-wal").exists())
                writer.execute("INSERT INTO cookies VALUES('not-committed')")
                reader = sqlite3.connect(source.as_uri() + "?mode=ro", uri=True)
                snapshot = sqlite3.connect(":memory:")
                reader.backup(snapshot)
                self.assertEqual(snapshot.execute("SELECT value FROM cookies").fetchall(), [("committed-in-wal",)])
                with self.assertRaises(sqlite3.OperationalError):
                    reader.execute("INSERT INTO cookies VALUES('must-not-write')")
            finally:
                if snapshot is not None:
                    snapshot.close()
                if reader is not None:
                    reader.close()
                writer.rollback(); writer.close()

    def test_missing_corrupt_and_empty_databases_are_distinct(self):
        with sqlite3.connect(":memory:") as empty:
            empty.execute("CREATE TABLE cookies(value TEXT)")
            self.assertEqual(empty.execute("SELECT COUNT(*) FROM cookies").fetchone()[0], 0)
            with self.assertRaises(sqlite3.DatabaseError):
                empty.execute("SELECT COUNT(*) FROM absent")
        with tempfile.TemporaryDirectory(prefix="import-offline-fixture-") as folder:
            bad = Path(folder) / "synthetic-corrupt.sqlite"
            bad.write_bytes(b"synthetic non-SQLite bytes")
            db = sqlite3.connect(bad.as_uri() + "?mode=ro", uri=True)
            try:
                with self.assertRaises(sqlite3.DatabaseError):
                    db.execute("SELECT COUNT(*) FROM cookies")
            finally:
                db.close()
            with self.assertRaises(sqlite3.OperationalError):
                sqlite3.connect((Path(folder) / "missing.sqlite").as_uri() + "?mode=ro", uri=True)

    def test_callback_counts_rejection_cancellation_and_flush(self):
        run = CompletionFixture()
        run.submit("accepted"); run.submit("rejected"); run.submit("not-queued", scheduled=False)
        self.assertEqual((run.accepted, run.rejected, run.queued), (0, 1, 2))
        run.finish_submissions()
        self.assertFalse(run.flush_started)
        run.cancelled = True
        self.assertFalse(run.submit("after-cancel"))
        run.callback("rejected", False); run.callback("accepted", True); run.callback("accepted", True)
        self.assertEqual((run.accepted, run.rejected, run.pending), (1, 2, 0))
        run.finish_submissions()
        self.assertTrue(run.flush_started)
        self.assertEqual(run.finished, 0)
        run.flush_callback(); run.flush_callback(); run.finish_submissions()
        self.assertEqual(run.finished, 1)
        self.assertTrue(run.flushed)

    def test_flush_scheduling_failure_keeps_accepted_counts(self):
        run = CompletionFixture(); run.submit("one"); run.callback("one", True)
        run.finish_submissions(flush_scheduled=False)
        self.assertEqual(run.accepted, 1)
        self.assertTrue(run.flush_failed)
        self.assertFalse(run.flushed)
        self.assertEqual(run.finished, 1)

    def test_password_batch_count_requires_store_acceptance(self):
        rows = [{"url": "https://fixture.test", "username": "synthetic", "password": ""}]
        attempts = []

        def store(payload, accepted):
            attempts.append(json.loads(payload))
            return accepted

        def apply_batch(accepted):
            payload = json.dumps({"passwords": rows})
            return len(rows) if store(payload, accepted) else 0

        self.assertEqual(apply_batch(False), 0)
        self.assertEqual(apply_batch(True), 1)
        self.assertEqual(attempts, [{"passwords": rows}, {"passwords": rows}])

    def test_cancel_before_submission_and_all_queue_failures_finish_once(self):
        cancelled = CompletionFixture(); cancelled.cancelled = True
        self.assertFalse(cancelled.submit("not-started"))
        cancelled.finish_submissions(); cancelled.finish_submissions()
        self.assertEqual((cancelled.accepted, cancelled.finished), (0, 1))
        self.assertFalse(cancelled.flush_started)
        rejected = CompletionFixture(); rejected.submit("one", scheduled=False)
        rejected.callback("one", False); rejected.finish_submissions()
        self.assertEqual((rejected.accepted, rejected.rejected, rejected.finished), (0, 1, 1))
        self.assertFalse(rejected.flush_started)


NODE_TEST = r'''
const assert=require('node:assert/strict'), vm=require('node:vm');
const source=JSON.parse(require('node:fs').readFileSync(0,'utf8'));
const nodes=new Map(), calls=[], commands=[];
class Element{
  constructor(){this.disabled=false;this.hidden=false;this.dataset={};this.attrs={};this.textContent='';this.innerHTML='';this.checked=true;
    this.parentNode={append:(...elements)=>elements.forEach(e=>nodes.set(e.id,e))};}
  addEventListener(type,fn){this["on"+type]=fn}
  setAttribute(k,v){this.attrs[k]=v} removeAttribute(k){delete this.attrs[k]}
  querySelector(k){return this.children[k]}
  querySelectorAll(k){assert.equal(k,'img[data-icon]');return []}
}
for(const id of ['importBrowsers','importResult','importProgress','importStart','importRefresh','importHtml','importNotice','importSummary','importCookieTransfer','importPasswordsCsv'])nodes.set(id,new Element());
nodes.get('importProgress').children={progress:new Element(),span:new Element(),'progress + span':new Element()};
const profile=new Element();profile.dataset.id='scan1-p0';
const type=new Element();type.dataset.importType='cookies';
const unsupported=new Element();unsupported.dataset.importType='autofill';unsupported.disabled=true;unsupported.checked=false;
const document={visibilityState:'visible',addEventListener(){},removeEventListener(){},createElement:()=>new Element(),getElementById:id=>nodes.get(id),querySelectorAll:selector=>{
  if(selector==='.import-profile,[data-import-type]')return[profile,type,unsupported];
  if(selector==='[data-import-type]')return[type,unsupported];
  if(selector==='.import-profile:checked')return[profile];
  if(selector==='[data-import-type]:checked')return[type];
  throw new Error('Unexpected selector '+selector);
}};
const R={sectionActive:()=>{},toast:()=>{},json:(payload,params,options)=>new Promise((resolve,reject)=>{
  const cmd=typeof payload==='string'?payload:payload.cmd;
  commands.push(cmd);
  if(cmd==='setupHandoff')resolve({present:false});
  else calls.push({cmd,params,options,resolve,reject});
})};
const context={R,document,window:{addEventListener(){},removeEventListener(){}},$:id=>nodes.get(id),page:'import',esc:s=>String(s??'').replace(/[&<>"']/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c]))};
vm.runInNewContext(source,context);
const drain=()=>new Promise(setImmediate);
const click=id=>nodes.get(id).onclick();
const last=()=>calls.at(-1);
const complete=(extra={})=>Object.assign({completed:true,ok:true,partial:false,cancelled:false,bookmarks:0,history:0,cookies:1,passwords:0,
  unsupportedCookies:0,unsupportedPasswords:0,decryptErrorsCookies:0,decryptErrorsPasswords:0,hostDigestErrors:0,skippedIsolationCookies:0,
  expiredCookies:0,invalidCookies:0,rejectedCookies:0,dbErrors:0,readErrors:0,passwordStoreErrors:0,rejectedPasswords:0,unsupportedSources:0,
  cookiesQueued:1,cookiesFlushed:true,flushFailed:false,errors:[]},extra);
(async()=>{
  assert.equal(last().cmd,'importScan');assert.equal(last().options.timeout,120000);
  assert(nodes.get('importStart').disabled);
  click('importRefresh');click('importStart');click('importHtml');
  assert.deepEqual(commands,['setupHandoff','importScan']);assert.equal(calls.length,1);
  last().resolve({browsers:[{id:'scan1-p0',name:'<unsafe>',kind:'chromium',profile:'synthetic',bookmarks:0,history:0,cookies:null,passwords:0}],dbErrors:1});
  await drain();assert(!nodes.get('importStart').disabled);assert(unsupported.disabled);
  assert(nodes.get('importBrowsers').innerHTML.includes('Часть данных недоступна'));
  assert(nodes.get('importBrowsers').innerHTML.includes('<strong>—</strong><small>Cookies</small>'));assert(nodes.get('importBrowsers').innerHTML.includes('&lt;unsafe&gt;'));
  click('importStart');const first=last();assert.equal(first.cmd,'importRun');assert.equal(first.options.timeout,600000);
  assert(Object.isFrozen(first.params.profiles));assert(Object.isFrozen(first.params.types));
  profile.dataset.id='mutated';assert.equal(first.params.profiles[0],'scan1-p0');
  click('importStart');click('importRefresh');click('importHtml');
  assert.deepEqual(commands,['setupHandoff','importScan','importRun']);assert.equal(calls.length,2);
  click('importCancel');const cancel=last();assert.equal(cancel.cmd,'importCancel');cancel.resolve({cancelRequested:true});
  await drain();assert(nodes.get('importStart').disabled);assert(nodes.get('importResult').textContent.includes('Отмена запрошена'));
  click('importStatus');last().resolve({completed:false,phase:'flushing',cookies:1});await drain();assert(nodes.get('importStart').disabled);
  click('importStatus');last().resolve(complete({cancelled:true,ok:false,partial:true}));await drain();assert(!nodes.get('importStart').disabled);
  assert(nodes.get('importResult').textContent.includes('Принятые ранее изменения не откатываются'));
  click('importStart');const second=last();first.reject(new Error('old query timed out'));await drain();
  assert(nodes.get('importStart').disabled);assert.equal(second.cmd,'importRun');
  second.reject(new Error('transport timeout'));await drain();assert(nodes.get('importStart').disabled);
  assert(nodes.get('importResult').textContent.includes('Неизвестное состояние завершения'));assert(!nodes.get('importStatus').hidden);
  click('importStatus');last().resolve(complete({ok:false,partial:true,flushFailed:true,cookiesFlushed:false,dbErrors:1,decryptErrorsCookies:2,unsupportedCookies:3}));await drain();
  const text=nodes.get('importResult').textContent;
  assert(text.startsWith('Импорт завершён с пропусками или ошибками'));
  assert(text.includes('Счётчик принятых cookies не гарантирует запись на диск'));
  assert(text.includes('Ошибки базы: 1'));
  assert.notEqual(text.split('\n')[0],'Импорт завершён');assert(!nodes.get('importStart').disabled);
  click('importStart');last().resolve({cookies:99});await drain();assert(nodes.get('importStart').disabled);
  assert(nodes.get('importResult').textContent.includes('Нативное завершение не подтверждено'));
  click('importCancel');last().resolve({error:'not integrated'});await drain();assert(nodes.get('importResult').textContent.includes('not integrated'));
  click('importStatus');last().resolve(complete({cookies:0,cookiesQueued:0,cookiesFlushed:false}));await drain();
  click('importHtml');assert.equal(last().cmd,'importBookmarksHtml');
  last().resolve(complete({cancelled:true,ok:false,partial:true,cookies:0,cookiesQueued:0,cookiesFlushed:false}));await drain();
  assert(nodes.get('importResult').textContent.startsWith('Импорт отменён.'));assert(unsupported.disabled);
  click('importHtml');last().reject(new Error('HTML timeout'));await drain();
  assert(nodes.get('importStart').disabled);assert(!nodes.get('importStatus').hidden);
  click('importCancel');assert.equal(last().cmd,'importCancel');last().resolve({cancelRequested:true});await drain();
  const issues=[{type:'bookmarks',code:'bookmarks_file_too_large'},
                {type:'bookmarks',code:'unknown_bookmarks_issue_42'}];
  click('importStatus');last().resolve(complete({bookmarks:3,cookies:0,cookiesQueued:0,cookiesFlushed:false,
    readErrors:1,ok:false,partial:true,errors:issues}));await drain();
  assert.deepEqual(issues.map(issue=>issue.code),['bookmarks_file_too_large','unknown_bookmarks_issue_42']);
  const report=nodes.get('importResult').textContent;
  assert.deepEqual(report.split('\n').slice(-2),[
    'Импорт: Файл закладок слишком большой.',
    'Импорт: Ошибка: unknown_bookmarks_issue_42'
  ]);
  assert(!report.includes('bookmarks_file_too_large'));
  assert(!nodes.get('importStart').disabled);
  console.log('IMPORT UI unit checks passed (stub DOM/bridge; no browser).');
})().catch(error=>{console.error(error);process.exitCode=1});
'''


class UIUnitTests(unittest.TestCase):
    def test_import_ui_busy_guard_timeouts_partial_results_and_stale_replies(self):
        self.assertTrue(NODE.is_file(), "The supplied managed Node executable is required; no download attempted.")
        result = subprocess.run([str(NODE), "-e", NODE_TEST], input=json.dumps(IMPORT), text=True,
                                capture_output=True, timeout=30, check=False)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("IMPORT UI unit checks passed", result.stdout)


if __name__ == "__main__":
    print("STATIC NATIVE ASSERTIONS: source inspection only; C++/CEF/CNG not executed.", flush=True)
    print("FIXTURE SEMANTICS: independent Python model, synthetic SQLite/WAL, supplied plaintext.", flush=True)
    print("UI UNIT TESTS: managed Node, stub DOM/bridge; no browser/network/profile access.", flush=True)
    unittest.main(verbosity=2)
