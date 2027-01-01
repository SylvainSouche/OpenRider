// The Garmin plugin against a Garmin of our own: nothing leaves the computer.

#include <atf-c++.hpp>

#include "garmin/archive.h"
#include "garmin/garmin_account.h"
#include "testing/temp_dir.h"

#include <openrider/plugin.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

extern "C" const or_plugin_info *openrider_plugin(void);

namespace {

using Lines = std::vector<std::string>;

std::string Le(uint64_t value, int size)
{
    std::string out;
    for (int i = 0; i < size; ++i)
        out += static_cast<char>(value >> (8 * i) & 0xff);
    return out;
}

// A FIT file: a trail run with `heart_rates`, a second apart.
std::string Fit(const std::vector<int> &heart_rates)
{
    std::string m = std::string("\x41\x00\x00", 3) + Le(18, 2) + std::string("\x02\x05\x01\x00\x06\x01\x00", 7) +
                    std::string("\x01\x01\x03", 3) + std::string("\x40\x00\x00", 3) + Le(20, 2) +
                    std::string("\x02\xfd\x04\x86\x03\x01\x02", 7);
    uint32_t time = 1000;
    for (const int hr : heart_rates)
        m += std::string(1, '\0') + Le(time++, 4) + Le(static_cast<uint64_t>(hr), 1);
    return std::string("\x0e\x10", 2) + Le(2132, 2) + Le(m.size(), 4) + ".FIT" + Le(0, 2) + m + Le(0, 2);
}

uint32_t Crc(const std::string &bytes)
{
    uint32_t crc = 0xffffffffu;
    for (const char c : bytes) {
        crc ^= static_cast<unsigned char>(c);
        for (int bit = 0; bit < 8; ++bit)
            crc = crc >> 1 ^ (crc & 1 ? 0xedb88320u : 0u);
    }
    return ~crc;
}

// A ZIP archive holding `file` under `name`, deflated in one stored block.
std::string Zip(const std::string &name, const std::string &file)
{
    const std::string packed = "\x01" + Le(file.size(), 2) + Le(~file.size() & 0xffff, 2) + file;
    const std::string sizes = Le(Crc(file), 4) + Le(packed.size(), 4) + Le(file.size(), 4) + Le(name.size(), 2);
    const std::string local = Le(0x04034b50, 4) + Le(20, 2) + Le(0, 2) + Le(8, 2) + Le(0, 4) + sizes + Le(0, 2) + name + packed;
    const std::string entry = Le(0x02014b50, 4) + Le(20, 2) + Le(20, 2) + Le(0, 2) + Le(8, 2) + Le(0, 4) + sizes +
                              Le(0, 2) + Le(0, 2) + Le(0, 2) + Le(0, 2) + Le(0, 4) + Le(0, 4) + name;
    return local + entry + Le(0x06054b50, 4) + Le(0, 4) + Le(1, 2) + Le(1, 2) + Le(entry.size(), 4) +
           Le(local.size(), 4) + Le(0, 2);
}

struct Activity {
    std::string id, start, name;
    std::string file;  // as downloaded; "": Garmin has none
};

// Garmin, as the plugin sees it.
struct FakeGarmin {
    std::vector<Activity> activities;  // the latest first
    std::string key = "the-key";
    int tokens = 0;           // given so far; the last one is valid
    Lines requests;           // paths asked for
    std::vector<double> pauses;
    std::vector<garmin::HttpResponse> next;  // answered first, whatever is asked
    size_t hidden = 9999;     // an activity the list leaves out by mistake

