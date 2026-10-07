#pragma once
// AI-CHAT-STYLES-PLAN §5.13: voice input for the AI panel, transcribed on this
// computer by rooted_stt.exe (whisper.cpp, CPU). The panel records audio and
// sends 16 kHz mono PCM WAV; nothing is sent to a model provider as audio.
#include "ai.h"

// aiVoiceStatus | aiVoiceDownload | aiVoiceCancel | aiVoiceRemove | aiVoiceTranscribe
bool HandleAIVoice(CefRefPtr<CefDictionaryValue> request, CefRefPtr<AiCallback> callback);
// Kills running transcriptions and stops a model download (browser exit).
void RootedVoiceShutdown();
