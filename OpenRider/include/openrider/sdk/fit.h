/// @file
/// Reading FIT activity files, the format of Garmin's, Suunto's and most
/// other devices (module-level utilities).
#pragma once

#include <openrider/input.h>
#include <openrider/sdk/result.h>

#include <string>
#include <vector>

namespace openrider::sdk {

/// What a FIT activity file holds, as far as OpenRider uses it.
struct FitActivity {
    std::string sport;             ///< sport of its first session, e.g. "running"; "" if none or unknown
    std::string sub_sport;         ///< its sub-sport, e.g. "trail"
    double avg_temp_c = 0.0;       ///< average temperature of the session, NaN if not told
    std::vector<or_point> points;  ///< the recorded samples, in time order, timed from the first
};

// @impl 0f87-6b36-9e83-6bd4
/// Decodes the FIT file `bytes`: every one of the files it holds when
/// several are chained. A file cut short gives what it holds up to there.
/// @return a failure if this is no FIT file
Result<FitActivity> DecodeFit(const std::string &bytes);

/// The FIT profile's name of sport number `sport` ("" if unknown).
std::string FitSportName(int sport);

/// The FIT profile's name of sub-sport number `sub_sport` ("" if unknown).
std::string FitSubSportName(int sub_sport);

} // namespace openrider::sdk
