// Accounts in the application: opened from the user's list, synced at
// launch and on demand, the library following. Provider: fake_provider.h.

#include <atf-c++.hpp>

#include "../../libcore.m/tests/fake_provider.h"
#include "app/dispatch.h"
#include "core/account_file.h"
#include "testing/temp_dir.h"

#include <algorithm>
#include <chrono>
#include <string>
#include <thread>
#include <vector>

namespace {

core::Account Of(const std::string &user)
{
    core::Account account;
    account.provider = "fake";
    account.name = user;
    account.config = "{\"user\":\"" + user + "\"}";
    return account;
}

// The application on the user folder `support`.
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

    explicit Fixture(const std::string &support, const or_input_vtable *vtable = &fake::kVtable)
    {
        app.AddProvider("fake", vtable);
        app.OpenAccounts(support);
        app.Start();
    }
    ~Fixture()
    {
        app.Shutdown();
        app.CloseInputs();
    }
    // Frames, until nothing is going on for a while.
    void Settle()
    {
        for (int i = 0, quiet = 0; i < 2000 && quiet < 15; ++i) {
            app::Step(c, intents);
            quiet = model.syncing || model.scanning || model.tracks_loading ? 0 : quiet + 1;
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
    }
    void Send(app::Intent intent)
    {
        intents.Push(std::move(intent));
        Settle();
    }
    int Find(const std::string &id) const
    {
        for (size_t i = 0; i < model.outings.size(); ++i)
            if (id == model.outings[i].raw.id)
                return static_cast<int>(i);
        return -1;
    }
};

std::string UserFolder(const std::vector<core::Account> &accounts)
{
    const std::string support = testing::TempDir("accounts");
    ATF_REQUIRE(core::WriteAccountFile(support + "/accounts.json", core::AccountsJson(accounts)).Ok());
    return support;
}

fake::Cloud Two()
{
    fake::Cloud cloud;
    cloud.workouts["a"] = {"2026-05-01 08:00:00", "hike", 9000.0};
    cloud.workouts["b"] = {"2026-05-02 08:00:00", "run", 10000.0};
    return cloud;
}

} // namespace

ATF_TEST_CASE_WITHOUT_HEAD(synced_at_launch_then_on_demand);
ATF_TEST_CASE_BODY(synced_at_launch_then_on_demand)
{
    fake::Clouds()["ann"] = Two();
    Fixture f(UserFolder({Of("ann")}));
    f.Settle();
    ATF_REQUIRE_EQ(f.model.outings.size(), 2u);
    ATF_REQUIRE_EQ(f.model.tracks.size(), 2u);
    ATF_REQUIRE(f.model.accounts[0].sync.phase == core::SyncPhase::Done);
    app::Intent select{app::IntentKind::SelectOuting};
    select.i = f.Find("b");
    f.Send(select);
    // One more at the provider, before the others; one gone.
    fake::Clouds()["ann"].workouts["0"] = {"2026-04-01 08:00:00", "hike", 5000.0};
    fake::Clouds()["ann"].workouts.erase("a");
    const uint64_t version = f.model.outings_version;
    f.Settle();
    ATF_REQUIRE_EQ(f.model.outings_version, version);  // nothing by itself
    f.Send(app::Intent{app::IntentKind::SyncAccounts});
    ATF_REQUIRE_EQ(f.model.outings.size(), 2u);
    ATF_REQUIRE_EQ(f.Find("a"), -1);
    ATF_REQUIRE(f.Find("0") >= 0);
    ATF_REQUIRE_EQ(f.model.selected, f.Find("b"));  // the selection follows
    ATF_REQUIRE_EQ(f.model.tracks.size(), 2u);
    // Nothing new: nothing changes.
    const uint64_t before = f.model.outings_version;
    f.Send(app::Intent{app::IntentKind::SyncAccounts});
    ATF_REQUIRE_EQ(f.model.outings_version, before);
    ATF_REQUIRE(f.model.errors.empty());
}

ATF_TEST_CASE_WITHOUT_HEAD(a_failure_is_an_error_only_when_asked);
ATF_TEST_CASE_BODY(a_failure_is_an_error_only_when_asked)
{
    fake::Clouds()["down"] = Two();
    fake::Clouds()["down"].fail_after = 1;
    fake::Clouds()["up"] = Two();
    fake::Clouds()["up"].workouts["c"] = {"2026-06-01 08:00:00", "run", 7000.0};
    Fixture f(UserFolder({Of("down"), Of("up")}));
    f.Settle();
    ATF_REQUIRE(f.model.errors.empty());  // at launch, offline maybe
    ATF_REQUIRE_EQ(f.model.accounts[0].sync.error, "fake: network down");
    ATF_REQUIRE(f.Find("c") >= 0);
    fake::Clouds()["down"].fail_after = 0;
    f.Send(app::Intent{app::IntentKind::SyncAccounts});
    ATF_REQUIRE_EQ(f.model.errors.size(), 1u);
    ATF_REQUIRE_EQ(f.model.errors[0], "fake (down): fake: network down");
}

