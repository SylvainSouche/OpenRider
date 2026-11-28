/// @file
/// Groups of the outings through a compared segment by the segments they
/// share (module-level utilities).
#pragma once

#include "app/app_model.h"

#include <openrider/sdk/segments.h>

#include <vector>

namespace app {

/// The groups of the outings through segment `segment` of `network` (the
/// segment's routes): for each set of outings that follow the same
/// segments, those segments -- as many as the set has in common, the
/// compared one among them. Groups nest: fewer shared segments, more
/// outings. Ordered from most shared segments to fewest; only groups of
/// two outings or more are kept, each with at least a quarter more outings
/// than the one before it, and the last group always holds every outing of
/// the segment. Empty when the segment has no route.
std::vector<ComparisonGroup> ComparisonGroups(const openrider::sdk::SegmentNetwork &network, int segment);

} // namespace app