    garmin::HttpResponse Answer(const garmin::HttpRequest &request)
    {
        const std::string base = "https://garmin.test";
        ATF_REQUIRE_EQ(request.url.compare(0, base.size(), base), 0);
        const std::string path = request.url.substr(base.size());
        requests.push_back(path);
        if (!next.empty()) {
            const garmin::HttpResponse response = next.front();
            next.erase(next.begin());
            return response;
        }
        auto has = [&](const std::string &header) {
            return std::count(request.headers.begin(), request.headers.end(), header) == 1;
        };
        if (path == "/personalapitoken-service/personal-api/personal-api-key/token") {
            ATF_REQUIRE(request.post);
            return has("Authorization: ApiKey " + key) ? Ok("tok." + std::to_string(++tokens) + "\n") : Status(401);
        }
        ATF_REQUIRE(!request.post);
        if (!has("Authorization: Bearer tok." + std::to_string(tokens)))
            return Status(401);
        size_t start = 0, limit = 0;
        if (std::sscanf(path.c_str(), "/activitylist-service/activities/search/activities?start=%zu&limit=%zu", &start,
                        &limit) == 2) {
            std::string out;
            for (size_t i = start; i < activities.size() && i < start + limit; ++i)
                if (i != hidden)
                    out += (out.empty() ? "" : ",") + Json(activities[i]);
            return Ok("[" + out + "]");
        }
        for (const Activity &a : activities) {
            if (path == "/activity-service/activity/" + a.id)
                return Ok(Json(a));
            if (path == "/download-service/files/activity/" + a.id)
                return a.file.empty() ? Status(404) : Ok(a.file);
        }
        return Status(404);
    }
    static std::string Json(const Activity &a)
    {
        return "{\"activityId\":" + a.id + ",\"activityName\":\"" + a.name + "\",\"startTimeLocal\":\"" + a.start +
               "\",\"activityType\":{\"typeKey\":\"trail_running\"},\"distance\":5000.5,\"averageHR\":141.6,"
               "\"startLatitude\":45.5,\"startLongitude\":6.5}";
    }
    static garmin::HttpResponse Ok(const std::string &body) { return {200, body, "", 0.0}; }
    static garmin::HttpResponse Status(long status) { return {status, "secret details", "", 0.0}; }

    int Count(const std::string &part) const
    {
        return static_cast<int>(std::count_if(requests.begin(), requests.end(), [&](const std::string &r) {
            return r.find(part) != std::string::npos;
        }));
    }
};

// The plugin's side.
struct App {
    FakeGarmin &cloud;
    std::string folder;
    garmin::GarminAccount account;

    App(FakeGarmin &garmin, const std::string &in, const std::string &more = "")
        : cloud(garmin), folder(in), account([this](const garmin::HttpRequest &r) { return cloud.Answer(r); },
                                             [this](double seconds, const garmin::KeepGoing &) { cloud.pauses.push_back(seconds); })
    {
        std::ofstream(folder + "/key") << "  the-key\n";
        ATF_REQUIRE(account.Open(("{\"base_url\":\"https://garmin.test/\",\"key_file\":\"" + folder +
                                  "/key\",\"store\":\"" + folder + "/garmin.sqlite\"" + more + "}").c_str()).Ok());
    }
    std::string Sync() { return account.Sync([](size_t, size_t, const std::string &) { return true; }).error; }
    Lines Names()
    {
        const auto outings = account.Outings();
        ATF_REQUIRE_EQ(outings.error, "");
        Lines names;
        for (const or_outing &o : outings.value)
            names.push_back(o.name);
        return names;
    }
    Lines Removed()
    {
        Lines ids;
        account.WithStore([&](openrider::provider::ProviderStore &store) {
            for (const auto &a : store.Attributes().value)
                if (a.key == OR_ATTRIBUTE_REMOVED)
                    ids.push_back(a.outing_id);
            return 0;
        });
        return ids;
    }
};

FakeGarmin Three()
{
    FakeGarmin cloud;
    cloud.activities = {{"30000000003", "2026-10-03 08:00:00", "c", Zip("30000000003_ACTIVITY.fit", Fit({150, 151}))},
                        {"30000000002", "2026-10-02 08:00:00", "b", ""},
                        {"30000000001", "2026-10-01 08:00:00", "a", Zip("x.FIT", Fit({120}))}};
    return cloud;
}

} // namespace

