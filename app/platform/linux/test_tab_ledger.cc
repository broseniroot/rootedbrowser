// Exercise the UI-thread host policy using real TabModel and protocol parsing.
// No fake browser: the callbacks below model ordering only, not CEF rendering.
#include "tab_ledger.h"
#include "include/cef_api_hash.h"

#include <iostream>

using namespace rooted::linux_pilot;

#define TAB_REQUIRE(condition) do { ++checks; if (!(condition)) { \
  std::cerr << "Failed at " << __LINE__ << ": " #condition "\n"; return 1; \
} } while (false)

int main() {
  int checks = 0;
  const char* hash = cef_api_hash(CEF_API_VERSION, 0);
  TAB_REQUIRE(hash && std::string(hash) == CEF_API_HASH_PLATFORM);
  TabLedger ledger;
  TabIds ids;
  TabModel model(ids);
  const auto command = [&](const CefString& request) {
    return DispatchTab(model, request, ledger.CanCreate());
  };
  constexpr auto plus = R"({"cmd":"newTab","url":""})";
  constexpr auto last = R"({"cmd":"closeTab","id":1})";
  TAB_REQUIRE(!ledger.Reserve(-1));
  TAB_REQUIRE(ledger.Reserve(0));
  TAB_REQUIRE(!ledger.Reserve(0));
  TAB_REQUIRE(!ledger.Live(0));
  TAB_REQUIRE(ledger.Created(0) && !ledger.Created(0));
  TAB_REQUIRE(ledger.Accept(0, true, true, kStripUrl, false, 1024));
  TAB_REQUIRE(!ledger.Accept(0, true, true, kStripUrl, false, 1025));
  TAB_REQUIRE(!ledger.Accept(0, true, true, kStripUrl, false, 0));
  TAB_REQUIRE(!ledger.Accept(0, false, true, kStripUrl, false, 1));
  TAB_REQUIRE(!ledger.Accept(0, true, false, kStripUrl, false, 1));
  TAB_REQUIRE(!ledger.Accept(0, true, true, kStripUrl, true, 1));
  TAB_REQUIRE(!ledger.Accept(0, true, true, SetupSession::kHome, false, 1));
  TAB_REQUIRE(!ledger.Accept(0, true, true, "rooted://app/index.html?new", false, 1));

  TAB_REQUIRE(model.Open().create == 1);
  TAB_REQUIRE(ledger.Reserve(1) && ledger.Created(1));
  model.Created(1);
  TAB_REQUIRE(!ledger.Accept(1, true, true, kStripUrl, false, 1));
  TAB_REQUIRE(ledger.Accept(1, true, true, SetupSession::kHome, false, 1));
  TAB_REQUIRE(ledger.Focus(1, false) == 0 && ledger.Focus(1, true) == 1);

  // Create and immediately retire chips without any physical close ACK.
  for (TabId id = 2; id <= 13; ++id) {
    auto add = command(plus);
    TAB_REQUIRE(add && add->effects.create == id && ledger.Reserve(id));
    TAB_REQUIRE(!ledger.Focus(id, true));
    auto close = command("{\"cmd\":\"closeTab\",\"id\":" + std::to_string(id) + "}");
    TAB_REQUIRE(close && close->effects.defer_close.empty());
    TAB_REQUIRE(ledger.Created(id));
    TAB_REQUIRE(model.Created(id).defer_close == std::vector<TabId>{id});
    TAB_REQUIRE(ledger.Retire(id) && !ledger.Retire(id));
    TAB_REQUIRE(!ledger.Focus(id, true));
    TAB_REQUIRE(!ledger.Accept(id, true, true, SetupSession::kHome, false, 1));
    TAB_REQUIRE(model.active() == 1);
  }
  TAB_REQUIRE(!ledger.CanCreate());
  for (int i = 0; i < 100; ++i) {
    TAB_REQUIRE(!command(plus));
    TAB_REQUIRE(!command(last));
    TAB_REQUIRE(!ledger.Reserve(14));
    TAB_REQUIRE(model.tabs().size() == 1 && model.active() == 1);
  }
  TAB_REQUIRE(ledger.Release(2) && !ledger.Release(2));
  model.Closed(2);
  auto replacement = command(last);
  TAB_REQUIRE(replacement && replacement->effects.create == 14 && ledger.Reserve(14));
  TAB_REQUIRE(!command(last));
  model.Failed(14);
  TAB_REQUIRE(ledger.Release(14) && ledger.CanCreate() && model.active() == 1);
  replacement = command(last);
  TAB_REQUIRE(replacement && replacement->effects.create == 15 && ledger.Reserve(15));
  // The original disappears, then the replacement fails. Retry is explicit.
  TAB_REQUIRE(ledger.Release(1));
  model.Closed(1);
  TAB_REQUIRE(ledger.Release(15));
  model.Failed(15);
  TAB_REQUIRE(!model.active() && model.tabs().empty());
  auto retry = command(plus);
  TAB_REQUIRE(retry && retry->effects.create == 16 && ledger.Reserve(16));
  TAB_REQUIRE(model.active() == 16);

  ledger.Stop();
  model.Shutdown();
  TAB_REQUIRE(!ledger.CanCreate() && !ledger.Reserve(17) && !command(plus));
  TAB_REQUIRE(!ledger.Live(0) && !ledger.drained() && !model.drained());
  TAB_REQUIRE(ledger.Created(16));
  TAB_REQUIRE(model.Created(16).defer_close == std::vector<TabId>{16});
  TAB_REQUIRE(ledger.Retire(16) && !ledger.Focus(16, true));
  for (TabId id = 3; id <= 13; ++id) {
    model.Closed(id);
    TAB_REQUIRE(ledger.Release(id) && !ledger.drained());
  }
  model.Closed(16);
  TAB_REQUIRE(ledger.Release(16) && !ledger.drained() && model.drained());
  TAB_REQUIRE(ledger.Release(0) && ledger.drained());
  // Dequeue an external last-close reservation after intervening commands.
  for (int scenario = 0; scenario < 5; ++scenario) {
    TabLedger physical;
    TabModel local(ids);
    const auto a = local.Open().create;
    local.Created(a);
    const auto waiting = local.Closed(a).create;
    TAB_REQUIRE(waiting && local.active() == waiting);
    if (scenario == 0) {
      TAB_REQUIRE(physical.ContinuePostedOpen(local, waiting));
      TAB_REQUIRE(physical.Reserve(waiting));
      TAB_REQUIRE(!physical.ContinuePostedOpen(local, waiting));  // duplicate delivery
      TAB_REQUIRE(local.active() == waiting);
      local.Failed(waiting);
      TAB_REQUIRE(physical.Release(waiting));
    } else if (scenario == 1) {
      const auto b = local.Open().create;
      local.Created(b);
      local.Close(waiting);
      local.Close(waiting);
      TAB_REQUIRE(!physical.ContinuePostedOpen(local, waiting));
      TAB_REQUIRE(local.active() == b && local.tabs().size() == 1);
    } else if (scenario == 2) {
      const auto keep = local.Close(waiting, LastTab::Keep).create;
      local.Created(keep);
      TAB_REQUIRE(!physical.ContinuePostedOpen(local, waiting));
      TAB_REQUIRE(local.active() == keep && local.tabs().size() == 1);
    }
    if (scenario == 4) {  // task runner refused to enqueue the new child
      local.Failed(waiting);
      TAB_REQUIRE(local.tabs().empty() && local.active() == 0);
    }
    physical.Stop();
    auto end = local.Shutdown();
    for (const auto id : end.defer_close) local.Closed(id);
    if (scenario == 3) {
      TAB_REQUIRE(!local.drained());
      TAB_REQUIRE(!physical.ContinuePostedOpen(local, waiting));
    }
    TAB_REQUIRE(physical.drained() && local.drained());
  }
  std::cout << "PASS local view ledger: " << checks << " checks\n";
}
