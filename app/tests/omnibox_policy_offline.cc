#include "omnibox_policy.h"
#include <cassert>
#include <cmath>
#include <iostream>
int main(){
 using namespace rooted;
 for(const auto& s:{"weather tomorrow","погода завтра","hello world","о","x","403"})assert(OmniboxRemoteAllowed(s));
 assert(!OmniboxSuggestFallbackEndpoint("ddg").empty()&&OmniboxSuggestFallbackEndpoint("ddg")!=OmniboxSuggestEndpoint("ddg"));
 assert(!OmniboxSuggestFallbackEndpoint("google").empty()&&OmniboxSuggestFallbackEndpoint("google")!=OmniboxSuggestEndpoint("google"));
 assert(OmniboxSuggestFallbackEndpoint("ddg").rfind("https://",0)==0&&OmniboxSuggestFallbackEndpoint("google").rfind("https://",0)==0);
 for(const auto& s:{"https://site.test/","site.test","a@b","localhost","sk-secret","Bearer abc","token abc","пароль тест","? hello","123456","hello\nthere"})assert(!OmniboxRemoteAllowed(s));
 for(const auto& s:{"example.com","localhost","localhost:8000","[::1]:3000","пример.рф"})assert(OmniboxLooksLikeHost(s));
 for(const auto& s:{"hello world","what is example.com","word.","a..b",".foo","https://example.com","/","?query","#fragment",""})assert(!OmniboxLooksLikeHost(s));
 int count=0;
 for(int dpi:{96,120,144,192,240})for(int w:{320,800,1920})for(int h:{120,600,1080})for(int ax:{0,50,500,1800})for(int ay:{30,80,500}){
  auto r=PlaceOmnibox(w,h,ax,ay,200,dpi);assert(r.x>=0&&r.y>=0&&r.width>0&&r.height>0);assert(r.x+r.width<=w);assert(r.y+r.height<=h);++count;
 }
 for(int dpi:{96,120,144}){
  const int anchor_top=960, gap=4*dpi/96;
  auto r=PlaceOmniboxAbove(1600,1080,120,anchor_top,500,dpi);
  assert(r.y>=0&&r.y+r.height==anchor_top-gap);
  assert(r.height==392*dpi/96&&r.x+r.width<=1600);++count;
 }
 assert(OmniboxEase(0)==0&&OmniboxEase(1)==1);double prev=0;for(int i=0;i<=1000;i++){double v=OmniboxEase(i/1000.0);assert(v>=prev&&v<=1);prev=v;}
 // Folding uses its own curve: still monotonic, still bounded, and it starts
 // slower than the opening ease so the card gathers speed before it settles.
 assert(OmniboxEaseClose(0)==0&&OmniboxEaseClose(1)==1);prev=0;
 for(int i=0;i<=1000;i++){double v=OmniboxEaseClose(i/1000.0);assert(v>=prev&&v<=1);prev=v;}
 assert(OmniboxEaseClose(0.1)<OmniboxEase(0.1)&&OmniboxEaseClose(0.5)<0.5);
 // Opening is front-loaded (decelerate): past half the travel by a quarter of the time.
 assert(OmniboxEase(0.25)>0.5&&OmniboxEase(0.5)>0.85);
 // The bezier matches CSS: symmetric linear control points give identity.
 for(int i=0;i<=100;i++){double t=i/100.0;assert(std::fabs(OmniboxBezier(t,1.0/3,1.0/3,2.0/3,2.0/3)-t)<1e-5);}
 assert(OmniboxEaseResize(0)==0&&OmniboxEaseResize(1)==1);prev=0;
 for(int i=0;i<=1000;i++){double v=OmniboxEaseResize(i/1000.0);assert(v>=prev&&v<=1);prev=v;}
 for(double t:{-1.0,0.0,0.5,1.0,2.0})assert(OmniboxEaseDirected(t,true)==OmniboxEase(t)&&OmniboxEaseDirected(t,false)==OmniboxEaseClose(t));
 // Zero keeps "no animation", every other base stays inside the CSS envelope.
 assert(OmniboxMotionDuration(0,true)==0&&OmniboxMotionDuration(0,false)==0);
 assert(OmniboxMotionDuration(-40,true)==0&&OmniboxMotionDuration(9000,true)==1425&&OmniboxMotionDuration(9000,true)<=1500);
 for(int base:{1,20,60,120,180,240,600,1200,1500}){
  const int up=OmniboxMotionDuration(base,true),down=OmniboxMotionDuration(base,false);
  // Tiny bases collapse onto the 40 ms floor; anything a user can perceive
  // keeps opening slower than closing.
  assert(up>=40&&up<=1500&&down>=40&&down<=1500&&up>=down);
  if(base>=60)assert(up>down);
 }
 assert(OmniboxMotionDuration(180,true)==171&&OmniboxMotionDuration(180,false)==121);
 assert(OmniboxResizeDuration(0)==0&&OmniboxResizeDuration(180)==108&&OmniboxResizeDuration(1)==40&&OmniboxResizeDuration(1500)==900);
 for(int base:{60,120,180,600})assert(OmniboxResizeDuration(base)<OmniboxMotionDuration(base,true));
 assert(OmniboxAskAllowed(true,true,0,700));
 assert(OmniboxAskAllowed(true,true,~0ull,700));
 assert(OmniboxAskAllowed(false,true,0,700));
 assert(OmniboxAskAllowed(false,true,699,700));
 assert(OmniboxAskAllowed(false,true,700,700));
 assert(!OmniboxAskAllowed(false,true,701,700));
 assert(!OmniboxAskAllowed(false,true,~0ull,700));
 assert(!OmniboxAskAllowed(true,false,0,700));
 assert(!OmniboxAskAllowed(false,false,0,700));
 for(unsigned long long ms=0;ms<=700;ms+=25)assert(OmniboxAskAllowed(false,true,ms,700));
 for(unsigned long long ms=701;ms<=8000;ms+=137)assert(!OmniboxAskAllowed(false,true,ms,700));
 std::cout<<"PASS privacy, input classification, "<<count<<" DPI/geometry cases and monotonic resize easing\n";
}
