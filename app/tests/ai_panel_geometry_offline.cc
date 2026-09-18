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
}
