#include <atf-c++.hpp>

#include "app/dispatch.h"
#include "app/graphs.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace {

app::AppModel ModelWithPoints(const char *id)
{
    app::AppModel m;
    m.points_id = id;
    for (int i = 0; i < 600; ++i) {  // 10 min, 2 m/s, +0.25 m/s
        or_point p{};
        p.t_s = i;
        p.dist_m = 2.0 * i;
        p.alt_m = 1000.0 + 0.25 * i;
        p.speed_ms = 2.0;
        m.points.push_back(p);
    }
    return m;
}

app::Intent Intent(app::IntentKind k, int i = 0, double x = 0.0)
{
    app::Intent in{k};
    in.i = i;
    in.x = x;
    return in;
}

} // namespace

ATF_TEST_CASE_WITHOUT_HEAD(main_layout);
ATF_TEST_CASE_BODY(main_layout)
{
    app::MainViewController c;
    c.Handle(Intent(app::IntentKind::ResizeList, 0, 300.0));
    ATF_REQUIRE_EQ(c.ViewModel().list_width, 300.0f);
    app::Intent map{app::IntentKind::ResizeMap};
    map.y = 250.0;
    c.Handle(map);
    ATF_REQUIRE_EQ(c.ViewModel().map_height, 250.0f);
    c.Handle(Intent(app::IntentKind::ShowAbout, 1));
    ATF_REQUIRE(c.ViewModel().show_about);
}

ATF_TEST_CASE_WITHOUT_HEAD(list_sorting);
ATF_TEST_CASE_BODY(list_sorting)
{
    app::ListViewController c;
    ATF_REQUIRE(c.ViewModel().sort_key == core::SortKey::Date && !c.ViewModel().ascending);
    c.Handle(Intent(app::IntentKind::SortBy, static_cast<int>(core::SortKey::Distance)));
    c.Handle(Intent(app::IntentKind::ToggleSortDirection));
    ATF_REQUIRE(c.ViewModel().sort_key == core::SortKey::Distance && c.ViewModel().ascending);
}

ATF_TEST_CASE_WITHOUT_HEAD(graph_stack_keeps_one);
ATF_TEST_CASE_BODY(graph_stack_keeps_one)
{
    const app::AppModel m = ModelWithPoints("a");
    app::OutingViewController c;
    c.Handle(Intent(app::IntentKind::RemoveGraph, 0), m);
    ATF_REQUIRE_EQ(c.ViewModel().graphs.size(), 1u);
    c.Handle(Intent(app::IntentKind::AddGraph), m);
    app::Intent spec = Intent(app::IntentKind::SetGraphSpec, 1);
    spec.spec.kind = openrider::sdk::SeriesKind::VerticalSpeed;
    c.Handle(spec, m);
    ATF_REQUIRE(c.ViewModel().graphs[1].kind == openrider::sdk::SeriesKind::VerticalSpeed);
    c.Handle(Intent(app::IntentKind::RemoveGraph, 0), m);
    ATF_REQUIRE_EQ(c.ViewModel().graphs.size(), 1u);
}

ATF_TEST_CASE_WITHOUT_HEAD(hover_finds_the_point);
ATF_TEST_CASE_BODY(hover_finds_the_point)
{
    const app::AppModel m = ModelWithPoints("a");
    app::OutingViewController c;
    c.Tick(m);
    c.Handle(Intent(app::IntentKind::GraphHover, 0, 2.5), m);  // 2.5 min on the time axis
    ATF_REQUIRE_EQ(c.ViewModel().hover_index, 150);
    ATF_REQUIRE_EQ(c.ViewModel().hover_end_index, -1);  // a curve: one point
    // Histogram: the bar holding x = 2.2 min starts at minute 2 (point 120).
    app::Intent spec = Intent(app::IntentKind::SetGraphSpec, 0);
    spec.spec.kind = openrider::sdk::SeriesKind::VerticalSpeed;
    spec.spec.type = openrider::sdk::GraphType::Histogram;
    c.Handle(spec, m);
    c.Handle(Intent(app::IntentKind::GraphHover, 0, 2.2), m);
    ATF_REQUIRE_EQ(c.ViewModel().hover_index, 120);
    // The whole bar is hovered (up to the next bar's first point), the
    // cursor at its centre.
    ATF_REQUIRE_EQ(c.ViewModel().hover_end_index, 180);
    ATF_REQUIRE(std::fabs(c.ViewModel().hover_x - 2.5) < 1e-9);
    // A new outing clears the hover.
    c.Tick(ModelWithPoints("b"));
    ATF_REQUIRE_EQ(c.ViewModel().hover_index, -1);
    ATF_REQUIRE_EQ(c.ViewModel().hover_end_index, -1);
}

