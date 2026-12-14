#include "codec_renderer.h"

#include <map>
#include <set>
#include <string>

#include "codec/codec_host_ipc.h"
#include "codec_messages.h"
// kCodecShim: generated from app/ui-source/codec-shim.js by build.py.
#include "codec_shim.generated.h"
#include "include/cef_command_line.h"
#include "include/wrapper/cef_helpers.h"

namespace {

namespace ipc = rooted_codec_ipc;


constexpr size_t kMaxPendingPerContext = 32;
constexpr size_t kMaxSessionsPerContext = 8;  // the browser allows 8 per tab (all frames)

struct Config {
  bool loaded = false;
  std::string sites, exclude, caps;
};
Config& GetConfig() {
  static Config config;
  if (!config.loaded) {
    config.loaded = true;
    auto command = CefCommandLine::GetGlobalCommandLine();
    if (command) {
      config.sites = command->GetSwitchValue("rooted-codec-sites").ToString();
      config.exclude = command->GetSwitchValue("rooted-codec-exclude").ToString();
      config.caps = command->GetSwitchValue("rooted-codec-caps").ToString();
    }
  }
  return config;
}

struct ContextState {
  CefRefPtr<CefV8Context> context;
  CefRefPtr<CefFrame> frame;
  std::set<uint32_t> sessions;
};

struct Pending {
  uint32_t context_id = 0;
  uint32_t op = 0;
  uint32_t session = 0;
  CefRefPtr<CefV8Value> promise;
};

std::map<uint32_t, ContextState>& Contexts() {
  static std::map<uint32_t, ContextState> contexts;
  return contexts;
}
std::map<uint32_t, Pending>& PendingRequests() {
  static std::map<uint32_t, Pending> pending;
  return pending;
}
uint32_t g_next_context = 0;
uint32_t g_next_session = 0;
uint32_t g_next_request = 0;

bool ArgUInt(const CefV8ValueList& args, size_t i, uint32_t* out) {
  if (i >= args.size() || !args[i]) return false;
  if (args[i]->IsUInt()) {
    *out = args[i]->GetUIntValue();
    return true;
  }
  if (args[i]->IsInt() && args[i]->GetIntValue() >= 0) {
    *out = uint32_t(args[i]->GetIntValue());
    return true;
  }
  if (args[i]->IsDouble()) {
    const double v = args[i]->GetDoubleValue();
    if (v >= 0 && v <= 4294967295.0 && v == double(uint32_t(v))) {
      *out = uint32_t(v);
      return true;
    }
  }
  return false;
}

CefRefPtr<CefV8Value> BytesValue(const std::vector<uint8_t>& bytes) {
  if (bytes.empty()) return CefV8Value::CreateNull();
  return CefV8Value::CreateArrayBufferWithCopy(const_cast<uint8_t*>(bytes.data()), bytes.size());
}

class CodecHandler : public CefV8Handler {
 public:
  explicit CodecHandler(uint32_t context_id) : context_id_(context_id) {}