ATF_TEST_CASE_WITHOUT_HEAD(first_sync_then_offline);
ATF_TEST_CASE_BODY(first_sync_then_offline)
{
    FakeGarmin cloud = Three();
    App app(cloud, testing::TempDir("garmin"));
    ATF_REQUIRE(app.Names().empty());
    ATF_REQUIRE(!std::filesystem::exists(app.folder + "/garmin.sqlite"));  // nothing done, nothing left
    ATF_REQUIRE_EQ(app.Sync(), "");
    ATF_REQUIRE(app.Names() == (Lines{"a", "b", "c"}));
    const or_outing o = app.account.Outings().value[2];
    ATF_REQUIRE_EQ(std::string(o.id), "30000000003");
    ATF_REQUIRE_EQ(std::string(o.start_local), "2026-10-03 08:00:00");
    ATF_REQUIRE_EQ(std::string(o.source_type), "trail_running");
    ATF_REQUIRE_EQ(std::string(o.fit_sport) + "/" + o.fit_sub_sport, "running/trail");
    ATF_REQUIRE_EQ(o.distance_m, 5000.5);
    ATF_REQUIRE_EQ(o.avg_hr, 142);
    ATF_REQUIRE_EQ(o.max_hr, -1);
    ATF_REQUIRE_EQ(o.start_lat, 45.5);
    ATF_REQUIRE(std::isnan(o.ascent_m));
    const size_t asked = cloud.requests.size();
    const auto points = app.account.Points("30000000003");
    ATF_REQUIRE_EQ(points.value.size(), 2u);
    ATF_REQUIRE_EQ(points.value[1].hr, 151.0);
    ATF_REQUIRE_EQ(points.value[1].t_s, 1.0);
    ATF_REQUIRE(app.account.Points("30000000002").Ok());  // typed in by hand: no recording
    ATF_REQUIRE(app.account.Points("30000000002").value.empty());
    ATF_REQUIRE(!app.account.Points("4").Ok());
    ATF_REQUIRE_EQ(cloud.requests.size(), asked);
    // Every request but the first came after a pause.
    ATF_REQUIRE_EQ(cloud.pauses.size() + 1, cloud.requests.size());
}

ATF_TEST_CASE_WITHOUT_HEAD(later_syncs_fetch_what_is_new);
ATF_TEST_CASE_BODY(later_syncs_fetch_what_is_new)
{
    FakeGarmin cloud = Three();
    App app(cloud, testing::TempDir("garmin"));
    ATF_REQUIRE_EQ(app.Sync(), "");
    ATF_REQUIRE_EQ(cloud.Count("/download-service/"), 3);
    cloud.activities[2].name = "renamed";
    cloud.activities.insert(cloud.activities.begin(),
                            {"30000000004", "2026-10-04 08:00:00", "d", Zip("d.fit", Fit({99}))});
    ATF_REQUIRE_EQ(app.Sync(), "");
    ATF_REQUIRE_EQ(cloud.Count("/download-service/"), 4);
    ATF_REQUIRE(app.Names() == (Lines{"renamed", "b", "c", "d"}));
    // Long lists come in pages.
    for (int i = 0; i < 230; ++i)
        cloud.activities.push_back({std::to_string(1000 + i), "2025-01-01 08:00:00", "old", ""});
    cloud.requests.clear();
    ATF_REQUIRE_EQ(app.Sync(), "");
    ATF_REQUIRE_EQ(cloud.Count("/activitylist-service/"), 3);
    ATF_REQUIRE_EQ(app.Names().size(), 234u);
}

ATF_TEST_CASE_WITHOUT_HEAD(only_the_latest);
ATF_TEST_CASE_BODY(only_the_latest)
{
    FakeGarmin cloud = Three();
    App app(cloud, testing::TempDir("garmin"), ",\"recent\":\"2\"");
    ATF_REQUIRE_EQ(app.Sync(), "");
    ATF_REQUIRE(app.Names() == (Lines{"b", "c"}));
    ATF_REQUIRE_EQ(cloud.Count("/download-service/"), 2);
    ATF_REQUIRE(app.Removed().empty());
}

// Gone only when Garmin says so: a list leaving one out is not enough.
ATF_TEST_CASE_WITHOUT_HEAD(removals_are_checked);
ATF_TEST_CASE_BODY(removals_are_checked)
{
    FakeGarmin cloud = Three();
    App app(cloud, testing::TempDir("garmin"));
    ATF_REQUIRE_EQ(app.Sync(), "");
    cloud.hidden = 1;
    ATF_REQUIRE_EQ(app.Sync(), "");
    ATF_REQUIRE(app.Removed().empty());
    cloud.hidden = 9999;
    cloud.activities.pop_back();
    ATF_REQUIRE_EQ(app.Sync(), "");
    ATF_REQUIRE(app.Removed() == Lines{"30000000001"});
    ATF_REQUIRE_EQ(app.Names().size(), 3u);  // kept
    ATF_REQUIRE_EQ(app.account.Points("30000000001").value.size(), 1u);
    cloud.requests.clear();
    ATF_REQUIRE_EQ(app.Sync(), "");
    ATF_REQUIRE_EQ(cloud.Count("/activity-service/"), 0);  // asked about once
    ATF_REQUIRE(app.Removed() == Lines{"30000000001"});
}

