#pragma once
// Pure, bounded Telegram multipart construction shared by production and tests.
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <stdexcept>
#include <string>
namespace rooted::telegram {
constexpr std::uint64_t kMaxFile=50ULL*1000*1000;
constexpr std::uint64_t kMaxPhoto=10ULL*1000*1000;
struct Upload {std::string kind,method,field,mime;std::uint64_t limit=kMaxFile;};
inline Upload Plan(std::string kind,const std::string& name,std::uint64_t size){
 auto pos=name.find_last_of('.');std::string ext=pos==std::string::npos?"":name.substr(pos);
 std::transform(ext.begin(),ext.end(),ext.begin(),[](unsigned char c){return char(std::tolower(c));});
 if(kind.empty()||kind=="auto"){
  if((ext==".jpg"||ext==".jpeg"||ext==".png")&&size<=kMaxPhoto)kind="photo";
  else if(ext==".mp4")kind="video";
  else if(ext==".mp3"||ext==".m4a")kind="audio";
  else if(ext==".gif")kind="animation";
  else kind="document"; // Archives and any other media retain their original bytes.
 }
 Upload out;
 if(kind=="photo")out={kind,"sendPhoto","photo",ext==".png"?"image/png":"image/jpeg",kMaxPhoto};
 else if(kind=="video")out={kind,"sendVideo","video","video/mp4",kMaxFile};
 else if(kind=="audio")out={kind,"sendAudio","audio",ext==".m4a"?"audio/mp4":"audio/mpeg",kMaxFile};
 else if(kind=="voice")out={kind,"sendVoice","voice",ext==".ogg"||ext==".opus"?"audio/ogg":ext==".m4a"?"audio/mp4":"audio/mpeg",kMaxFile};
 else if(kind=="animation")out={kind,"sendAnimation","animation",ext==".gif"?"image/gif":"video/mp4",kMaxFile};
 else if(kind=="document")out={kind,"sendDocument","document","application/octet-stream",kMaxFile};
 else throw std::invalid_argument("Unknown media kind");
 if(!size||size>out.limit)throw std::invalid_argument("Empty file or Telegram size limit exceeded");
 return out;
}
inline bool PrivateChat(const std::string& s){return !s.empty()&&s.size()<=15&&s[0]>='1'&&s[0]<='9'&&std::all_of(s.begin(),s.end(),[](char c){return c>='0'&&c<='9';});}
inline std::string SafeFilename(std::string name){
 auto slash=name.find_last_of("/\\");if(slash!=std::string::npos)name=name.substr(slash+1);
 for(auto& c:name)if(static_cast<unsigned char>(c)<32||c=='"'||c=='\\'||c==127)c='_';
 if(name.empty()||name=="."||name=="..")name="attachment.bin";
 if(name.size()>768)throw std::invalid_argument("Filename too long");
 return name;
}
inline std::string Multipart(const Upload& upload,const std::string& boundary,const std::string& target,const std::string& caption,const std::string& filename,const std::string& data){
 if(!PrivateChat(target)||boundary.size()<16||boundary.size()>80||!std::all_of(boundary.begin(),boundary.end(),[](unsigned char c){return std::isalnum(c)||c=='-';}))throw std::invalid_argument("Invalid multipart destination/boundary");
 if(data.empty()||data.size()>upload.limit||caption.size()>4096)throw std::invalid_argument("Multipart too large");
 for(const auto* value:{&data,&caption,&filename})if(value->find(boundary)!=std::string::npos)throw std::invalid_argument("Multipart boundary collision; select the file again");
 std::string out;out.reserve(data.size()+caption.size()+filename.size()+1024);
 auto field=[&](const std::string& name,const std::string& value){out+="--"+boundary+"\r\nContent-Disposition: form-data; name=\""+name+"\"\r\n\r\n"+value+"\r\n";};
 field("chat_id",target);if(!caption.empty())field("caption",caption);
 // No parse_mode, external file URL, redirect, destination override or filename path.
 out+="--"+boundary+"\r\nContent-Disposition: form-data; name=\""+upload.field+"\"; filename=\""+SafeFilename(filename)+"\"\r\nContent-Type: "+upload.mime+"\r\n\r\n";
 out.append(data);out+="\r\n--"+boundary+"--\r\n";return out;
}
}
