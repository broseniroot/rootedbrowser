#include "memory_store.h"
#include "private_store.h"
#include "storage.h"
#include <regex>
#include <set>
#include <stdexcept>
#include <algorithm>
namespace {
std::filesystem::path Path(const std::string& id){
 if(!RootedMemoryID(id))throw std::runtime_error("Memory requires a bound chat");
 const auto root=std::filesystem::path(RootedStorage::DataDir())/L"AIMemory";
 const auto file=root/(CefString(id).ToWString()+L".dpapi");
 // Reject junctions/symlinks at the capability boundary, including temp files.
 auto tmp=file;tmp+=L".tmp";
 for(const auto& p:{root,file,tmp}){DWORD a=GetFileAttributesW(p.c_str());if(a!=INVALID_FILE_ATTRIBUTES&&(a&FILE_ATTRIBUTE_REPARSE_POINT))throw std::runtime_error("Memory reparse points are not allowed");}
 return file;
}
const std::set<std::string> writable={"notes.md","facts.md","progress.md"};
const std::set<std::string> readable={"notes.md","facts.md","progress.md","summary.md","trajectory.jsonl"};
}
bool RootedMemoryID(const std::string& s){return std::regex_match(s,std::regex("[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}"));}
bool RootedMemoryDelete(const std::string& id){try{std::error_code ec;std::filesystem::remove(Path(id),ec);return !ec;}catch(...){return false;}}
void RootedMemory(const std::string& id,const std::string& op,CefRefPtr<CefDictionaryValue> a,CefRefPtr<AiCallback> cb,bool runtime){
 try{
  const auto path=Path(id);bool healthy=false;auto doc=RootedPrivate::Read(path,healthy);
  if(!healthy||!doc)throw std::runtime_error("Memory cannot be decrypted; original file was not overwritten");
  auto files=doc->GetDictionary("files");if(!files){files=CefDictionaryValue::Create();doc->SetDictionary("files",files);}
  auto out=CefDictionaryValue::Create();out->SetBool("untrusted",true);out->SetString("scope","Current chat only; encrypted virtual files, no OS filesystem access");
  if(op=="memoryList"){
   auto list=CefListValue::Create();int n=0;for(const auto& name:readable)if(files->HasKey(name)){auto item=CefDictionaryValue::Create();item->SetString("name",name);item->SetInt("bytes",static_cast<int>(files->GetString(name).ToString().size()));list->SetDictionary(n++,item);}out->SetList("files",list);
  }else if(op=="memoryRead"){
   const std::string name=a->GetString("name");if(!readable.count(name))throw std::runtime_error("Unknown memory filename");
   const std::string text=files->GetString(name);int offset=(std::max)(0,a->GetInt("offset")),limit=(std::clamp)(a->HasKey("limit")?a->GetInt("limit"):12000,1,32000);
   size_t begin=(std::min)(static_cast<size_t>(offset),text.size());while(begin<text.size()&&(static_cast<unsigned char>(text[begin])&0xc0)==0x80)++begin;size_t end=(std::min)(begin+limit,text.size());while(end>begin&&end<text.size()&&(static_cast<unsigned char>(text[end])&0xc0)==0x80)--end;if(end==begin&&end<text.size()){++end;while(end<text.size()&&(static_cast<unsigned char>(text[end])&0xc0)==0x80)++end;}out->SetString("text",text.substr(begin,end-begin));out->SetInt("totalBytes",static_cast<int>(text.size()));out->SetBool("exists",files->HasKey(name));
   if(end<text.size())out->SetInt("nextOffset",static_cast<int>(end));else out->SetNull("nextOffset");
  }else if(op=="memoryWrite"){
   const std::string name=a->GetString("name"),text=a->GetString("text");
   if(!writable.count(name)||text.size()>32768)throw std::runtime_error("Write only notes.md, facts.md or progress.md; maximum 32 KiB each");
   files->SetString(name,text);out->SetBool("saved",true);
  }else if(op=="checkpoint"&&runtime){
   if(a->HasKey("summary")){const std::string text=a->GetString("summary");if(text.size()>65536)throw std::runtime_error("Summary exceeds memory limit");files->SetString("summary.md",text);}
   auto event=a->GetDictionary("event");if(event){
    // Runtime submits only bounded action metadata; never prompt, cookies, images or hidden reasoning.
    auto clean=CefDictionaryValue::Create();for(const char* k:{"type","at","name","status","callId","model"})clean->SetString(k,event->GetString(k).ToString().substr(0,200));
    auto text=files->GetString("trajectory.jsonl").ToString()+RootedPrivate::Json(clean)+"\n";
    if(text.size()>131072){auto cut=text.find('\n',text.size()-98304);text=cut==std::string::npos?"":text.substr(cut+1);}files->SetString("trajectory.jsonl",text);
   }
   out->SetBool("saved",true);
  }else throw std::runtime_error("Memory operation denied");
  if((op=="memoryWrite"||op=="checkpoint")&&!RootedPrivate::Write(path,doc))throw std::runtime_error("Memory could not be saved");
  cb->Success(RootedPrivate::Json(out));
 }catch(const std::exception& e){cb->Failure(-1,e.what());}
}