ATF_TEST_CASE_WITHOUT_HEAD(trouble_on_the_way);
ATF_TEST_CASE_BODY(trouble_on_the_way)
{
    FakeGarmin cloud = Three();
    App app(cloud, testing::TempDir("garmin"));
    // The token expires at once; then Garmin asks for a pause.
    cloud.next = {FakeGarmin::Ok("stale"), FakeGarmin::Status(401)};
    ATF_REQUIRE_EQ(app.Sync(), "");
    ATF_REQUIRE_EQ(cloud.tokens, 1);
    cloud.next = {{429, "", "", 7.0}, {0, "", "timed out", 0.0}};
    ATF_REQUIRE_EQ(app.Sync(), "");
    ATF_REQUIRE_EQ(std::count(cloud.pauses.begin(), cloud.pauses.end(), 7.0), 1);
    // Too long a pause: given up, and nothing lost.
    cloud.next = {FakeGarmin::Ok("stale"), {429, "", "", 3600.0}};
    ATF_REQUIRE_EQ(app.Sync(), "Garmin asks to slow down; try again later");
    ATF_REQUIRE_EQ(app.Names().size(), 3u);
    ATF_REQUIRE(app.Removed().empty());
    // Three failures in a row; what Garmin answered is not repeated.
    cloud.next = {FakeGarmin::Ok("stale"), FakeGarmin::Status(503), FakeGarmin::Status(503), FakeGarmin::Status(503)};
    ATF_REQUIRE_EQ(app.Sync(), "Garmin answered with an error (HTTP 503)");
    // A damaged download is no file: fetched again at the next sync.
    cloud.activities.insert(cloud.activities.begin(), {"30000000005", "2026-10-05 08:00:00", "e", "PK\x05\x06"});
    ATF_REQUIRE(app.Sync() != "");
    ATF_REQUIRE(!app.account.Points("30000000005").Ok());
    cloud.activities[0].file = Zip("e.fit", Fit({88}));
    ATF_REQUIRE_EQ(app.Sync(), "");
    ATF_REQUIRE_EQ(app.account.Points("30000000005").value.size(), 1u);
}

ATF_TEST_CASE_WITHOUT_HEAD(cancelled_then_resumed);
ATF_TEST_CASE_BODY(cancelled_then_resumed)
{
    FakeGarmin cloud = Three();
    App app(cloud, testing::TempDir("garmin"));
    const auto stopped = app.account.Sync([](size_t done, size_t, const std::string &) { return done == 0; });
    ATF_REQUIRE_EQ(stopped.error, "cancelled");
    ATF_REQUIRE_EQ(cloud.Count("/download-service/"), 1);
    ATF_REQUIRE_EQ(app.account.Points("30000000003").value.size(), 2u);  // the latest first
    ATF_REQUIRE(!app.account.Points("30000000001").Ok());
    ATF_REQUIRE(app.Names() == Lines{"c"});  // only what can be opened
    ATF_REQUIRE_EQ(app.Sync(), "");
    ATF_REQUIRE_EQ(cloud.Count("/download-service/"), 3);
    // Cancelled during a pause: no request more.
    const size_t asked = cloud.requests.size();
    int told = 0;
    ATF_REQUIRE_EQ(app.account.Sync([&](size_t, size_t, const std::string &) { return ++told < 4; }).error, "cancelled");
    ATF_REQUIRE_EQ(cloud.requests.size(), asked + 1);  // the token
}

