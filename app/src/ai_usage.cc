#include "ai.h"
#include "storage.h"
#include "private_store.h"
#include <algorithm>
#include <cmath>
#include <regex>
namespace {
CefRefPtr<CefDictionaryValue> ledger,session;
bool healthy=true;
std::filesystem::path Path(){return std::filesystem::path(RootedStorage::DataDir())/L"ai-usage.dpapi";}
CefRefPtr<CefDictionaryValue> Load(){if(!session)session=CefDictionaryValue::Create();if(!ledger){ledger=RootedPrivate::Read(Path(),healthy);if(ledger&&!ledger->GetDictionary("days"))ledger->SetDictionary("days",CefDictionaryValue::Create());}return ledger;}
void Add(CefRefPtr<CefDictionaryValue> to,CefRefPtr<CefDictionaryValue> r){for(const char* k:{"input","output"})to->SetDouble(k,RootedPrivate::Number(to,k)+RootedPrivate::Number(r,k));to->SetDouble("requests",RootedPrivate::Number(to,"requests")+1);to->SetBool("estimated",to->GetBool("estimated")||r->GetBool("estimated"));}
std::string Result(const std::string& day){auto d=CefDictionaryValue::Create();auto days=ledger->GetDictionary("days");auto today=days->GetDictionary(day);d->SetDictionary("today",today?today->Copy(false):CefDictionaryValue::Create());d->SetDictionary("session",session->Copy(false));return RootedPrivate::Json(d);}
}
bool HandleAIUsage(CefRefPtr<CefDictionaryValue> d,CefRefPtr<AiCallback> cb){
 const std::string cmd=d->GetString("cmd");if(cmd!="aiUsageAdd"&&cmd!="aiUsageGet")return false;
 if(!Load()||!healthy){cb->Failure(-1,"Хранилище расхода не расшифровано; файл не изменён");return true;}
 auto r=d->GetDictionary("record");std::string day=cmd=="aiUsageGet"?d->GetString("day").ToString():r?r->GetString("day").ToString():"";
 if(!std::regex_match(day,std::regex("[0-9]{4}-[0-9]{2}-[0-9]{2}"))){cb->Failure(-2,"Некорректный день");return true;}
 if(cmd=="aiUsageGet"){cb->Success(Result(day));return true;}
 const std::string id=r?r->GetString("id").ToString():"";
 if(!r||id.size()!=36){cb->Failure(-2,"Некорректная запись расхода");return true;}
 for(const char* k:{"input","output"}){double n=RootedPrivate::Number(r,k);if(!std::isfinite(n)||n<0||n>100000000){cb->Failure(-2,"Некорректный usage");return true;}}
 auto next=ledger->Copy(false);auto seen=next->GetDictionary("seen");if(!seen){seen=CefDictionaryValue::Create();next->SetDictionary("seen",seen);}
 if(seen->HasKey(id)){cb->Success(Result(day));return true;}
 // Retain daily totals, prune only deduplication IDs older than 35 calendar days.

 seen->SetString(id,day);
 auto days=next->GetDictionary("days"),daily=days->GetDictionary(day);if(!daily){daily=CefDictionaryValue::Create();days->SetDictionary(day,daily);}Add(daily,r);
 // ISO day strings sort chronologically. Keep the most recent 35 days of request IDs.
 CefDictionaryValue::KeyList keys;days->GetKeys(keys);std::sort(keys.begin(),keys.end());
 if(keys.size()>35){std::string cutoff=keys[keys.size()-35];CefDictionaryValue::KeyList ids;seen->GetKeys(ids);for(const auto& key:ids)if(seen->GetString(key).ToString()<cutoff)seen->Remove(key);}
 if(seen->GetSize()>50000){cb->Failure(-2,"Лимит журнала расхода; данные остаются в диалоге");return true;}
 if(!RootedPrivate::Write(Path(),next)){cb->Failure(-1,"Не удалось сохранить общий расход");return true;}
 ledger=next;Add(session,r);cb->Success(Result(day));return true;
}
