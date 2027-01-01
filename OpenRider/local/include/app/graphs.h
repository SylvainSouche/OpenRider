/// @file
/// Graph helpers shared by the outing view and its controller
/// (module-level utilities).
#pragma once

#include "app/app_model.h"

#include <openrider/input.h>
#include <openrider/sdk/series.h>

#include <vector>

namespace app {

/// The series a graph shows: curve or histogram, per its spec.
openrider::sdk::Series GraphSeries(const std::vector<or_point> &points, openrider::sdk::XAxis axis,
                         const openrider::sdk::SeriesSpec &spec);

/// Position of a compared passage's point on the comparison graphs' x
/// axis: its position along the segment (km) on the distance axis, the
/// time since its entry into the segment (min) on the time axis; for a
/// whole outing, its distance and time from the start.
double PassageX(const ComparedRun &run, openrider::sdk::XAxis axis, size_t point);

/// The point of a compared passage nearest `x` on the comparison graphs' x
/// axis (see PassageX()).
size_t PassagePointAt(const ComparedRun &run, openrider::sdk::XAxis axis, double x);

/// Whether a logarithmic vertical scale is offered for `kind`: the speeds,
/// horizontal and vertical, whose climbs and descents differ by an order of
/// magnitude.
bool HasLogScale(openrider::sdk::SeriesKind kind);

/// Where the logarithmic scale of `spec` starts, in its unit: 1 km/h, or
/// 100 m/h of vertical speed. Values closer to zero are on a near-linear
/// part, so that stops, noise and both signs stay readable.
double LogScaleStart(const openrider::sdk::SeriesSpec &spec);

/// Position of `value` on a logarithmic scale starting at `start` (see
/// LogScaleStart()): near-linear within it, logarithmic beyond, symmetric
/// for negative values.
double LogScalePosition(double value, double start);

/// The value at `position` on that scale: the inverse of
/// LogScalePosition().
double LogScaleValue(double position, double start);

/// Ticks of that scale between `low` and `high`, ascending: 0 and the
/// powers of ten, then their multiples by 5 and 2 where there is room, any
/// two at least `min_gap` apart (a fraction of the scale's extent).
std::vector<double> LogScaleTicks(double low, double high, double start, double min_gap);

} // namespace app