ATF_TEST_CASE_WITHOUT_HEAD(the_list_is_changed_by_the_user);
ATF_TEST_CASE_BODY(the_list_is_changed_by_the_user)
{
    fake::Clouds()["ann"] = Two();
    fake::Clouds()["bob"] = Two();
    fake::Clouds()["bob"].workouts["c"] = {"2026-06-01 08:00:00", "run", 7000.0};
    const std::string support = UserFolder({Of("ann")});
    Fixture f(support);
    f.Settle();
    app::Intent type{app::IntentKind::SetOutingType};
    type.i = f.Find("a");
    type.text = "walking/generic";
    f.Send(type);
    app::Intent show{app::IntentKind::ShowAccounts};
    show.i = 1;
    show.accounts = {Of("ann"), Of("not a name")};
    f.Send(show);
    app::Intent set{app::IntentKind::SetAccounts};
    set.accounts = show.accounts;
    f.Send(set);
    ATF_REQUIRE_EQ(f.model.errors.size(), 1u);  // refused, still being edited
    ATF_REQUIRE(f.main.ViewModel().show_accounts);
    ATF_REQUIRE_EQ(f.model.accounts.size(), 1u);
    f.model.errors.clear();
    // Bob's first: he wins for what both have, and takes over Ann's correction.
    set.accounts = {Of("bob"), Of("ann")};
    f.Send(set);
    ATF_REQUIRE(f.model.errors.empty());
    ATF_REQUIRE(!f.main.ViewModel().show_accounts);
    ATF_REQUIRE_EQ(f.model.accounts.size(), 2u);
    ATF_REQUIRE_EQ(f.model.outings.size(), 3u);
    ATF_REQUIRE_EQ(f.model.tracks.size(), 3u);
    const core::Outing &moved = f.model.outings[static_cast<size_t>(f.Find("a"))];
    ATF_REQUIRE_EQ(moved.source, 0u);
    ATF_REQUIRE_EQ(moved.type.Key(), "walking/generic");
    ATF_REQUIRE(moved.type_edited);
    std::vector<std::string> problems;
    ATF_REQUIRE(core::AccountsOf(core::ReadTextFile(support + "/accounts.json"), {"fake"}, problems) == set.accounts);
    // Bob alone: the correction is his now.
    set.accounts = {Of("bob")};
    f.Send(set);
    ATF_REQUIRE_EQ(f.model.outings[static_cast<size_t>(f.Find("a"))].type.Key(), "walking/generic");
    set.accounts.clear();
    f.Send(set);
    ATF_REQUIRE(f.model.outings.empty());
    ATF_REQUIRE(f.model.tracks.empty());
    ATF_REQUIRE(f.model.errors.empty());
}

ATF_TEST_CASE_WITHOUT_HEAD(stopped_by_the_user);
ATF_TEST_CASE_BODY(stopped_by_the_user)
{
    or_input_vtable slow = fake::kVtable;
    slow.sync = [](void *, or_sync_cb cb, void *user, char *err, size_t errlen) -> int {
        while (cb(user, 1, 2, "slowly") == 0)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        return fake::Fail(err, errlen, "cancelled");
    };
    Fixture f(UserFolder({Of("slow")}), &slow);
    for (int i = 0; i < 500 && f.model.accounts[0].sync.done == 0; ++i) {
        app::Step(f.c, f.intents);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    ATF_REQUIRE(f.model.syncing);
    ATF_REQUIRE_EQ(f.model.accounts[0].sync.text, "slowly");
    f.Send(app::Intent{app::IntentKind::StopSync});
    ATF_REQUIRE(!f.model.syncing);
    ATF_REQUIRE(f.model.accounts[0].sync.phase == core::SyncPhase::Stopped);
    ATF_REQUIRE(f.model.errors.empty());
}

ATF_INIT_TEST_CASES(tcs)
{
    ATF_ADD_TEST_CASE(tcs, synced_at_launch_then_on_demand);
    ATF_ADD_TEST_CASE(tcs, a_failure_is_an_error_only_when_asked);
    ATF_ADD_TEST_CASE(tcs, the_list_is_changed_by_the_user);
    ATF_ADD_TEST_CASE(tcs, stopped_by_the_user);
}
