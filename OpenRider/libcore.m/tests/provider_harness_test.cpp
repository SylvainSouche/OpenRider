// The provider harness end to end: a provider plugin with a cloud behind it
// (fake_provider.h), through InputSet, Library and the combined table.

#include <atf-c++.hpp>

#include "core/accounts.h"
#include "core/library.h"
#include "fake_provider.h"
#include "testing/temp_dir.h"

#include <cstddef>
#include <string>
#include <vector>

namespace {

using Lines = std::vector<std::string>;

// The application's side: accounts opened, scanned into one table.
struct App {
    core::InputSet inputs;
    core::TypeCatalog catalog;
    core::OutingIndex index;
    std::string root;
    std::vector<core::Outing> outings;
    std::string error;

    explicit App(const std::string &folder) : root(folder)
    {
        catalog.LoadSource("fake", "{\"hike\":{\"sport\":\"hiking\",\"sub_sport\":\"generic\"},"
                                   "\"run\":{\"sport\":\"running\",\"sub_sport\":\"generic\"}}");
        ATF_REQUIRE_EQ(index.Open(root + "/library.sqlite").error, "");
    }
    ~App() { inputs.CloseAll(); }

    void Add(const std::string &account, const std::string &person)
    {
        core::Account a{"fake", account, person, "{\"user\":\"" + account + "\"}"};
        core::InputSet::Source source;
        source.vtable = &fake::kVtable;
        source.name = source.types = "fake";
        source.account = account;
        source.person = person;
        source.store = core::AccountStore(root, a);
        char err[256] = "";
        source.handle = fake::Open(core::WithMember(a.config, "store", source.store).c_str(), err, sizeof err);
        ATF_REQUIRE_EQ(std::string(err), "");
        inputs.Add(source);
    }

    // The outings shown after a scan, "id sport".
    Lines Scan()
    {
        core::Library library;
        library.StartScan(&inputs, &catalog, &index);
        library.Wait();
        outings.clear();
        error = library.Take(outings);
        Lines out;
        for (const core::Outing &o : outings)
            out.push_back(std::string(o.raw.id) + " " + o.type.sport);
        return out;
    }
    std::string Sync(size_t source = 0) { return inputs.Sync(source, {}).error; }
};

fake::Cloud &ThreeWorkouts(const std::string &user)
{
    fake::Cloud &cloud = fake::Clouds()[user];
    cloud = {};
    cloud.workouts["a"] = {"2026-05-01 08:00:00", "hike", 9000.0};
    cloud.workouts["b"] = {"2026-05-02 08:00:00", "run", 10000.0};
    cloud.workouts["c"] = {"2026-05-03 08:00:00", "run", 11000.0};
    return cloud;
}

} // namespace

ATF_TEST_CASE_WITHOUT_HEAD(replicates_then_serves);
ATF_TEST_CASE_BODY(replicates_then_serves)
{
    fake::Cloud &cloud = ThreeWorkouts("main");
    App app(testing::TempDir("harness"));
    app.Add("main", "me");
    ATF_REQUIRE(app.inputs.CanSync(0));
    ATF_REQUIRE(app.Scan().empty());  // nothing replicated yet
    ATF_REQUIRE_EQ(app.Sync(), "");
    ATF_REQUIRE(app.Scan() == (Lines{"a hiking", "b running", "c running"}));
    ATF_REQUIRE_EQ(cloud.downloads, 3);
    // Only what changed is downloaded again.
    cloud.workouts["b"].activity = "hike";
    cloud.workouts["b"].revision = 2;
    ATF_REQUIRE_EQ(app.Sync(), "");
    ATF_REQUIRE_EQ(cloud.downloads, 4);
    ATF_REQUIRE(app.Scan() == (Lines{"a hiking", "b hiking", "c running"}));
    // The cloud out of reach, everything is still served.
    cloud.workouts.clear();
    std::vector<or_point> points;
    ATF_REQUIRE(app.inputs.LoadPoints("c", points).Ok());
    ATF_REQUIRE_EQ(points.size(), 1u);
    ATF_REQUIRE_EQ(points[0].dist_m, 11000.0);
}

