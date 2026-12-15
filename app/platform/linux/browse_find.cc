#include "browse_find.h"

#include "find_appearance.h"
#include "find_scale.h"
#include "include/cef_color_ids.h"

#include "include/views/cef_box_layout.h"
#include "include/views/cef_button_delegate.h"
#include "include/views/cef_label_button.h"
#include "include/views/cef_panel_delegate.h"
#include "include/views/cef_textfield.h"
#include "include/views/cef_textfield_delegate.h"

namespace rooted::linux_pilot {
namespace {
enum Command { kPrevious = 621, kNext, kClose };
}  // namespace

struct FindBar::State {
  CefRefPtr<CefPanel> panel;
  CefRefPtr<CefTextfield> edit;
  CefRefPtr<CefLabelButton> status, previous, next, close;
  CefRefPtr<CefBrowser> browser;
  FindTabs model;
  FindAppearance appearance;
  UiScale scale;
  FindMetrics metrics;

  void SizeBar(int width) {
    if (!panel || !panel->IsValid() || !edit || !edit->IsValid() || !status || !status->IsValid() ||
        !previous || !previous->IsValid() || !next || !next->IsValid() ||
        !close || !close->IsValid())
      return;
    const auto target = FindMetrics::For(scale, width);
    if (target == metrics) return;
    // Cache first: changing native constraints may schedule another layout.
    const auto old = metrics;
    metrics = target;
    ApplyFindMetrics(old, target, *edit, *status, *previous, *next, *close);
  }

  void Paint() {
    if (!panel || !panel->IsValid() || !panel->IsAttached() || !edit || !edit->IsValid() ||
        !status || !status->IsValid() || !previous || !previous->IsValid() ||
        !next || !next->IsValid() || !close || !close->IsValid())
      return;
    const auto colors = appearance.Resolve(panel->GetThemeColor(CEF_ColorPrimaryBackground));
    PaintFindBar(colors, *panel, *edit, *status, *previous, *next, *close);
  }

  // CEF resets per-view colors when a theme changes. Children receive the
  // event first, so repaint once on the panel without touching query or focus.
  class Strip final : public CefPanelDelegate {
   public:
    explicit Strip(const std::shared_ptr<State>& state) : state_(state) {}
    CefSize GetPreferredSize(CefRefPtr<CefView>) override {
      if (auto state = state_.lock())
        return CefSize(360, FindMetrics::For(state->scale, 0).height);
      return CefSize(360, 42);
    }
    void OnLayoutChanged(CefRefPtr<CefView>, const CefRect& bounds) override {
      if (auto state = state_.lock(); state && bounds.width > 0) state->SizeBar(bounds.width);
    }
    void OnThemeChanged(CefRefPtr<CefView>) override {
      if (auto state = state_.lock()) state->Paint();
    }
   private:
    std::weak_ptr<State> state_;
    IMPLEMENT_REFCOUNTING(Strip);
  };

  void Show(bool visible) {
    if (!panel || !panel->IsValid()) return;
    panel->SetVisible(visible);
    auto window = panel->GetWindow();
    if (window && window->IsValid() && !window->IsClosed()) window->Layout();
  }

  void End(bool restore_focus, bool closing = false) {
    if (!browser) return;
    auto old = browser;
    browser = nullptr;
    model.Close();
    if (!closing && old->IsValid()) old->GetHost()->StopFinding(true);
    if (edit->IsValid()) {
      edit->SetText("");
      edit->ClearEditHistory();
    }
    if (status->IsValid()) status->SetText("");
    Show(false);
    if (restore_focus && old->IsValid()) old->GetHost()->SetFocus(true);
  }

  void Search(bool step, bool forward) {
    if (!browser || !browser->IsValid() || !edit->IsValid()) return;
    const auto text = edit->GetText();
    using R = FindState::Request;
    const auto request = model.Change(text.ToString(), step, forward);
    if (request == R::None) return;
    status->SetText(model.Status());
    auto host = browser->GetHost();
    if (request == R::Cancel) host->StopFinding(true);
    else host->Find(text, request != R::Previous, false, request != R::First);
  }

