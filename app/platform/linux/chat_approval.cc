#include "chat_approval.h"

#include <algorithm>
#include <string.h>
#include <utility>

#include "browse_chat.h"
#include "chat_transport.h"
#include "find_appearance.h"
#include "include/cef_color_ids.h"
#include "include/views/cef_box_layout.h"
#include "include/cef_menu_model_delegate.h"
#include "include/views/cef_menu_button.h"
#include "include/views/cef_label_button.h"
#include "include/views/cef_textfield.h"
#include "include/views/cef_textfield_delegate.h"
#include "include/views/cef_window.h"
#include "include/views/cef_window_delegate.h"

namespace rooted::linux_pilot {
namespace {
using Window = CefRefPtr<CefWindow>;
using Field = CefRefPtr<CefTextfield>;
using Label = CefRefPtr<CefLabelButton>;
enum { kRecipient = 930, kNote, kPreview, kModel, kEffort, kSecret, kStatus, kCancel, kSend };
constexpr int kEffortFirst = MENU_ID_USER_FIRST + 32;
constexpr int kReviewHeight = 336;
}  // namespace

class ChatApproval::Dialog final : public CefWindowDelegate,
                                   public CefTextfieldDelegate,
                                   public CefMenuButtonDelegate,
                                   public CefMenuModelDelegate {
 public:
  Dialog(Window parent, int scale, int width, bool ru, const std::string& theme,
         const std::string& accent) : parent_(parent), scale_(scale), width_(width), ru_(ru) {
    appearance_.Set(theme, accent);
  }

  bool Present(CefRefPtr<CefBrowserView> panel, const std::string& text, Decision done) {
    const auto window = CefWindow::CreateTopLevelWindow(this);
    if (!window || !ready_ || !window_ || !window_->IsValid() || window_->IsClosed())
      return false;
    preview_->SetText(ChatReviewLine(text));
    preview_->SelectRange(CefRange(0, 0));
    preview_->ClearEditHistory();
    done_ = std::move(done);
    // CEF makes the panel modal, not the website. Dismissing or destroying
    // its owner cannot turn this into an independent credential window.
    window_->ShowAsBrowserModalDialog(panel);
    if (done_ && model_->IsValid()) model_->RequestFocus();
    return true;
  }

  bool visible() const { return !!done_; }
  void Dismiss() {
    done_ = nullptr;
    if (closing_) return;
    closing_ = true;
    ready_ = false;
    Clear();
    if (window_ && window_->IsValid() && !window_->IsClosed()) window_->Close();
  }

  cef_runtime_style_t GetWindowRuntimeStyle() override { return CEF_RUNTIME_STYLE_ALLOY; }
  Window GetParentWindow(Window, bool* is_menu, bool* can_activate) override {
    if (is_menu) *is_menu = false;
    if (can_activate) *can_activate = false;
    return parent_;
  }
  bool CanResize(Window) override { return false; }
  bool CanMaximize(Window) override { return false; }
  bool CanMinimize(Window) override { return false; }

  CefSize GetPreferredSize(CefRefPtr<CefView> view) override {
    const int id = view->GetID();
    if (id < kRecipient || id > kSend) return CefSize(width_, Dip(kReviewHeight));
    return CefSize(width_ - 2 * Dip(10), Dip(id == kNote || id == kStatus ? 22 : 32));
  }

  void OnWindowCreated(Window window) override {
    window_ = window;
    window->SetTitle("ROOTED · OpenAI");
    CefBoxLayoutSettings box;
    const int pad = Dip(10);
    box.horizontal = false;
    box.inside_border_insets = CefInsets(pad, pad, pad, pad);
    box.cross_axis_alignment = CEF_AXIS_ALIGNMENT_STRETCH;
    box.between_child_spacing = Dip(5);
    if (!window->SetToBoxLayout(box)) return;
    auto label = [&](int id, const char* text, bool action = false) {
      auto button = CefLabelButton::CreateLabelButton(this, text);
      if (!button) return button;
      button->SetID(id);
      button->SetFontList(Font(action || id == kRecipient ? 14 : 12));
      button->SetEnabled(action);
      button->SetFocusable(action);
      button->SetAccessibleName(text);
      button->SetHorizontalAlignment(CEF_HORIZONTAL_ALIGNMENT_CENTER);
      window->AddChildView(button);
      return button;
    };
    auto field = [&](int id, const char* hint) {
      auto entry = CefTextfield::CreateTextfield(this);
      if (!entry) return entry;
      entry->SetID(id);
      if (id == kSecret) entry->SetPasswordInput(true);
      if (id == kPreview) entry->SetReadOnly(true);
      entry->SetAccessibleName(hint);
      entry->SetPlaceholderText(hint);
      entry->SetFontList(Font(14));
      window->AddChildView(entry);
      return entry;
    };
    recipient_ = label(kRecipient, "OpenAI  ·  api.openai.com");
    note_ = label(kNote, ru_ ? "Только это сообщение · API платный" :
                               "One message · API charges may apply");
    preview_ = field(kPreview, ru_ ? "Текст для отправки" : "Message to send");
    model_ = field(kModel, ru_ ? "ID модели OpenAI" : "OpenAI model ID");
    effort_ = CefMenuButton::CreateMenuButton(this, EffortText());
    if (!effort_) return;
    effort_->SetID(kEffort);
    effort_->SetAccessibleName(EffortText());
    effort_->SetTooltipText(ru_ ? "Поддержка зависит от модели" : "Support depends on the model");
    effort_->SetFontList(Font(14));
    effort_->SetFocusable(true);
    window->AddChildView(effort_);
    key_ = field(kSecret, ru_ ? "Ключ API на один запрос" : "API key for this request only");
    status_ = label(kStatus, ru_ ? "Ключ не сохраняется · Esc: отменить" :
                                  "Key not saved · Esc to cancel");
    cancel_ = label(kCancel, ru_ ? "Отмена" : "Cancel", true);
    send_ = label(kSend, ru_ ? "Отправить в OpenAI" : "Send to OpenAI", true);
    if (!recipient_ || !note_ || !preview_ || !model_ || !key_ || !status_ || !cancel_ || !send_ ||
        !key_->IsPasswordInput() || !preview_->IsReadOnly()) return;
    window->SetAccelerator(kCancel, 0x1b, false, false, false, true);
    ready_ = true;
    Paint();
  }

  void OnThemeChanged(CefRefPtr<CefView> view) override {
    if (ready_ && window_ && view->IsSame(window_)) Paint();
  }
  void OnWindowActivationChanged(Window, bool active) override {
    if (active) activated_ = true;
    else if (activated_ && done_) Resolve(false);
  }
  void OnWindowClosing(Window) override {
    closing_ = true;
    ready_ = false;
    Resolve(true);
  }
  void OnWindowDestroyed(Window) override {
    closing_ = true;
    ready_ = false;
    window_ = nullptr;
    parent_ = nullptr;
    key_ = model_ = preview_ = nullptr;
    effort_ = nullptr;
    recipient_ = note_ = status_ = cancel_ = send_ = nullptr;
    Resolve(true);
  }
  bool OnAccelerator(Window, int id) override {
    if (id != kCancel) return false;
    Resolve(false);
    return true;
  }
  bool OnKeyEvent(Field, const CefKeyEvent& event) override {
    if (event.type != KEYEVENT_RAWKEYDOWN) return false;
    if (event.windows_key_code == 0x1b) Resolve(false);
    else if (event.windows_key_code != 0x0d) return false;
    // Enter in a textfield is never consent. Only the explicit send button
    // (including its own keyboard activation) can release a message.
    return true;
  }
  void OnMenuButtonPressed(CefRefPtr<CefMenuButton> button, const CefPoint& point,
                           CefRefPtr<CefMenuButtonPressedLock>) override {
    if (!ready_ || !done_ || !effort_ || !button || !button->IsSame(effort_)) return;
    const auto menu = CefMenuModel::CreateMenuModel(this);
    if (!menu) return;
    for (size_t i = 0; i < kChatEfforts.size(); ++i) {
      const auto& option = kChatEfforts[i];
      const int id = kEffortFirst + static_cast<int>(i);
      if (!menu->AddRadioItem(id, ru_ ? option.ru : option.en, 1) ||
          (option.value == selected_effort_ && !menu->SetChecked(id, true))) return;
    }
    button->ShowMenu(menu, point, CEF_MENU_ANCHOR_TOPLEFT);
  }
  void ExecuteCommand(CefRefPtr<CefMenuModel>, int id, cef_event_flags_t) override {
    if (!ready_ || !done_ || !effort_ || !effort_->IsDrawn() || id < kEffortFirst ||
        id >= kEffortFirst + static_cast<int>(kChatEfforts.size())) return;
    selected_effort_ = kChatEfforts[id - kEffortFirst].value;
    effort_->SetText(EffortText());
    effort_->SetAccessibleName(EffortText());
    // Changing a choice never reads the key, releases a prompt or starts a request.
  }
  void OnButtonPressed(CefRefPtr<CefButton> button) override {
    if (!ready_ || !done_ || !button) return;
    if (button->IsSame(cancel_)) return Resolve(false);
    if (!button->IsSame(send_) || !button->IsEnabled() || !button->IsDrawn() ||
        !window_->IsActive() || !parent_->IsValid() || parent_->IsClosed() ||
        !key_->IsPasswordInput() || !preview_->IsReadOnly()) return;
    auto model = model_->GetText().ToString();
    if (!ValidChatModel(model))
      return Invalid(model_, ru_ ? "Проверьте ID модели" : "Check the model ID");
    // The only read of the password. Nothing is saved for the next prompt.
    auto key = key_->GetText().ToString();
    if (ValidChatKey(key)) Resolve(false, std::move(model), std::move(key));
    else {
      ClearField(key_);
      Invalid(key_, ru_ ? "Проверьте формат ключа" : "Check the API key format");
    }
    if (!key.empty()) explicit_bzero(key.data(), key.size());
  }

 private:
  int Dip(int value) const { return (value * scale_ + 50) / 100; }
  std::string Font(int size) const { return "sans-serif, " + std::to_string(Dip(size)) + "px"; }
  std::string EffortText() const {
    const auto* option = ChatEffortDetails(selected_effort_);
    return std::string(ru_ ? "Режим рассуждений: " : "Reasoning effort: ") +
           (ru_ ? option->ru : option->en);
  }
  void Paint() {
    auto palette = appearance_.Resolve(window_->GetThemeColor(CEF_ColorPrimaryBackground));
    window_->SetBackgroundColor(palette.surface);
    for (const auto& field : {key_, model_, preview_}) {
      field->SetBackgroundColor(palette.raised);
      field->SetTextColor(palette.text);
      field->SetPlaceholderTextColor(palette.muted);
      field->SetSelectionBackgroundColor(palette.accent);
      field->SetSelectionTextColor(palette.ink);
    }
    for (const auto& text : {recipient_, note_, status_}) {
      text->SetBackgroundColor(palette.surface);
      text->SetTextColor(CEF_BUTTON_STATE_DISABLED, palette.text);
    }
    send_->SetEnabledTextColors(palette.ink);
    send_->SetBackgroundColor(palette.accent);
    cancel_->SetEnabledTextColors(palette.text);
    cancel_->SetBackgroundColor(palette.raised);
    effort_->SetEnabledTextColors(palette.text);
    effort_->SetBackgroundColor(palette.raised);
  }
  void Invalid(Field field, const char* message) {
    status_->SetText(message);
    status_->SetAccessibleName(message);
    field->RequestFocus();
  }
  void ClearField(Field field) {
    if (field && field->IsValid()) {
      field->SetText("");
      field->ClearEditHistory();
    }
  }
  void Clear() {
    ClearField(key_);
    ClearField(model_);
    ClearField(preview_);
  }
  void Resolve(bool closing, std::string model = {}, std::string&& key = {}) {
    if (!done_) return;
    CefRefPtr<Dialog> keep(this);
    auto done = std::exchange(done_, nullptr);
    closing_ = true;
    ready_ = false;
    Clear();
    if (!closing && window_ && window_->IsValid() && !window_->IsClosed()) window_->Close();
    done(std::move(model), std::move(key), selected_effort_);
  }

  Window parent_, window_;
  const int scale_, width_;
  const bool ru_;
  bool ready_ = false, activated_ = false, closing_ = false;
  FindAppearance appearance_;
  Field key_, model_, preview_;
  Label recipient_, note_, status_, cancel_, send_;
  CefRefPtr<CefMenuButton> effort_;
  ChatEffort selected_effort_ = ChatEffort::Default;
  Decision done_;
  IMPLEMENT_REFCOUNTING(Dialog);
};

ChatApproval::ChatApproval() = default;
ChatApproval::~ChatApproval() { Dismiss(); }
bool ChatApproval::visible() const { return dialog_ && dialog_->visible(); }
void ChatApproval::Dismiss() {
  if (auto old = std::exchange(dialog_, nullptr)) old->Dismiss();
}

bool ChatApproval::Show(CefRefPtr<CefBrowserView> panel, const std::string& text,
                        const UiScale& scale, bool ru, const std::string& theme,
                        const std::string& accent, Decision done) {
  if (visible() || !done || text.empty() || !panel || !panel->IsValid() ||
      !panel->IsDrawn() || !panel->IsEnabled()) return false;
  const auto parent = panel->GetWindow();
  if (!parent || !parent->IsValid() || parent->IsClosed() || !parent->IsActive()) return false;
  const auto size = panel->GetSize();
  if (size.width < 256 || size.height < 293) return false;
  const int fit = std::min({scale.percent(), (size.width - 12) * 100 / 304,
                             (size.height - 24) * 100 / kReviewHeight});
  if (fit < 80) return false;
  const int width = std::min(size.width - 12, 388 * fit / 100);
  CefRefPtr<Dialog> dialog = new Dialog(parent, fit, width, ru, theme, accent);
  dialog_ = dialog;  // hold a local reference during synchronous close callbacks
  if (dialog->Present(panel, text, std::move(done))) return true;
  Dismiss();
  return false;
}

}  // namespace rooted::linux_pilot
