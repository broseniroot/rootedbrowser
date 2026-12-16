#include "chat_transport.h"

#include <string.h>
#include <utility>

#include "chat_exchange.h"
#include "include/cef_request_context_handler.h"
#include "include/cef_task.h"
#include "include/cef_urlrequest.h"

namespace rooted::linux_pilot {
namespace {

using chat_detail::Operation;

// UI tasks carry only a weak request identity. A delayed timeout cannot
// keep a prompt, key, browser window or a subsequent submission alive.
class Later final : public CefTask {
 public:
  explicit Later(std::function<void()> fn) : fn_(std::move(fn)) {}
  void Execute() override { fn_(); }
 private:
  std::function<void()> fn_;
  IMPLEMENT_REFCOUNTING(Later);
};

class Sender final : public CefURLRequestClient {
 public:
  explicit Sender(std::weak_ptr<Operation> op) : op_(std::move(op)) {}
  void OnRequestComplete(CefRefPtr<CefURLRequest> request) override {
    if (const auto op = op_.lock(); op && op->active()) {
      op->Complete(request->GetRequestStatus() == UR_SUCCESS &&
                   request->GetRequestError() == ERR_NONE,
                   request->ResponseWasCached(), request->GetResponse());
    }
  }
  void OnUploadProgress(CefRefPtr<CefURLRequest>, int64_t, int64_t) override {}
  void OnDownloadProgress(CefRefPtr<CefURLRequest>, int64_t current, int64_t total) override {
    if (auto op = op_.lock()) op->Progress(current, total);
  }
  void OnDownloadData(CefRefPtr<CefURLRequest>, const void* bytes, size_t length) override {
    if (auto op = op_.lock()) op->Data(bytes, length);
  }
  // Called on the IO thread. No sign-in, proxy fallback or credential prompt.
  bool GetAuthCredentials(bool, const CefString&, int, const CefString&, const CefString&,
                          CefRefPtr<CefAuthCallback>) override { return false; }
 private:
  const std::weak_ptr<Operation> op_;
  IMPLEMENT_REFCOUNTING(Sender);
};

void Start(const std::weak_ptr<Operation>& weak, CefRefPtr<CefRequestContext> context) {
  auto op = weak.lock();
  if (!op || !op->active()) return;
  auto post = op->TakePost();
  if (!post || !context) return op->Unavailable();
  // Not a frame request. Exactly one new request, never a retry, URL from
  // the page, provider redirect, shared browser context or global fallback.
  auto request = CefURLRequest::Create(post, new Sender(weak), context);
  if (!request) return op->Unavailable();
  if (op->active()) {
    op->Attach([request, context] {
      if (context && request->GetRequestStatus() == UR_IO_PENDING) request->Cancel();
    });
  }
}

}  // namespace

ChatTransport::~ChatTransport() { Cancel(); }

bool ChatTransport::Send(std::string model, std::string key, std::string text, ChatEffort effort,
                         Completion done,
                         CefRefPtr<CefRequestContext> panel, CefRefPtr<CefRequestContext> local,
                         CefRefPtr<CefRequestContext> network) {
  const bool eligible = done && panel && local && network && CefCurrentlyOn(TID_UI) && !busy();
  auto post = eligible ? chat_detail::MakePost(model, key, text, effort) : nullptr;
  if (!key.empty()) explicit_bzero(key.data(), key.size());
  if (!post) return false;
  auto context = CefRequestContext::CreateContext(CefRequestContextSettings(), nullptr);
  if (!context || context->IsGlobal() || !context->GetCachePath().empty() ||
      context->IsSharingWith(panel) || context->IsSharingWith(local) ||
      context->IsSharingWith(network)) return false;

  pending_ = std::make_shared<Operation>(std::move(post), std::move(done));
  std::weak_ptr<Operation> weak = pending_;
  if (!CefPostDelayedTask(TID_UI, new Later([weak] {
        if (auto op = weak.lock()) op->Timeout();
      }), chat_detail::kTimeoutMs) ||
      !CefPostTask(TID_UI, new Later([weak, context] { Start(weak, context); }))) {
    Cancel();
    return false;
  }
  return true;
}

void ChatTransport::Cancel() {
  if (auto detached = std::move(pending_)) detached->Cancel();
}

bool ChatTransport::busy() const { return pending_ && pending_->active(); }

}  // namespace rooted::linux_pilot
