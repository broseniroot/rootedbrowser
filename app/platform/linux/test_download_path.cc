// Real local files, fake completion bytes. Neither a browser nor an HTTP
// request is needed to test the boundary between the picker and the filesystem.
#include "download_path.h"

#include <sys/stat.h>
#include <unistd.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

namespace {
namespace fs = std::filesystem;
using rooted::linux_pilot::DownloadTarget;
using rooted::linux_pilot::NewDownloadPath;
using rooted::linux_pilot::SuggestedDownloadName;
int checks = 0;
#define CHECK(condition)                                                       \
  do {                                                                         \
    ++checks;                                                                  \
    if (!(condition)) {                                                        \
      std::fprintf(stderr, "Failed at %d: %s\n", __LINE__, #condition);        \
      return false;                                                            \
    }                                                                          \
  } while (false)

bool Put(const fs::path& path, const std::string& bytes) {
  std::ofstream file(path, std::ios::binary);
  file.write(bytes.data(), bytes.size());
  file.close();
  return file.good();
}

std::string Get(const fs::path& path) {
  std::ifstream file(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(file), {});
}

bool Mode(const fs::path& path, mode_t bits) {
  struct stat st {};
  return lstat(path.c_str(), &st) == 0 && st.st_uid == geteuid() &&
         (st.st_mode & 07777) == bits;
}

bool Run(const fs::path& temp) {
  const auto home = temp / "Пользователь A";
  const auto folder = home / "Мои загрузки";
  const auto chosen = folder / "Тест 1.txt";
  const auto elsewhere = temp / "outside";
  CHECK(mkdir(home.c_str(), 0700) == 0 && mkdir(folder.c_str(), 0755) == 0);
  CHECK(mkdir(elsewhere.c_str(), 0700) == 0);
  CHECK(setenv("HOME", (home.string() + "/").c_str(), 1) == 0);
  for (const auto* key : {"XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_STATE_HOME",
                           "XDG_CACHE_HOME", "XDG_RUNTIME_DIR"})
    CHECK(unsetenv(key) == 0);

  for (const auto& valid : std::vector<std::string>{
           "hello", "one.txt", "Реферат №1.pdf", "猫.png", "🖥.webp", "my file.tar.gz",
           "a+b(4).doc", std::string(240, 'n')}) {
    CHECK(SuggestedDownloadName(valid) == valid);
    CHECK(NewDownloadPath((folder / valid).string()));
  }
  for (const auto& bad : std::vector<std::string>{
           "", ".", "..", ".ssh", ".hidden.txt", "/tmp/a", "../a", "a/../b", "a/b",
           "a\\b", "C:note.txt", "-arg", " begin", "end ", "end.", "a\nb", "a\tb", "a\rb",
           "a\x7f", std::string("a\0b", 3), "a\u202eb", "a\u061cb", "a\u2066b", "a\u200db",
           "a\ufeffb", "a\u2028b", "a\u00adb", "a\x80", "a\xc0\xaf", "a\xe0\x80\xaf",
           "a\xf0\x80\x80\x80", "a\xed\xa0\x80", "a\xf4\x90\x80\x80", "a\xc2",
           "open.desktop", "launch.png.DesKToP", "foo.SERVICE", "shell.timer", "foo.socket",
           "drive.mount", "link.url", "link.lnk", "autOrun.INF", "mimeapps.list",
           std::string(241, 'n')}) {
    CHECK(SuggestedDownloadName(bad) == "download");
    if (bad.find('/') == std::string::npos)
      CHECK(!DownloadTarget::Reserve(folder.string() + "/" + bad));
  }
  for (const auto& bad : {std::string(), std::string("relative.txt"), home.string(),
                          folder.string(), folder.string() + "/", folder.string() + "//a.txt",
                          folder.string() + "/./a", folder.string() + "/../a",
                          (folder / "missing/a").string(), (elsewhere / "a").string(),
                          (temp / "Пользователь AB/file").string(), std::string("/etc/file")})
    CHECK(!NewDownloadPath(bad) && !DownloadTarget::Reserve(bad));
  CHECK(fs::is_empty(folder) && fs::is_empty(elsewhere));
  for (const auto* part : {".local", ".config", ".ssh", "applications", "autostart", "bin",
                           "Rooted-Linux-Pilot", "systemd"}) {
    const auto path = home / part;
    CHECK(mkdir(path.c_str(), 0700) == 0);
    CHECK(!NewDownloadPath((path / "file").string()) && fs::is_empty(path));
  }
  for (const auto* key : {"XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_STATE_HOME",
                           "XDG_CACHE_HOME", "XDG_RUNTIME_DIR"}) {
    CHECK(setenv(key, folder.c_str(), 1) == 0);
    CHECK(!DownloadTarget::Reserve(chosen.string()));
    CHECK(setenv(key, (folder.string() + "//./").c_str(), 1) == 0);
    CHECK(!NewDownloadPath(chosen.string()));
    CHECK(unsetenv(key) == 0);
  }
  CHECK(chmod(folder.c_str(), 0777) == 0 && !NewDownloadPath(chosen.string()));
  CHECK(chmod(folder.c_str(), 0500) == 0 && !NewDownloadPath(chosen.string()));
  CHECK(chmod(folder.c_str(), 0755) == 0);
  CHECK(chmod(home.c_str(), 0770) == 0 && !NewDownloadPath(chosen.string()));
  CHECK(chmod(home.c_str(), 0700) == 0);
  CHECK(symlink(elsewhere.c_str(), (home / "alias").c_str()) == 0);
  CHECK(!DownloadTarget::Reserve((home / "alias/file").string()));
  CHECK(symlink((elsewhere / "absent").c_str(), chosen.c_str()) == 0);
  CHECK(!NewDownloadPath(chosen.string()) && unlink(chosen.c_str()) == 0);
  CHECK(mkfifo(chosen.c_str(), 0600) == 0);
  CHECK(!NewDownloadPath(chosen.string()) && unlink(chosen.c_str()) == 0);

  // A clean completion keeps the selected name, never appears prematurely,
  // and loses executable bits regardless of the staged mode.
  const std::string bytes("hello\0world", 11);
  CHECK(NewDownloadPath(chosen.string()) && fs::is_empty(folder));
  {
    auto target = DownloadTarget::Reserve(chosen.string());
    CHECK(target && !fs::exists(chosen));
    const fs::path path = target->staging_path();
    CHECK(path.parent_path().parent_path() == folder && path.filename() == chosen.filename());
    CHECK(Mode(path.parent_path(), 0700) && !fs::exists(path));
    CHECK(!target->Commit(path.string()));
    CHECK(Put(path, bytes) && chmod(path.c_str(), 0755) == 0);
    CHECK(!target->Commit(chosen.string()) && !target->Commit("") && !fs::exists(chosen));
    CHECK(target->Commit(path.string()) && !target->Commit(path.string()));
    CHECK(!fs::exists(path) && Mode(chosen, 0600) && Get(chosen) == bytes);
  }
  CHECK(!DownloadTarget::Reserve(chosen.string()) && Get(chosen) == bytes);
  CHECK(unlink(chosen.c_str()) == 0 && fs::is_empty(folder));
  {
    auto target = DownloadTarget::Reserve(chosen.string());
    CHECK(target && Put(target->staging_path() + ".crdownload", "partial"));
    CHECK(!target->Commit(target->staging_path()));
  }
  CHECK(!fs::exists(chosen) && fs::is_empty(folder));
  {
    auto target = DownloadTarget::Reserve(chosen.string());
    CHECK(target && Put(target->staging_path(), "cancelled"));
  }
  CHECK(fs::is_empty(folder));

  // Two simultaneous choices of the same name: first publication wins.
  {
    auto one = DownloadTarget::Reserve(chosen.string());
    auto two = DownloadTarget::Reserve(chosen.string());
    CHECK(one && two && one->staging_path() != two->staging_path());
    CHECK(Put(one->staging_path(), "first") && Put(two->staging_path(), "second"));
    CHECK(one->Commit(one->staging_path()) && !two->Commit(two->staging_path()));
    CHECK(Get(chosen) == "first");
  }
  CHECK(unlink(chosen.c_str()) == 0 && fs::is_empty(folder));
  // Start two finalizers together rather than relying on just the preflight
  // existing-file case. The committed bytes must be from the sole winner.
  for (int round = 0; round < 16; ++round) {
    auto first = DownloadTarget::Reserve(chosen.string());
    auto second = DownloadTarget::Reserve(chosen.string());
    CHECK(first && second && Put(first->staging_path(), "A") && Put(second->staging_path(), "B"));
    std::atomic<int> barrier{0};
    const auto publish = [&](DownloadTarget& item) {
      ++barrier;
      while (barrier.load() < 2) std::this_thread::yield();
      return item.Commit(item.staging_path());
    };
    bool a = false;
    std::thread other([&] { a = publish(*first); });
    const bool b = publish(*second);
    other.join();
    CHECK(a != b && Get(chosen) == (a ? "A" : "B"));
    first.reset();
    second.reset();
    CHECK(unlink(chosen.c_str()) == 0 && fs::is_empty(folder));
  }
  const auto outside = elsewhere / "kept";
  CHECK(Put(outside, "keep"));
  {
    auto target = DownloadTarget::Reserve(chosen.string());
    CHECK(target && Put(target->staging_path(), "replacement"));
    CHECK(symlink(outside.c_str(), chosen.c_str()) == 0);
    CHECK(!target->Commit(target->staging_path()));
    CHECK(fs::is_symlink(chosen) && Get(outside) == "keep");
    CHECK(unlink(chosen.c_str()) == 0);
  }
  for (int type = 0; type < 3; ++type) {
    auto target = DownloadTarget::Reserve(chosen.string());
    CHECK(target);
    const auto path = target->staging_path();
    if (type == 0) CHECK(symlink(outside.c_str(), path.c_str()) == 0);
    if (type == 1) CHECK(link(outside.c_str(), path.c_str()) == 0);
    if (type == 2) CHECK(mkfifo(path.c_str(), 0600) == 0);
    CHECK(!target->Commit(path) && !fs::exists(chosen) && Get(outside) == "keep");
  }
  CHECK(fs::is_empty(folder));
  {
    auto target = DownloadTarget::Reserve(chosen.string());
    CHECK(target && Put(target->staging_path(), "delayed"));
    CHECK(chmod(folder.c_str(), 0777) == 0);
    CHECK(!target->Commit(target->staging_path()));
    CHECK(chmod(folder.c_str(), 0755) == 0);
    const auto original = home / "moved";
    CHECK(rename(folder.c_str(), original.c_str()) == 0 && mkdir(folder.c_str(), 0700) == 0);
    CHECK(!target->Commit(target->staging_path()));
    CHECK(fs::is_empty(folder) && !fs::exists(original / chosen.filename()));
    target.reset();
    CHECK(fs::is_empty(original));
  }
  CHECK(setenv("HOME", "/", 1) == 0 && !NewDownloadPath(chosen.string()));
  CHECK(unsetenv("HOME") == 0 && !NewDownloadPath(chosen.string()));
  return true;
}
}  // namespace

int main() {
  char temp[] = "/tmp/rooted-download-test-XXXXXX";
  if (!mkdtemp(temp)) return 1;
  const bool ok = Run(temp);
  std::error_code error;
  fs::remove_all(temp, error);
  if (!ok || error) return 1;
  std::printf("PASS %d local download name, staging and no-replace checks\n", checks);
  return 0;
}
