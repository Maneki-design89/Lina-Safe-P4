#pragma once

#include "balloon_presence.hpp"

namespace lina {

bool load_balloon_profile(ObservationGrid &image, BalloonCalibration &geometry);
bool save_balloon_profile(const ObservationGrid &image, const BalloonCalibration &geometry);

}
