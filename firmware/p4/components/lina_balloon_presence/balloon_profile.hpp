#pragma once

#include "nozzle_tracker.hpp"

namespace lina {

bool load_balloon_profile(NozzleSignature &signature);
bool save_balloon_profile(const NozzleSignature &signature);

}
