// The store a provider plugin keeps for one account.

#include <atf-c++.hpp>

#include <openrider/provider/provider_abi.h>
#include <openrider/provider/provider_store.h>
#include <openrider/provider/sqlite_statement.h>

#include "testing/temp_dir.h"

#include <filesystem>
#include <string>
#include <vector>

using openrider::provider::Attribute;
using openrider::provider::ProviderStore;
using openrider::provider::SqliteStatement;

namespace {

// Every attribute as "id key=value", in order; an error instead.
std::vector<std::string> Listed(ProviderStore &store, bool with_dates = false)
{
    const auto attributes = store.Attributes();
    if (!attributes.Ok())
        return {"error: " + attributes.error};
    std::vector<std::string> out;
    for (const Attribute &a : attributes.value)
        out.push_back(a.outing_id + " " + a.key + (a.key == "removed" && !with_dates ? "" : "=" + a.value));
    return out;
}

using Lines = std::vector<std::string>;

} // namespace

ATF_TEST_CASE_WITHOUT_HEAD(edits_last_and_can_be_taken_back);
ATF_TEST_CASE_BODY(edits_last_and_can_be_taken_back)
{
    const std::string path = testing::TempDir("store") + "/new/folder/a.sqlite";
    {
        ProviderStore store;
        store.SetPath(path);
        ATF_REQUIRE_EQ(store.SetEdit("1", "type", "hiking/generic").error, "");
        ATF_REQUIRE_EQ(store.SetEdit("1", "type", "running/trail").error, "");
        ATF_REQUIRE_EQ(store.SetEdit("2", "hidden", "1").error, "");
        ATF_REQUIRE_EQ(store.SetEdit("3", "hidden", "1").error, "");
        ATF_REQUIRE_EQ(store.SetEdit("3", "hidden", nullptr).error, "");
    }
    ProviderStore again;
    again.SetPath(path);
    ATF_REQUIRE(Listed(again) == (Lines{"1 type=running/trail", "2 hidden=1"}));
}

ATF_TEST_CASE_WITHOUT_HEAD(reading_creates_no_file);
ATF_TEST_CASE_BODY(reading_creates_no_file)
{
    const std::string path = testing::TempDir("store") + "/a.sqlite";
    ProviderStore store;
    store.SetPath(path);
    ATF_REQUIRE(Listed(store).empty());
    ATF_REQUIRE_EQ(store.State("cursor").value, "");
    ATF_REQUIRE(store.SetEdit("1", "type", nullptr).Ok());
    ATF_REQUIRE(!std::filesystem::exists(path));
}

ATF_TEST_CASE_WITHOUT_HEAD(without_a_store_writes_fail);
ATF_TEST_CASE_BODY(without_a_store_writes_fail)
{
    ProviderStore store;
    ATF_REQUIRE(Listed(store).empty());
    ATF_REQUIRE(!store.SetEdit("1", "type", "hiking/generic").Ok());
}

ATF_TEST_CASE_WITHOUT_HEAD(only_a_complete_listing_removes);
ATF_TEST_CASE_BODY(only_a_complete_listing_removes)
{
    ProviderStore store;
    store.SetPath(testing::TempDir("store") + "/a.sqlite");
    ATF_REQUIRE_EQ(store.RecordListing({"1", "2", "3"}, true).error, "");
    ATF_REQUIRE(store.SetEdit("2", "type", "hiking/generic").Ok());
    // Cut short by the network: nothing is held to be gone.
    ATF_REQUIRE(store.RecordListing({"1"}, false).Ok());
    ATF_REQUIRE(Listed(store) == Lines{"2 type=hiking/generic"});
    // Complete: 2 and 3 are gone, 2 keeps its edit.
    ATF_REQUIRE(store.RecordListing({"1"}, true).Ok());
    ATF_REQUIRE(Listed(store) == (Lines{"2 removed", "2 type=hiking/generic", "3 removed"}));
    // 3 is back.
    ATF_REQUIRE(store.RecordListing({"1", "3"}, true).Ok());
    ATF_REQUIRE(Listed(store) == (Lines{"2 removed", "2 type=hiking/generic"}));
    // "removed" is no edit.
    ATF_REQUIRE(!store.SetEdit("1", "removed", "2026-01-01").Ok());
}

