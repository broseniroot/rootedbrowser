#include "../src/ai_panel_geometry.h"
#include <cassert>
#include <iostream>
int main(){
 for(int panel=0;panel<=420;++panel){
  assert(rooted::AIPageRight(200,1400,panel,true)==1400);
  assert(rooted::AIPageRight(200,1400,panel,false)==1400-panel);
 }
 assert(rooted::AIPageRight(200,300,420,false)==200);
 assert(rooted::AIPageRight(200,300,-5,false)==300);
 std::cout<<"PASS stable page viewport during open/close and clamped resting geometry\n";
 // 8.9.10.2: corner stair of the card region — outermost row most inset,
 // never growing inward, zero at the end of the arc.
 for(int r=1;r<=60;++r){
  int last=r;
  for(int row=0;row<r;++row){const int i=rooted::AICornerInset(r,row);assert(i>=0&&i<r&&i<=last);last=i;}
  assert(rooted::AICornerInset(r,r-1)==0);assert(rooted::AICornerInset(r,r)==0);
 }
 assert(rooted::AICornerInset(0,0)==0);
 std::cout<<"PASS even, monotonic corner stairs\n";
 // overlays rise from below the content edge and rest at its top
 auto o=rooted::AIOverlayRect(0,80,1000,900,0.0);assert(o.y==900&&o.visible_h==0&&o.h==820);
 o=rooted::AIOverlayRect(0,80,1000,900,0.5);assert(o.y==490&&o.visible_h==410);
 o=rooted::AIOverlayRect(0,80,1000,900,1.0);assert(o.y==80&&o.visible_h==820&&o.w==1000);
 const auto l=rooted::AIPanelLayoutFor("glass");assert(l.mode==rooted::kAIPanelOverlay&&l.sheet);
 std::cout<<"PASS overlay sheet rises over the page\n";
}
