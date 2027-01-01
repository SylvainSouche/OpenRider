// Syncing accounts in the background, with the provider of fake_provider.h.

#include <atf-c++.hpp>

#include "core/account_sync.h"
#include "core/library.h"
#include "fake_provider.h"
#include "testing/temp_dir.h"

#include <atomic>
#include <chrono>
#include <string>
#include <thread>
#include <vector>

namespace {

void Add(core::InputSet &inputs, const std::string &root, const std::string &user, const or_input_vtable *vtable = &fake::kVtable)
{
    core::InputSet::Source source;
    source.vtable = vtable;
    source.name = source.types = "fake";
    source.account = user;
    source.store = root + "/" + user + ".sqlite";
    char err[256] = "";
    source.handle = fake::Open(("{\"user\":\"" + user + "\",\"store\":\"" + source.store + "\"}").c_str(), err, sizeof err);
    ATF_REQUIRE(source.handle != nullptr);
    inputs.Add(source);
}

void WaitFor(const core::AccountSync &sync)
{
    while (sync.Running())
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
}

fake::Cloud Two()
{
    fake::Cloud cloud;
    cloud.workouts["a"] = {"2026-05-01 08:00:00", "hike", 9000.0};
    cloud.workouts["b"] = {"2026-05-02 08:00:00", "run", 10000.0};
    return cloud;
}

std::atomic<bool> g_slow_started{false};

// A sync that lasts until it is cancelled.
int SlowSync(void *, or_sync_cb cb, void *user, char *err, size_t errlen)
{
    while (cb(user, 1, 2, "slowly") == 0) {
        g_slow_started = true;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return fake::Fail(err, errlen, "cancelled");
}

} // namespace

ATF_TEST_CASE_WITHOUT_HEAD(one_failing_does_not_stop_the_others);
ATF_TEST_CASE_BODY(one_failing_does_not_stop_the_others)
{
    const std::string root = testing::TempDir("sync");
    fake::Clouds()["broken"] = Two();
    fake::Clouds()["broken"].fail_after = 1;
    fake::Clouds()["good"] = Two();
    or_input_vtable local = fake::kVtable;
    local.sync = nullptr;
    core::InputSet inputs;
    Add(inputs, root, "broken");
    Add(inputs, root, "files", &local);
    Add(inputs, root, "good");
    core::AccountSync sync;
    ATF_REQUIRE(sync.States().empty());
    sync.Start(&inputs);
    WaitFor(sync);
    const auto states = sync.States();
    ATF_REQUIRE_EQ(states.size(), 3u);
    ATF_REQUIRE(states[0].phase == core::SyncPhase::Failed);
    ATF_REQUIRE_EQ(states[0].error, "fake: network down");
    ATF_REQUIRE(states[1].phase == core::SyncPhase::Idle);
    ATF_REQUIRE(states[2].phase == core::SyncPhase::Done);
    ATF_REQUIRE_EQ(fake::Clouds()["good"].downloads, 2);
    sync.Start(&inputs);  // again
    WaitFor(sync);
    ATF_REQUIRE_EQ(fake::Clouds()["good"].downloads, 2);
    inputs.CloseAll();
}

ATF_TEST_CASE_WITHOUT_HEAD(stopped);
ATF_TEST_CASE_BODY(stopped)
{
    const std::string root = testing::TempDir("sync");
    or_input_vtable slow = fake::kVtable;
    slow.sync = SlowSync;
    core::InputSet inputs;
    Add(inputs, root, "slow", &slow);
    Add(inputs, root, "next");
    core::AccountSync sync;
    sync.Start(&inputs);
    while (!g_slow_started)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    ATF_REQUIRE_EQ(sync.States()[0].text, "slowly");
    ATF_REQUIRE_EQ(sync.States()[0].total, 2u);
    ATF_REQUIRE(sync.States()[1].phase == core::SyncPhase::Waiting);
    sync.Stop();
    ATF_REQUIRE(!sync.Running());
    ATF_REQUIRE(sync.States()[0].phase == core::SyncPhase::Stopped);
    ATF_REQUIRE_EQ(sync.States()[0].error, "");
    ATF_REQUIRE(sync.States()[1].phase == core::SyncPhase::Stopped);
    inputs.CloseAll();
}

// An outing first read from one source, then found at an earlier one: its id
// is that of a first scan, whatever was known before.
ATF_TEST_CASE_WITHOUT_HEAD(ids_do_not_depend_on_the_past);
ATF_TEST_CASE_BODY(ids_do_not_depend_on_the_past)
{
    const std::string root = testing::TempDir("sync");
    fake::Clouds()["first"] = Two();
    fake::Clouds()["second"] = Two();
    core::InputSet inputs;
    Add(inputs, root, "first");
    Add(inputs, root, "second");
    ATF_REQUIRE(inputs.Sync(1, {}).Ok());
    core::TypeCatalog catalog;
    core::OutingIndex index;
    core::Library library;
    std::vector<core::Outing> outings;
    for (size_t source : {1u, 0u}) {
        outings.clear();
        library.StartScan(&inputs, &catalog, &index);
        library.Wait();
        library.Take(outings);
        ATF_REQUIRE_EQ(outings.size(), 2u);
        ATF_REQUIRE_EQ(std::string(outings[0].raw.id), "a");
        ATF_REQUIRE_EQ(outings[0].source, source);
        ATF_REQUIRE_EQ(inputs.SourceOf("a"), source);
        ATF_REQUIRE(inputs.Sync(0, {}).Ok());
    }
    ATF_REQUIRE_EQ(library.Duplicates().size(), 2u);
    ATF_REQUIRE_EQ(library.Duplicates()[0].kept, "a");
    inputs.Clear();
    ATF_REQUIRE(inputs.Empty());
}

ATF_INIT_TEST_CASES(tcs)
{
    ATF_ADD_TEST_CASE(tcs, one_failing_does_not_stop_the_others);
    ATF_ADD_TEST_CASE(tcs, stopped);
    ATF_ADD_TEST_CASE(tcs, ids_do_not_depend_on_the_past);
}