ATF_TEST_CASE_WITHOUT_HEAD(the_key_is_kept_safe);
ATF_TEST_CASE_BODY(the_key_is_kept_safe)
{
    FakeGarmin cloud = Three();
    App app(cloud, testing::TempDir("garmin"));
    cloud.key = "another";
    const std::string refused = app.Sync();
    ATF_REQUIRE(refused.find("refused the key") != std::string::npos);
    ATF_REQUIRE(refused.find("the-key") == std::string::npos);
    std::ofstream(app.folder + "/key") << "two words\r\nX-Header: 1";
    ATF_REQUIRE(app.Sync().find("does not hold") != std::string::npos);
    std::filesystem::remove(app.folder + "/key");
    ATF_REQUIRE(app.Sync().find("put it in") != std::string::npos);
    ATF_REQUIRE_EQ(cloud.requests.size(), 1u);
    ATF_REQUIRE(garmin::SafeForKey("https://personal.connectapi.garmin.com"));
    ATF_REQUIRE(garmin::SafeForKey("http://127.0.0.1:8080"));
    ATF_REQUIRE(!garmin::SafeForKey("http://personal.connectapi.garmin.com"));
    ATF_REQUIRE(!garmin::SafeForKey("http://127.0.0.1.example.com"));
    ATF_REQUIRE(!garmin::SafeForKey("http://localhost:x@example.com"));
}

ATF_TEST_CASE_WITHOUT_HEAD(archives);
ATF_TEST_CASE_BODY(archives)
{
    const std::string fit = Fit({100, 101, 102});
    ATF_REQUIRE_EQ(garmin::FitFileOf(fit).value, fit);
    ATF_REQUIRE_EQ(garmin::FitFileOf(Zip("a.fit", fit)).value, fit);
    ATF_REQUIRE(garmin::FitFileOf(Zip("a.tcx", "<tcx/>")).Ok());
    ATF_REQUIRE_EQ(garmin::FitFileOf(Zip("a.tcx", "<tcx/>")).value, "");
    const std::string zip = Zip("a.fit", fit);
    for (size_t length = 0; length < zip.size(); ++length)
        ATF_REQUIRE(!garmin::FitFileOf(zip.substr(0, length)).Ok());
    for (size_t at = 0; at < zip.size(); ++at)  // whatever is damaged: no crash, no wrong file
        for (const char bits : {'\x01', '\x80', '\xff'}) {
            std::string damaged = zip;
            damaged[at] ^= bits;
            const auto file = garmin::FitFileOf(damaged);
            ATF_REQUIRE(!file.Ok() || file.value.empty() || file.value == fit);
        }
}

// Through the plugin itself: with no key it opens and lists nothing.
ATF_TEST_CASE_WITHOUT_HEAD(plugin_without_a_key);
ATF_TEST_CASE_BODY(plugin_without_a_key)
{
    const std::string folder = testing::TempDir("garmin");
    const auto *vt = static_cast<const or_input_vtable *>(openrider_plugin()->vtable);
    char err[256] = "";
    void *h = vt->open(("{\"key_file\":\"" + folder + "/none\",\"store\":\"" + folder + "/s.sqlite\"}").c_str(), err,
                       sizeof err);
    ATF_REQUIRE(h != nullptr);
    int listed = 0;
    auto count = [](void *user, const or_outing *, size_t, size_t) { return ++*static_cast<int *>(user), 0; };
    ATF_REQUIRE_EQ(vt->list_outings(h, count, &listed, err, sizeof err), 0);
    ATF_REQUIRE_EQ(listed, 0);
    ATF_REQUIRE(vt->sync(h, nullptr, nullptr, err, sizeof err) != 0);
    ATF_REQUIRE(std::string(err).find("no Garmin API key") != std::string::npos);
    vt->close(h);
}

ATF_INIT_TEST_CASES(tcs)
{
    ATF_ADD_TEST_CASE(tcs, first_sync_then_offline);
    ATF_ADD_TEST_CASE(tcs, later_syncs_fetch_what_is_new);
    ATF_ADD_TEST_CASE(tcs, only_the_latest);
    ATF_ADD_TEST_CASE(tcs, removals_are_checked);
    ATF_ADD_TEST_CASE(tcs, trouble_on_the_way);
    ATF_ADD_TEST_CASE(tcs, cancelled_then_resumed);
    ATF_ADD_TEST_CASE(tcs, the_key_is_kept_safe);
    ATF_ADD_TEST_CASE(tcs, archives);
    ATF_ADD_TEST_CASE(tcs, plugin_without_a_key);
}
