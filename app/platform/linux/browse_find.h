#pragma once

#include <memory>
#include <string>

#include "include/cef_browser.h"
#include "include/views/cef_window.h"
#include "ui_scale.h"

namespace rooted::linux_pilot {

// Native controls are relabelled in place. Locale changes must not overwrite
// an in-progress query, selection, focus or a pending result.
template <typename Field, typename Button>
void ApplyFindLocale(bool ru, Field& field, Button& previous, Button& next, Button& close) {
  const char* prompt = ru ? "Найти на странице" : "Find on page";
  field.SetPlaceholderText(prompt);
  field.SetAccessibleName(prompt);
  const auto label = [](Button& button, const char* text) {
    button.SetAccessibleName(text);
    button.SetTooltipText(text);
  };
  label(previous, ru ? "Назад (Shift+Enter)" : "Previous (Shift+Enter)");
  label(next, ru ? "Далее (Enter)" : "Next (Enter)");
  label(close, ru ? "Закрыть (Esc)" : "Close (Esc)");
}

// CEF may deliver partial updates (-1 means that field was not updated) or
// late notifications from an earlier query. This model has no browser/DOM I/O.
struct FindState {
  enum class Request { None, Cancel, First, Next, Previous };

  Request Change(const std::string& text, bool step, bool forward) {
    if (text != query) {
      query = text;
      count = active = 0;
      pending = !query.empty();
      return pending ? Request::First : Request::Cancel;
    }
    if (query.empty() || !step) return Request::None;
    return forward ? Request::Next : Request::Previous;
  }

  bool Update(int id, int total, int ordinal, bool finished) {
    if (query.empty() || (id >= 0 && id < latest)) return false;
    if (id >= 0) latest = id;
    if (total >= 0) count = total;
    if (ordinal >= 0) active = ordinal;
    if (finished) pending = false;
    return true;
  }

  std::string Status() const {
    if (query.empty()) return "";
    if (pending && !count) return "…";
    return std::to_string(active <= count ? active : 0) + " / " + std::to_string(count);
  }

  std::string query;
  int count = 0, active = 0, latest = -1;
  bool pending = false;
};

// This control is outside web content. No injected scripts, page bridge,
// persistent search history or remote queries. Only call on CEF's UI thread.
class FindBar {
 public:
  bool Attach(CefRefPtr<CefWindow> window, bool ru);
  void SetLocale(bool ru);
  void SetScale(const UiScale& scale);
  void SetAppearance(const std::string& theme, const std::string& accent);
  void Open(CefRefPtr<CefBrowser> target);
  void Close();
  bool visible() const;
  void Result(CefRefPtr<CefBrowser> target, int count, int active,
              bool final_update, int identifier = -1);

 private:
  struct State;
  std::shared_ptr<State> state_;
};

}  // namespace rooted::linux_pilot
