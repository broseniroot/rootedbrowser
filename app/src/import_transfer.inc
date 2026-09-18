// Included by import_wizard.cc: reuses its cancellation, accounting, SetCookie
// callbacks and FlushStore. No cookie/plaintext file is created by the importer.
namespace {
struct TransferSecret { std::string value; ~TransferSecret() { Wipe(value); } };
std::string DecodeTransfer(CefRefPtr<CefDictionaryValue> root, const char* field, size_t limit) {
  if (!root || root->GetType(field)!=VTYPE_STRING) throw DbError("invalid_transfer_file");
  std::string encoded=root->GetString(field);
  if (encoded.empty() || encoded.size()>limit*2 || encoded.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/=")!=std::string::npos) throw DbError("invalid_transfer_encoding");
  auto value=CefBase64Decode(encoded);
  if (!value || value->GetSize()>limit) throw DbError("invalid_transfer_encoding");
  std::string bytes(value->GetSize(),'\0'); value->GetData(bytes.data(),bytes.size(),0); return bytes;
}
std::string ReadTransferFile(const std::filesystem::path& path) {
  std::ifstream file(path,std::ios::binary|std::ios::ate);
  if (!file) throw DbError("transfer_read_failed");
  const auto size=file.tellg();
  if (size<0 || size>32*1024*1024) throw DbError("transfer_file_too_large");
  std::string bytes(static_cast<size_t>(size),'\0'); file.seekg(0);
  if (!file.read(bytes.data(),static_cast<std::streamsize>(bytes.size()))) throw DbError("transfer_read_failed");
  return bytes;
}
void ReadTransferredCookies(const std::filesystem::path& path, const std::shared_ptr<TransferSecret>& password,
    const RootedImportHandle& run, Prepared& result) {
  std::string file=ReadTransferFile(path);
  auto parsed=CefParseJSON(file,JSON_PARSER_RFC); Wipe(file);
  auto envelope=parsed && parsed->GetType()==VTYPE_DICTIONARY ? parsed->GetDictionary() : nullptr;
  if (!envelope || envelope->GetString("format")!="rooted.cookie-transfer/v1" ||
      envelope->GetString("kdf")!="PBKDF2-SHA256" || envelope->GetInt("iterations")!=310000 ||
      envelope->GetString("cipher")!="AES-256-GCM") throw DbError("unsupported_transfer_format");
  std::string salt=DecodeTransfer(envelope,"salt",16), iv=DecodeTransfer(envelope,"iv",12);
  std::string data=DecodeTransfer(envelope,"data",24*1024*1024);
  if (salt.size()!=16 || iv.size()!=12 || data.size()<16 || password->value.empty() || password->value.size()>4096) throw DbError("invalid_transfer_file");
  std::vector<unsigned char> key(32); BCRYPT_ALG_HANDLE sha=nullptr;
  bool derived=false;
  if (BCryptOpenAlgorithmProvider(&sha,BCRYPT_SHA256_ALGORITHM,nullptr,BCRYPT_ALG_HANDLE_HMAC_FLAG)>=0) {
    derived=BCryptDeriveKeyPBKDF2(sha,reinterpret_cast<PUCHAR>(password->value.data()),static_cast<ULONG>(password->value.size()),
        reinterpret_cast<PUCHAR>(salt.data()),static_cast<ULONG>(salt.size()),310000,key.data(),static_cast<ULONG>(key.size()),0)>=0;
    BCryptCloseAlgorithmProvider(sha,0);
  }
  Wipe(password->value);
  std::string packed="rt1"+iv+data; TransferSecret plain;
  const bool decrypted=derived && AesGcm(key,packed.data(),static_cast<int>(packed.size()),&plain.value);
  SecureZeroMemory(key.data(),key.size());
  if (!decrypted) throw DbError("wrong_transfer_password_or_damaged_file");
  if (run->cancelled.load()) return;
  auto value=CefParseJSON(plain.value,JSON_PARSER_RFC); Wipe(plain.value);
  auto root=value && value->GetType()==VTYPE_DICTIONARY ? value->GetDictionary() : nullptr;
  auto rows=root && root->GetString("format")=="rooted.cookies/v1" ? root->GetList("cookies") : nullptr;
  if (!rows || rows->GetSize()>100000) throw DbError("invalid_transfer_payload");
  for (size_t i=0;i<rows->GetSize() && !run->cancelled.load();++i) {
    auto row=rows->GetDictionary(i);
    if (!row) {++result.counts.invalidCookies;continue;}
    if ((row->HasKey("partitionKey") && row->GetType("partitionKey")!=VTYPE_NULL) ||
        !row->GetString("firstPartyDomain").empty() || row->GetBool("sameParty")) {
      ++result.counts.skippedIsolationCookies; row->Remove("value"); continue;
    }
    if (row->GetType("domain")!=VTYPE_STRING || row->GetType("name")!=VTYPE_STRING || row->GetType("value")!=VTYPE_STRING ||
        row->GetType("path")!=VTYPE_STRING || row->GetType("hostOnly")!=VTYPE_BOOL || row->GetType("secure")!=VTYPE_BOOL ||
        row->GetType("httpOnly")!=VTYPE_BOOL || row->GetType("session")!=VTYPE_BOOL || row->GetType("sameSite")!=VTYPE_STRING) {
      ++result.counts.invalidCookies; row->Remove("value"); continue;
    }
    ImportedCookie cookie;
    cookie.domain=row->GetString("domain"); cookie.name=row->GetString("name"); cookie.value=row->GetString("value"); row->Remove("value"); cookie.path=row->GetString("path");
    const bool hostOnly=row->GetBool("hostOnly");
    if (!cookie.domain.empty() && cookie.domain[0]=='.') cookie.domain.erase(0,1);
    if (!hostOnly) cookie.domain="."+cookie.domain;
    cookie.secure=row->GetBool("secure"); cookie.httpOnly=row->GetBool("httpOnly"); cookie.persistent=!row->GetBool("session");
    cookie.sourceScheme=cookie.secure?2:0;
    const std::string sameSite=row->GetString("sameSite");
    cookie.sameSite=sameSite=="unspecified"?-1:sameSite=="no_restriction"?0:sameSite=="lax"?1:sameSite=="strict"?2:-2;
    if (!RepresentableHost(cookie.domain) || cookie.domain.size()>255 || cookie.name.size()>4096 || cookie.value.size()>16384 ||
        cookie.path.empty() || cookie.path[0]!='/' || cookie.path.size()>4096 || cookie.sameSite==-2 ||
        cookie.name.find_first_of("\r\n\0",0,3)!=std::string::npos || cookie.value.find_first_of("\r\n\0",0,3)!=std::string::npos ||
        cookie.path.find_first_of("\r\n\0",0,3)!=std::string::npos) {++result.counts.invalidCookies;continue;}
    if (cookie.persistent) {
      if (row->GetType("expirationDate")!=VTYPE_DOUBLE && row->GetType("expirationDate")!=VTYPE_INT) {++result.counts.invalidCookies;continue;}
      const double seconds=row->GetType("expirationDate")==VTYPE_INT ? static_cast<double>(row->GetInt("expirationDate")) : row->GetDouble("expirationDate");
      if (!std::isfinite(seconds) || seconds<=0 || seconds>253402300799.0) {++result.counts.invalidCookies;continue;}
      cookie.expires=static_cast<long long>(seconds*1000000.0)+kEpochMicros;
      if (cookie.expires<=NowMicros()) {++result.counts.expiredCookies;continue;}
    }
    result.cookies.push_back(std::move(cookie));
  }
  rows->Clear();
}
void ReadCsvTransfer(const std::filesystem::path& path,const RootedImportHandle& run,Prepared& result) {
  std::ifstream file(path,std::ios::binary); if (!file) throw DbError("password_csv_read_failed");
  auto parsed=rooted::ReadPasswordCsv(file);
  if (!parsed.error.empty()) throw DbError(parsed.error);
  result.counts.rejectedPasswords+=parsed.skipped;
  // Moderate batches keep the UI-only vault commit from monopolizing a turn.
  auto flush=[&](CefRefPtr<CefListValue> rows) {
    if (!rows->GetSize()) return;
    auto root=CefDictionaryValue::Create(); root->SetList("passwords",rows);
    result.passwords.push_back({Json(root),static_cast<int>(rows->GetSize())});
    for(size_t i=0;i<rows->GetSize();++i) rows->GetDictionary(i)->SetString("password", "");
    rows->Clear();
  };
  auto rows=CefListValue::Create();
  for (auto& login:parsed.rows) {
    if (run->cancelled.load()) break;
    CefURLParts parts;
    if (!CefParseURL(login.url,parts) || (CefString(&parts.scheme)!="https" && CefString(&parts.scheme)!="http") ||
        CefString(&parts.host).empty() || !CefString(&parts.username).empty() || !CefString(&parts.password).empty()) {
      ++result.counts.rejectedPasswords; continue;
    }
    auto row=CefDictionaryValue::Create(); row->SetString("url",login.url); row->SetString("username",login.username); row->SetString("password",login.password);
    rows->SetDictionary(rows->GetSize(),row); rooted::WipeCsv(login.password);
    if (rows->GetSize()>=128) flush(rows);
  }
  flush(rows);
}
void TransferOnWorker(RootedImportHandle run,std::filesystem::path path,bool cookies,std::shared_ptr<TransferSecret> password) {
  auto prepared=std::make_shared<Prepared>();
  try { if (!run->cancelled.load()) { if (cookies) ReadTransferredCookies(path,password,run,*prepared); else ReadCsvTransfer(path,run,*prepared); } }
  catch (const DbError& error) { prepared->cookies.clear(); for(auto& batch:prepared->passwords) Wipe(batch.json); prepared->passwords.clear(); ++prepared->counts.readErrors; prepared->issues.push_back({"",cookies?"cookies":"passwords",error.what()}); }
  catch (...) { prepared->cookies.clear(); for(auto& batch:prepared->passwords) Wipe(batch.json); prepared->passwords.clear(); ++prepared->counts.readErrors; prepared->issues.push_back({"","transfer","transfer_read_failed"}); }
  Wipe(password->value);
  CefPostTask(TID_UI,base::BindOnce(&PreparedOnUI,run,std::move(prepared)));
}
}
RootedImportHandle RootedImportExternalFile(HWND owner,CefRefPtr<CefDictionaryValue> request,
    RootedImportCompletion completion,std::function<bool()> still_current) {
  auto run=NewRun(std::move(completion)); if (!run) return {};
  auto password=std::make_shared<TransferSecret>(); password->value=request->GetString("passphrase"); request->Remove("passphrase");
  const bool cookies=request->GetString("cmd")=="importCookieTransfer";
  if (!request->GetBool("consent") || (cookies && (password->value.empty() || password->value.size()>4096))) {
    run->issues.push_back({"","transfer","explicit_transfer_consent_required"}); DeferredFinish(run); return run;
  }
  if (auto active=active_import.lock();active && !active->completed) {run->issues.push_back({"","run","import_already_running"});DeferredFinish(run);return run;}
  active_import=run; run->phase="selecting";
  ComOwner<IFileOpenDialog> dialog; ComOwner<IShellItem> item; DialogPath path;
  const auto current=[&](){return still_current && IsWindow(owner) && still_current();};
  if (!current()) {run->cancelled.store(true);DeferredFinish(run);return run;}
  if (FAILED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dialog.ptr)))) {
    run->issues.push_back({"","transfer","file_dialog_unavailable"});DeferredFinish(run);return run;
  }
  COMDLG_FILTERSPEC filter={cookies?L"Encrypted ROOTED cookie transfer":L"Browser password CSV",cookies?L"*.rooted-transfer.json;*.json":L"*.csv"};
  dialog.ptr->SetFileTypes(1,&filter); dialog.ptr->SetTitle(cookies?L"Перенести cookies из браузера":L"Импортировать пароли из CSV браузера");
  DWORD options=0; if (SUCCEEDED(dialog.ptr->GetOptions(&options))) dialog.ptr->SetOptions(options|FOS_FORCEFILESYSTEM|FOS_FILEMUSTEXIST|FOS_PATHMUSTEXIST);
  if (FAILED(dialog.ptr->Show(owner)) || !current()) {run->cancelled.store(true);DeferredFinish(run);return run;}
  if (FAILED(dialog.ptr->GetResult(&item.ptr)) || FAILED(item.ptr->GetDisplayName(SIGDN_FILESYSPATH,&path.ptr)) || !path.ptr) {
    run->issues.push_back({"","transfer","transfer_path_unavailable"});DeferredFinish(run);return run;
  }
  if (!current()) {run->cancelled.store(true);DeferredFinish(run);return run;}
  run->phase="reading";
  if (!CefPostTask(TID_FILE_USER_BLOCKING,base::BindOnce(&TransferOnWorker,run,std::filesystem::path(path.ptr),cookies,password))) {
    run->issues.push_back({"","transfer","worker_unavailable"});DeferredFinish(run);
  }
  return run;
}