  // Views retain their delegates. Delegates must not keep the window, its
  // owner, or a search target alive when a tab or the last window closes.
  class Events final : public CefTextfieldDelegate, public CefButtonDelegate {
   public:
    explicit Events(const std::shared_ptr<State>& state) : state_(state) {}
    void OnAfterUserAction(CefRefPtr<CefTextfield>) override {
      if (auto state = state_.lock()) state->Search(false, true);
    }
    bool OnKeyEvent(CefRefPtr<CefTextfield> field, const CefKeyEvent& key) override {
      auto state = state_.lock();
      if (!state || !state->browser || key.type != KEYEVENT_RAWKEYDOWN ||
          (key.modifiers & (EVENTFLAG_ALT_DOWN | EVENTFLAG_ALTGR_DOWN | EVENTFLAG_COMMAND_DOWN)))
        return false;
      const bool shift = (key.modifiers & EVENTFLAG_SHIFT_DOWN) != 0;
      if (key.modifiers & EVENTFLAG_CONTROL_DOWN) {
        if (shift || key.windows_key_code != 'F') return false;
        field->SelectAll(false);
        return true;
      }
      if (key.windows_key_code == 0x1B && !shift) state->End(true);
      else if (key.windows_key_code == 0x0D) state->Search(true, !shift);
      else return false;
      return true;
    }
    void OnButtonPressed(CefRefPtr<CefButton> button) override {
      auto state = state_.lock();
      if (!state || !state->browser) return;
      const int id = button->GetID();
      if (id == kClose) state->End(true);
      if (id == kPrevious || id == kNext) {
        state->Search(true, id == kNext);
        state->edit->RequestFocus();
      }
    }
   private:
    std::weak_ptr<State> state_;
    IMPLEMENT_REFCOUNTING(Events);
  };
};

bool FindBar::Attach(CefRefPtr<CefWindow> window, bool ru) {
  if (state_ || !window || !window->IsValid()) return false;
  auto state = std::make_shared<State>();
  state->panel = CefPanel::CreatePanel(new State::Strip(state));
  if (!state->panel) return false;
  CefBoxLayoutSettings settings;
  settings.horizontal = true;
  settings.inside_border_insets = CefInsets(FindMetrics::kVertical, FindMetrics::kHorizontal,
                                             FindMetrics::kVertical, FindMetrics::kHorizontal);
  settings.between_child_spacing = FindMetrics::kGap;
  settings.cross_axis_alignment = CEF_AXIS_ALIGNMENT_STRETCH;
  auto layout = state->panel->SetToBoxLayout(settings);
  CefRefPtr<State::Events> events = new State::Events(state);
  state->edit = CefTextfield::CreateTextfield(events);
  state->status = CefLabelButton::CreateLabelButton(events, "");
  if (!layout || !state->edit || !state->status) return false;
  state->panel->AddChildView(state->edit);
  layout->SetFlexForView(state->edit, 1);
  state->status->SetEnabled(false);
  state->panel->AddChildView(state->status);
  const auto button = [&](int id, const char* glyph, CefRefPtr<CefLabelButton>& view) {
    view = CefLabelButton::CreateLabelButton(events, glyph);
    if (!view) return false;
    view->SetID(id);
    view->SetFocusable(true);
    state->panel->AddChildView(view);
    return true;
  };
  if (!button(kPrevious, "↑", state->previous) ||
      !button(kNext, "↓", state->next) ||
      !button(kClose, "×", state->close))
    return false;
  state->panel->SetVisible(false);
  window->AddChildView(state->panel);
  state_ = state;
  SetLocale(ru);
  state->SizeBar(window->GetClientAreaBoundsInScreen().width);
  state->Paint();
  return true;
}

void FindBar::SetLocale(bool ru) {
  if (!state_ || !state_->panel->IsValid() || !state_->edit->IsValid() ||
      !state_->previous->IsValid() || !state_->next->IsValid() || !state_->close->IsValid())
    return;
  ApplyFindLocale(ru, *state_->edit, *state_->previous, *state_->next, *state_->close);
}

void FindBar::SetScale(const UiScale& scale) {
  if (!state_ || !state_->panel->IsValid() || state_->scale.percent() == scale.percent()) return;
  state_->scale = scale;
  state_->SizeBar(state_->panel->GetSize().width);
  state_->panel->InvalidateLayout();
}

void FindBar::SetAppearance(const std::string& theme, const std::string& accent) {
  if (state_ && state_->appearance.Set(theme, accent)) state_->Paint();
}

bool FindBar::visible() const {
  return state_ && state_->browser && state_->panel->IsValid() && state_->panel->IsVisible();
}

bool FindBar::HasFocus() const {
  const auto focused = [](const auto& view) {
    return view && view->IsValid() && view->HasFocus();
  };
  return visible() && (focused(state_->edit) || focused(state_->previous) ||
                       focused(state_->next) || focused(state_->close));
}

void FindBar::Open(CefRefPtr<CefBrowser> target) {
  if (!state_ || !target || !target->IsValid() || !state_->edit->IsValid()) return;
  if (state_->browser && !state_->browser->IsSame(target)) Close();
  state_->model.Open(target->GetIdentifier());
  state_->browser = target;
  state_->Show(true);
  state_->edit->RequestFocus();
  state_->edit->SelectAll(false);
}

void FindBar::Close() {
  if (state_) state_->End(false);
}

void FindBar::Forget(int browser) {
  if (!state_) return;
  if (state_->browser && state_->browser->GetIdentifier() == browser)
    state_->End(false, /*closing=*/true);
  state_->model.Forget(browser);
}

void FindBar::Result(CefRefPtr<CefBrowser> target, int count, int active,
                     bool final_update, int identifier) {
  if (!state_ || !target || !target->IsValid()) return;
  if (state_->model.Update(target->GetIdentifier(), identifier, count, active, final_update) &&
      visible() && state_->browser->IsSame(target))
    state_->status->SetText(state_->model.Status());
}

}  // namespace rooted::linux_pilot
