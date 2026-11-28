#include "app/comparison_domain.h"

#include "app/comparison_groups.h"
#include "core/log.h"

#include <openrider/sdk/segment_passages.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace app {

namespace {

// For a network without step ranges only: passages found from geometry.
constexpr double kPassageDistanceM = 30.0;  // a point this close to the segment's line is on it
constexpr double kPassageCoverage = 0.8;    // a passage covers this much of the segment at least

/// The passages along segment `line` of an outing (its recorded `points`):
/// the steps of its `route` on that segment, whose ranges index those
/// points. Found from geometry when the route is unknown or has no step
/// ranges.
std::vector<openrider::sdk::SegmentPassage> PassagesOf(const openrider::sdk::NetworkRoute *route,
                                                       const openrider::sdk::NetworkSegment &line,
                                                       const std::vector<or_point> &points)
{
    const bool ranged = route != nullptr &&
                        std::any_of(route->steps.begin(), route->steps.end(), [](const auto &s) { return s.last > s.first; });
    if (!ranged)
        return openrider::sdk::FindPassages(points, line, kPassageDistanceM, kPassageCoverage);
    std::vector<openrider::sdk::SegmentPassage> passages;
    for (const openrider::sdk::RouteStep &step : route->steps)
        if (step.segment == line.id && step.first < step.last && step.last < points.size())
            passages.push_back(openrider::sdk::PassageAlong(points, step.first, step.last, step.forward, line));
    return passages;
}

} // namespace

bool ComparisonDomain::Handles(IntentKind kind) const
{
    return kind == IntentKind::OpenSegmentComparison || kind == IntentKind::CloseSegmentComparison ||
           kind == IntentKind::SetComparisonWhole;
}

void ComparisonDomain::Handle(const Intent &intent, Intents &)
{
    if (intent.kind == IntentKind::OpenSegmentComparison) {
        Open(intent.i, intent.j);
    } else if (intent.kind == IntentKind::CloseSegmentComparison) {
        model_.comparison.open = false;
        model_.comparison.runs.clear();
    } else if (intent.kind == IntentKind::SetComparisonWhole) {
        const bool whole = intent.i != 0;
        if (whole == model_.comparison.whole)
            return;
        model_.comparison.whole = whole;
        if (model_.comparison.open)
            LoadRuns();
    }
}

// @impl 0f87-6ace-35a8-5c96
void ComparisonDomain::Open(int group, int segment)
{
    if (!input_.Ready() || group < 0 || group >= static_cast<int>(model_.segment_groups.size()))
        return;
    const openrider::sdk::SegmentNetwork &network = model_.segment_groups[static_cast<size_t>(group)].network;
    if (segment < 0 || segment >= static_cast<int>(network.segments.size()))
        return;
    // The segment, its outings' routes and their groups are copied: the
    // networks are rebuilt whenever the listed outings change. Whole or
    // passages: as the previous comparison.
    const core::SegmentGroup &segment_group = model_.segment_groups[static_cast<size_t>(group)];
    SegmentComparison &comparison = model_.comparison;
    SegmentComparison opened;
    opened.open = true;
    opened.generation = comparison.generation + 1;
    opened.runs_version = comparison.runs_version;
    opened.whole = comparison.whole;
    opened.sport = segment_group.sport;
    opened.segment = network.segments[static_cast<size_t>(segment)];
    opened.segment.id = segment;  // what the routes' steps refer to
    for (const openrider::sdk::NetworkRoute &route : network.routes)
        if (std::find(opened.segment.route_ids.begin(), opened.segment.route_ids.end(), route.id) != opened.segment.route_ids.end())
            opened.routes.push_back(route);
    opened.groups = ComparisonGroups(network, segment);
    comparison = std::move(opened);
    LoadRuns();
}

// @impl 0f87-6b0b-08cc-275f
void ComparisonDomain::LoadRuns()
{
    SegmentComparison &comparison = model_.comparison;
    comparison.runs.clear();
    ++comparison.runs_version;
    // Each outing's recorded points (loaded now: a few dozen outings at
    // most), and its passages along the segment from its route's steps on
    // it -- or the whole outing.
    for (const std::string &id : comparison.segment.route_ids) {
        size_t outing = model_.outings.size();
        for (size_t i = 0; i < model_.outings.size(); ++i)
            if (id == model_.outings[i].raw.id)
                outing = i;
        if (outing == model_.outings.size())
            continue;
        std::vector<or_point> points;
        if (!input_.LoadPoints(id, points).Ok() || points.empty())
            continue;
        if (comparison.whole) {
            ComparedRun run;
            run.outing = outing;
            run.points = std::move(points);
            for (const or_point &point : run.points)
                run.along_m.push_back(point.dist_m);
            run.duration_s = run.points.back().t_s - run.points.front().t_s;
            comparison.runs.push_back(std::move(run));
            continue;
        }
        const auto route = std::find_if(comparison.routes.begin(), comparison.routes.end(), [&](const auto &r) { return r.id == id; });
        int pass = 0;
        for (openrider::sdk::SegmentPassage &passage :
             PassagesOf(route == comparison.routes.end() ? nullptr : &*route, comparison.segment, points)) {
            ComparedRun run;
            run.outing = outing;
            run.pass = ++pass;
            run.forward = passage.forward;
            run.points.assign(points.begin() + static_cast<long>(passage.first),
                              points.begin() + static_cast<long>(passage.last) + 1);
            // Time and distance from the entry into the segment.
            const double t0 = run.points.front().t_s, d0 = run.points.front().dist_m;
            for (or_point &point : run.points) {
                point.t_s -= t0;
                if (!std::isnan(d0))
                    point.dist_m -= d0;
            }
            run.duration_s = run.points.back().t_s;
            run.along_m = std::move(passage.along_m);
            comparison.runs.push_back(std::move(run));
        }
    }
    std::stable_sort(comparison.runs.begin(), comparison.runs.end(), [&](const ComparedRun &a, const ComparedRun &b) {
        const int order = std::strcmp(model_.outings[a.outing].raw.start_local, model_.outings[b.outing].raw.start_local);
        return order != 0 ? order > 0 : a.pass < b.pass;
    });
    core::LogLine("comparing segment %d: %zu %s, %zu groups", comparison.segment.id, comparison.runs.size(),
                  comparison.whole ? "outings" : "passages", comparison.groups.size());
}

} // namespace app
