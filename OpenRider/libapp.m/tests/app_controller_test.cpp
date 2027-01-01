// AppController with fake input and filter plugins: the model only changes
// through intents and ticks.

#include <atf-c++.hpp>

#include "app/dispatch.h"
#include "app/graphs.h"
#include "testing/temp_dir.h"

#include <openrider/sdk/route_ranges.h>
#include <openrider/sdk/segment_exchange.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <thread>

namespace {

// Three outings, 100 points each (1 s apart, 2 m/s north).
int FakeList(void *, or_outing_cb cb, void *user, char *, size_t)
{
    for (size_t i = 0; i < 3; ++i) {
        or_outing o{};
        std::snprintf(o.id, sizeof o.id, "id%zu", i);
        std::snprintf(o.name, sizeof o.name, "Outing %zu", i);
        std::snprintf(o.start_local, sizeof o.start_local, "2026-0%zu-10 10:00:00", i + 1);
        std::snprintf(o.fit_sport, sizeof o.fit_sport, i == 2 ? "cycling" : "running");
        cb(user, &o, i, 3);
    }
    return 0;
}

int FakePoints(void *, const char *, or_point_cb cb, void *user, char *, size_t)
{
    for (int i = 0; i < 100; ++i) {
        or_point p{};
        p.t_s = i;
        p.lat = 45.9 + i * 2.0 * 9e-6;
        p.lon = 6.6;
        p.alt_m = 1000.0 + i;
        p.speed_ms = 2.0;
        cb(user, &p);
    }
    return 0;
}

const or_input_vtable kInput = {sizeof(or_input_vtable), nullptr, nullptr, FakeList, FakePoints};

// Keeps every other point.
int HalfFilter(const or_point *, size_t n, const double *, unsigned char *keep, char *, size_t)
{
    for (size_t i = 0; i < n; ++i)
        keep[i] = i % 2 == 0 || i + 1 == n;
    return 0;
}
const or_filter_param kParams[] = {{"k", "K", 1.0, 0.0, 2.0}};
const or_filter_vtable kHalf = {sizeof(or_filter_vtable), OR_FILTER_TRACK, "half", "Half", 1, kParams, HalfFilter};

// Segments plugin: one shared segment along the first track, followed by
// every track.
std::atomic<int> g_segment_builds{0};  // builds run by FakeSegments

int FakeSegments(const or_segment_track *tracks, size_t count, const double *, or_segment_cancel_cb, void *,
                 or_segment_network **out, char *, size_t)
{
    ++g_segment_builds;
    const std::vector<openrider::sdk::RecordedTrack> input = openrider::sdk::ImportTracks(tracks, count);
    openrider::sdk::SegmentNetwork network;
    const std::vector<or_point> &first = input[0].points;
    network.nodes = {{0, first.front().lon, first.front().lat}, {1, first.back().lon, first.back().lat}};
    openrider::sdk::NetworkSegment segment;
    segment.from = 0;
    segment.to = 1;
    for (const or_point &p : first) {
        segment.lon.push_back(p.lon);
        segment.lat.push_back(p.lat);
    }
    for (const openrider::sdk::RecordedTrack &track : input) {
        segment.route_ids.push_back(track.id);
        network.routes.push_back({track.id, {{0, true}}});
    }
    network.segments.push_back(segment);
    openrider::sdk::AssignStepRanges(network, input);
    *out = openrider::sdk::ExportNetwork(network, input);
    return 0;
}
void FreeSegments(or_segment_network *network) { openrider::sdk::FreeExportedNetwork(network); }
const or_filter_param kSegmentParams[] = {{"width", "Width", 8.0, 1.0, 50.0}};
const or_segments_vtable kSegments = {sizeof(or_segments_vtable), "fake", "Fake", 1, kSegmentParams, FakeSegments, FreeSegments};

// A GPX folder of one outing, on the fake points, whose type is to be
// confirmed.
int FakeGpxList(void *, or_outing_cb cb, void *user, char *, size_t)
{
    or_outing o{};
    std::snprintf(o.id, sizeof o.id, "gpx:x");
    std::snprintf(o.name, sizeof o.name, "Walk");
    std::snprintf(o.start_local, sizeof o.start_local, "2026-07-01 08:00:00");
    std::snprintf(o.source_type, sizeof o.source_type, "hike");
    cb(user, &o, 0, 1);
    return 0;
}
const or_input_vtable kGpx = {sizeof(or_input_vtable), nullptr, nullptr, FakeGpxList, FakePoints};

// A folder source: one outing per file, the file holding its start time
// ("YYYY-MM-DD HH:MM:SS"); the handle is the folder's path.
int FolderList(void *handle, or_outing_cb cb, void *user, char *, size_t)
{
    const std::string dir = *static_cast<const std::string *>(handle);
    std::vector<std::string> names;
    for (const auto &entry : std::filesystem::directory_iterator(dir))
        names.push_back(entry.path().filename().string());
    std::sort(names.begin(), names.end());
    for (size_t i = 0; i < names.size(); ++i) {
        std::ifstream in(dir + "/" + names[i]);
        std::string start;
        std::getline(in, start);
        or_outing o{};
        std::snprintf(o.id, sizeof o.id, "f:%s", names[i].c_str());
        std::snprintf(o.name, sizeof o.name, "%s", names[i].c_str());
        std::snprintf(o.start_local, sizeof o.start_local, "%s", start.c_str());
        std::snprintf(o.source_type, sizeof o.source_type, "hike");
        cb(user, &o, i, names.size());
    }
    return 0;
}
const or_input_vtable kFolder = {sizeof(or_input_vtable), nullptr, nullptr, FolderList, FakePoints};

struct Fixture {
    app::AppModel model;
    app::AppController app{model};
    app::MainViewController main;
    app::ListViewController list;
    app::MapViewController map;
    app::OutingViewController outing;
    app::ComparisonViewController comparison;
    app::Controllers c{model, app, main, list, map, outing, comparison};
    app::Intents intents;