ATF_TEST_CASE_WITHOUT_HEAD(plugin_tables_upgrade_step_by_step);
ATF_TEST_CASE_BODY(plugin_tables_upgrade_step_by_step)
{
    const std::string path = testing::TempDir("store") + "/a.sqlite";
    const std::vector<std::string> one = {"CREATE TABLE workout (id TEXT PRIMARY KEY); INSERT INTO workout VALUES ('w');"};
    std::vector<std::string> two = one;
    two.push_back("ALTER TABLE workout ADD COLUMN gear TEXT DEFAULT 'skis';");
    {
        ProviderStore store;
        store.SetPath(path);
        ATF_REQUIRE_EQ(store.Migrate(one).error, "");
        ATF_REQUIRE_EQ(store.Migrate(one).error, "");  // already there
        ATF_REQUIRE(store.SetState("cursor", "42").Ok());
    }
    {
        ProviderStore store;
        store.SetPath(path);
        // A failing step leaves the tables as they were.
        std::vector<std::string> bad = one;
        bad.push_back("CREATE TABLE half (id TEXT); NONSENSE;");
        ATF_REQUIRE(!store.Migrate(bad).Ok());
        ATF_REQUIRE_EQ(store.Migrate(two).error, "");
        SqliteStatement read(store.Database(), "SELECT gear, (SELECT count(*) FROM sqlite_master WHERE name = 'half')"
                                               " FROM workout");
        ATF_REQUIRE(read.Step());
        ATF_REQUIRE_EQ(read.Text(0), "skis");
        ATF_REQUIRE_EQ(read.Integer(1), 0);
        ATF_REQUIRE_EQ(store.State("cursor").value, "42");
    }
    ProviderStore older;  // an older plugin meets the newer tables
    older.SetPath(path);
    ATF_REQUIRE(!older.Migrate(one).Ok());
}

ATF_TEST_CASE_WITHOUT_HEAD(abi_side);
ATF_TEST_CASE_BODY(abi_side)
{
    using namespace openrider::provider;
    ATF_REQUIRE_EQ(ConfigText("{\"store\":\"/x/y.sqlite\",\"n\":3}", "store"), "/x/y.sqlite");
    ATF_REQUIRE_EQ(ConfigText("{\"n\":3}", "n"), "");
    ATF_REQUIRE_EQ(ConfigText(nullptr, "store"), "");
    ProviderStore store;
    char err[64] = "";
    ATF_REQUIRE(SetEdit(store, "1", "type", "x/y", err, sizeof err) != 0);
    ATF_REQUIRE_EQ(std::string(err), "no store configured");
    store.SetPath(testing::TempDir("store") + "/a.sqlite");
    ATF_REQUIRE_EQ(SetEdit(store, "1", "type", "x/y", err, sizeof err), 0);
    ATF_REQUIRE_EQ(SetEdit(store, "2", "type", "x/z", err, sizeof err), 0);
    int calls = 0;  // stops when told
    auto once = [](void *user, const char *, const char *, const char *) { return ++*static_cast<int *>(user); };
    ATF_REQUIRE_EQ(ListAttributes(store, once, &calls, err, sizeof err), 0);
    ATF_REQUIRE_EQ(calls, 1);
}

ATF_INIT_TEST_CASES(tcs)
{
    ATF_ADD_TEST_CASE(tcs, edits_last_and_can_be_taken_back);
    ATF_ADD_TEST_CASE(tcs, reading_creates_no_file);
    ATF_ADD_TEST_CASE(tcs, without_a_store_writes_fail);
    ATF_ADD_TEST_CASE(tcs, only_a_complete_listing_removes);
    ATF_ADD_TEST_CASE(tcs, plugin_tables_upgrade_step_by_step);
    ATF_ADD_TEST_CASE(tcs, abi_side);
}