  bool Execute(const CefString& name, CefRefPtr<CefV8Value>, const CefV8ValueList& args,
               CefRefPtr<CefV8Value>& retval, CefString& exception) override {
    auto it = Contexts().find(context_id_);
    if (it == Contexts().end() || !it->second.context->IsValid() || !it->second.frame ||
        !it->second.frame->IsValid()) {
      exception = "codec: context closed";
      return true;
    }
    ContextState& state = it->second;
    const std::string fn = name.ToString();
    uint32_t session = 0;
    if (fn == "close") {
      if (ArgUInt(args, 0, &session) && state.sessions.erase(session))
        Send(state, ipc::kClose, 0, session, nullptr, 0);
      retval = CefV8Value::CreateUndefined();
      return true;
    }
    size_t pending_here = 0;
    for (const auto& [id, p] : PendingRequests()) pending_here += p.context_id == context_id_;
    if (pending_here >= kMaxPendingPerContext) {
      exception = "codec: limit: requests";
      return true;
    }
    uint32_t op = 0;
    const uint8_t* data = nullptr;
    size_t size = 0;
    uint8_t flags = 0;
    if (fn == "open") {
      if (state.sessions.size() >= kMaxSessionsPerContext) {
        exception = "codec: limit: sessions";
        return true;
      }
      uint32_t f = 0;
      if (ArgUInt(args, 0, &f)) flags = uint8_t(f & 1);
      session = ++g_next_session;
      if (!session) session = ++g_next_session;
      state.sessions.insert(session);
      op = ipc::kOpen;
      data = &flags;
      size = 1;
    } else if (fn == "append" || fn == "reset" || fn == "eos") {
      if (!ArgUInt(args, 0, &session) || !state.sessions.count(session)) {
        exception = "codec: no such session";
        return true;
      }
      op = fn == "append" ? ipc::kAppend : fn == "reset" ? ipc::kReset : ipc::kEndOfStream;
      if (op == ipc::kAppend) {
        uint32_t offset = 0, length = 0;
        if (args.size() < 4 || !args[1] || !args[1]->IsArrayBuffer() || !ArgUInt(args, 2, &offset) ||
            !ArgUInt(args, 3, &length)) {
          exception = "codec: append(session, ArrayBuffer, offset, length)";
          return true;
        }
        const size_t total = args[1]->GetArrayBufferByteLength();
        if (size_t(offset) > total || size_t(length) > total - offset ||
            length > ipc::kMaxAppendBytes) {
          exception = "codec: limit: append size";
          return true;
        }
        data = static_cast<const uint8_t*>(args[1]->GetArrayBufferData());
        if (!data && length) {
          exception = "codec: detached buffer";
          return true;
        }
        data = data ? data + offset : nullptr;
        size = length;
      }
    } else if (fn == "selfTest") {
      op = ipc::kSelfTest;
    } else {
      return false;
    }
    const uint32_t request = ++g_next_request ? g_next_request : ++g_next_request;
    Pending pending;
    pending.context_id = context_id_;
    pending.op = op;
    pending.session = session;
    pending.promise = CefV8Value::CreatePromise();
    PendingRequests()[request] = pending;
    Send(state, op, request, session, data, size);
    retval = pending.promise;
    return true;
  }

  static void Send(ContextState& state, uint32_t op, uint32_t request, uint32_t session,
                   const uint8_t* data, size_t size) {
    state.frame->SendProcessMessage(
        PID_BROWSER, ipc::BuildCodecMessage(ipc::kCodecRequest, op, request, session, data, size));
  }

 private:
  uint32_t context_id_;
  IMPLEMENT_REFCOUNTING(CodecHandler);
};

CefRefPtr<CefV8Value> OutputValue(const uint8_t* data, size_t size, std::string* error) {
  rooted_codec::WireOutput output;
  if (!rooted_codec::DecodeOutput(data, size, &output)) {
    *error = "codec: bad reply";
    return nullptr;
  }
  auto result = CefV8Value::CreateObject(nullptr, nullptr);
  result->SetValue("slow", CefV8Value::CreateBool(output.slow), V8_PROPERTY_ATTRIBUTE_NONE);
  result->SetValue("gpu", CefV8Value::CreateBool(output.gpu), V8_PROPERTY_ATTRIBUTE_NONE);
  auto tracks = CefV8Value::CreateArray(int(output.tracks.size()));
  for (size_t i = 0; i < output.tracks.size(); ++i) {
    const auto& t = output.tracks[i];
    auto track = CefV8Value::CreateObject(nullptr, nullptr);
    track->SetValue("video", CefV8Value::CreateBool(t.video), V8_PROPERTY_ATTRIBUTE_NONE);
    track->SetValue("trackId", CefV8Value::CreateUInt(t.track_id), V8_PROPERTY_ATTRIBUTE_NONE);
    track->SetValue("mime", CefV8Value::CreateString(t.mime), V8_PROPERTY_ATTRIBUTE_NONE);
    track->SetValue("init", BytesValue(t.init), V8_PROPERTY_ATTRIBUTE_NONE);
    track->SetValue("media", BytesValue(t.media), V8_PROPERTY_ATTRIBUTE_NONE);
    tracks->SetValue(int(i), track);
  }
  result->SetValue("tracks", tracks, V8_PROPERTY_ATTRIBUTE_NONE);
  return result;
}

}  // namespace

