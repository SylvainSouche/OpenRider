/// @file
/// The archives Garmin gives original activity files in (module-level
/// utilities).
#pragma once

#include <openrider/sdk/result.h>

#include <string>

namespace garmin {

/// The first FIT file in the ZIP archive `bytes` (or `bytes` themselves if
/// they are a FIT file); "" if there is none in it: an activity typed in by
/// hand, or imported from another format. A failure if it is damaged.
openrider::sdk::Result<std::string> FitFileOf(const std::string &bytes);

} // namespace garmin
