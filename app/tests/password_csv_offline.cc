// Executes the production portable CSV parser, not a copied parser.
#include "password_csv.h"
#include <iostream>
#include <sstream>
#include <stdexcept>
int main() {
  int checks=0;
  const auto check=[&](bool ok) {if(!ok) throw std::runtime_error("CSV check "+std::to_string(checks+1));++checks;};
  const auto parse=[](const std::string& text) {std::istringstream input(text);return rooted::ReadPasswordCsv(input);};
  const std::string header="name,url,username,password,note\r\n";
  auto normal=parse(header+"Site,https://test,alice,secret,\r\n");
  check(normal.error.empty() && normal.rows.size()==1 && normal.rows[0].password=="secret");
  auto quoted=parse(header+"Site,https://test,\"a,b\",\"line1\r\nline2\"\"quoted\",note\r\n");
  check(quoted.error.empty() && quoted.rows[0].username=="a,b" && quoted.rows[0].password=="line1\r\nline2\"quoted");
  auto unicode=parse("\xEF\xBB\xBF\"url\",\"password\"\nhttps://test,漢字🔑\n");
  check(unicode.error.empty() && unicode.rows[0].username.empty() && unicode.rows[0].password=="漢字🔑");
  auto empty=parse("url,username,password\nhttps://test,,secret\n\nhttps://test,bob,\n");
  check(empty.error.empty() && empty.rows.size()==1 && empty.skipped==1);
  check(parse("url,password,password\n").error=="duplicate_csv_header");
  check(parse("url,username\n").error=="expected_browser_password_csv");
  check(parse("url,password\nhttps://test,\"unfinished").error=="truncated_password_csv");
  check(parse("url,password\nhttps://test,\"a\"b\n").error=="invalid_csv_quoting");
  check(parse("url,password\nhttps://test,secret,extra\n").error=="invalid_csv_columns");
  check(parse("").error=="empty_password_csv");
  auto nul=std::string("url,password\nhttps://test,a")+'\0'+"b\n";
  check(parse(nul).error=="invalid_csv_nul");
  check(parse("url,password\nhttps://test,"+std::string(16385,'x')).skipped==1);
  for (const auto& invalid: {std::string("\xC0\xAF"),std::string("\xED\xA0\x80"),std::string("\xF4\x90\x80\x80"),std::string("\xE2\x82"),std::string("\x80"),std::string("\xFF")}) {
    auto bad=parse("url,password\nhttps://test,valid\nhttps://test,"+invalid);
    check(bad.error=="invalid_csv_encoding" && bad.rows.empty());
  }
  check(rooted::CsvUtf8Valid("\xF4\x8F\xBF\xBF") && rooted::CsvUtf8Valid("\xC2\x80"));
  auto formula=parse("url,password\nhttps://test,=1+2");check(formula.rows[0].password=="=1+2");
  auto reordered=parse("PASSWORD,URL,USERNAME\nexact,https://test,alice");check(reordered.rows[0].password=="exact");
  std::string secret="erase-me";rooted::WipeCsv(secret);check(secret.empty());
  std::cout<<"Production CSV parser: "<<checks<<" checks passed. No native vault/DPAPI executed.\n";
}
