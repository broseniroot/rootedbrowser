// Contract-only: use the pinned CEF JSON parser, no display or renderer.
#include "pilot_route.h"

#include <cstdlib>
#include <iostream>

#include "include/cef_api_hash.h"
#include "include/cef_parser.h"

namespace {
using rooted::linux_pilot::SetupSession;
constexpr auto kWelcome = SetupSession::kWelcome;
constexpr auto kHome = SetupSession::kHome;
constexpr char kStatus[] = R"({"cmd":"welcomeStatus"})";
constexpr char kDesign[] = R"({"cmd":"designGet"})";
constexpr char kEnglish[] = R"({"cmd":"setSetting","k":"locale","v":"en-US"})";
constexpr char kRussian[] = R"({"cmd":"setSetting","k":"locale","v":"ru-RU"})";
constexpr char kLight[] = R"({"cmd":"welcomeTheme","theme":"light","expectedRevision":0})";
constexpr char kDone[] = R"({"cmd":"welcomeDone","action":"skip"})";

int checks = 0;
void Require(bool ok, int line) {
  ++checks;
  if (!ok) {
    std::cerr << "Setup contract failed at line " << line << '\n';
    std::exit(1);
  }
}
#define REQUIRE(expr) Require(static_cast<bool>(expr), __LINE__)

CefRefPtr<CefDictionaryValue> Reply(SetupSession& session, const CefString& message) {
  const auto reply = session.Query(session.page(), true, false, message);
  REQUIRE(reply);
  auto parsed = CefParseJSON(*reply, JSON_PARSER_RFC);
  REQUIRE(parsed && parsed->GetType() == VTYPE_DICTIONARY);
  return parsed->GetDictionary();
}

void RoundTrip(const std::string& locale, const std::string& theme) {
  auto session = SetupSession::Create(true, "en-US");
  REQUIRE(session && session->pending() && std::string(session->page()) == kWelcome);
  REQUIRE(Reply(*session, kDesign)->GetInt("revision") == 0);
  const auto status = Reply(*session, kStatus);
  REQUIRE(status->GetSize() == 3 && status->GetBool("pending") &&
          status->GetBool("sessionOnly") && status->GetString("locale") == "en-US");
  const auto saved = Reply(*session, locale == "en-US" ? kEnglish : kRussian);
  REQUIRE(saved->GetString("locale").ToString() == locale);
  REQUIRE(Reply(*session, kStatus)->GetString("locale").ToString() == locale);
  const auto design = Reply(*session, R"({"cmd":"welcomeTheme","expectedRevision":0,"theme":")" +
                                    theme + R"("})");
  REQUIRE(design->GetSize() == 3 && design->GetString("api") == "rooted.design/v1" &&
          design->GetInt("revision") == 1);
  const auto appearance = design->GetDictionary("appearance");
  REQUIRE(appearance && appearance->GetString("theme").ToString() == theme &&
          appearance->GetString("accent") == "mint");
  REQUIRE(Reply(*session, kDone)->GetBool("done"));
  REQUIRE(!session->pending() && std::string(session->page()) == kHome);
  REQUIRE(session->locale() == locale && session->theme() == theme);
  REQUIRE(design->IsEqual(Reply(*session, kDesign)));
  for (const auto* cmd : {kStatus, kEnglish, kLight, kDone}) {
    REQUIRE(!session->Query(kWelcome, true, false, cmd));
    REQUIRE(!session->Query(kHome, true, false, cmd));
  }
  REQUIRE(!session->Query(kWelcome, true, false, kDesign));
  std::cout << locale << " / " << theme << ": state=done, read-only design\n";
}

