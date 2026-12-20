#pragma once

#include <memory>

#include "browse_chat.h"
#include "browse_policy.h"

namespace rooted::linux_pilot {

void OpenBrowseWindow(std::shared_ptr<BrowseSession> session, Files files, bool& opened,
                      Files chat_files = {}, ChatMode mode = ChatMode::Off,
                      std::string external_url = {}, const std::string& site_root = {});

}  // namespace rooted::linux_pilot
