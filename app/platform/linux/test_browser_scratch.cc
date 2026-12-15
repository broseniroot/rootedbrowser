// Synthetic directories in this process only; no CEF, GUI or profile data.
#include "browser_scratch.h"

#include <fstream>

namespace fs = std::filesystem;
using namespace rooted::linux_pilot;

namespace {
int checks = 0;
void Check(bool ok, int line) {
  ++checks;
  if (!ok) {
    std::cerr << "Scratch directory check failed at line " << line << '\n';
    std::exit(1);
  }
}
#define REQUIRE(x) Check((x), __LINE__)

void Launch(const std::string& dir, bool changed) {
  REQUIRE(!setenv("TMPDIR", dir.c_str(), 1));
  fs::path profile;
  {
    BrowserScratch scratch;
    REQUIRE(scratch.Create());
    REQUIRE(!scratch.Create());
    profile = scratch.path();
    struct stat st {};
    REQUIRE(!lstat(scratch.path(), &st) && S_ISDIR(st.st_mode) && st.st_uid == geteuid() &&
            (st.st_mode & 07777) == 0700);
    const std::string actual = std::getenv("TMPDIR");
    if (!changed) {
      REQUIRE(actual == dir);
      REQUIRE(!fs::exists(profile / "tmp"));
    } else {
      REQUIRE(actual == profile / "tmp" && !NeedsShortTemp(actual));
      REQUIRE(!lstat(actual.c_str(), &st) && S_ISDIR(st.st_mode) &&
              st.st_uid == geteuid() && (st.st_mode & 07777) == 0700);
      std::ofstream(profile / "tmp" / "test") << "temporary";
    }
  }
  REQUIRE(!fs::exists(profile));
}
}  // namespace

int main() {
  const std::string path = std::string("/") + std::string(61, 'a');
  REQUIRE(sizeof(sockaddr_un::sun_path) == 108 && path.size() == 62);
  for (size_t n = 1; n < 1024; ++n) {
    const auto dir = std::string("/") + std::string(n - 1, 'b');
    REQUIRE(NeedsShortTemp(dir) == (n >= 63));
    REQUIRE(NeedsShortTemp(dir + "///") == (n >= 63));
  }
  Launch("/tmp", false);
  Launch(path, false);
  Launch(path + "///", false);
  Launch(path + "a", true);
  Launch(path + "abcdef", true);
  Launch(path.substr(0, 60) + "я", false);
  Launch(path.substr(0, 61) + "я", true);

  // Neither a symlink nor a new directory with the same name/owner/mode
  // may replace the pinned child before cleanup. Never touch its target.
  REQUIRE(!setenv("TMPDIR", (path + "x").c_str(), 1));
  for (bool link : {false, true}) {
    fs::path root;
    {
      BrowserScratch scratch;
      REQUIRE(scratch.Create());
      root = scratch.path();
      fs::rename(root / "tmp", root / "original");
      if (link) fs::create_directory_symlink("original", root / "tmp");
      else REQUIRE(!mkdir((root / "tmp").c_str(), 0700));
      std::ofstream(root / "tmp" / "keep") << "synthetic";
    }
    REQUIRE(fs::is_regular_file(root / "tmp" / "keep"));
    REQUIRE(fs::is_directory(root / "original"));
    // Explicit test teardown; both nodes were created by this test.
    fs::remove_all(root);
    REQUIRE(!setenv("TMPDIR", (path + "x").c_str(), 1));
  }
  std::cout << "PASS " << checks << " short socket path and private scratch checks\n";
}
