#pragma once
#include <algorithm>
#include <istream>
#include <string>
#include <vector>

namespace rooted {
inline void WipeCsv(std::string& text) { volatile char* p = text.empty() ? nullptr : &text[0]; for (size_t i=0;i<text.size();++i) p[i]=0; text.clear(); }
inline bool CsvUtf8Valid(const std::string& text) {
  for (size_t i=0;i<text.size();) {
    const auto first=static_cast<unsigned char>(text[i++]);
    if (first<0x80) continue;
    size_t length=0; unsigned int point=0, minimum=0;
    if (first>=0xC2 && first<=0xDF) {length=1;point=first&0x1F;minimum=0x80;}
    else if (first>=0xE0 && first<=0xEF) {length=2;point=first&0x0F;minimum=0x800;}
    else if (first>=0xF0 && first<=0xF4) {length=3;point=first&0x07;minimum=0x10000;}
    else return false;
    if (length>text.size()-i) return false;
    while (length--) {const auto next=static_cast<unsigned char>(text[i++]);if ((next&0xC0)!=0x80) return false;point=(point<<6)|(next&0x3F);}
    if (point<minimum || point>0x10FFFF || (point>=0xD800 && point<=0xDFFF)) return false;
  }
  return true;
}
struct CsvLogin {
  std::string url, username, password;
  CsvLogin() = default; CsvLogin(CsvLogin&&) = default; CsvLogin& operator=(CsvLogin&&) = default;
  ~CsvLogin() { WipeCsv(password); }
};
struct CsvPasswords { std::vector<CsvLogin> rows; std::string error; int skipped=0; };
// RFC4180-style quoted fields, embedded newlines and BOM; no spreadsheet evaluation.
// A malformed/oversized file commits nothing. Callers validate origins separately.
inline CsvPasswords ReadPasswordCsv(std::istream& input) {
  CsvPasswords out;
  size_t bytes=0; std::vector<std::string> columns, fields; std::string field;
  bool quoted=false, closed=false, at_start=true, header=false;
  int url=-1,user=-1,password=-1;
  auto wipe_fields=[&]() { WipeCsv(field); for(auto& f:fields) WipeCsv(f); fields.clear(); };
  auto fail=[&](const char* error) { out.error=error; out.rows.clear(); wipe_fields(); };
  auto end_field=[&]() { fields.push_back(std::move(field)); field.clear(); at_start=true; closed=false; };
  auto end_row=[&]() -> bool {
    end_field();
    for (const auto& item:fields) if (!CsvUtf8Valid(item)) {fail("invalid_csv_encoding");return false;}
    if (!header) {
      columns=fields; if (!columns.empty() && columns[0].rfind("\xEF\xBB\xBF",0)==0) columns[0].erase(0,3);
      for(size_t i=0;i<columns.size();++i) {
        auto name=columns[i]; std::transform(name.begin(),name.end(),name.begin(),[](unsigned char c){return c>='A'&&c<='Z'?char(c-'A'+'a'):char(c);});
        int* slot=name=="url"?&url:name=="username"?&user:name=="password"?&password:nullptr;
        if(slot) { if(*slot!=-1) {fail("duplicate_csv_header");return false;} *slot=static_cast<int>(i); }
      }
      if(url<0 || password<0) {fail("expected_browser_password_csv");return false;}
      header=true;
    } else if(fields.size()==1 && fields[0].empty()) { /* empty trailing line */ }
    else if(fields.size()!=columns.size()) { fail("invalid_csv_columns"); return false; }
    else if(fields[url].empty() || fields[password].empty() || fields[url].size()>16384 || fields[password].size()>16384 || (user>=0 && fields[user].size()>4096)) ++out.skipped;
    else {
      if(out.rows.size()>=100000) {fail("too_many_passwords");return false;}
      CsvLogin login; login.url=std::move(fields[url]); login.password=std::move(fields[password]);
      if(user>=0) login.username=std::move(fields[user]);
      out.rows.push_back(std::move(login));
    }
    wipe_fields(); return true;
  };
  if (input.peek()==0xEF) {
    char bom[3]{}; input.read(bom,3); bytes=3;
    if (input.gcount()!=3 || static_cast<unsigned char>(bom[1])!=0xBB || static_cast<unsigned char>(bom[2])!=0xBF) {
      fail("invalid_csv_encoding"); return out;
    }
  }
  char c;
  while(input.get(c)) {
    if(++bytes>32*1024*1024) {fail("password_csv_too_large");return out;}
    if(c=='\0') {fail("invalid_csv_nul");return out;}
    if(quoted) {
      if(c=='"') { if(input.peek()=='"') {input.get(c);++bytes;field+='"';} else {quoted=false;closed=true;} }
      else field+=c;
    } else if(c==',' ) {end_field();}
    else if(c=='\r' || c=='\n') {if(c=='\r' && input.peek()=='\n') {input.get(c);++bytes;} if(!end_row())return out;}
    else if(c=='"' && at_start) {quoted=true;at_start=false;}
    else {if(closed || c=='"') {fail("invalid_csv_quoting");return out;} field+=c;at_start=false;}
    if(field.size()>1024*1024 || fields.size()>128) {fail("csv_field_too_large");return out;}
  }
  if(input.bad() || quoted) {fail("truncated_password_csv");return out;}
  if(!field.empty() || !fields.empty() || closed) {if(!end_row())return out;}
  if(!header) fail("empty_password_csv");
  wipe_fields(); return out;
}
} // namespace rooted
