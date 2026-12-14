#pragma once

#include <memory>
#include <string>

#include "pilot_route.h"

namespace rooted::linux_pilot {

// Browser UI thread. |opened| is the process-lifetime result flag used by main.
void OpenTabWindow(std::string directory, std::string locale, std::string strip,
                   std::string script, std::unique_ptr<PilotRoute> route, bool& opened);

}  // namespace rooted::linux_pilot