// The logarithmic scale: for the speeds only, the same curve in every
// unit, both signs and zero; its ticks round values, spaced out.
ATF_TEST_CASE_WITHOUT_HEAD(log_scale);
ATF_TEST_CASE_BODY(log_scale)
{
    openrider::sdk::SeriesSpec spec;
    ATF_REQUIRE(!spec.log_scale);
    ATF_REQUIRE(!app::HasLogScale(openrider::sdk::SeriesKind::Altitude));
    ATF_REQUIRE(!app::HasLogScale(openrider::sdk::SeriesKind::Grade));
    ATF_REQUIRE(app::HasLogScale(openrider::sdk::SeriesKind::Speed));
    ATF_REQUIRE(app::HasLogScale(openrider::sdk::SeriesKind::VerticalSpeed));

    // 720 m/h is 12 m/min and 0.2 m/s: the same position.
    spec.kind = openrider::sdk::SeriesKind::VerticalSpeed;
    const double position = app::LogScalePosition(720.0, app::LogScaleStart(spec));
    spec.vspeed_unit = openrider::sdk::VSpeedUnit::MetresPerMinute;
    ATF_REQUIRE(std::fabs(app::LogScalePosition(12.0, app::LogScaleStart(spec)) - position) < 1e-9);
    spec.vspeed_unit = openrider::sdk::VSpeedUnit::MetresPerSecond;
    ATF_REQUIRE(std::fabs(app::LogScalePosition(0.2, app::LogScaleStart(spec)) - position) < 1e-9);

    ATF_REQUIRE_EQ(app::LogScalePosition(0.0, 100.0), 0.0);
    ATF_REQUIRE(std::fabs(app::LogScalePosition(-500.0, 100.0) + app::LogScalePosition(500.0, 100.0)) < 1e-9);
    ATF_REQUIRE(std::fabs(app::LogScaleValue(app::LogScalePosition(-3200.0, 100.0), 100.0) + 3200.0) < 1e-6);

    // A ski tour: up at 600 m/h, down at 4000 m/h.
    auto same = [](const std::vector<double> &ticks, const std::vector<double> &expected) {
        bool equal = ticks.size() == expected.size();
        for (size_t i = 0; equal && i < ticks.size(); ++i)
            equal = std::fabs(ticks[i] - expected[i]) < 1e-9 * std::max(1.0, std::fabs(expected[i]));
        return equal;
    };
    ATF_REQUIRE(same(app::LogScaleTicks(-4000.0, 600.0, 100.0, 0.05), {-2000, -1000, -500, -200, -100, 0, 100, 200, 500}));
    ATF_REQUIRE(same(app::LogScaleTicks(-4000.0, 600.0, 100.0, 0.2), {-1000, -200, 0, 500}));  // a low graph
    ATF_REQUIRE(same(app::LogScaleTicks(0.0, 60.0, 1.0, 0.05), {0, 1, 2, 5, 10, 20, 50}));
    ATF_REQUIRE(app::LogScaleTicks(3.0, 3.0, 1.0, 0.05).empty());
}

// The comparison's group: the last (every outing) when it opens; choosing
// another lists and shows only its outings' runs, and keeps them shown
// when the runs are rebuilt; runs outside it cannot be shown.
ATF_TEST_CASE_WITHOUT_HEAD(comparison_groups);
ATF_TEST_CASE_BODY(comparison_groups)
{
    app::AppModel m;
    for (const char *id : {"a", "b", "c"}) {
        core::Outing outing;
        std::snprintf(outing.raw.id, sizeof outing.raw.id, "%s", id);
        m.outings.push_back(outing);
    }
    m.comparison.open = true;
    m.comparison.generation = 1;
    m.comparison.runs_version = 1;
    for (size_t o = 0; o < 3; ++o) {
        app::ComparedRun run;
        run.outing = o;
        m.comparison.runs.push_back(run);
    }
    m.comparison.groups = {{{0, 1}, 200.0, {"a", "b"}}, {{0}, 100.0, {"a", "b", "c"}}};
    app::ComparisonViewController c;
    c.Tick(m);
    ATF_REQUIRE_EQ(c.ViewModel().group, 1u);
    ATF_REQUIRE(c.ViewModel().listed == (std::vector<bool>{true, true, true}));
    ATF_REQUIRE(c.ViewModel().shown == (std::vector<bool>{true, true, true}));

    c.Handle(Intent(app::IntentKind::SelectComparisonGroup, 0), m);
    ATF_REQUIRE_EQ(c.ViewModel().group, 0u);
    ATF_REQUIRE(c.ViewModel().listed == (std::vector<bool>{true, true, false}));
    ATF_REQUIRE(c.ViewModel().shown == (std::vector<bool>{true, true, false}));
    c.Handle(Intent(app::IntentKind::ToggleComparedRun, 2), m);
    c.Handle(Intent(app::IntentKind::ShowAllComparedRuns, 1), m);
    ATF_REQUIRE(c.ViewModel().shown == (std::vector<bool>{true, true, false}));
    c.Handle(Intent(app::IntentKind::SelectComparisonGroup, 5), m);  // no such group
    ATF_REQUIRE_EQ(c.ViewModel().group, 0u);

    // Runs rebuilt (whole outings): same group.
    ++m.comparison.runs_version;
    c.Tick(m);
    ATF_REQUIRE_EQ(c.ViewModel().group, 0u);
    ATF_REQUIRE(c.ViewModel().shown == (std::vector<bool>{true, true, false}));
    // Another comparison: every outing again.
    ++m.comparison.generation;
    ++m.comparison.runs_version;
    c.Tick(m);
    ATF_REQUIRE_EQ(c.ViewModel().group, 1u);
}

ATF_INIT_TEST_CASES(tcs)
{
    ATF_ADD_TEST_CASE(tcs, main_layout);
    ATF_ADD_TEST_CASE(tcs, list_sorting);
    ATF_ADD_TEST_CASE(tcs, graph_stack_keeps_one);
    ATF_ADD_TEST_CASE(tcs, hover_finds_the_point);
    ATF_ADD_TEST_CASE(tcs, log_scale);
    ATF_ADD_TEST_CASE(tcs, comparison_groups);
}
