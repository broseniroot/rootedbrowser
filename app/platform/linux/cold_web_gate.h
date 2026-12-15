// UI-thread policy for one initial, unexposed network BrowserView.
// It decides when a commit gate ends, not when a compositor frame is shown.
#ifndef ROOTED_LINUX_COLD_WEB_GATE_H_
#define ROOTED_LINUX_COLD_WEB_GATE_H_

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

#include "tab_model/tab_model.h"

namespace rooted::linux_pilot {

struct ColdWebKey {
  TabId tab = 0;
  int browser = 0;
  std::string frame;
  std::uint64_t generation = 0;

  // A visual watchdog is tied to the same navigation even if CEF has
  // re-bound its main frame while following a redirect in this browser.
  bool SameNavigation(TabId owner, int browser_id, std::uint64_t epoch) const {
    return owner > 0 && browser_id > 0 && epoch != 0 &&
           tab == owner && browser == browser_id && generation == epoch;
  }
};

enum class ColdWebCommit { Ignored, Active, Background };

class ColdWebGate {
 public:
  // Keep this instance with the first WebClient of one tab in one window.
  // All addresses must have passed the native HttpURL() parser already.
  bool Arm(ColdWebKey key, std::string address, bool prior_web_document, bool web_exposed) {
    if (state_ != State::Unused || prior_web_document || web_exposed || key.tab <= 0 ||
        key.browser <= 0 || !Frame(key.frame) || !key.generation || !Web(address)) return false;
    key_ = std::move(key);
    expected_ = std::move(address);
    state_ = State::Pending;
    return true;
  }

  bool Matches(const ColdWebKey& key) const {
    return state_ == State::Pending && key.tab == key_.tab && key.browser == key_.browser &&
           key.frame == key_.frame && key.generation == key_.generation;
  }

  bool ShouldCover(const ColdWebKey& key, TabId selected_tab) const {
    return Matches(key) && selected_tab == key_.tab;
  }

  // The host proves the redirect continues this key's original main request.
  bool Redirect(const ColdWebKey& key, std::string_view previous, std::string address) {
    if (!Matches(key) || previous != expected_ || !Web(address)) return false;
    expected_ = std::move(address);
    return true;
  }

  // Only for OnMainFrameChanged on this specific browser with old == key.frame
  // and a valid new frame matching browser->GetMainFrame(). Retain the epoch.
  bool RebindMainFrame(const ColdWebKey& key, std::string frame) {
    if (!Matches(key) || !Frame(frame) || frame == key_.frame) return false;
    key_.frame = std::move(frame);
    return true;
  }

  // Never call from OnLoadEnd, an address-bar update or a paint inference.
  // A background exact commit settles bookkeeping only; no reveal or focus.
  ColdWebCommit Commit(const ColdWebKey& key, std::string_view address, TabId selected_tab,
                       bool web_exposed) {
    if (!Matches(key) || web_exposed || address != expected_ || selected_tab < 0)
      return ColdWebCommit::Ignored;
    Clear(State::Done);
    return selected_tab == key_.tab ? ColdWebCommit::Active : ColdWebCommit::Background;
  }

  // Abort, timeout, or supersession is terminal for this instance. Never
  // rearm on that BrowserView: CEF has no request ID in its commit callback.
  bool Cancel(const ColdWebKey& key) {
    if (!Matches(key)) return false;
    Clear(State::Done);
    return true;
  }

  // The matching owner closes regardless of navigation state.
  bool Close(TabId tab, int browser) {
    if (state_ == State::Unused || state_ == State::Closed || tab != key_.tab ||
        browser != key_.browser) return false;
    Clear(State::Closed);
    return true;
  }

 private:
  enum class State { Unused, Pending, Done, Closed };
  static bool Frame(std::string_view frame) {
    return !frame.empty() && frame.size() <= 256 && frame != "-4";
  }
  static bool Web(std::string_view address) {
    const auto offset = address.compare(0, 7, "http://") == 0 ? 7u :
                        address.compare(0, 8, "https://") == 0 ? 8u : 0u;
    if (!offset || address.size() <= offset || address.size() > 8192) return false;
    for (unsigned char c : address)
      if (c <= 32 || c == 127 || c == '\\') return false;
    const auto authority = address.substr(offset, address.find_first_of("/?#", offset) - offset);
    return !authority.empty() && authority.find('@') == std::string_view::npos;
  }
  void Clear(State state) {
    state_ = state;
    expected_.clear();
    key_.frame.clear();
    key_.generation = 0;
    // Keep only tab/browser integers for a later exact Close acknowledgement.
  }

  State state_ = State::Unused;
  ColdWebKey key_;
  std::string expected_;
};

}  // namespace rooted::linux_pilot
#endif  // ROOTED_LINUX_COLD_WEB_GATE_H_