void RouteChecks() {
  // Only synthetic root tags and the capability marker. Never modify the
  // real wizard or substitute a working UI when the installed one is old.
  using rooted::linux_pilot::PilotPage;
  using rooted::linux_pilot::PilotRoute;
  using Resource = PilotPage::Resource;
  constexpr char home[] = R"(<html lang="ru" data-theme="dark"><head></head></html>)";
  constexpr char marker[] = R"(<meta name="rooted-setup" content="session-only-v1">)";
  const auto wizard = std::string(R"(<html lang="en"><head>)") + marker + "</head></html>";
  constexpr char kFont[] = "rooted://app/inter-rooted.woff2";
  constexpr char kGreeting[] = "rooted://app/greeting.js";
  constexpr char kHistory[] = R"({"cmd":"newtabData"})";

  REQUIRE(!PilotRoute::Open(true, "en-US", home, ""));
  REQUIRE(!PilotRoute::Open(true, "en-US", home, home));
  REQUIRE(!PilotRoute::Open(true, "fr-FR", home, wizard));
  REQUIRE(!PilotRoute::Open(true, "en-US", "", wizard));
  REQUIRE(!PilotRoute::SupportsSetup(std::string(home) + marker));
  REQUIRE(!PilotRoute::SupportsSetup(wizard + marker));
  REQUIRE(!PilotRoute::SupportsSetup(std::string("<head><!--") + marker + "--></head>"));
  REQUIRE(!PilotRoute::SupportsSetup(std::string("<head><script>") + marker + "</script></head>"));
  const auto standalone = PilotRoute::Open(false, "en-US", home, wizard);
  REQUIRE(standalone);
  const auto ordinary = standalone->Current();
  REQUIRE(!ordinary->wizard && ordinary->Resolve(kGreeting) == Resource::kGreeting);
  REQUIRE(ordinary->Resolve(kWelcome) == Resource::kDenied);
  REQUIRE(ordinary->Resolve(kFont) == Resource::kDenied);
  REQUIRE(!standalone->Query(kHome, true, false, kDesign));
  REQUIRE(!standalone->Query(kWelcome, true, false, kStatus));
  REQUIRE(standalone->Query(kHome, true, false, kHistory));

  const auto route = PilotRoute::Open(true, "en-US", home, wizard);
  REQUIRE(route);
  const auto first = route->Current();
  REQUIRE(first->wizard && first->Resolve(kWelcome) == Resource::kDocument);
  REQUIRE(first->Resolve(kFont) == Resource::kFont);
  REQUIRE(first->Resolve(kGreeting) == Resource::kDenied);
  REQUIRE(first->Resolve(kHome) == Resource::kDenied);
  REQUIRE(first->Resolve("rooted://app/import.html") == Resource::kDenied);
  REQUIRE(first->Resolve("rooted://app/inter-rooted.woff2?extra") == Resource::kDenied);
  REQUIRE(!route->Query(kHome, true, false, kHistory));
  REQUIRE(!route->Query(kWelcome, true, false, kHistory));
  REQUIRE(!route->Query(kWelcome, false, false, kRussian));
  REQUIRE(!route->Query(kWelcome, true, true, kRussian));
  REQUIRE(route->Query(kWelcome, true, false, kRussian));
  REQUIRE(route->Current()->html.find(R"(lang="ru-RU" data-locale="ru-RU")") != std::string::npos);
  const auto design = route->Query(kWelcome, true, false, kLight);
  REQUIRE(design && design->find(R"("theme":"light")") != std::string::npos);
  REQUIRE(route->Current()->wizard);
  REQUIRE(!route->Query(kWelcome, true, false, R"({"cmd":"welcomeDone","action":"import"})"));
  REQUIRE(route->Current()->wizard);
  REQUIRE(route->Query(kWelcome, true, false, kDone));
  const auto after = route->Current();
  REQUIRE(!after->wizard && after->Resolve(kHome) == Resource::kDocument);
  REQUIRE(after->Resolve(kWelcome) == Resource::kDenied);
  REQUIRE(after->Resolve(kFont) == Resource::kDenied);
  REQUIRE(after->Resolve(kGreeting) == Resource::kGreeting);
  REQUIRE(!route->Query(kWelcome, true, false, kStatus));
  REQUIRE(route->Query(kHome, true, false, kHistory));
  REQUIRE(route->Query(kHome, true, false, kDesign) == design);
  REQUIRE(!route->Query(kHome, true, false, R"({"cmd":"designSet","design":{}})"));
  // Only locale binding changes markup. Neither the shared theme nor another
  // session nor pages retained by a previous resource reader are overwritten.
  const auto reference = PilotRoute::Open(false, "ru-RU", home, "");
  REQUIRE(reference && after->html == reference->Current()->html);
  REQUIRE(first->html.find(R"(lang="en-US" data-locale="en-US")") != std::string::npos);
  REQUIRE(ordinary == standalone->Current() && !standalone->Query(kHome, true, false, kDesign));
  std::cout << "Synthetic document: setup -> New Tab, isolated locale and design\n";
}