ATF_TEST_CASE_WITHOUT_HEAD(edits_survive_a_sync_and_a_restart);
ATF_TEST_CASE_BODY(edits_survive_a_sync_and_a_restart)
{
    fake::Cloud &cloud = ThreeWorkouts("main");
    const std::string root = testing::TempDir("harness");
    {
        App app(root);
        app.Add("main", "me");
        ATF_REQUIRE_EQ(app.Sync(), "");
        app.Scan();
        ATF_REQUIRE(app.inputs.CanEdit(0));
        ATF_REQUIRE_EQ(app.inputs.SetEdit("a", OR_ATTRIBUTE_TYPE, "walking/generic").error, "");
        ATF_REQUIRE_EQ(app.inputs.SetEdit("b", OR_ATTRIBUTE_HIDDEN, "1").error, "");
    }
    cloud.workouts["a"].activity = "run";  // changed there too: the user's edit wins
    cloud.workouts["a"].revision = 2;
    App app(root);
    app.Add("main", "me");
    ATF_REQUIRE_EQ(app.Sync(), "");
    ATF_REQUIRE(app.Scan() == (Lines{"a walking", "c running"}));  // b hidden
    ATF_REQUIRE(app.outings[0].type_edited);
    ATF_REQUIRE(app.inputs.SetEdit("b", OR_ATTRIBUTE_HIDDEN, nullptr).Ok());
    ATF_REQUIRE(app.Scan() == (Lines{"a walking", "b running", "c running"}));
}

ATF_TEST_CASE_WITHOUT_HEAD(deleted_in_the_cloud_is_kept);
ATF_TEST_CASE_BODY(deleted_in_the_cloud_is_kept)
{
    fake::Cloud &cloud = ThreeWorkouts("main");
    App app(testing::TempDir("harness"));
    app.Add("main", "me");
    ATF_REQUIRE_EQ(app.Sync(), "");
    cloud.workouts.erase("b");
    ATF_REQUIRE_EQ(app.Sync(), "");
    ATF_REQUIRE(app.Scan() == (Lines{"a hiking", "c running"}));
    const core::SourceScan scan = core::ScanSource(app.inputs, app.catalog, 0, {});
    ATF_REQUIRE_EQ(scan.withheld.size(), 1u);
    ATF_REQUIRE_EQ(std::string(scan.withheld[0].raw.id), "b");
    ATF_REQUIRE(!scan.withheld[0].removed.empty());
    std::vector<or_point> points;  // still there to be seen
    ATF_REQUIRE(app.inputs.LoadPoints("b", points).Ok());
}

ATF_TEST_CASE_WITHOUT_HEAD(a_failed_or_cancelled_sync_removes_nothing);
ATF_TEST_CASE_BODY(a_failed_or_cancelled_sync_removes_nothing)
{
    fake::Cloud &cloud = ThreeWorkouts("main");
    App app(testing::TempDir("harness"));
    app.Add("main", "me");
    ATF_REQUIRE_EQ(app.Sync(), "");
    cloud.workouts["0"] = {"2026-05-04 08:00:00", "run", 12000.0};
    cloud.fail_after = 0;
    ATF_REQUIRE_EQ(app.Sync(), "fake: network down");
    ATF_REQUIRE_EQ(app.Scan().size(), 3u);
    cloud.fail_after = -1;
    size_t told = 0;
    const auto cancelled = app.inputs.Sync(0, [&](size_t, size_t total, const std::string &) {
        ATF_REQUIRE_EQ(total, 4u);
        return ++told < 2;
    });
    ATF_REQUIRE_EQ(cancelled.error, "fake: cancelled");
    ATF_REQUIRE_EQ(app.Scan().size(), 4u);  // what was fetched before is kept
}

