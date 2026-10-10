#pragma once
// Platform-free guardrails shared by native omnibox code and executable tests.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <regex>
#include <string>
namespace rooted {
inline bool OmniboxRemoteAllowed(const std::string& q) {
  // UTF-8 byte ceiling is conservative; the renderer also limits UTF-16 length.
  if(q.empty() || q.size()>320 || q.rfind("? ",0)==0)return false;
  for(unsigned char c:q)if(c<32 || c==127 || std::string(".@:/\\?#=&%<>").find(c)!=std::string::npos)return false;
  std::string lower=q;for(auto& c:lower)c=static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  static const std::regex secrets(R"(^(localhost|password|passwd|bearer|token|secret|api[-_ ]?key|sk[-_]|gh[pousr]_|akia|eyj))");
  if(std::regex_search(lower,secrets) || lower.rfind("пароль",0)==0 || lower.rfind("Пароль",0)==0)return false;
  unsigned digits=0,identifier=0;
  for(unsigned char c:q){digits=std::isdigit(c)?digits+1:0;identifier=(std::isalnum(c)||c=='_'||c=='-')?identifier+1:0;if(digits>=6 || identifier>=32)return false;}
  return true;
}
// Suggestion endpoints are the free, keyless ones real browsers use: no API
// keys, no paid plans and no hardcoded phrase lists - the engine answers.
inline std::string OmniboxSuggestEndpoint(const std::string& engine) {
  if(engine=="google")return "https://suggestqueries.google.com/complete/search?client=firefox&q=";
  if(engine=="bing")return "https://api.bing.com/osjson.aspx?query=";
  // DuckDuckGo's open autocomplete also backs Brave and unknown engines.
  return "https://duckduckgo.com/ac/?q=";
}
// Live completions are opt-out: only an explicit "0" keeps the omnibox local.
// DuckDuckGo and Brave return nothing for numeric or single-letter queries, so
// one keyless fallback source is tried before the row set stays local. No keys,
// no accounts, no paid endpoints: the chain never repeats the same host.
inline std::string OmniboxSuggestFallbackEndpoint(const std::string& engine) {
  if(engine=="google")return "https://duckduckgo.com/ac/?q=";
  return "https://suggestqueries.google.com/complete/search?client=firefox&q=";
}

inline bool OmniboxSuggestionsEnabled(const std::string& setting) {
  return setting!="0";
}
inline bool OmniboxLooksLikeHost(const std::string& q) {
  if(q.empty() || q.find_first_of(" \t\r\n<>\"'\\@")!=std::string::npos)return false;
  auto end=q.find_first_of("/?#");auto host=q.substr(0,end);
  if(host.empty())return false;
  if(host=="localhost" || host.rfind("localhost:",0)==0)return true;
  if(host.front()=='[')return host.find(']')!=std::string::npos;
  auto port=host.find(':');if(port!=std::string::npos){auto p=host.substr(port+1);if(p.empty()||p.size()>5||p.find_first_not_of("0123456789")!=std::string::npos)return false;host.resize(port);}
  return host.find('.')!=std::string::npos && host.front()!='.' && host.back()!='.' && host.find("..") == std::string::npos;
}
struct OmniboxBounds {int x=0,y=0,width=1,height=1;};
inline OmniboxBounds PlaceOmnibox(int window_w,int window_h,int anchor_x,int anchor_bottom,int anchor_w,int dpi=96) {
  const auto scale=[dpi](int v){return static_cast<int>(std::lround(v*std::max(48,dpi)/96.0));};
  const int margin=std::min(scale(8),std::max(0,window_w/4));
  const int w=std::max(1,std::min(std::max(anchor_w,scale(320)),window_w-margin*2));
  const int x=std::clamp(anchor_x,margin,std::max(margin,window_w-w-margin));
  const int y=std::clamp(anchor_bottom+scale(4),0,std::max(0,window_h-1));
  return {x,y,w,std::max(1,std::min(scale(392),window_h-y-margin))};
}
// Hotfix 5: chrome at the bottom of the window — the list opens upwards and
// its bottom edge sits just above the address field.
inline OmniboxBounds PlaceOmniboxAbove(int window_w,int window_h,int anchor_x,int anchor_top,int anchor_w,int dpi=96) {
  const auto scale=[dpi](int v){return static_cast<int>(std::lround(v*std::max(48,dpi)/96.0));};
  const int margin=std::min(scale(8),std::max(0,window_w/4));
  const int w=std::max(1,std::min(std::max(anchor_w,scale(320)),window_w-margin*2));
  const int x=std::clamp(anchor_x,margin,std::max(margin,window_w-w-margin));
  const int bottom=std::clamp(anchor_top-scale(4),1,std::max(1,window_h));
  const int h=std::max(1,std::min(scale(392),bottom-margin));
  return {x,bottom-h,w,h};
}
// Clicking the AI row blurs the omnibox before the choose event arrives, so a
// recent explicit pick keeps the request valid while the window stays in front.
inline bool OmniboxAskAllowed(bool chrome_focused,bool window_foreground,unsigned long long since_gesture_ms,unsigned long long grace_ms){
  if(!window_foreground)return false;
  if(chrome_focused)return true;
  return since_gesture_ms<=grace_ms;
}
// CSS-style cubic-bezier(x1,y1,x2,y2) evaluated on progress t. Newton steps
// with a bisection fallback keep it exact to ~1e-7 and strictly monotonic for
// control points inside 0..1, so native motion matches the page's CSS curves.
inline double OmniboxBezier(double t,double x1,double y1,double x2,double y2){
  t=std::clamp(t,0.0,1.0);
  if(t<=0.0)return 0.0;
  if(t>=1.0)return 1.0;
  auto bx=[&](double u){return ((1.0-3.0*x2+3.0*x1)*u+(3.0*x2-6.0*x1))*u*u+3.0*x1*u;};
  auto by=[&](double u){return ((1.0-3.0*y2+3.0*y1)*u+(3.0*y2-6.0*y1))*u*u+3.0*y1*u;};
  auto dx=[&](double u){return 3.0*(1.0-3.0*x2+3.0*x1)*u*u+2.0*(3.0*x2-6.0*x1)*u+3.0*x1;};
  double u=t;
  for(int i=0;i<8;i++){const double e=bx(u)-t,d=dx(u);if(std::fabs(e)<1e-7)return std::clamp(by(u),0.0,1.0);if(std::fabs(d)<1e-6)break;u-=e/d;}
  double lo=0.0,hi=1.0;u=t;
  for(int i=0;i<60;i++){const double x=bx(u);if(std::fabs(x-t)<1e-7)break;if(x<t)lo=u;else hi=u;u=(lo+hi)/2.0;}
  return std::clamp(by(u),0.0,1.0);
}
// 8.9.10.11: opening uses the "emphasized decelerate" curve (.2,.8,.2,1): the
// card is already most of the way out in the first frames, then settles - the
// eye reads it as instant but soft, not as a slow wipe.
inline double OmniboxEase(double t){return OmniboxBezier(t,0.2,0.8,0.2,1.0);}
// Closing is an accelerate-out (.4,0,.9,.6): it starts gently, so a blur never
// looks like a cut, and leaves at speed - the last frames that the compositor
// may drop are the shortest ones, so no half-faded silhouette lingers.
inline double OmniboxEaseClose(double t){return OmniboxBezier(t,0.4,0.0,0.9,0.6);}
inline double OmniboxEaseDirected(double t,bool opening){return opening?OmniboxEase(t):OmniboxEaseClose(t);}
// Height changes while typing (rows added/removed) are a quiet follow, not an
// entrance: a soft cubic-out without the strong overshoot-like front.
inline double OmniboxEaseResize(double t){t=std::clamp(t,0.0,1.0);return 1.0-std::pow(1.0-t,3.0);}
// One CSS duration drives every direction, but they should not feel the same:
// opening is quick and decelerates (most of the travel happens up front, so it
// can be a touch shorter than the base), closing is brisker still. Both stay
// inside the caller's 0..1500 ms envelope and 0 still means "no animation".
inline int OmniboxMotionDuration(int base,bool opening){
  base=std::clamp(base,0,1500);
  if(base==0)return 0;
  const double scaled=base*(opening?0.95:0.67);
  return static_cast<int>(std::lround(std::clamp(scaled,40.0,1500.0)));
}
// Resizing an already open list: short, so typing never feels laggy.
inline int OmniboxResizeDuration(int base){
  base=std::clamp(base,0,1500);
  if(base==0)return 0;
  return static_cast<int>(std::lround(std::clamp(base*0.6,40.0,900.0)));
}
}
