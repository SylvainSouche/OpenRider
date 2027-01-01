/// @file
/// Garmin Connect's summary of an activity, which the garmindb plugin finds
/// in files and the garmin one asks of Garmin (module-level utilities).
#pragma once

#include <openrider/input.h>

#include <string>

namespace openrider::provider {

/// Puts what the JSON object `summary` says of an activity over `outing`:
/// its name, Garmin Connect's type (with the user's corrections), times,
/// distance, elevation, speeds, heart rate, temperatures. What it does not
/// say, or if it is not JSON, stays as it is.
void ApplyGarminSummary(const std::string &summary, or_outing &outing);

} // namespace openrider::provider
