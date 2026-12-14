#pragma once

#include <memory>

#include "browse_policy.h"

namespace rooted::linux_pilot {

void OpenBrowseWindow(std::shared_ptr<BrowseSession> session, Files files, bool& opened);

}  // namespace rooted::linux_pilot