ATF_TEST_CASE_WITHOUT_HEAD(two_accounts);
ATF_TEST_CASE_BODY(two_accounts)
{
    // The same outing by two people; and ids that clash, for other outings.
    ThreeWorkouts("alice");
    fake::Cloud &bob = fake::Clouds()["bob"];
    bob = {};
    bob.workouts["a"] = {"2026-06-01 08:00:00", "hike", 5000.0};
    bob.workouts["z"] = {"2026-05-02 08:00:10", "run", 10050.0};
    for (const bool same_person : {false, true}) {
        App app(testing::TempDir("harness"));
        app.Add("alice", "Alice");
        app.Add("bob", same_person ? "Alice" : "Bob");
        ATF_REQUIRE_EQ(app.Sync(0), "");
        ATF_REQUIRE_EQ(app.Sync(1), "");
        const size_t shown = app.Scan().size();
        ATF_REQUIRE_EQ(app.error, "");
        // z is b again for one person, and an outing of their own for two.
        ATF_REQUIRE_EQ(shown, same_person ? 4u : 5u);
        const core::Outing &clash = app.outings.back();
        ATF_REQUIRE(std::string(clash.raw.id) != "a");
        ATF_REQUIRE_EQ(app.inputs.NativeId(clash.raw.id), "a");
        ATF_REQUIRE_EQ(app.inputs.SourceOf(clash.raw.id), 1u);
        std::vector<or_point> points;
        ATF_REQUIRE(app.inputs.LoadPoints(clash.raw.id, points).Ok());
        ATF_REQUIRE_EQ(points[0].dist_m, 5000.0);
        ATF_REQUIRE(app.inputs.LoadPoints("a", points).Ok());
        ATF_REQUIRE_EQ(points[0].dist_m, 9000.0);
        // An edit goes to its own account, and the ids stay the same.
        const std::string id = clash.raw.id;
        ATF_REQUIRE(app.inputs.SetEdit(id, OR_ATTRIBUTE_TYPE, "walking/generic").Ok());
        const Lines after = app.Scan();
        ATF_REQUIRE_EQ(after.front(), "a hiking");
        ATF_REQUIRE_EQ(after.back(), id + " walking");
    }
}

// Gone from one provider, an outing the other has too is shown from there;
// hidden by the user, it stays hidden.
ATF_TEST_CASE_WITHOUT_HEAD(duplicates_of_withheld_outings);
ATF_TEST_CASE_BODY(duplicates_of_withheld_outings)
{
    fake::Cloud &first = ThreeWorkouts("first");
    ThreeWorkouts("second");
    App app(testing::TempDir("harness"));
    app.Add("first", "me");
    app.Add("second", "me");
    ATF_REQUIRE_EQ(app.Sync(0), "");
    ATF_REQUIRE_EQ(app.Sync(1), "");
    ATF_REQUIRE_EQ(app.Scan().size(), 3u);
    ATF_REQUIRE(app.inputs.SetEdit("a", OR_ATTRIBUTE_HIDDEN, "1").Ok());
    first.workouts.erase("b");
    ATF_REQUIRE_EQ(app.Sync(0), "");
    ATF_REQUIRE_EQ(app.Scan().size(), 2u);
    ATF_REQUIRE_EQ(std::string(app.outings[0].raw.id), "c");
    ATF_REQUIRE_EQ(app.inputs.NativeId(app.outings[1].raw.id), "b");
    ATF_REQUIRE_EQ(app.outings[1].source, 1u);
}

// A plugin built for ABI 2.0 or 2.1: a shorter table, whose end is never read.
ATF_TEST_CASE_WITHOUT_HEAD(older_plugins_only_serve);
ATF_TEST_CASE_BODY(older_plugins_only_serve)
{
    or_input_vtable old = fake::kVtable;
    old.struct_size = offsetof(or_input_vtable, list_attributes);
    core::InputSet inputs;
    core::InputSet::Source source;
    source.vtable = &old;
    source.name = "old";
    source.store = "/nonexistent/x.sqlite";
    inputs.Add(source);
    ATF_REQUIRE(!inputs.CanEdit(0));
    ATF_REQUIRE(!inputs.CanSync(0));
    ATF_REQUIRE(inputs.Sync(0, {}).Ok());
    ATF_REQUIRE(inputs.Attributes(0).value.empty());
    ATF_REQUIRE(!inputs.SetEdit("x", OR_ATTRIBUTE_HIDDEN, "1").Ok());
}

ATF_INIT_TEST_CASES(tcs)
{
    ATF_ADD_TEST_CASE(tcs, replicates_then_serves);
    ATF_ADD_TEST_CASE(tcs, edits_survive_a_sync_and_a_restart);
    ATF_ADD_TEST_CASE(tcs, deleted_in_the_cloud_is_kept);
    ATF_ADD_TEST_CASE(tcs, a_failed_or_cancelled_sync_removes_nothing);
    ATF_ADD_TEST_CASE(tcs, two_accounts);
    ATF_ADD_TEST_CASE(tcs, duplicates_of_withheld_outings);
    ATF_ADD_TEST_CASE(tcs, older_plugins_only_serve);
}
