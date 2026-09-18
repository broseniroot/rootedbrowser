#include "process_lifecycle.h"
#include <windows.h>
#include <objbase.h>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <string>
#include "include/base/cef_logging.h"
namespace {
HANDLE childJob=nullptr;
std::wstring jobName;
// Intentionally process-lifetime storage: the watchdog must remain valid if
// a late CEF teardown callback stalls or static destruction has started.
struct ExitFence {std::mutex mutex;std::condition_variable cv;unsigned generation=0;bool armed=false;bool complete=false;};
ExitFence& Fence(){static auto* value=new ExitFence;return *value;}
}
void RootedInitializeProcessLifecycle(){
 GUID id{};if(FAILED(CoCreateGuid(&id)))return;
 wchar_t guid[64]{};StringFromGUID2(id,guid,64);
 jobName=L"Local\\RootedCEF-"+std::to_wstring(GetCurrentProcessId())+L"-"+guid;
 childJob=CreateJobObjectW(nullptr,jobName.c_str());
 if(!childJob){LOG(ERROR)<<"rooted: cannot create CEF child job "<<GetLastError();jobName.clear();return;}
 JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
 if(!SetInformationJobObject(childJob,JobObjectExtendedLimitInformation,&limits,sizeof(limits))){LOG(ERROR)<<"rooted: cannot configure CEF child job "<<GetLastError();CloseHandle(childJob);childJob=nullptr;jobName.clear();}
}
void RootedPrepareChildCommand(CefRefPtr<CefCommandLine> command){if(!jobName.empty())command->AppendSwitchWithValue("rooted-cef-job",CefString(jobName));}
void RootedEnterChildLifecycle(CefRefPtr<CefCommandLine> command){
 auto name=command->GetSwitchValue("rooted-cef-job").ToWString();
 if(name.rfind(L"Local\\RootedCEF-",0)!=0||name.size()>140)return;
 HANDLE job=OpenJobObjectW(JOB_OBJECT_ASSIGN_PROCESS,FALSE,name.c_str());
 if(job){if(!AssignProcessToJobObject(job,GetCurrentProcess()))LOG(ERROR)<<"rooted: CEF child job assignment failed "<<GetLastError();CloseHandle(job);}
}
void RootedArmExitDeadline(){
 auto& f=Fence();unsigned serial;
 {std::lock_guard<std::mutex> lock(f.mutex);f.armed=true;serial=++f.generation;}
 f.cv.notify_all();
 std::thread([serial]{auto& state=Fence();std::unique_lock<std::mutex> lock(state.mutex);
  if(state.cv.wait_for(lock,std::chrono::seconds(25),[&]{return state.complete||!state.armed||state.generation!=serial;}))return;
  // Never call CefShutdown with live observers. Session/settings were saved
  // before arming; this final fallback only terminates this closing instance.
  LOG(ERROR)<<"rooted: shutdown deadline exceeded; terminating own instance";
  TerminateProcess(GetCurrentProcess(),0xE004);
 }).detach();
}
void RootedCancelExitDeadline(){auto& f=Fence();{std::lock_guard<std::mutex> lock(f.mutex);f.armed=false;++f.generation;}f.cv.notify_all();}
void RootedFinishProcessLifecycle(){auto& f=Fence();{std::lock_guard<std::mutex> lock(f.mutex);f.complete=true;}f.cv.notify_all();if(childJob){CloseHandle(childJob);childJob=nullptr;}}
