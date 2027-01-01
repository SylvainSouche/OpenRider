// The groups of the outings through a compared segment by the segments
// they share.

#include <atf-c++.hpp>

#include "app/comparison_groups.h"

#include <string>
#include <vector>

namespace {

// A network of `segments` segments of 100 m, and one route per entry of
// `routes` (its id, then the segments it follows); every route is listed
// on the segments it follows.
openrider::sdk::SegmentNetwork Network(int segments, const std::vector<std::pair<std::string, std::vector<int>>> &routes)
{
    openrider::sdk::SegmentNetwork network;
    for (int s = 0; s < segments; ++s) {
        openrider::sdk::NetworkSegment segment;
        segment.id = s;
        segment.length_m = 100.0;
        network.segments.push_back(segment);
    }
    for (const auto &[id, steps] : routes) {
        openrider::sdk::NetworkRoute route{id, {}};
        for (const int s : steps) {
            route.steps.push_back({s, true});
            auto &ids = network.segments[static_cast<size_t>(s)].route_ids;
            if (ids.empty() || ids.back() != id)
                ids.push_back(id);
        }
        network.routes.push_back(route);
    }
    return network;
}

} // namespace

// Nested groups, most shared segments first, each set of outings once and
// with a quarter more outings than the one before (so {c, d}, after
// {a, b, e}, is left out), the last with every outing through the segment;
// routes not through it are left out.
ATF_TEST_CASE_WITHOUT_HEAD(nested_groups);
ATF_TEST_CASE_BODY(nested_groups)
{
    const openrider::sdk::SegmentNetwork network =
        Network(7, {{"a", {0, 1, 2, 3}}, {"e", {3, 2, 1, 0}}, {"b", {0, 1, 2, 4}}, {"c", {5, 0, 1}}, {"d", {0, 5}}, {"x", {6}}});
    const std::vector<app::ComparisonGroup> groups = app::ComparisonGroups(network, 0);
    ATF_REQUIRE_EQ(groups.size(), 4u);
    ATF_REQUIRE(groups[0].segments == (std::vector<int>{0, 1, 2, 3}));
    ATF_REQUIRE(groups[0].route_ids == (std::vector<std::string>{"a", "e"}));
    ATF_REQUIRE_EQ(groups[0].length_m, 400.0);
    ATF_REQUIRE(groups[1].segments == (std::vector<int>{0, 1, 2}));
    ATF_REQUIRE(groups[1].route_ids == (std::vector<std::string>{"a", "b", "e"}));
    ATF_REQUIRE(groups[2].segments == (std::vector<int>{0, 1}));
    ATF_REQUIRE(groups[2].route_ids == (std::vector<std::string>{"a", "b", "c", "e"}));
    ATF_REQUIRE(groups[3].segments == (std::vector<int>{0}));
    ATF_REQUIRE(groups[3].route_ids == (std::vector<std::string>{"a", "b", "c", "d", "e"}));
    ATF_REQUIRE_EQ(groups[3].length_m, 100.0);
}

// One outing: a single group, with every segment of its route; no route
// or no such segment: no group.
ATF_TEST_CASE_WITHOUT_HEAD(one_or_no_outing);
ATF_TEST_CASE_BODY(one_or_no_outing)
{
    const openrider::sdk::SegmentNetwork network = Network(3, {{"a", {0, 1}}});
    const std::vector<app::ComparisonGroup> groups = app::ComparisonGroups(network, 1);
    ATF_REQUIRE_EQ(groups.size(), 1u);
    ATF_REQUIRE(groups[0].segments == (std::vector<int>{0, 1}));
    ATF_REQUIRE(groups[0].route_ids == (std::vector<std::string>{"a"}));
    ATF_REQUIRE(app::ComparisonGroups(network, 2).empty());
    ATF_REQUIRE(app::ComparisonGroups(network, 3).empty());
    ATF_REQUIRE(app::ComparisonGroups(network, -1).empty());
}

ATF_INIT_TEST_CASES(tcs)
{
    ATF_ADD_TEST_CASE(tcs, nested_groups);
    ATF_ADD_TEST_CASE(tcs, one_or_no_outing);
}
