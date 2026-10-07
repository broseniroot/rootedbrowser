// rooted_stt.exe — one-shot local speech recognition for the AI panel
// (docs/AI-CHAT-STYLES-PLAN.md §5.13). Started by app/src/voice_input.cc:
//
//   rooted_stt.exe --model <ggml.bin> --in <16 kHz mono PCM16 .wav>
//                  [--lang auto|ru|en] [--threads N]
//
// Prints one JSON object to stdout: {"text":"…","lang":"ru","ms":1234}.
// Exit codes: 0 ok, 1 usage, 2 model, 3 audio, 4 recognition.
// Paths are wide (the profile folder may contain Cyrillic), so the model is
// read through whisper_model_loader with _wfopen instead of a char path.
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include "whisper.h"

namespace {
size_t LoaderRead(void* ctx, void* out, size_t size) { return std::fread(out, 1, size, static_cast<FILE*>(ctx)); }
bool LoaderEof(void* ctx) { return std::feof(static_cast<FILE*>(ctx)) != 0; }
void LoaderClose(void* ctx) { std::fclose(static_cast<FILE*>(ctx)); }
void Quiet(enum ggml_log_level, const char*, void*) {}

std::uint32_t U32(const unsigned char* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (static_cast<std::uint32_t>(p[3]) << 24); }
std::uint16_t U16(const unsigned char* p) { return static_cast<std::uint16_t>(p[0] | (p[1] << 8)); }

// Minimal RIFF reader: PCM16, 16 kHz, mono or stereo (stereo is mixed down).
bool ReadWav(const wchar_t* path, std::vector<float>* pcm) {
  FILE* f = _wfopen(path, L"rb");
  if (!f) return false;
  std::vector<unsigned char> data;
  unsigned char buffer[1 << 15];
  size_t got;
  while ((got = std::fread(buffer, 1, sizeof(buffer), f)) > 0) data.insert(data.end(), buffer, buffer + got);
  std::fclose(f);
  if (data.size() < 44 || std::memcmp(data.data(), "RIFF", 4) || std::memcmp(data.data() + 8, "WAVE", 4)) return false;
  size_t pos = 12;
  int channels = 0, bits = 0;
  std::uint32_t rate = 0;
  while (pos + 8 <= data.size()) {
    const std::uint32_t size = U32(&data[pos + 4]);
    const size_t body = pos + 8;
    if (body + size > data.size() && std::memcmp(&data[pos], "data", 4)) return false;
    if (!std::memcmp(&data[pos], "fmt ", 4) && size >= 16) {
      if (U16(&data[body]) != 1) return false;  // PCM only
      channels = U16(&data[body + 2]);
      rate = U32(&data[body + 4]);
      bits = U16(&data[body + 14]);
    } else if (!std::memcmp(&data[pos], "data", 4)) {
      if (channels < 1 || channels > 2 || bits != 16 || rate != WHISPER_SAMPLE_RATE) return false;
      const size_t end = (std::min)(data.size(), body + static_cast<size_t>(size));
      const size_t frames = (end - body) / (2 * channels);
      pcm->resize(frames);
      for (size_t i = 0; i < frames; ++i) {
        float sum = 0;
        for (int c = 0; c < channels; ++c) sum += static_cast<std::int16_t>(U16(&data[body + (i * channels + c) * 2])) / 32768.0f;
        (*pcm)[i] = sum / channels;
      }
      return true;
    }
    pos = body + size + (size & 1);
  }
  return false;
}

void Escape(const std::string& in, std::string* out) {
  static const char hex[] = "0123456789abcdef";
  for (unsigned char c : in) {
    if (c == '"' || c == '\\') { out->push_back('\\'); out->push_back(static_cast<char>(c)); }
    else if (c == '\n') out->append("\\n");
    else if (c == '\r') out->append("\\r");
    else if (c == '\t') out->append("\\t");
    else if (c < 0x20) { out->append("\\u00"); out->push_back(hex[c >> 4]); out->push_back(hex[c & 15]); }
    else out->push_back(static_cast<char>(c));
  }
}
}  // namespace

int wmain(int argc, wchar_t** argv) {
  const wchar_t* model = nullptr;
  const wchar_t* input = nullptr;
  std::string lang = "auto";
  int threads = 4;
  for (int i = 1; i + 1 < argc; i += 2) {
    const std::wstring key = argv[i];
    if (key == L"--model") model = argv[i + 1];
    else if (key == L"--in") input = argv[i + 1];
    else if (key == L"--lang") lang = std::wcscmp(argv[i + 1], L"ru") == 0 ? "ru" : std::wcscmp(argv[i + 1], L"en") == 0 ? "en" : "auto";
    else if (key == L"--threads") threads = (std::max)(1, (std::min)(16, _wtoi(argv[i + 1])));
  }
  if (!model || !input) { std::fputs("usage: rooted_stt --model <ggml.bin> --in <file.wav> [--lang auto|ru|en] [--threads N]\n", stderr); return 1; }
  _setmode(_fileno(stdout), _O_BINARY);
  whisper_log_set(Quiet, nullptr);
  std::vector<float> pcm;
  if (!ReadWav(input, &pcm) || pcm.size() < WHISPER_SAMPLE_RATE / 10) return 3;
  FILE* file = _wfopen(model, L"rb");
  if (!file) return 2;
  whisper_model_loader loader{};
  loader.context = file;
  loader.read = LoaderRead;
  loader.eof = LoaderEof;
  loader.close = LoaderClose;
  whisper_context_params cparams = whisper_context_default_params();
  cparams.use_gpu = false;
  const ULONGLONG start = ::GetTickCount64();
  whisper_context* ctx = whisper_init_with_params(&loader, cparams);  // closes the file
  if (!ctx) return 2;
  whisper_full_params params = whisper_full_default_params(WHISPER_SAMPLING_GREEDY);
  params.n_threads = threads;
  params.language = lang.c_str();
  params.translate = false;
  params.no_timestamps = true;
  params.print_progress = false;
  params.print_realtime = false;
  params.print_timestamps = false;
  params.print_special = false;
  params.suppress_blank = true;
  if (whisper_full(ctx, params, pcm.data(), static_cast<int>(pcm.size())) != 0) { whisper_free(ctx); return 4; }
  std::string text;
  const int segments = whisper_full_n_segments(ctx);
  for (int i = 0; i < segments; ++i) {
    const char* part = whisper_full_get_segment_text(ctx, i);
    if (part) text += part;
  }
  while (!text.empty() && (text.front() == ' ')) text.erase(text.begin());
  const int lang_id = whisper_full_lang_id(ctx);
  const char* detected = lang_id >= 0 ? whisper_lang_str(lang_id) : nullptr;
  std::string out = "{\"text\":\"";
  Escape(text, &out);
  out += "\",\"lang\":\"";
  Escape(detected ? detected : lang, &out);
  out += "\",\"ms\":" + std::to_string(static_cast<long long>(::GetTickCount64() - start)) + "}\n";
  std::fwrite(out.data(), 1, out.size(), stdout);
  std::fflush(stdout);
  whisper_free(ctx);
  return 0;
}
