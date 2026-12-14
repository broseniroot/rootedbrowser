// Platform-independent checks of the real profile code. Only synthetic files.
#include "ui_profile.h"

#include <cassert>
#include <iostream>
#include <iterator>

namespace fs = std::filesystem;
std::string Read(const fs::path& file) {
  std::ifstream in(file, std::ios::binary);
  return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}
int main(int argc, char** argv) {
  assert(argc == 2);
  fs::path root(argv[1]);
  assert(fs::is_empty(root));
  int test = 0;
  const auto fresh = [&] {
    fs::path dir = root / std::to_string(++test);
    assert(fs::create_directory(dir));
    return dir;
  };
  const auto dir = fresh(), marker = dir / "ui-locale.txt";
  RootedUiProfile ui;
  ui.Open(dir, false);
  assert(std::string(ui.locale()) == "en-US" && ui.pending());
  assert(Read(marker) == "en-US pending\n");
  for (int mask = 0; mask < 8; ++mask)
    assert(ui.Offer(mask & 1, mask & 2, mask & 4) == !mask);
  assert(!ui.SetLocale("") && !ui.SetLocale("ru") && !ui.SetLocale("de-DE"));
  assert(ui.SetLocale("ru-RU"));
  std::ofstream(dir / ".rooted-profile") << "existing";
  std::ofstream(dir / "design.json") << "synthetic custom theme";
  ui.Open(dir, false);
  assert(std::string(ui.locale()) == "ru-RU" && ui.pending());
  assert(fs::create_directory(dir / "ui-locale.txt.tmp"));
  assert(!ui.SetLocale("en-US") && !ui.Complete());
  assert(ui.pending() && Read(marker) == "ru-RU pending\n");
  assert(fs::remove(dir / "ui-locale.txt.tmp"));
  assert(ui.Complete() && !ui.Complete());
  ui.Open(dir, false);
  assert(!ui.pending() && !ui.Offer(false, false, false));
  assert(Read(marker) == "ru-RU done\n");
  assert(ui.SetLocale("en-US"));
  ui.Open(dir, true);
  assert(!ui.pending() && std::string(ui.locale()) == "en-US");
  assert(Read(dir / "design.json") == "synthetic custom theme");
  std::cout << "PASS: launch/URL/private/restore matrix; restart; write refusal; retry; theme preservation\n";
  for (const char* old : {".rooted-profile", "settings.json", "design.json", "bookmarks.json",
                          "history.json", "downloads.json", "Local State", "session.json", "mcp.dat",
                          "Default", "ui-locale.txt"}) {
    const auto d = fresh();
    std::ofstream(d / old) << "synthetic, do not parse";
    ui.Open(d, false);
    assert(!ui.pending() && std::string(ui.locale()) == "ru-RU");
    assert(Read(d / old) == "synthetic, do not parse");
  }
  const auto reuse = fresh();
  ui.Open(reuse, true);
  assert(!ui.pending() && std::string(ui.locale()) == "ru-RU");
  const auto interrupted = fresh();
  ui.Open(interrupted, false);
  ui.Open(interrupted, true);
  assert(!ui.pending());
  ui.Open(interrupted, false);
  assert(!ui.pending());
  assert(RootedUiProfile::IsWelcomeUrl("rooted://app/welcome.html#abc"));
  assert(!RootedUiProfile::IsWelcomeUrl("https://example.invalid/welcome.html"));
  std::cout << "PASS: legacy/reused profiles; malformed state; no wizard in session URLs\n";
}
