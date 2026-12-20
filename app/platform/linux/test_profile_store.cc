// Test the real file boundary with synthetic, isolated data and no CEF, network
// or existing user profile. JSON syntax and schema belong to test_browse_policy.
#include "profile_store.h"

#include <fcntl.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

namespace {
namespace fs = std::filesystem;
using rooted::linux_pilot::ProfileStore;
int checks = 0;
#define CHECK(condition)                                                        \
  do {                                                                          \
    ++checks;                                                                   \
    if (!(condition)) {                                                         \
      std::fprintf(stderr, "Failed at %d: %s\n", __LINE__, #condition);         \
      return false;                                                             \
    }                                                                           \
  } while (false)

bool Mode(const fs::path& path, int bits) {
  struct stat st {};
  return lstat(path.c_str(), &st) == 0 && st.st_uid == geteuid() &&
         (st.st_mode & 07777) == static_cast<mode_t>(bits);
}

bool Place(const fs::path& file, const std::string& value) {
  std::ofstream stream(file);
  stream << value;
  stream.close();
  return stream.good() && chmod(file.c_str(), 0600) == 0;
}

std::string Contents(const fs::path& path) {
  std::ifstream stream(path);
  return std::string(std::istreambuf_iterator<char>(stream), {});
}

bool Run(const fs::path& temp) {
  std::string json, error;
  const std::string first = R"({"example":"тест"})";
  const std::string next = R"({"example":2})";
  const auto home = temp / "пользователь A";
  const auto state = temp / "состояние B";
  const auto suffix = fs::path("rooted-linux-pilot") / "profile-v1";
  const auto dir = state / suffix;
  const auto file = dir / "state.json";
  CHECK(unsetenv("HOME") == 0 && unsetenv("XDG_STATE_HOME") == 0);
  CHECK(!ProfileStore::Open(error) && !error.empty());
  CHECK(setenv("HOME", home.c_str(), 1) == 0);
  for (const auto& bad : {"relative", "/", "/.", "/..", "/a\nb"}) {
    CHECK(setenv("XDG_STATE_HOME", bad, 1) == 0);
    CHECK(!ProfileStore::Open(error));
  }
  CHECK(setenv("XDG_STATE_HOME", (temp / "bad/../escape").c_str(), 1) == 0);
  CHECK(!ProfileStore::Open(error) && !fs::exists(temp / "bad"));
  CHECK(!fs::exists(home));
  CHECK(setenv("XDG_STATE_HOME", "", 1) == 0);
  auto store = ProfileStore::Open(error);
  CHECK(store && error.empty());
  const auto fallback = home / ".local/state" / suffix / "state.json";
  CHECK(store->Read(json, error) && json.empty() && !fs::exists(fallback));
  CHECK(store->Write(first, error) && Contents(fallback) == first);
  store.reset();
  CHECK(unsetenv("XDG_STATE_HOME") == 0);
  store = ProfileStore::Open(error);
  CHECK(store && store->Read(json, error) && json == first);
  store.reset();

  // XDG overrides HOME, including for non-ASCII paths with spaces.
  CHECK(setenv("XDG_STATE_HOME", state.c_str(), 1) == 0);
  store = ProfileStore::Open(error);
  CHECK(store && Mode(dir.parent_path(), 0700) && Mode(dir, 0700));
  CHECK(!ProfileStore::Open(error) && !error.empty());  // One session only.
  CHECK(!store->Write(first, error) && !fs::exists(file));  // Must read first.
  std::string root;
  const auto sites = dir / "site-data-v1";
  CHECK(!store->PrepareSiteData(root, error) && !fs::exists(sites));
  json = "stale";
  CHECK(store->Read(json, error) && json.empty() && error.empty());
  CHECK(symlink(home.c_str(), sites.c_str()) == 0);
  CHECK(!store->PrepareSiteData(root, error) && root.empty() && !fs::exists(home / "Web"));
  CHECK(unlink(sites.c_str()) == 0);
  CHECK(store->PrepareSiteData(root, error) && root == sites.string());
  CHECK(Mode(sites, 0700) && Mode(sites / "Web", 0700));
  CHECK(chmod((sites / "Web").c_str(), 0755) == 0);
  CHECK(!store->PrepareSiteData(root, error) && root.empty());
  CHECK(rmdir((sites / "Web").c_str()) == 0);
  CHECK(symlink(home.c_str(), (sites / "Web").c_str()) == 0);
  CHECK(!store->PrepareSiteData(root, error) && root.empty());
  CHECK(unlink((sites / "Web").c_str()) == 0 && rmdir(sites.c_str()) == 0);
  CHECK(!store->Write("", error) && !fs::exists(file));
  CHECK(!store->Write(std::string("a\0b", 3), error) && !fs::exists(file));
  CHECK(!store->Write(std::string(ProfileStore::kMaxBytes + 1, 'A'), error));
  CHECK(store->Write(first, error) && Mode(file, 0600) && Contents(file) == first);
  const int old = open(file.c_str(), O_RDONLY | O_CLOEXEC);
  CHECK(old >= 0 && store->Write(next, error));
  char previous[256] = {};
  CHECK(read(old, previous, sizeof(previous)) == static_cast<ssize_t>(first.size()));
  CHECK(close(old) == 0 && previous == first);  // Earlier open file was not truncated.
  CHECK(Contents(file) == next && Contents(fallback) == first);
  CHECK(Mode(file, 0600) && store->Read(json, error) && json == next);
  CHECK(!store->Write(std::string(ProfileStore::kMaxBytes + 1, 'Z'), error));
  CHECK(Contents(file) == next && !error.empty());
  const std::string limit(ProfileStore::kMaxBytes, 'x');
  CHECK(store->Write(limit, error));
  store.reset();
  store = ProfileStore::Open(error);
  CHECK(store && store->Read(json, error) && json == limit);
  CHECK(Place(file, first));  // A non-cooperating editor updated it.
  CHECK(!store->Write(next, error) && Contents(file) == first);
  CHECK(store->Read(json, error) && json == first);
  CHECK(unlink(file.c_str()) == 0);
  CHECK(!store->Write(next, error) && !fs::exists(file));
  CHECK(store->Read(json, error) && json.empty());
  CHECK(Place(file, next));
  CHECK(!store->Write(first, error) && Contents(file) == next);

  const auto rejects = [&] {
    json = "stale";
    return !store->Read(json, error) && json.empty() && !error.empty() &&
           !store->Write("{}", error);
  };
  CHECK(chmod(file.c_str(), 0644) == 0 && rejects() && Contents(file) == next);
  CHECK(chmod(file.c_str(), 0600) == 0);
  const auto other = temp / "external";
  CHECK(link(file.c_str(), other.c_str()) == 0 && rejects());
  CHECK(unlink(file.c_str()) == 0 && symlink(other.c_str(), file.c_str()) == 0);
  CHECK(rejects() && Contents(other) == next);
  CHECK(unlink(file.c_str()) == 0 && mkfifo(file.c_str(), 0600) == 0 && rejects());
  CHECK(unlink(file.c_str()) == 0 && mkdir(file.c_str(), 0700) == 0 && rejects());
  CHECK(rmdir(file.c_str()) == 0);
  CHECK(Place(file, "") && rejects());
  CHECK(Place(file, std::string("ab\0c", 4)) && rejects());
  CHECK(Place(file, limit + "x") && rejects());
  CHECK(fs::file_size(file) == ProfileStore::kMaxBytes + 1);
  CHECK(Place(file, next) && store->Read(json, error) && json == next);
  CHECK(chmod(dir.c_str(), 0755) == 0);
  CHECK(!store->Write(first, error) && rejects());
  store.reset();
  CHECK(!ProfileStore::Open(error) && Contents(file) == next);
  CHECK(chmod(dir.c_str(), 0700) == 0);
  CHECK(chmod(dir.parent_path().c_str(), 0750) == 0 && !ProfileStore::Open(error));
  CHECK(chmod(dir.parent_path().c_str(), 0700) == 0);
  CHECK(chmod(state.c_str(), 0777) == 0 && !ProfileStore::Open(error));
  CHECK(chmod(state.c_str(), 0700) == 0);
  CHECK(std::distance(fs::directory_iterator(dir), fs::directory_iterator()) == 1);

  const auto alias = temp / "alias";
  CHECK(symlink(state.c_str(), alias.c_str()) == 0);
  CHECK(setenv("XDG_STATE_HOME", alias.c_str(), 1) == 0);
  CHECK(!ProfileStore::Open(error) && Contents(file) == next);
  CHECK(setenv("XDG_STATE_HOME", state.c_str(), 1) == 0);
  const auto moved = temp / "moved";
  CHECK(rename(dir.c_str(), moved.c_str()) == 0);
  CHECK(symlink(moved.c_str(), dir.c_str()) == 0);
  CHECK(!ProfileStore::Open(error) && Contents(file) == next);
  CHECK(Contents(other) == next && Contents(fallback) == first);
  return true;
}

struct SidecarCase {
  const char* filename;
  size_t limit;
  decltype(&ProfileStore::ReadAppearance) read;
  decltype(&ProfileStore::WriteAppearance) write;
  std::string first, second;
};

bool Sidecar(const fs::path& temp, const SidecarCase& option) {
  const auto root = temp / ("profile-" + std::string(option.filename));
  const auto dir = root / "rooted-linux-pilot/profile-v1";
  const auto main = dir / "state.json";
  const auto file = dir / option.filename;
  const auto other = temp / ("outside-" + std::string(option.filename));
  const std::string profile = R"({"schema":1,"locale":"ru-RU","search":"bing","showBar":true,)"
                              R"("bookmarks":[{"u":"https://test.invalid/","t":"Тест"}],"history":[]})";
  const auto& first = option.first;
  const auto& second = option.second;
  std::string json = "stale", error;
  CHECK(setenv("XDG_STATE_HOME", root.c_str(), 1) == 0);
  auto store = ProfileStore::Open(error);
  const auto load = [&] {
    return ((*store).*option.read)(json, error);
  };
  const auto save = [&](const std::string& value) {
    return ((*store).*option.write)(value, error);
  };
  CHECK(store && !ProfileStore::Open(error));
  CHECK(!load() && json.empty() && !error.empty());
  CHECK(!save(first));
  CHECK(store->Read(json, error) && json.empty());
  CHECK(load() && json.empty() && error.empty());
  CHECK(!save(first) && !fs::exists(file));
  CHECK(store->Write(profile, error) && !fs::exists(file));

  struct stat before {};
  CHECK(lstat(main.c_str(), &before) == 0);
  const auto primary_intact = [&] {
    struct stat after {};
    return lstat(main.c_str(), &after) == 0 && after.st_ino == before.st_ino &&
           after.st_mode == before.st_mode && after.st_ctim.tv_sec == before.st_ctim.tv_sec &&
           after.st_ctim.tv_nsec == before.st_ctim.tv_nsec && Contents(main) == profile;
  };
  CHECK(save(first) && Mode(file, 0600) && Contents(file) == first);
  CHECK(load() && json == first);
  const int old = open(file.c_str(), O_RDONLY | O_CLOEXEC);
  CHECK(old >= 0 && save(second));
  char held[256] = {};
  CHECK(read(old, held, sizeof(held)) == static_cast<ssize_t>(first.size()));
  CHECK(close(old) == 0 && held == first && Contents(file) == second);
  CHECK(!save(""));
  CHECK(!save(std::string("X\0Y", 3)));
  const std::string limit(option.limit, 'A');
  CHECK(!save(limit + "Z"));
  CHECK(Contents(file) == second && primary_intact());
  CHECK(save(limit) && Contents(file) == limit);
  store.reset();
  store = ProfileStore::Open(error);
  CHECK(store && store->Read(json, error) && json == profile);
  CHECK(!save(second));  // Reading one file cannot authorize the other.
  CHECK(load() && json == limit);
  CHECK(store->Read(json, error) && !save(second));
  CHECK(load() && save(second));
  CHECK(Place(file, first) && !save(second));
  CHECK(Contents(file) == first);
  CHECK(load() && unlink(file.c_str()) == 0);
  CHECK(!save(second));
  CHECK(load() && json.empty());
  CHECK(Place(file, second) && !save(first));

  const auto rejects = [&] {
    json = "stale";
    return !load() && json.empty() && !error.empty() &&
           !save(first);
  };
  CHECK(chmod(file.c_str(), 0644) == 0 && rejects() && Contents(file) == second);
  CHECK(chmod(file.c_str(), 0600) == 0);
  CHECK(link(file.c_str(), other.c_str()) == 0 && rejects());
  CHECK(unlink(file.c_str()) == 0 && symlink(other.c_str(), file.c_str()) == 0);
  CHECK(rejects() && Contents(other) == second);
  CHECK(unlink(file.c_str()) == 0 && mkfifo(file.c_str(), 0600) == 0 && rejects());
  CHECK(unlink(file.c_str()) == 0 && mkdir(file.c_str(), 0700) == 0 && rejects());
  CHECK(rmdir(file.c_str()) == 0);
  CHECK(Place(file, "") && rejects());
  CHECK(Place(file, std::string("a\0b", 3)) && rejects());
  CHECK(Place(file, limit + "Z") && rejects() && primary_intact());
  // Failure on the optional sidecar must not revoke or rewrite valid v1 data.
  CHECK(store->Write(profile, error) && Contents(file) == limit + "Z");
  CHECK(Place(file, first) && load() && json == first);
  CHECK(unlink(main.c_str()) == 0 && !save(second));
  CHECK(store->Read(json, error) && json.empty() && rejects());  // Orphan.
  CHECK(store->Write(profile, error) && !save(second));
  CHECK(Contents(file) == first && Contents(main) == profile && Contents(other) == second);
  CHECK(std::distance(fs::directory_iterator(dir), fs::directory_iterator()) == 2);
  return true;
}

bool Sidecars(const fs::path& temp) {
  const SidecarCase cases[] = {
      {"appearance-v1.json", 1024, &ProfileStore::ReadAppearance, &ProfileStore::WriteAppearance,
       R"({"schema":1,"theme":"light","accent":"lilac"})",
       R"({"schema":1,"theme":"system","accent":"sand"})"},
      {"ui-prefs-v1.json", 1024, &ProfileStore::ReadUiPrefs, &ProfileStore::WriteUiPrefs,
       R"({"schema":1,"uiScale":"175","lastTabClose":"confirm"})",
       R"({"schema":1,"uiScale":"80","lastTabClose":"close"})"},
      {"session-v1.json", 128 * 1024, &ProfileStore::ReadSession, &ProfileStore::WriteSession,
       R"({"schema":1,"tabs":[{"local":"history"}]})", R"({"schema":1,"tabs":[]})"}};
  for (const auto& option : cases) CHECK(Sidecar(temp, option));
  return true;
}

bool IndependentSidecars(const fs::path& temp) {
  const auto root = temp / "independent state";
  const auto dir = root / "rooted-linux-pilot/profile-v1";
  const auto main = dir / "state.json";
  const auto colors = dir / "appearance-v1.json";
  const auto prefs = dir / "ui-prefs-v1.json";
  const auto session = dir / "session-v1.json";
  const std::string tabs = R"({"schema":1,"tabs":[{"local":"settings"}]})";
  const std::string profile = R"({"schema":1,"locale":"en-US","search":"bing","showBar":true,)"
                              R"("bookmarks":[],"history":[]})";
  const std::string light = R"({"schema":1,"theme":"light","accent":"lilac"})";
  const std::string dark = R"({"schema":1,"theme":"dark","accent":"ice"})";
  const std::string ask = R"({"schema":1,"uiScale":"125","lastTabClose":"confirm"})";
  const std::string keep = R"({"schema":1,"uiScale":"90","lastTabClose":"keep"})";
  std::string json, error;
  CHECK(setenv("XDG_STATE_HOME", root.c_str(), 1) == 0);
  auto store = ProfileStore::Open(error);
  CHECK(store && store->Read(json, error) && json.empty());
  CHECK(store->ReadAppearance(json, error) && json.empty());
  CHECK(store->Write(profile, error) && store->WriteAppearance(light, error));
  CHECK(!store->WriteUiPrefs(ask, error) && !fs::exists(prefs));
  CHECK(store->ReadUiPrefs(json, error) && json.empty());
  CHECK(store->WriteUiPrefs(ask, error));
  CHECK(Contents(prefs) == ask && Contents(colors) == light && Contents(main) == profile);

  // A fresh primary read revokes both observations. Reading one sidecar
  // must not authorize the other, and saving one must not rewrite the other.
  CHECK(store->Read(json, error) && json == profile);
  CHECK(!store->WriteAppearance(dark, error) && !store->WriteUiPrefs(keep, error));
  CHECK(store->ReadUiPrefs(json, error) && json == ask && !store->WriteAppearance(dark, error));
  CHECK(store->ReadAppearance(json, error) && json == light);
  CHECK(store->WriteUiPrefs(keep, error) && Contents(colors) == light);
  CHECK(store->WriteAppearance(dark, error) && Contents(prefs) == keep);

  // Intervening replacements and rejected reads affect only their own file.
  CHECK(Place(colors, light) && !store->WriteAppearance(dark, error));
  CHECK(store->WriteUiPrefs(ask, error) && Contents(colors) == light);
  CHECK(store->ReadAppearance(json, error) && json == light);
  CHECK(Place(prefs, keep) && !store->WriteUiPrefs(ask, error));
  CHECK(store->WriteAppearance(dark, error) && Contents(prefs) == keep);
  CHECK(chmod(prefs.c_str(), 0644) == 0 && !store->ReadUiPrefs(json, error) && json.empty());
  CHECK(store->WriteAppearance(light, error) && !store->WriteUiPrefs(ask, error));
  CHECK(chmod(prefs.c_str(), 0600) == 0 && store->ReadUiPrefs(json, error) && json == keep);
  CHECK(chmod(colors.c_str(), 0644) == 0 && !store->ReadAppearance(json, error) && json.empty());
  CHECK(store->WriteUiPrefs(ask, error) && !store->WriteAppearance(dark, error));
  CHECK(chmod(colors.c_str(), 0600) == 0 && store->ReadAppearance(json, error));
  CHECK(Contents(main) == profile && Contents(colors) == light && Contents(prefs) == ask);
  CHECK(std::distance(fs::directory_iterator(dir), fs::directory_iterator()) == 3);

  // No implicit session access. An explicit read is required even when
  // the other two sidecars and the primary state have been read and saved.
  CHECK(!store->WriteSession(tabs, error) && !fs::exists(session));
  CHECK(store->ReadSession(json, error) && json.empty());
  CHECK(store->WriteSession(tabs, error) && Mode(session, 0600));
  CHECK(store->Read(json, error) && store->ReadUiPrefs(json, error));
  CHECK(!store->WriteSession(tabs, error));
  CHECK(store->ReadAppearance(json, error) && !store->WriteSession(tabs, error));
  CHECK(store->ReadSession(json, error) && json == tabs);
  CHECK(chmod(session.c_str(), 0644) == 0 && !store->ReadSession(json, error));
  CHECK(!store->WriteSession(tabs, error) && Contents(session) == tabs);
  CHECK(store->WriteUiPrefs(ask, error) && store->WriteAppearance(dark, error));
  CHECK(chmod(session.c_str(), 0600) == 0 && store->ReadSession(json, error) && json == tabs);
  CHECK(Place(prefs, keep) && !store->WriteUiPrefs(ask, error));
  CHECK(Place(colors, light) && !store->WriteAppearance(dark, error));
  CHECK(store->WriteSession(tabs, error) && Contents(colors) == light && Contents(prefs) == keep);
  CHECK(store->ReadUiPrefs(json, error) && store->ReadAppearance(json, error));
  CHECK(std::distance(fs::directory_iterator(dir), fs::directory_iterator()) == 4);

  // No sidecar may write against a primary file changed by someone else.
  CHECK(Place(main, profile + " ") && !store->WriteUiPrefs(keep, error));
  CHECK(!store->WriteAppearance(dark, error));
  CHECK(!store->WriteSession(tabs, error) && Contents(session) == tabs);
  CHECK(Contents(colors) == light && Contents(prefs) == keep);
  return true;
}

bool FreshProfile(const fs::path& temp) {
  const auto base = temp / "первый запуск";
  const auto dir = base / "rooted-linux-pilot/profile-v1";
  const auto main = dir / "state.json";
  const auto colors = dir / "appearance-v1.json";
  const auto prefs = dir / "ui-prefs-v1.json";
  std::string json, error;
  CHECK(setenv("XDG_STATE_HOME", base.c_str(), 1) == 0);
  auto store = ProfileStore::Open(error);
  CHECK(store && !store->Fresh());
  CHECK(store->Read(json, error) && json.empty() && !store->Fresh());
  CHECK(store->ReadAppearance(json, error) && json.empty() && !store->Fresh());
  CHECK(store->ReadUiPrefs(json, error) && json.empty());
  CHECK(store->Fresh() && store->Fresh() && fs::is_empty(dir));
  // Canceling a new setup must be able to offer the same choices next time.
  store.reset();
  CHECK(fs::is_empty(dir));
  store = ProfileStore::Open(error);
  CHECK(store);
  const auto absent = [&] {
    return store->Read(json, error) && json.empty() &&
           store->ReadUiPrefs(json, error) && json.empty() &&
           store->ReadAppearance(json, error) && json.empty();
  };
  CHECK(absent() && store->Fresh());
  CHECK(store->Read(json, error) && !store->Fresh());
  CHECK(absent() && store->Fresh());
  CHECK(Place(dir / ".new-stale", "unchanged") && !store->Fresh());
  CHECK(!store->Fresh() && Contents(dir / ".new-stale") == "unchanged");
  CHECK(fs::remove(dir / ".new-stale") && fs::create_directory(dir / "other"));
  CHECK(!store->Fresh() && fs::remove(dir / "other"));
  CHECK(symlink("missing", (dir / "link").c_str()) == 0 && !store->Fresh());
  CHECK(fs::remove(dir / "link") && store->Fresh());
  CHECK(chmod(dir.c_str(), 0755) == 0 && !store->Fresh());
  CHECK(chmod(dir.c_str(), 0700) == 0 && store->Fresh());

  for (const auto& file : {colors, prefs}) {
    CHECK(Place(file, "{}") && !store->Fresh() && !absent() && !store->Fresh());
    CHECK(Contents(file) == "{}" && !fs::exists(main));
    CHECK(fs::remove(file) && !store->Fresh());
    CHECK(absent() && store->Fresh());
  }
  const auto session = dir / "session-v1.json";
  CHECK(Place(session, "orphan") && absent() && !store->Fresh());
  CHECK(!store->ReadSession(json, error) && !store->WriteSession("{}", error));
  CHECK(Contents(session) == "orphan" && fs::remove(session));
  CHECK(absent() && store->Fresh() && store->ReadSession(json, error) && json.empty());
  CHECK(store->Fresh() && fs::is_empty(dir));
  // A zero-byte file is not a successful empty read. Any nonempty record
  // is existing data even before the caller checks its JSON schema.
  CHECK(Place(main, "") && !store->Fresh());
  CHECK(!store->Read(json, error) && json.empty() && !store->Fresh());
  CHECK(!store->Write("{}", error) && fs::file_size(main) == 0);
  for (const auto& value : {"not JSON", R"({"schema":404})", R"({"schema":1})"}) {
    CHECK(Place(main, value) && store->Read(json, error) && json == value);
    CHECK(store->ReadAppearance(json, error) && store->ReadUiPrefs(json, error));
    CHECK(!store->Fresh() && Contents(main) == value);
  }
  CHECK(fs::remove(main) && !store->Fresh());
  CHECK(absent() && store->Fresh());
  CHECK(store->Write(R"({"schema":1})", error) && !store->Fresh());
  return true;
}
}  // namespace

int main() {
  char temp[] = "/tmp/rooted-profile-test-XXXXXX";
  if (!mkdtemp(temp)) return 1;
  const bool ok = Run(temp) && Sidecars(temp) &&
                  IndependentSidecars(temp) && FreshProfile(temp);
  std::error_code error;
  fs::remove_all(temp, error);
  if (!ok || error) return 1;
  std::printf("PASS %d private XDG state checks\n", checks);
  return 0;
}
