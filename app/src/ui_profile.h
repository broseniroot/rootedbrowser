#pragma once

#include <atomic>
#include <filesystem>
#include <fstream>
#include <string>
#if defined(_WIN32)
#include <windows.h>
#endif

// The browser UI thread owns the profile state. The scheme handler can
// run on IO: it reads only the published language, never the settings map.
class RootedUiProfile {
 public:
  static constexpr const char* kWelcome = "rooted://app/welcome.html";

  const char* locale() const { return russian_.load() ? "ru-RU" : "en-US"; }
  bool pending() const { return pending_; }

  // Sample *before* CefInitialize creates Local State/Default and before the
  // installer marker is updated. Never parse existing user data for migration.
  void Open(const std::filesystem::path& dir, bool reused) {
    russian_.store(true);
    pending_ = false;
    path_.clear();
    if (dir.empty()) return;
    path_ = dir / "ui-locale.txt";
    if (Exists(path_)) {
      std::ifstream in(path_, std::ios::binary);
      char buf[32];
      in.read(buf, sizeof(buf));
      if (!in.eof() || in.bad()) return;
      const std::string value(buf, static_cast<size_t>(in.gcount()));
      in.close();
      for (const std::string language : {"en-US", "ru-RU"}) {
        const bool waiting = value == language + " pending\n";
        if (waiting || value == language + " done\n") {
          russian_.store(language == "ru-RU");
          pending_ = waiting && !reused;
          // An explicit installer "keep my data" wins over an unfinished
          // wizard from a previous installation; never change its language.
          if (waiting && reused) Write(language, false);
          return;
        }
      }
      return;  // unreadable/unknown state: keep the existing profile intact
    }
    if (reused) return;
    for (const char* name : {".rooted-profile", "settings.json", "design.json",
                             "session.json", "history.json", "downloads.json",
                             "bookmarks.json", "mcp.dat", "Local State", "Default"}) {
      if (Exists(dir / name)) return;
    }
    russian_.store(false);
    pending_ = true;
    // Record pending even on a first explicit-URL/private launch. A temporary
    // write failure must not mark setup complete: Continue retries the write.
    Write(locale(), true);
  }

  bool Offer(bool explicit_url, bool incognito, bool has_session) const {
    return pending_ && !explicit_url && !incognito && !has_session;
  }

  static bool IsWelcomeUrl(const std::string& url) {
    return url.substr(0, url.find_first_of("?#")) == kWelcome;
  }

  bool SetLocale(const std::string& value) {
    if ((value != "en-US" && value != "ru-RU") || !Write(value, pending_)) return false;
    russian_.store(value == "ru-RU");
    return true;
  }

  bool Complete() {
    if (!pending_ || !Write(locale(), false)) return false;
    pending_ = false;
    return true;
  }

 private:
  static bool Exists(const std::filesystem::path& path) {
    std::error_code ec;
    const bool exists = std::filesystem::exists(path, ec);
    return exists || static_cast<bool>(ec);
  }

  bool Write(const std::string& language, bool pending) const {
    if (path_.empty()) return false;
    auto temp = path_;
    temp += ".tmp";
    {
      std::ofstream out(temp, std::ios::binary | std::ios::trunc);
      if (!out) return false;
      out << language << (pending ? " pending\n" : " done\n");
      out.close();
      if (!out) return false;
    }
#if defined(_WIN32)
    return ::MoveFileExW(temp.c_str(), path_.c_str(),
                         MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
    std::error_code ec;
    std::filesystem::rename(temp, path_, ec);
    return !ec;
#endif
  }

  std::atomic<bool> russian_{false};
  bool pending_ = false;
  std::filesystem::path path_;
};

inline RootedUiProfile& RootedUi() {
  static RootedUiProfile ui;
  return ui;
}
