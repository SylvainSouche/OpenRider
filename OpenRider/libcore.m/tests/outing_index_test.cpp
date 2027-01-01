// The combined table: what goes in comes out, field by field.

#include <atf-c++.hpp>

#include "core/outing_index.h"
#include "testing/temp_dir.h"

#include <openrider/provider/sqlite_statement.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

namespace {

core::InputSet::Source Account(const std::string &name)
{
    core::InputSet::Source source;
    source.name = "fake";
    source.account = name;
    return source;
}

// An outing with a different value in every field.
core::Outing Full(const char *id)
{
    core::Outing o{};
    or_outing &r = o.raw;
    std::snprintf(r.id, sizeof r.id, "%s", id);
    std::snprintf(r.name, sizeof r.name, "Tour d'été \"%s\"", id);
    std::snprintf(r.start_local, sizeof r.start_local, "2026-01-02 03:04:05");
    std::snprintf(r.fit_sport, sizeof r.fit_sport, "running");
    std::snprintf(r.fit_sub_sport, sizeof r.fit_sub_sport, "trail");
    std::snprintf(r.source_type, sizeof r.source_type, "backcountry_skiing");
    double value = 0.1;
    for (double *field : {&r.duration_s, &r.moving_s, &r.distance_m, &r.ascent_m, &r.descent_m, &r.avg_speed_ms,
                          &r.max_speed_ms, &r.start_lat, &r.start_lon, &r.min_alt_m, &r.max_alt_m, &r.avg_temp_c,
                          &r.min_temp_c, &r.max_temp_c, &r.calories, &r.aerobic_te, &r.anaerobic_te})
        *field = (value += 1.0 / 3.0);
    r.avg_hr = -1;
    r.max_hr = 181;
    o.type = {"alpine_skiing", "backcountry", "tour"};
    o.confirmed = false;
    return o;
}

} // namespace

ATF_TEST_CASE_WITHOUT_HEAD(every_field_comes_back);
ATF_TEST_CASE_BODY(every_field_comes_back)
{
    core::InputSet inputs;
    inputs.Add(Account("a"));
    core::SourceScan scan;
    scan.complete = true;
    scan.outings = {Full("2"), Full("1")};
    scan.outings[1].raw.duration_s = std::nan("");
    core::OutingIndex index;
    ATF_REQUIRE_EQ(index.Replace(inputs, 0, scan).error, "");
    const auto back = index.Outings(inputs.Sources()[0], 7);
    ATF_REQUIRE_EQ(back.error, "");
    ATF_REQUIRE_EQ(back.value.size(), 2u);  // in the plugin's order
    ATF_REQUIRE_EQ(std::memcmp(&back.value[0].raw, &scan.outings[0].raw, sizeof(or_outing)), 0);
    ATF_REQUIRE(back.value[0].type == scan.outings[0].type);
    ATF_REQUIRE(!back.value[0].confirmed);
    ATF_REQUIRE_EQ(back.value[0].source, 7u);
    ATF_REQUIRE(!back.value[1].Timed());
    ATF_REQUIRE_EQ(back.value[1].raw.moving_s, scan.outings[1].raw.moving_s);
}

ATF_TEST_CASE_WITHOUT_HEAD(scans_replace_one_account);
ATF_TEST_CASE_BODY(scans_replace_one_account)
{
    core::InputSet inputs;
    inputs.Add(Account("a"));
    inputs.Add(Account("b"));
    const auto &a = inputs.Sources()[0], &b = inputs.Sources()[1];
    core::OutingIndex index;
    core::SourceScan scan;
    scan.complete = true;
    scan.outings = {Full("1"), Full("2")};
    ATF_REQUIRE(index.Replace(inputs, 0, scan).Ok());
    ATF_REQUIRE(index.Replace(inputs, 1, scan).Ok());
    ATF_REQUIRE(index.SetType(a, "2", {"hiking", "generic", ""}).Ok());
    ATF_REQUIRE(index.Forget(a, "1").Ok());
    ATF_REQUIRE_EQ(index.Outings(a, 0).value.size(), 1u);
    ATF_REQUIRE_EQ(index.Outings(a, 0).value[0].type.Key(), "hiking/generic");
    ATF_REQUIRE(index.Outings(a, 0).value[0].confirmed);
    ATF_REQUIRE_EQ(index.Outings(b, 1).value.size(), 2u);
    scan.outings = {Full("3")};
    scan.withheld = {Full("4")};
    scan.withheld[0].hidden = true;
    scan.duplicates = {{Full("5"), "3"}};
    ATF_REQUIRE(index.Replace(inputs, 1, scan).Ok());
    ATF_REQUIRE_EQ(index.Outings(b, 1).value.size(), 1u);
    ATF_REQUIRE_EQ(std::string(index.Outings(b, 1).value[0].raw.id), "3");
    ATF_REQUIRE_EQ(index.Outings(a, 0).value.size(), 1u);
}

// The index is rebuilt by scans: a file of another version starts afresh.
ATF_TEST_CASE_WITHOUT_HEAD(another_version_starts_afresh);
ATF_TEST_CASE_BODY(another_version_starts_afresh)
{
    const std::string path = testing::TempDir("index") + "/library.sqlite";
    core::InputSet inputs;
    inputs.Add(Account("a"));
    core::SourceScan scan;
    scan.complete = true;
    scan.outings = {Full("1")};
    {
        core::OutingIndex index;
        ATF_REQUIRE_EQ(index.Open(path).error, "");
        ATF_REQUIRE(index.Replace(inputs, 0, scan).Ok());
    }
    {
        core::OutingIndex index;
        ATF_REQUIRE(index.Open(path).Ok());
        ATF_REQUIRE_EQ(index.Outings(inputs.Sources()[0], 0).value.size(), 1u);
    }
    {
        openrider::provider::SqliteDatabase raw;
        ATF_REQUIRE(raw.Open(path).Ok());
        ATF_REQUIRE(raw.Exec("PRAGMA user_version = 99; ALTER TABLE outing DROP COLUMN calories;").Ok());
    }
    core::OutingIndex index;
    ATF_REQUIRE_EQ(index.Open(path).error, "");
    ATF_REQUIRE_EQ(index.Outings(inputs.Sources()[0], 0).value.size(), 0u);
    ATF_REQUIRE_EQ(index.Replace(inputs, 0, scan).error, "");
}

ATF_INIT_TEST_CASES(tcs)
{
    ATF_ADD_TEST_CASE(tcs, every_field_comes_back);
    ATF_ADD_TEST_CASE(tcs, scans_replace_one_account);
    ATF_ADD_TEST_CASE(tcs, another_version_starts_afresh);
}
