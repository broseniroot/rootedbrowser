#pragma once
#include <windows.h>
#include <winhttp.h>
#include <atomic>
#include <algorithm>
#include <memory>
#include <functional>
#include <string>
#include <vector>
#include <cstring>

// The UI only signals cancellation. All WinHTTP operations and handle closes
// stay on the owning worker, so a reused HINTERNET can never be touched by a
// cancelled worker. Sessions must be opened with WINHTTP_FLAG_ASYNC.
struct RootedHttpRun {
 std::atomic<bool> cancel{false};
 HANDLE event=CreateEventW(nullptr,TRUE,FALSE,nullptr);
 void Cancel(){cancel=true;if(event)SetEvent(event);}
 ~RootedHttpRun(){if(event)CloseHandle(event);}
};
class RootedHttpHandle {
 struct Completion {
  std::atomic<unsigned> references{1};
  HANDLE wake=CreateEventW(nullptr,FALSE,FALSE,nullptr);
  HANDLE closed=CreateEventW(nullptr,TRUE,FALSE,nullptr);
  std::atomic<DWORD> status{0},bytes{0},error{0};
  std::vector<char> readBuffer;
  void Release(){if(references.fetch_sub(1)==1)delete this;}
  ~Completion(){if(wake)CloseHandle(wake);if(closed)CloseHandle(closed);}
 };
 Completion* completion_=nullptr;
 std::shared_ptr<RootedHttpRun> owner_;
 std::shared_ptr<RootedHttpRun> cancellation_peer_;
 ULONGLONG deadline_=0;
 static void CALLBACK OnStatus(HINTERNET,DWORD_PTR context,DWORD status,LPVOID info,DWORD length){
  auto* c=reinterpret_cast<Completion*>(context);if(!c)return;
  if(status==WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING){SetEvent(c->closed);c->Release();return;}
  if(status==WINHTTP_CALLBACK_STATUS_REQUEST_ERROR){c->error=info?static_cast<WINHTTP_ASYNC_RESULT*>(info)->dwError:ERROR_WINHTTP_INTERNAL_ERROR;}
  else if(status==WINHTTP_CALLBACK_STATUS_READ_COMPLETE)c->bytes=length;
  else if(status!=WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE&&status!=WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE)return;
  c->status=status;SetEvent(c->wake);
 }
 bool Await(const std::function<BOOL()>& start,DWORD expected){
  if(!completion_||!owner_||owner_->cancel||(cancellation_peer_&&cancellation_peer_->cancel))return false;
  const auto now=GetTickCount64();
  if(deadline_&&now>=deadline_){SetLastError(ERROR_WINHTTP_TIMEOUT);return false;}
  const DWORD timeout=deadline_?static_cast<DWORD>((std::min)(deadline_-now,static_cast<ULONGLONG>(900000))):900000;
  completion_->status=0;completion_->error=0;completion_->bytes=0;ResetEvent(completion_->wake);
  if(!start()&&GetLastError()!=ERROR_IO_PENDING)return false;
  HANDLE events[]={owner_->event,completion_->wake,cancellation_peer_?cancellation_peer_->event:nullptr};
  const DWORD result=WaitForMultipleObjects(cancellation_peer_?3:2,events,FALSE,timeout);
  if(result!=WAIT_OBJECT_0+1||owner_->cancel||(cancellation_peer_&&cancellation_peer_->cancel)){SetLastError(result==WAIT_TIMEOUT?ERROR_WINHTTP_TIMEOUT:ERROR_WINHTTP_OPERATION_CANCELLED);return false;}
  if(completion_->status!=expected){SetLastError(completion_->error?completion_->error.load():ERROR_WINHTTP_INTERNAL_ERROR);return false;}
  return true;
 }
 public:
 HINTERNET h=nullptr;
 explicit RootedHttpHandle(HINTERNET handle):h(handle){}
 RootedHttpHandle(const RootedHttpHandle&)=delete;
 RootedHttpHandle& operator=(const RootedHttpHandle&)=delete;
 operator HINTERNET()const{return h;}
 // Optional total worker-side deadline; existing long-running AI streams keep
 // their default behavior unless a caller explicitly sets one.
 void SetCancellationPeer(std::shared_ptr<RootedHttpRun> run){cancellation_peer_=std::move(run);}
 void SetDeadline(DWORD timeout_ms){deadline_=GetTickCount64()+timeout_ms;}
 bool Track(std::shared_ptr<RootedHttpRun> run){
  if(!h||!run||run->cancel||!run->event||(cancellation_peer_&&(!cancellation_peer_->event||cancellation_peer_->cancel)))return false;
  auto* c=new Completion;if(!c->wake||!c->closed){c->Release();return false;}
  DWORD_PTR context=reinterpret_cast<DWORD_PTR>(c);
  if(!WinHttpSetOption(h,WINHTTP_OPTION_CONTEXT_VALUE,&context,sizeof(context))){c->Release();return false;}
  if(WinHttpSetStatusCallback(h,&OnStatus,WINHTTP_CALLBACK_FLAG_ALL_NOTIFICATIONS,0)==WINHTTP_INVALID_STATUS_CALLBACK){c->Release();return false;}
  ++c->references;completion_=c;owner_=std::move(run);return true;
 }
 bool Send(const std::wstring& headers,void* body,DWORD size){
  return Await([&]{return WinHttpSendRequest(h,headers.c_str(),static_cast<DWORD>(-1),body,size,size,reinterpret_cast<DWORD_PTR>(completion_));},WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE)
      &&Await([&]{return WinHttpReceiveResponse(h,nullptr);},WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE);
 }
 bool Read(void* buffer,DWORD capacity,DWORD& read){
  read=0;if(!completion_)return false;completion_->readBuffer.resize(capacity);if(!Await([&]{return WinHttpReadData(h,completion_->readBuffer.data(),capacity,nullptr);},WINHTTP_CALLBACK_STATUS_READ_COMPLETE))return false;
  read=completion_->bytes;if(read>capacity)return false;if(read)std::memcpy(buffer,completion_->readBuffer.data(),read);return true;
 }
 ~RootedHttpHandle(){
  if(h)WinHttpCloseHandle(h);
  // HANDLE_CLOSING is the last callback. Keep request body/read buffers alive
  // until then. The process-level deadline still covers a broken Windows stack.
  if(completion_){WaitForSingleObject(completion_->closed,INFINITE);completion_->Release();}
 }
};
