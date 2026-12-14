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
  json = "stale";
  CHECK(store->Read(json, error) && json.empty() && error.empty());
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

bool Appearance(const fs::path& temp) {
  const auto root = temp / "appearance state";
  const auto dir = root / "rooted-linux-pilot/profile-v1";
  const auto main = dir / "state.json";
  const auto style = dir / "appearance-v1.json";
  const auto other = temp / "outside-sidecar";
  const std::string profile = R"({"schema":1,"locale":"ru-RU","search":"bing","showBar":true,)"
                              R"("bookmarks":[{"u":"https://test.invalid/","t":"Тест"}],"history":[]})";
  const std::string first = R"({"schema":1,"theme":"light","accent":"lilac"})";
  const std::string second = R"({"schema":1,"theme":"system","accent":"sand"})";
  std::string json = "stale", error;
  CHECK(setenv("XDG_STATE_HOME", root.c_str(), 1) == 0);
  auto store = ProfileStore::Open(error);
  CHECK(store && !ProfileStore::Open(error));
  CHECK(!store->ReadAppearance(json, error) && json.empty() && !error.empty());
  CHECK(!store->WriteAppearance(first, error));
  CHECK(store->Read(json, error) && json.empty());
  CHECK(store->ReadAppearance(json, error) && json.empty() && error.empty());
  CHECK(!store->WriteAppearance(first, error) && !fs::exists(style));
  CHECK(store->Write(profile, error) && !fs::exists(style));

  struct stat before {};
  CHECK(lstat(main.c_str(), &before) == 0);
  const auto primary_intact = [&] {
    struct stat after {};
    return lstat(main.c_str(), &after) == 0 && after.st_ino == before.st_ino &&
           after.st_mode == before.st_mode && after.st_ctim.tv_sec == before.st_ctim.tv_sec &&
           after.st_ctim.tv_nsec == before.st_ctim.tv_nsec && Contents(main) == profile;
  };
  CHECK(store->WriteAppearance(first, error) && Mode(style, 0600) && Contents(style) == first);
  CHECK(store->ReadAppearance(json, error) && json == first);
  const int old = open(style.c_str(), O_RDONLY | O_CLOEXEC);
  CHECK(old >= 0 && store->WriteAppearance(second, error));
  char held[256] = {};
  CHECK(read(old, held, sizeof(held)) == static_cast<ssize_t>(first.size()));
  CHECK(close(old) == 0 && held == first && Contents(style) == second);
  CHECK(!store->WriteAppearance("", error));
  CHECK(!store->WriteAppearance(std::string("X\0Y", 3), error));
  const std::string limit(ProfileStore::kMaxAppearanceBytes, 'A');
  CHECK(limit.size() == 1024 && !store->WriteAppearance(limit + "Z", error));
  CHECK(Contents(style) == second && primary_intact());
  CHECK(store->WriteAppearance(limit, error) && Contents(style) == limit);
  store.reset();
  store = ProfileStore::Open(error);
  CHECK(store && store->Read(json, error) && json == profile);
  CHECK(!store->WriteAppearance(second, error));  // Reading one file cannot authorize the other.
  CHECK(store->ReadAppearance(json, error) && json == limit);
  CHECK(store->Read(json, error) && !store->WriteAppearance(second, error));
  CHECK(store->ReadAppearance(json, error) && store->WriteAppearance(second, error));
  CHECK(Place(style, first) && !store->WriteAppearance(second, error));
  CHECK(Contents(style) == first);
  CHECK(store->ReadAppearance(json, error) && unlink(style.c_str()) == 0);
  CHECK(!store->WriteAppearance(second, error));
  CHECK(store->ReadAppearance(json, error) && json.empty());
  CHECK(Place(style, second) && !store->WriteAppearance(first, error));

  const auto rejects = [&] {
    json = "stale";
    return !store->ReadAppearance(json, error) && json.empty() && !error.empty() &&
           !store->WriteAppearance(first, error);
  };
  CHECK(chmod(style.c_str(), 0644) == 0 && rejects() && Contents(style) == second);
  CHECK(chmod(style.c_str(), 0600) == 0);
  CHECK(link(style.c_str(), other.c_str()) == 0 && rejects());
  CHECK(unlink(style.c_str()) == 0 && symlink(other.c_str(), style.c_str()) == 0);
  CHECK(rejects() && Contents(other) == second);
  CHECK(unlink(style.c_str()) == 0 && mkfifo(style.c_str(), 0600) == 0 && rejects());
  CHECK(unlink(style.c_str()) == 0 && mkdir(style.c_str(), 0700) == 0 && rejects());
  CHECK(rmdir(style.c_str()) == 0);
  CHECK(Place(style, "") && rejects());
  CHECK(Place(style, std::string("a\0b", 3)) && rejects());
  CHECK(Place(style, limit + "Z") && rejects() && primary_intact());
  // Failure on the optional sidecar must not revoke or rewrite valid v1 data.
  CHECK(store->Write(profile, error) && Contents(style) == limit + "Z");
  CHECK(Place(style, first) && store->ReadAppearance(json, error) && json == first);
  CHECK(unlink(main.c_str()) == 0 && !store->WriteAppearance(second, error));
  CHECK(store->Read(json, error) && json.empty() && rejects());  // Orphan.
  CHECK(store->Write(profile, error) && !store->WriteAppearance(second, error));
  CHECK(Contents(style) == first && Contents(main) == profile && Contents(other) == second);
  CHECK(std::distance(fs::directory_iterator(dir), fs::directory_iterator()) == 2);
  return true;
}
}  // namespace

int main() {
  char temp[] = "/tmp/rooted-profile-test-XXXXXX";
  if (!mkdtemp(temp)) return 1;
  const bool ok = Run(temp) && Appearance(temp);
  std::error_code error;
  fs::remove_all(temp, error);
  if (!ok || error) return 1;
  std::printf("PASS %d private XDG state checks\n", checks);
  return 0;
}