void RootedCodecContextCreated(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
                               CefRefPtr<CefV8Context> context) {
  CEF_REQUIRE_RENDERER_THREAD();
  const Config& config = GetConfig();
  if (config.sites.empty() || config.caps.empty()) return;
  if (!browser || !frame || !frame->IsValid() || !context || !context->IsValid()) return;
  if (Contexts().size() >= 256) return;
  if (!context->Enter()) return;
  const uint32_t id = ++g_next_context;
  ContextState state;
  state.context = context;
  state.frame = frame;
  Contexts()[id] = state;
  CefRefPtr<CodecHandler> handler = new CodecHandler(id);
  auto native = CefV8Value::CreateObject(nullptr, nullptr);
  native->SetValue("sites", CefV8Value::CreateString(config.sites), V8_PROPERTY_ATTRIBUTE_NONE);
  native->SetValue("exclude", CefV8Value::CreateString(config.exclude), V8_PROPERTY_ATTRIBUTE_NONE);
  native->SetValue("caps", CefV8Value::CreateString(config.caps), V8_PROPERTY_ATTRIBUTE_NONE);
  for (const char* fn : {"open", "append", "reset", "eos", "close", "selfTest"})
    native->SetValue(fn, CefV8Value::CreateFunction(fn, handler), V8_PROPERTY_ATTRIBUTE_NONE);
  // Same bootstrap as the password agent: a temporary global that the shim
  // IIFE takes and the native side deletes right after Eval, before any page
  // script can run.
  static const char kNativeName[] = "__rootedCodecNative";
  auto global = context->GetGlobal();
  const bool published = global && global->SetValue(kNativeName, native, V8_PROPERTY_ATTRIBUTE_NONE);
  CefRefPtr<CefV8Value> result;
  CefRefPtr<CefV8Exception> exception;
  const bool ran = published && context->Eval(kCodecShim, "", 0, result, exception);
  if (global && global->IsValid()) global->DeleteValue(kNativeName);
  const bool installed = ran && result && result->IsString() &&
                         result->GetStringValue().ToString() == "rooted-codec:installed";
  if (!installed) Contexts().erase(id);
  context->Exit();
}

void RootedCodecContextReleased(CefRefPtr<CefV8Context> context) {
  CEF_REQUIRE_RENDERER_THREAD();
  for (auto it = Contexts().begin(); it != Contexts().end();) {
    ContextState& state = it->second;
    const bool gone = !state.context->IsValid() || (context && state.context->IsSame(context));
    if (!gone) {
      ++it;
      continue;
    }
    if (state.frame && state.frame->IsValid())
      for (uint32_t session : state.sessions) CodecHandler::Send(state, ipc::kClose, 0, session, nullptr, 0);
    const uint32_t id = it->first;
    for (auto p = PendingRequests().begin(); p != PendingRequests().end();)
      p = p->second.context_id == id ? PendingRequests().erase(p) : std::next(p);
    it = Contexts().erase(it);
  }
}

bool RootedCodecRendererMessage(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>, CefProcessId source,
                                CefRefPtr<CefProcessMessage> message) {
  CEF_REQUIRE_RENDERER_THREAD();
  if (!message || message->GetName() != ipc::kCodecReply) return false;
  if (source != PID_BROWSER) return true;
  ipc::CodecMessage m;
  if (!ipc::ParseCodecMessage(message, &m)) return true;
  auto it = PendingRequests().find(m.request_id);
  if (it == PendingRequests().end()) return true;
  const Pending pending = it->second;
  PendingRequests().erase(it);
  auto state = Contexts().find(pending.context_id);
  if (state == Contexts().end() || !state->second.context->IsValid()) return true;
  CefRefPtr<CefV8Context> context = state->second.context;
  if (!context->Enter()) return true;
  if (m.op != ipc::kOk) {
    std::string reason(reinterpret_cast<const char*>(m.data), m.size);
    if (reason.size() > 200) reason.resize(200);
    if (pending.op == ipc::kOpen) state->second.sessions.erase(pending.session);
    pending.promise->RejectPromise("codec: " + (reason.empty() ? std::string("error") : reason));
  } else if (pending.op == ipc::kOpen) {
    pending.promise->ResolvePromise(CefV8Value::CreateUInt(pending.session));
  } else if (pending.op == ipc::kAppend || pending.op == ipc::kEndOfStream) {
    std::string error;
    auto value = OutputValue(m.data, m.size, &error);
    if (value)
      pending.promise->ResolvePromise(value);
    else
      pending.promise->RejectPromise(error);
  } else if (pending.op == ipc::kSelfTest) {
    pending.promise->ResolvePromise(CefV8Value::CreateString(
        std::string(reinterpret_cast<const char*>(m.data), m.size)));
  } else {
    pending.promise->ResolvePromise(CefV8Value::CreateUndefined());
  }
  context->Exit();
  return true;
}