    // `types_file` given: a GPX source too, the settled types kept there.
    // `folder` given: a folder source taking imports instead.
    std::string folder;
    explicit Fixture(const std::string &types_file = "", const std::string &import_folder = "") : folder(import_folder)
    {
        app.AddInput(&kInput, nullptr, "fake", "garmin_connect");
        if (!types_file.empty())
            app.SetOutingTypesFile(types_file);
        if (!folder.empty())
            app.AddInput(&kFolder, &folder, "folder", "gpx", true, folder);
        else if (!types_file.empty())
            app.AddInput(&kGpx, nullptr, "gpx", "gpx", true);
        app.AddFilter(&kHalf);
        app.AddSegmentMethod(&kSegments);
        app.Start();
        const size_t expected = types_file.empty() || !import_folder.empty() ? 3 : 4;
        for (int i = 0; i < 500 && (model.outings.size() < expected || model.scanning || model.tracks_loading ||
                                    model.tracks.size() < expected);
             ++i) {
            app::Step(c, intents);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
    }
    void Send(app::Intent in)
    {
        intents.Push(std::move(in));
        app::Dispatch(c, intents);
    }
    void Send(app::IntentKind k, int i = 0, int j = 0, double x = 0.0)
    {
        intents.Push(k, i, j, x);
        app::Dispatch(c, intents);
    }
};

} // namespace

ATF_TEST_CASE_WITHOUT_HEAD(scan_and_overview_fill_the_model);
ATF_TEST_CASE_BODY(scan_and_overview_fill_the_model)
{
    Fixture f;
    ATF_REQUIRE_EQ(f.model.outings.size(), 3u);
    ATF_REQUIRE_EQ(f.model.tracks.size(), 3u);
    ATF_REQUIRE_EQ(f.model.status, "3 outings, 3 tracks");
    ATF_REQUIRE_EQ(f.model.selected, -1);
}

ATF_TEST_CASE_WITHOUT_HEAD(selecting_loads_points_and_stats);
ATF_TEST_CASE_BODY(selecting_loads_points_and_stats)
{
    Fixture f;
    f.Send(app::IntentKind::SelectOuting, 1);
    ATF_REQUIRE_EQ(f.model.selected, 1);
    ATF_REQUIRE_EQ(f.model.points_id, "id1");
    ATF_REQUIRE_EQ(f.model.points.size(), 100u);
    ATF_REQUIRE(std::fabs(f.model.computed.distance_m - 198.0) < 2.0);
    f.Send(app::IntentKind::SelectOuting, -1);
    ATF_REQUIRE_EQ(f.model.selected, -1);
}

ATF_TEST_CASE_WITHOUT_HEAD(filters_are_non_destructive);
ATF_TEST_CASE_BODY(filters_are_non_destructive)
{
    Fixture f;
    f.Send(app::IntentKind::SelectOuting, 0);
    f.Send(app::IntentKind::ToggleFilter, 0, 1);
    ATF_REQUIRE_EQ(f.model.points.size(), 51u);
    ATF_REQUIRE_EQ(f.model.raw_points.size(), 100u);  // the original stays
    f.Send(app::IntentKind::ToggleFilter, 0, 0);
    ATF_REQUIRE_EQ(f.model.points.size(), 100u);
    f.Send(app::IntentKind::SetFilterParam, 0, 0, 1.5);
    ATF_REQUIRE_EQ(f.model.filters[0].values[0], 1.5);
    f.Send(app::IntentKind::ResetFilterParams, 0);
    ATF_REQUIRE_EQ(f.model.filters[0].values[0], 1.0);
}

// Toggling a filter loads the overview tracks again, through the filter.
ATF_TEST_CASE_WITHOUT_HEAD(filters_reload_the_overview);
ATF_TEST_CASE_BODY(filters_reload_the_overview)
{
    Fixture f;
    f.Send(app::IntentKind::ToggleFilter, 0, 1);
    ATF_REQUIRE(f.model.tracks.size() < 3u);  // cleared, reloading
    for (int i = 0; i < 500 && (f.model.tracks_loading || f.model.tracks.size() < 3); ++i) {
        app::Step(f.c, f.intents);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    ATF_REQUIRE_EQ(f.model.tracks.size(), 3u);
}

ATF_TEST_CASE_WITHOUT_HEAD(query_drives_list_and_map_filters);
ATF_TEST_CASE_BODY(query_drives_list_and_map_filters)
{
    Fixture f;
    app::Intent type{app::IntentKind::SetTypeFilter};
    type.text = "cycling/generic";
    f.Send(type);
    ATF_REQUIRE_EQ(core::SelectOutings(f.model.outings, f.model.ListFilter(), core::SortKey::Date, true).size(), 1u);
    app::Intent vis{app::IntentKind::SetVisibleIds};
    vis.ids = {"id0"};
    f.Send(vis);
    f.Send(app::IntentKind::SelectOuting, 2);
    f.Send(app::IntentKind::SetOnlyVisible, 1);
    ATF_REQUIRE_EQ(f.model.selected, -1);  // back to the overview
    ATF_REQUIRE_EQ(core::SelectOutings(f.model.outings, f.model.ListFilter(), core::SortKey::Date, true).size(), 0u);
    ATF_REQUIRE_EQ(core::SelectOutings(f.model.outings, f.model.MapFilter(), core::SortKey::Date, true).size(), 1u);
}

ATF_TEST_CASE_WITHOUT_HEAD(errors_queue_and_quit);
ATF_TEST_CASE_BODY(errors_queue_and_quit)
{
    Fixture f;
    app::Intent e{app::IntentKind::ReportError};
    e.text = "boom";
    f.Send(e);
    ATF_REQUIRE_EQ(f.model.errors.size(), 1u);
    f.Send(app::IntentKind::DismissError);
    ATF_REQUIRE(f.model.errors.empty());
    f.Send(app::IntentKind::Quit);
    ATF_REQUIRE(f.model.quit);
}

// The two running outings follow the same line: one running network with a
// shared segment; the lone cycling outing makes no network.
ATF_TEST_CASE_WITHOUT_HEAD(segments_follow_the_overview);
ATF_TEST_CASE_BODY(segments_follow_the_overview)
{
    Fixture f;
    f.Send(app::IntentKind::SetShowSegments, 1);
    ATF_REQUIRE(f.model.show_segments);
    for (int i = 0; i < 500 && (f.model.segments_building || f.model.segment_groups.empty()); ++i) {
        app::Step(f.c, f.intents);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    ATF_REQUIRE_EQ(f.model.segment_groups.size(), 1u);
    ATF_REQUIRE_EQ(f.model.segment_groups[0].sport, "running");
    bool shared = false;
    for (const openrider::sdk::NetworkSegment &segment : f.model.segment_groups[0].network.segments)
        shared = shared || segment.route_ids.size() == 2;
    ATF_REQUIRE(shared);

    // Parameters of the method: clamped to their declared range.
    f.Send(app::IntentKind::SetSegmentParam, 0, 0, 100.0);
    ATF_REQUIRE_EQ(f.model.segment_methods[0].values[0], 50.0);

    // Restricting the overview to cycling leaves no group of two.
    app::Intent type{app::IntentKind::SetTypeFilter};
    type.text = f.model.outings[2].type.Key();
    f.Send(type);
    for (int i = 0; i < 500 && (f.model.segments_building || !f.model.segment_groups.empty()); ++i) {
        app::Step(f.c, f.intents);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    ATF_REQUIRE(f.model.segment_groups.empty());
}

// Double-clicking a segment compares the outings along it: one passage
// per running outing (the fake segment follows the shared line), newest
// first, all shown; the panel's own intents change only its view model.
ATF_TEST_CASE_WITHOUT_HEAD(segment_comparison);
ATF_TEST_CASE_BODY(segment_comparison)
{
    Fixture f;
    f.Send(app::IntentKind::SetShowSegments, 1);
    for (int i = 0; i < 500 && (f.model.segments_building || f.model.segment_groups.empty()); ++i) {
        app::Step(f.c, f.intents);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    f.Send(app::IntentKind::OpenSegmentComparison, 0, 0);
    app::Step(f.c, f.intents);
    ATF_REQUIRE(f.model.comparison.open);
    ATF_REQUIRE_EQ(f.model.comparison.runs.size(), 2u);
    ATF_REQUIRE_EQ(f.model.outings[f.model.comparison.runs[0].outing].raw.id, std::string("id1"));  // newest first
    ATF_REQUIRE_EQ(f.model.comparison.runs[0].points.front().t_s, 0.0);  // time from the entry
    ATF_REQUIRE_EQ(f.model.comparison.runs[0].duration_s, 99.0);  // the step's range: the whole outing
    ATF_REQUIRE_EQ(f.comparison.ViewModel().shown.size(), 2u);
    ATF_REQUIRE(f.comparison.ViewModel().shown[1]);

    f.Send(app::IntentKind::ToggleComparedRun, 1);
    ATF_REQUIRE(!f.comparison.ViewModel().shown[1]);
    f.Send(app::IntentKind::AddComparisonGraph);
    ATF_REQUIRE_EQ(f.comparison.ViewModel().graphs.size(), 2u);
    ATF_REQUIRE_EQ(f.outing.ViewModel().graphs.size(), 1u);  // the outing panel's own graphs are untouched

    // Pointing at the graphs: the cursor's position, and each passage's
    // point there (100 m along the segment).
    f.Send(app::IntentKind::ComparisonHover, 0, 0, 0.1);
    ATF_REQUIRE(f.comparison.ViewModel().hovering);
    const app::ComparedRun &run = f.model.comparison.runs[0];
    const size_t point = app::PassagePointAt(run, openrider::sdk::XAxis::Distance, 0.1);
    ATF_REQUIRE(std::fabs(run.along_m[point] - 100.0) < 10.0);
    ATF_REQUIRE(std::fabs(app::PassageX(run, openrider::sdk::XAxis::Time, point) - run.points[point].t_s / 60.0) < 1e-9);
    f.Send(app::IntentKind::ComparisonHoverEnd);
    ATF_REQUIRE(!f.comparison.ViewModel().hovering);

    // Its group: both running outings, sharing the one segment.
    ATF_REQUIRE_EQ(f.model.comparison.groups.size(), 1u);
    ATF_REQUIRE_EQ(f.model.comparison.groups[0].route_ids.size(), 2u);
    ATF_REQUIRE_EQ(f.comparison.ViewModel().group, 0u);

    // Whole outings: one run per outing, every point, from the start; the
    // selection follows, and the map refits to them.
    const unsigned runs_version = f.model.comparison.runs_version;
    f.Send(app::IntentKind::SetComparisonWhole, 1);
    app::Step(f.c, f.intents);
    ATF_REQUIRE(f.model.comparison.whole);
    ATF_REQUIRE(f.model.comparison.runs_version != runs_version);
    ATF_REQUIRE_EQ(f.model.comparison.runs.size(), 2u);
    ATF_REQUIRE_EQ(f.model.comparison.runs[0].points.size(), 100u);
    ATF_REQUIRE_EQ(f.model.comparison.runs[0].duration_s, 99.0);
    ATF_REQUIRE_EQ(f.model.comparison.runs[0].along_m.size(), 100u);
    const double along = f.model.comparison.runs[0].along_m[50], dist = f.model.comparison.runs[0].points[50].dist_m;
    ATF_REQUIRE(along == dist || (std::isnan(along) && std::isnan(dist)));  // the distance from the start
    ATF_REQUIRE(f.comparison.ViewModel().shown == (std::vector<bool>{true, true}));
    f.Send(app::IntentKind::SetComparisonWhole, 0);
    ATF_REQUIRE(!f.model.comparison.whole);
    ATF_REQUIRE_EQ(f.model.comparison.runs.size(), 2u);

    f.Send(app::IntentKind::CloseSegmentComparison);
    ATF_REQUIRE(!f.model.comparison.open);
}

// A parameter change, however small, rebuilds the networks.
ATF_TEST_CASE_WITHOUT_HEAD(small_parameter_change_rebuilds);
ATF_TEST_CASE_BODY(small_parameter_change_rebuilds)
{
    Fixture f;
    auto settle = [&] {
        for (int i = 0; i < 500 && (f.model.segments_building || f.model.segment_groups.empty()); ++i) {
            app::Step(f.c, f.intents);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
    };
    f.Send(app::IntentKind::SetShowSegments, 1);
    settle();
    const int builds = g_segment_builds.load();
    ATF_REQUIRE(builds > 0);
    f.Send(app::IntentKind::SetSegmentParam, 0, 0, 8.0000001);  // to_string(double) keeps 6 decimals
    app::Step(f.c, f.intents);
    settle();
    ATF_REQUIRE(g_segment_builds.load() > builds);
}

// A GPX outing comes unconfirmed; its type is changed, then confirmed and
// remembered: the next start finds it settled.
ATF_TEST_CASE_WITHOUT_HEAD(gpx_types_confirmed_and_remembered);
ATF_TEST_CASE_BODY(gpx_types_confirmed_and_remembered)
{
    const std::string file = testing::TempDir("types") + "/outing_types.json";
    {
        Fixture f(file);
        ATF_REQUIRE_EQ(f.model.outings.size(), 4u);
        const size_t gpx = 3;
        ATF_REQUIRE_EQ(std::string(f.model.outings[gpx].raw.id), "gpx:x");
        ATF_REQUIRE(!f.model.outings[gpx].confirmed);
        ATF_REQUIRE(f.model.outings[0].confirmed);
        app::Intent set{app::IntentKind::SetOutingType};
        set.i = static_cast<int>(gpx);
        set.text = "walking/generic";
        f.Send(set);
        ATF_REQUIRE_EQ(f.model.outings[gpx].type.Key(), "walking/generic");
        ATF_REQUIRE(!f.model.outings[gpx].confirmed);  // still to be confirmed
        f.Send(app::IntentKind::ConfirmOutingTypes);
        ATF_REQUIRE(f.model.outings[gpx].confirmed);
    }
    Fixture again(file);
    ATF_REQUIRE(again.model.outings[3].confirmed);
    ATF_REQUIRE_EQ(again.model.outings[3].type.Key(), "walking/generic");
}

// Files imported one after the other: copied into the folder and read back;
// kept with the type chosen, refused when the library has the outing
// already, dropped on cancel.
ATF_TEST_CASE_WITHOUT_HEAD(files_imported_one_by_one);
ATF_TEST_CASE_BODY(files_imported_one_by_one)
{
    const std::string root = testing::TempDir("import"), folder = root + "/gpx", outside = root + "/chosen";
    std::filesystem::create_directories(folder);
    std::filesystem::create_directories(outside);
    std::ofstream(outside + "/a.gpx") << "2026-08-01 07:00:00\n";
    std::ofstream(outside + "/b.gpx") << "2026-01-10 10:00:20\n";  // the first fake outing again
    std::ofstream(outside + "/c.gpx") << "2026-08-02 07:00:00\n";
    Fixture f(root + "/types.json", folder);
    ATF_REQUIRE_EQ(f.model.outings.size(), 3u);
    ATF_REQUIRE(f.model.can_import);
    app::Intent import{app::IntentKind::ImportFiles};
    import.ids = {outside + "/a.gpx", outside + "/b.gpx", outside + "/c.gpx"};
    f.Send(import);
    ATF_REQUIRE_EQ(f.model.importing, 3);  // a, asked about
    ATF_REQUIRE_EQ(std::string(f.model.outings[3].raw.id), "f:a.gpx");
    ATF_REQUIRE(std::filesystem::exists(folder + "/a.gpx"));
    app::Intent set{app::IntentKind::SetOutingType};
    set.i = 3;
    set.text = "walking/generic";
    f.Send(set);
    f.Send(app::IntentKind::ImportAccept);
    // b is the library's first outing again: refused; c is asked about.
    ATF_REQUIRE_EQ(f.model.errors.size(), 1u);
    ATF_REQUIRE(f.model.errors[0].find("already") != std::string::npos);
    ATF_REQUIRE(!std::filesystem::exists(folder + "/b.gpx"));
    ATF_REQUIRE_EQ(f.model.importing, 4);
    ATF_REQUIRE_EQ(std::string(f.model.outings[4].raw.id), "f:c.gpx");
    f.Send(app::IntentKind::ImportCancel);
    ATF_REQUIRE_EQ(f.model.importing, -1);
    ATF_REQUIRE_EQ(f.model.outings.size(), 4u);  // a kept, c dropped
    ATF_REQUIRE(!std::filesystem::exists(folder + "/c.gpx"));
    ATF_REQUIRE(f.model.outings[3].confirmed);
    ATF_REQUIRE_EQ(f.model.outings[3].type.Key(), "walking/generic");
    std::ifstream types(root + "/types.json");
    std::stringstream saved;
    saved << types.rdbuf();
    ATF_REQUIRE(saved.str().find("f:a.gpx") != std::string::npos);
}

// Edits kept by a source, as a provider plugin would: by outing id, and key.
std::map<std::string, std::string> g_edits;
int KeepEdit(void *, const char *id, const char *key, const char *value, char *, size_t)
{
    g_edits[std::string(id) + " " + key] = value;
    return 0;
}
int GiveEdits(void *, or_attribute_cb cb, void *user, char *, size_t)
{
    for (const auto &[name, value] : g_edits) {
        const size_t space = name.find(' ');
        cb(user, name.substr(0, space).c_str(), name.substr(space + 1).c_str(), value.c_str());
    }
    return 0;
}
const or_input_vtable kProvider = {sizeof(or_input_vtable), nullptr, nullptr, FakeList, FakePoints, GiveEdits, KeepEdit, nullptr};

// A source keeping edits: the types file is read once, for the types settled
// before, and written no more.
ATF_TEST_CASE_WITHOUT_HEAD(types_kept_by_the_provider);
ATF_TEST_CASE_BODY(types_kept_by_the_provider)
{
    g_edits.clear();
    const std::string file = testing::TempDir("types") + "/outing_types.json";
    std::ofstream(file) << "{\"id1\":{\"sport\":\"hiking\",\"sub_sport\":\"generic\"}}";
    const auto size = std::filesystem::file_size(file);
    core::InputSet::Source source;
    source.vtable = &kProvider;
    source.name = "provider";
    source.store = "kept in g_edits";
    auto run = [&](app::AppModel &model, app::AppController &app) {
        app.AddInput(source);
        app.SetOutingTypesFile(file);
        app.Start();
        app::Intents out;
        for (int i = 0; i < 500 && (model.outings.size() < 3 || model.scanning); ++i) {
            app.Tick(out);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        ATF_REQUIRE_EQ(model.outings.size(), 3u);
    };
    {
        app::AppModel model;
        app::AppController app(model);
        run(model, app);
        ATF_REQUIRE_EQ(model.outings[1].type.Key(), "hiking/generic");
        ATF_REQUIRE_EQ(g_edits["id1 type"], "hiking/generic");  // taken over
        app::Intent set{app::IntentKind::SetOutingType};
        set.i = 0;
        set.text = "walking/generic";
        app::Intents out;
        app.Handle(set, out);
        ATF_REQUIRE_EQ(g_edits["id0 type"], "walking/generic");
        set.i = 1;  // the edit now wins over the file
        set.text = "cycling/generic";
        app.Handle(set, out);
        ATF_REQUIRE(model.errors.empty());
    }
    app::AppModel model;
    app::AppController app(model);
    run(model, app);
    ATF_REQUIRE_EQ(model.outings[0].type.Key(), "walking/generic");
    ATF_REQUIRE_EQ(model.outings[1].type.Key(), "cycling/generic");
    ATF_REQUIRE_EQ(std::filesystem::file_size(file), size);
}

ATF_INIT_TEST_CASES(tcs)
{
    ATF_ADD_TEST_CASE(tcs, types_kept_by_the_provider);
    ATF_ADD_TEST_CASE(tcs, segment_comparison);
    ATF_ADD_TEST_CASE(tcs, small_parameter_change_rebuilds);
    ATF_ADD_TEST_CASE(tcs, segments_follow_the_overview);
    ATF_ADD_TEST_CASE(tcs, scan_and_overview_fill_the_model);
    ATF_ADD_TEST_CASE(tcs, selecting_loads_points_and_stats);
    ATF_ADD_TEST_CASE(tcs, filters_are_non_destructive);
    ATF_ADD_TEST_CASE(tcs, filters_reload_the_overview);
    ATF_ADD_TEST_CASE(tcs, gpx_types_confirmed_and_remembered);
    ATF_ADD_TEST_CASE(tcs, files_imported_one_by_one);
    ATF_ADD_TEST_CASE(tcs, query_drives_list_and_map_filters);
    ATF_ADD_TEST_CASE(tcs, errors_queue_and_quit);
}
