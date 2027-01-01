#include "app/graphs.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace app {

openrider::sdk::Series GraphSeries(const std::vector<or_point> &points, openrider::sdk::XAxis axis,
                         const openrider::sdk::SeriesSpec &spec)
{
    return spec.type == openrider::sdk::GraphType::Histogram ? openrider::sdk::HistogramSeries(points, axis, spec)
                                                   : openrider::sdk::ComputeSeries(points, axis, spec);
}

// @impl 0f87-6ace-37d9-900e
double PassageX(const ComparedRun &run, openrider::sdk::XAxis axis, size_t point)
{
    return axis == openrider::sdk::XAxis::Distance ? run.along_m[std::min(point, run.along_m.size() - 1)] / 1000.0
                                         : run.points[point].t_s / 60.0;
}

size_t PassagePointAt(const ComparedRun &run, openrider::sdk::XAxis axis, double x)
{
    size_t nearest = 0;
    double best = std::numeric_limits<double>::infinity();
    for (size_t point = 0; point < run.points.size(); ++point) {
        const double gap = std::fabs(PassageX(run, axis, point) - x);
        if (gap < best) {
            best = gap;
            nearest = point;
        }
    }
    return nearest;
}

bool HasLogScale(openrider::sdk::SeriesKind kind)
{
    return kind == openrider::sdk::SeriesKind::Speed || kind == openrider::sdk::SeriesKind::VerticalSpeed;
}

// @impl 0f87-6b36-0c0d-aba0
double LogScaleStart(const openrider::sdk::SeriesSpec &spec)
{
    if (spec.kind != openrider::sdk::SeriesKind::VerticalSpeed)
        return 1.0;
    switch (spec.vspeed_unit) {
    case openrider::sdk::VSpeedUnit::MetresPerSecond: return 100.0 / 3600.0;
    case openrider::sdk::VSpeedUnit::MetresPerMinute: return 100.0 / 60.0;
    case openrider::sdk::VSpeedUnit::MetresPerHour: break;
    }
    return 100.0;
}

double LogScalePosition(double value, double start) { return std::asinh(value / start); }

double LogScaleValue(double position, double start) { return start * std::sinh(position); }

std::vector<double> LogScaleTicks(double low, double high, double start, double min_gap)
{
    if (!(low < high) || !(start > 0.0))
        return {};
    const double gap = min_gap * (LogScalePosition(high, start) - LogScalePosition(low, start));
    std::vector<double> ticks;
    auto add = [&](double value) {
        const double position = LogScalePosition(value, start);
        if (value < low || value > high || std::any_of(ticks.begin(), ticks.end(), [&](double tick) {
                return std::fabs(LogScalePosition(tick, start) - position) < gap;
            }))
            return;
        ticks.push_back(value);
    };
    // The most telling first, largest first: a crowded one is left out.
    add(0.0);
    const int first = static_cast<int>(std::ceil(std::log10(start) - 1e-9));
    const int last = static_cast<int>(std::floor(std::log10(std::max({std::fabs(low), std::fabs(high), start}))));
    for (const double multiple : {1.0, 5.0, 2.0})
        for (int exponent = last; exponent >= first - 1; --exponent) {
            const double value = multiple * std::pow(10.0, exponent);
            if (value < start * (1.0 - 1e-9))
                continue;
            add(value);
            add(-value);
        }
    std::sort(ticks.begin(), ticks.end());
    return ticks;
}

} // namespace app
