// Compile/run by password_native_offline.py. No Windows or CEF application build.
#include "password_save_flow.h"
#include <array>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <utility>
using Flow = rooted::PasswordSaveFlow;
const std::string action = "https://example.test/session";
const std::string home = "https://example.test/home";
void check(bool value) { if (!value) throw std::runtime_error("assertion failed"); }
Flow captured() { Flow f; check(f.Capture(100, 60100, action)); return f; }
Flow navigating() { auto f = captured(); check(f.Navigate(101, action, "POST", false)); return f; }
int main() {
  int passed = 0, failed = 0;
  auto test = [&](const char* name, const std::function<void()>& run) {
    try { run(); ++passed; std::cout << "PASS " << name << '\n'; }
    catch (const std::exception& e) { ++failed; std::cout << "FAIL " << name << ": " << e.what() << '\n'; }
  };
  test("all six candidate/release/navigation orderings", [] {
    std::array<int,3> events{0,1,2};
    do {
      Flow f; unsigned now=100;
      for (int e:events) {
        if (e==0) check(f.Capture(now, 60100, action));
        if (e==1) check(f.Release(now));
        if (e==2) check(f.Navigate(now, action, "POST", false));
        ++now;
      }
      check(f.Load(now, action, 200)); f.Stopped(); check(f.Ready(now));
    } while (std::next_permutation(events.begin(),events.end()));
  });
  test("load/stop/candidate completion orderings", [] {
    std::array<int,3> events{0,1,2};
    do { Flow f; check(f.Navigate(100,action,"POST",false)); unsigned now=101;
      for(int e:events){if(e==0)check(f.Capture(now,60100,action));if(e==1)check(f.Load(now,action,200));if(e==2)f.Stopped();++now;}
      check(f.Ready(now));
    } while(std::next_permutation(events.begin(),events.end()));
  });
  test("same-document challenge is single phase", [] { auto f=captured();check(f.BeginCheck(101));check(!f.BeginCheck(102));check(!f.Ready(102)); });
  test("late negative document check permits only native rendezvous", [] { auto f=captured();check(f.BeginCheck(101));check(f.Release(102));check(!f.BeginCheck(103));check(f.Navigate(104,action,"POST",false));check(f.Load(105,action,200));f.Stopped();check(f.Ready(106)); });
  test("late submitted/check cannot change navigation phase", [] { auto f=navigating();check(!f.BeginCheck(102));check(f.Release(103));check(f.phase==Flow::Navigating); });
  test("release without native POST expires", [] { auto f=captured();check(f.Release(101));check(!f.Expired(2100));check(f.Expired(2101));check(!f.Navigate(2101,action,"POST",false)); });
  test("lost candidate IPC expires native rendezvous", [] { Flow f;check(f.Navigate(100,action,"POST",false));check(!f.Expired(2099));check(f.Expired(2100));check(!f.Capture(2100,60100,action)); });
  test("redirects do not extend missing IPC grace", [] { Flow f;check(f.Navigate(100,action,"POST",false));check(f.Navigate(1800,home,"GET",true));check(f.handoff_deadline==2100); });
  test("duplicate release never extends grace", [] { auto f=captured();check(f.Release(101));check(f.Release(201));check(f.handoff_deadline==2101); });
  test("candidate action must match preobserved POST", [] { Flow f;check(f.Navigate(100,home,"POST",false));check(!f.Capture(101,60100,action));check(!f.candidate); });
  test("captured attempt may navigate to a different same-origin endpoint", [] { auto f=captured();check(f.Navigate(101,home,"POST",false)); });
  test("fragments do not change submitted resource", [] { auto f=captured();check(f.Navigate(101,action+"#anchor","POST",false));check(f.destination==action+"#anchor"); });
  test("captured SPA GET allowed; uncaptured GET, unsafe methods and initial redirects denied", [] { auto spa=captured();check(spa.Navigate(101,home,"GET",false)); Flow empty;check(!empty.Navigate(101,home,"GET",false));for(auto method:{"HEAD","PUT",""}){auto f=captured();check(!f.Navigate(101,action,method,false));}auto f=captured();check(!f.Navigate(101,action,"POST",true)); });
  test("302/303 GET and 307/308 POST redirect shapes", [] { for(auto method:{"GET","POST"}){auto f=navigating();check(f.Navigate(102,home,method,true));check(f.Load(103,home,200));f.Stopped();check(f.Ready(104));} });
  test("redirect limit exact boundary", [] { auto f=navigating();for(int i=0;i<Flow::kMaxRedirects;++i)check(f.Navigate(102+i,home+std::to_string(i),"GET",true));check(!f.Navigate(120,home,"GET",true)); });
  test("reload/history/unrelated second navigation rejected", [] { auto f=navigating();check(!f.Navigate(102,action,"POST",false));check(!f.Navigate(102,home,"GET",false)); });
  test("redirect after committed load rejected", [] { auto f=navigating();check(f.Load(102,action,200));check(!f.Navigate(103,home,"GET",true)); });
  test("absolute TTL is not extended by redirects", [] { auto f=navigating();check(f.Navigate(50000,home,"GET",true));check(f.expires==60100);check(f.Load(60100,home,200)==false); });
  test("renderer TTL may shorten but never lengthen native deadline", [] { Flow f;check(f.Navigate(100,action,"POST",false));check(f.Capture(101,60101,action));check(f.expires==60100);Flow g;check(g.Navigate(100,action,"POST",false));check(g.Capture(101,500,action));check(g.expires==500); });
  test("expired/future TTL and duplicate candidates rejected", [] { Flow f;check(!f.Capture(100,100,action));check(!f.Capture(100,60101,action));check(f.Capture(100,60100,action));check(!f.Capture(101,60100,action)); });
  test("load status and exact destination binding", [] { for(int status:{0,199,204,205,300,302,304,400,500}){auto f=navigating();check(!f.Load(102,action,status));}auto f=navigating();check(!f.Load(102,home,200));check(!f.Load(102,action+"#other",200)); });
  test("both completion callbacks required and duplicates harmless", [] { auto f=navigating();f.Stopped();check(!f.Ready(102));check(f.Load(103,action,200));check(f.Load(104,action,200));f.Stopped();check(f.Ready(105));f.phase=Flow::DestinationConsent;check(!f.Ready(106)); });
  test("candidate must exist before consent", [] { Flow f;check(f.Navigate(100,action,"POST",false));check(f.Load(101,action,200));f.Stopped();check(!f.Ready(102)); });
  test("modeless offer permits native handoff; final recheck cannot hand off", [] {auto f=captured();f.phase=Flow::Consent;check(f.Release(101));check(f.Navigate(102,home,"GET",false));auto g=captured();g.phase=Flow::Rechecking;check(!g.Release(101));check(!g.Navigate(101,action,"POST",false)); });
  test("hard cancellation disables all paths", [] { auto f=navigating();f.Cancel();check(f.Expired(102));check(!f.Release(102));check(!f.Load(102,action,200));check(!f.Capture(102,60100,action));check(!f.Navigate(102,home,"GET",true));f.Stopped();check(!f.Ready(102)); });
  test("only known superseded redirect abort may be ignored", [] { auto f=navigating();check(!f.SupersededAbort(action,true));check(f.Navigate(102,home,"GET",true));check(f.SupersededAbort(action,true));check(!f.SupersededAbort(home,true));check(!f.SupersededAbort("https://other.test",true));check(!f.SupersededAbort(action,false));check(f.Load(103,home,200));check(!f.SupersededAbort(action,true)); });
  std::cout << "RESULT " << passed << " passed, " << failed << " failed\n";
  return failed ? 1 : 0;
}
