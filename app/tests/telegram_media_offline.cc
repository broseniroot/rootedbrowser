#include "../src/telegram_media_protocol.h"
#include <cassert>
#include <functional>
#include <iostream>
using namespace rooted::telegram;
int checks=0;
void Check(bool v){assert(v);++checks;}
void Reject(const std::function<void()>& fn){bool rejected=false;try{fn();}catch(const std::invalid_argument&){rejected=true;}Check(rejected);}
int main(){
 Check(Plan("auto","IMAGE.JPG",1).method=="sendPhoto");
 Check(Plan("auto","photo.png",kMaxPhoto+1).kind=="document");
 Check(Plan("auto","clip.mp4",100).method=="sendVideo");
 Check(Plan("auto","song.mp3",100).method=="sendAudio");
 Check(Plan("auto","song.m4a",100).mime=="audio/mp4");
 Check(Plan("auto","loop.gif",100).method=="sendAnimation");
 Check(Plan("voice","message.ogg",100).method=="sendVoice");
 for(const auto* name:{"backup.zip","data.7z","data.tar.gz","track.flac","clip.mkv","no-extension"})Check(Plan("auto",name,100).method=="sendDocument");
 Check(Plan("document","photo.jpg",100).field=="document");
 Reject([]{Plan("photo","x.png",kMaxPhoto+1);});Reject([]{Plan("auto","x.zip",kMaxFile+1);});Reject([]{Plan("document","x",0);});Reject([]{Plan("unknown","x",10);});
 Check(PrivateChat("123456789"));for(const auto* target:{"","-1234","0","@username","123\r\nx","1234567890123456"})Check(!PrivateChat(target));
 Check(SafeFilename("C:\\private\\image.png")=="image.png");Check(SafeFilename("/private/image.png")=="image.png");Check(SafeFilename("bad\"\r\nname.zip")=="bad___name.zip");
 const char raw[]="\0\x01\xffZIP\r\n--raw\0end";std::string binary(raw,sizeof(raw)-1),boundary="ROOTED-test-0123456789012345";
 auto upload=Plan("document","архив.zip",binary.size());
 auto body=Multipart(upload,boundary,"12345","<b>literal caption</b>","архив.zip",binary);
 Check(body.find(binary)!=std::string::npos);Check(body.find("filename=\"архив.zip\"")!=std::string::npos);
 Check(body.find("name=\"document\"")!=std::string::npos);Check(body.find("parse_mode")==std::string::npos);
 Check(body.find("name=\"chat_id\"\r\n\r\n12345\r\n")!=std::string::npos);
 Check(body.substr(body.size()-boundary.size()-8)=="\r\n--"+boundary+"--\r\n");
 Reject([&]{Multipart(upload,"bad\r\nboundary","123","","x",binary);});
 Reject([&]{Multipart(upload,boundary,"@evil","","x",binary);});
 Reject([&]{Multipart(upload,boundary,"123","","x",boundary);});
 Reject([&]{Multipart(upload,boundary,"123",boundary,"x",binary);});
 Reject([&]{Multipart(upload,boundary,"123","",boundary,binary);});
 Reject([&]{Multipart(upload,boundary,"123",std::string(4097,'x'),"x",binary);});
 std::cout<<"PASS "<<checks<<" actual C++ media selection/multipart/limit checks; no network\n";
}