void Rejections() {
  REQUIRE(!SetupSession::Create(false, "en-US"));
  REQUIRE(!SetupSession::Create(true, "fr-FR"));
  auto session = SetupSession::Create(true, "ru-RU");
  REQUIRE(session && session->locale() == "ru-RU" && session->theme() == "dark");
  REQUIRE(!session->Query(kWelcome, false, false, kEnglish));
  REQUIRE(!session->Query(kWelcome, true, true, kEnglish));
  for (const auto* page : {kHome, "rooted://app/welcome.html?x", "rooted://app/import.html",
                            "about:blank", "rooted://app/welcome.html#fragment"}) {
    REQUIRE(!session->Query(page, true, false, kEnglish));
    REQUIRE(!session->Query(page, true, false, kDesign));
  }
  REQUIRE(!session->Query(kWelcome, true, false, std::string(1024, ' ') + kEnglish));
  for (const auto* invalid : {"", "{", "[]", "null", "{}", kLight, kDone,
      R"({"cmd":"setSetting","k":"locale","v":"de-DE"})",
      R"({"cmd":"setSetting","k":"locale","v":true})",
      R"({"cmd":"setSetting","k":"theme","v":"en-US"})",
      R"({"cmd":"setSetting","k":"locale","v":"en-US","extra":1})",
      R"({"cmd":"designSet","design":{}})", R"({"cmd":"designProfilesGet"})",
      R"({"cmd":"navigate","url":"about:blank"})", R"({"cmd":"importRun"})"}) {
    REQUIRE(!session->Query(kWelcome, true, false, invalid));
  }
  REQUIRE(session->locale() == "ru-RU" && session->revision() == 0);
  Reply(*session, kEnglish);
  for (const auto* invalid : {kDone, R"({"cmd":"welcomeTheme","theme":"light"})",
      R"({"cmd":"welcomeTheme","theme":"dark","expectedRevision":-1})",
      R"({"cmd":"welcomeTheme","theme":"light","expectedRevision":"0"})",
      R"({"cmd":"welcomeTheme","theme":"light","expectedRevision":false})",
      R"({"cmd":"welcomeTheme","theme":"custom","expectedRevision":0})",
      R"({"cmd":"welcomeTheme","theme":"dark","expectedRevision":0,"design":{}})"}) {
    REQUIRE(!session->Query(kWelcome, true, false, invalid));
  }
  REQUIRE(session->theme() == "dark" && session->revision() == 0);
  Reply(*session, kLight);
  REQUIRE(!session->Query(kWelcome, true, false, kLight));  // stale revision
  REQUIRE(!session->Query(kWelcome, true, false, R"({"cmd":"welcomeDone","action":"import"})"));
  REQUIRE(!session->Query(kWelcome, true, false, R"({"cmd":"welcomeDone","action":"skip","extra":1})"));
  REQUIRE(session->pending() && session->theme() == "light" && session->revision() == 1);
  Reply(*session, kRussian);  // Back, language changed: require a new confirmation.
  REQUIRE(!session->Query(kWelcome, true, false, kDone));
  Reply(*session, R"({"cmd":"welcomeTheme","theme":"system","expectedRevision":1})");
  REQUIRE(Reply(*session, kDone)->GetBool("done") && session->revision() == 2);
  const auto fresh = SetupSession::Create(true, "en-US");
  REQUIRE(fresh && fresh->pending() && fresh->locale() == "en-US" &&
          fresh->theme() == "dark" && fresh->revision() == 0);
}
}  // namespace

int main() {
  const char* hash = cef_api_hash(CEF_API_VERSION, 0);
  REQUIRE(hash && std::string(hash) == CEF_API_HASH_PLATFORM);
  for (const auto* locale : {"en-US", "ru-RU"}) {
    for (const auto* theme : {"dark", "light", "system"}) RoundTrip(locale, theme);
  }
  Rejections();
  RouteChecks();
  std::cout << "Passed " << checks << " setup contract checks (no renderer)\n";
}
