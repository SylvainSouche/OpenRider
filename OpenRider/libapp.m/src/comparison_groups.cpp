#include "app/comparison_groups.h"

#include <algorithm>
#include <iterator>
#include <map>
#include <set>
#include <string>

namespace app {

namespace {

// A group is listed when it has this many times the outings of the group
// listed before it, at least: from most shared segments to every outing in
// about twenty steps, however many routes differ a little.
constexpr double kOutingsStep = 1.25;

/// Sorted, distinct segment ids.
using SegmentSet = std::vector<int>;

/// The segments common to `a` and `b`.
SegmentSet Common(const SegmentSet &a, const SegmentSet &b)
{
    SegmentSet common;
    std::set_intersection(a.begin(), a.end(), b.begin(), b.end(), std::back_inserter(common));
    return common;
}

} // namespace

// @impl 0f87-6b0b-08cc-11d4
std::vector<ComparisonGroup> ComparisonGroups(const openrider::sdk::SegmentNetwork &network, int segment)
{
    if (segment < 0 || segment >= static_cast<int>(network.segments.size()))
        return {};
    // Each outing through the segment, with the segments of its route.
    std::vector<std::string> ids;
    std::vector<SegmentSet> sets;
    for (const std::string &id : network.segments[static_cast<size_t>(segment)].route_ids) {
        const auto route = std::find_if(network.routes.begin(), network.routes.end(), [&](const auto &r) { return r.id == id; });
        if (route == network.routes.end() || std::find(ids.begin(), ids.end(), id) != ids.end())
            continue;
        SegmentSet set;
        for (const openrider::sdk::RouteStep &step : route->steps)
            set.push_back(step.segment);
        set.push_back(segment);  // by definition, whatever its steps say
        std::sort(set.begin(), set.end());
        set.erase(std::unique(set.begin(), set.end()), set.end());
        ids.push_back(id);
        sets.push_back(std::move(set));
    }
    if (ids.empty())
        return {};

    // A group is the outings following every segment some two of them have
    // in common, with all they share: every larger set of members is found
    // from one of its pairs, and the whole lot is added for the last group.
    // Keyed by members, so a set of outings is listed once.
    std::map<std::vector<size_t>, SegmentSet> groups;
    std::set<SegmentSet> tried;
    auto add = [&](const SegmentSet &common) {
        if (!tried.insert(common).second)
            return;
        std::vector<size_t> members;
        SegmentSet shared;
        for (size_t o = 0; o < sets.size(); ++o) {
            if (!std::includes(sets[o].begin(), sets[o].end(), common.begin(), common.end()))
                continue;
            shared = members.empty() ? sets[o] : Common(shared, sets[o]);
            members.push_back(o);
        }
        groups.emplace(std::move(members), std::move(shared));
    };
    SegmentSet everyone = sets[0];
    for (size_t a = 0; a < sets.size(); ++a) {
        everyone = Common(everyone, sets[a]);
        for (size_t b = a + 1; b < sets.size(); ++b)
            add(Common(sets[a], sets[b]));
    }
    add(everyone);

    std::vector<ComparisonGroup> result;
    for (const auto &[members, shared] : groups) {
        if (members.size() < 2 && members.size() < ids.size())
            continue;
        ComparisonGroup group;
        group.segments = shared;
        for (const int s : shared)
            if (s >= 0 && s < static_cast<int>(network.segments.size()))
                group.length_m += network.segments[static_cast<size_t>(s)].length_m;
        for (const size_t o : members)
            group.route_ids.push_back(ids[o]);
        std::sort(group.route_ids.begin(), group.route_ids.end());
        result.push_back(std::move(group));
    }
    // Most shared segments first; a group's segments include those of every
    // larger group, so every outing's group comes last.
    std::sort(result.begin(), result.end(), [](const ComparisonGroup &a, const ComparisonGroup &b) {
        if (a.segments.size() != b.segments.size())
            return a.segments.size() > b.segments.size();
        return a.route_ids.size() < b.route_ids.size();
    });
    // The ladder: each group listed has notably more outings than the one
    // before; every outing's group is always kept.
    std::vector<ComparisonGroup> listed;
    for (size_t g = 0; g < result.size(); ++g)
        if (g + 1 == result.size() || listed.empty() ||
            static_cast<double>(result[g].route_ids.size()) >= kOutingsStep * static_cast<double>(listed.back().route_ids.size()))
            listed.push_back(std::move(result[g]));
    return listed;
}

} // namespace app
