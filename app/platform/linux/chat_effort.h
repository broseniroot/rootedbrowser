#pragma once

#include <array>

namespace rooted::linux_pilot {

// Leave Default out of the request. Non-default values are sent exactly as
// selected; supported values are decided by the user's model at OpenAI.
enum class ChatEffort { Default, None, Minimal, Low, Medium, High, ExtraHigh, Max };

struct ChatEffortOption {
  ChatEffort value;
  const char* wire;
  const char* en;
  const char* ru;
};

inline constexpr std::array<ChatEffortOption, 8> kChatEfforts{{
    {ChatEffort::Default, "", "Model default", "По умолчанию"},
    {ChatEffort::None, "none", "None", "Без рассуждений"},
    {ChatEffort::Minimal, "minimal", "Minimal", "Минимальный"},
    {ChatEffort::Low, "low", "Low", "Низкий"},
    {ChatEffort::Medium, "medium", "Medium", "Средний"},
    {ChatEffort::High, "high", "High", "Высокий"},
    {ChatEffort::ExtraHigh, "xhigh", "Extra high (xhigh)", "Очень высокий (xhigh)"},
    {ChatEffort::Max, "max", "Max", "Максимальный"},
}};

inline constexpr const ChatEffortOption* ChatEffortDetails(ChatEffort selected) {
  for (const auto& option : kChatEfforts)
    if (option.value == selected) return &option;
  return nullptr;
}

}  // namespace rooted::linux_pilot
