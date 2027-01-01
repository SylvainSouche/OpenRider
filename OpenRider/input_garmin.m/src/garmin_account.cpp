#include "garmin/garmin_account.h"

#include <openrider/provider/garmin_summary.h>
#include <openrider/provider/provider_abi.h>
#include <openrider/provider/sqlite_statement.h>
#include <openrider/provider/sqlite_transaction.h>
#include <openrider/sdk/fit.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <set>
#include <utility>

namespace garmin {

namespace {

using openrider::provider::ConfigText;
using openrider::provider::SqliteStatement;
using openrider::provider::SqliteTransaction;
using openrider::sdk::Result;
using openrider::sdk::Status;

const char kGarmin[] = "https://personal.connectapi.garmin.com";
const char kKeyFile[] = "~/.config/garmin/connect-personal-api-key";
constexpr size_t kPage = 100;  // activities asked for at once

// An activity's file: not downloaded yet, here, or none to be had.
constexpr int64_t kFileWanted = 0, kFileHere = 1, kFileNone = 2;

const std::vector<std::string> &Tables()
{
    static const std::vector<std::string> steps = {
        "CREATE TABLE garmin_activity (id TEXT PRIMARY KEY, start_local TEXT NOT NULL, name TEXT NOT NULL,"
        " lat REAL, lon REAL, summary TEXT NOT NULL, file INTEGER NOT NULL DEFAULT 0,"
        " fit_sport TEXT NOT NULL DEFAULT '', fit_sub_sport TEXT NOT NULL DEFAULT '', avg_temp_c REAL, fit BLOB);"
        "CREATE INDEX garmin_activity_by_start ON garmin_activity (start_local);"};
    return steps;
}

// `path` with a leading "~/" made the home folder.
std::string Expanded(const std::string &path)
{
    if (path.compare(0, 2, "~/") != 0)
        return path;
    const char *home = std::getenv("HOME");
    if (!home || !*home)
        home = std::getenv("USERPROFILE");  // Windows
    return std::string(home ? home : "") + path.substr(1);
}

// The key in `file`.
Result<std::string> ReadKey(const std::string &file)
{
    std::ifstream in(file, std::ios::binary);
    if (!in)
        return Result<std::string>::Failure("no Garmin API key: put it in " + file);
    std::string key((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    const char blanks[] = " \t\r\n";
    key.erase(0, std::min(key.find_first_not_of(blanks), key.size()));
    key.erase(key.find_last_not_of(blanks) + 1);
    // One word: anything else is no key, and must not reach a header.
    if (key.empty() || std::any_of(key.begin(), key.end(), [](unsigned char c) { return c <= ' ' || c >= 127; }))
        return Result<std::string>::Failure(file + " does not hold a Garmin API key");
    return Result<std::string>::Success(key);
}

Status Cancelled() { return Status::Failure("cancelled"); }

} // namespace

GarminAccount::GarminAccount(HttpTransport transport, GarminApi::Sleep sleep)
    : transport_(std::move(transport)), sleep_(std::move(sleep))
{
}

Status GarminAccount::Open(const char *config)
{
    base_url_ = ConfigText(config, "base_url");
    if (base_url_.empty())
        base_url_ = kGarmin;
    key_file_ = ConfigText(config, "key_file");
    key_file_ = Expanded(key_file_.empty() ? kKeyFile : key_file_);
    recent_ = static_cast<size_t>(std::max(0, std::atoi(ConfigText(config, "recent").c_str())));
    store_.SetPath(ConfigText(config, "store"));
    return Status::Success();
}

Result<std::vector<or_outing>> GarminAccount::Outings()
{
    using Outings = Result<std::vector<or_outing>>;
    std::lock_guard<std::mutex> lock(data_mutex_);
    // Nothing ever synced: no database, and none made for so little.
    if (const Result<std::string> synced = store_.State("synced"); !synced.Ok() || synced.value.empty())
        return synced.Ok() ? Outings::Success({}) : Outings::Failure(synced.error);
    if (const Status ready = store_.Migrate(Tables()); !ready.Ok())
        return Outings::Failure(ready.error);
    SqliteStatement read(store_.Database(), "SELECT id, start_local, lat, lon, summary, fit_sport, fit_sub_sport,"
                                            " avg_temp_c FROM garmin_activity WHERE file <> 0 ORDER BY start_local, id");
    std::vector<or_outing> outings;
    while (read.Step()) {
        or_outing o{};
        std::snprintf(o.id, sizeof o.id, "%s", read.Text(0).c_str());
        std::snprintf(o.start_local, sizeof o.start_local, "%s", read.Text(1).c_str());
        std::snprintf(o.fit_sport, sizeof o.fit_sport, "%s", read.Text(5).c_str());
        std::snprintf(o.fit_sub_sport, sizeof o.fit_sub_sport, "%s", read.Text(6).c_str());
        for (double *number : {&o.duration_s, &o.moving_s, &o.distance_m, &o.ascent_m, &o.descent_m, &o.avg_speed_ms,
                               &o.max_speed_ms, &o.min_alt_m, &o.max_alt_m, &o.avg_temp_c, &o.min_temp_c,
                               &o.max_temp_c, &o.calories, &o.aerobic_te, &o.anaerobic_te})
            *number = NAN;
        o.avg_hr = o.max_hr = -1;
        o.avg_temp_c = read.Number(7);
        o.start_lat = read.Number(2);
        o.start_lon = read.Number(3);
        openrider::provider::ApplyGarminSummary(read.Text(4), o);
        outings.push_back(o);
    }
    return read.Ok() ? Outings::Success(std::move(outings)) : Outings::Failure(store_.Database().Error());
}

Result<std::vector<or_point>> GarminAccount::Points(const std::string &id)
{
    using Points = Result<std::vector<or_point>>;
    std::string file;
    {
        std::lock_guard<std::mutex> lock(data_mutex_);
        if (const Status ready = store_.Migrate(Tables()); !ready.Ok())
            return Points::Failure(ready.error);
        SqliteStatement read(store_.Database(), "SELECT file, fit FROM garmin_activity WHERE id = ?");
        read.Bind(1, id);
        if (!read.Step())
            return Points::Failure(read.Ok() ? "no activity " + id : store_.Database().Error());
        if (read.Integer(0) == kFileWanted)
            return Points::Failure("activity " + id + " is not downloaded yet");
        file = read.Bytes(1);
    }
    if (file.empty())
        return Points::Success({});
    openrider::sdk::Result<openrider::sdk::FitActivity> activity = openrider::sdk::DecodeFit(file);
    return activity.Ok() ? Points::Success(std::move(activity.value.points)) : Points::Failure(activity.error);
}

int GarminAccount::WithStore(const std::function<int(openrider::provider::ProviderStore &)> &use)
{
    std::lock_guard<std::mutex> lock(data_mutex_);
    return use(store_);
}

Status GarminAccount::Sync(const Progress &told)
{
    // During a request or a pause, the last progress is told again: a cancel
    // is heard without waiting for the next activity.
    size_t last_done = 0, last_total = 0;
    std::string last_text;
    bool cancelled = false;
    const Progress progress = [&](size_t done, size_t total, const std::string &text) {
        last_done = done;
        last_total = total;
        last_text = text;
        cancelled = cancelled || !told(done, total, text);
        return !cancelled;
    };
    const Status synced = SyncAll(progress, [&] { return progress(last_done, last_total, std::string(last_text)); });
    return cancelled ? Cancelled() : synced;
}

Status GarminAccount::SyncAll(const Progress &progress, const KeepGoing &keep_going)
{
    std::unique_lock<std::mutex> syncing(sync_mutex_, std::try_to_lock);
    if (!syncing.owns_lock())
        return Status::Failure("already syncing");
    const Result<std::string> key = ReadKey(key_file_);
    if (!key.Ok())
        return Status::Failure(key.error);
    if (!progress(0, 0, "Signing in to Garmin"))
        return Cancelled();
    GarminApi api(base_url_, transport_, sleep_, keep_going);
    if (const Status authorized = api.Authorize(key.value); !authorized.Ok())
        return authorized;
    {
        std::lock_guard<std::mutex> lock(data_mutex_);
        if (const Status ready = store_.Migrate(Tables()); !ready.Ok())
            return ready;
    }
    std::vector<std::string> listed;
    Status status = SyncSummaries(api, progress, listed);
    if (status.Ok() && recent_ == 0)
        status = SyncRemovals(api, progress, listed);
    return status.Ok() ? SyncFiles(api, progress, listed) : status;
}

Status GarminAccount::SyncSummaries(GarminApi &api, const Progress &progress, std::vector<std::string> &listed)
{
    std::set<std::string> seen;
    for (size_t start = 0;; start += kPage) {
        if (!progress(0, 0, "Listing activities"))
            return Cancelled();
        const size_t wanted = recent_ ? std::min(kPage, recent_ - start) : kPage;
        const Result<std::vector<ListedActivity>> page = api.List(start, wanted);
        if (!page.Ok())
            return Status::Failure(page.error);
        std::lock_guard<std::mutex> lock(data_mutex_);
        SqliteTransaction transaction(store_.Database());
        if (!transaction.Begun().Ok())
            return transaction.Begun();
        SqliteStatement write(store_.Database(),
                              "INSERT INTO garmin_activity (id, start_local, name, lat, lon, summary)"
                              " VALUES (?, ?, ?, ?, ?, ?) ON CONFLICT (id) DO UPDATE SET"
                              " start_local = excluded.start_local, name = excluded.name, lat = excluded.lat,"
                              " lon = excluded.lon, summary = excluded.summary");
        for (const ListedActivity &activity : page.value) {
            write.Bind(1, activity.id);
            write.Bind(2, activity.start_local);
            write.Bind(3, activity.name);
            write.Bind(4, activity.lat);
            write.Bind(5, activity.lon);
            write.Bind(6, activity.summary);
            if (!write.Run())
                return Status::Failure(store_.Database().Error());
            if (seen.insert(activity.id).second)
                listed.push_back(activity.id);
        }
        if (const Status committed = transaction.Commit(); !committed.Ok())
            return committed;
        if (const Status marked = store_.SetState("synced", "1"); !marked.Ok())
            return marked;
        if (page.value.size() < wanted || (recent_ && start + wanted >= recent_))
            return Status::Success();
    }
}

Status GarminAccount::SyncRemovals(GarminApi &api, const Progress &progress, std::vector<std::string> listed)
{
    // Those known and not listed, but for the ones already known to be gone.
    std::set<std::string> there(listed.begin(), listed.end());
    const Result<std::vector<openrider::provider::Attribute>> attributes = store_.Attributes();
    if (!attributes.Ok())
        return Status::Failure(attributes.error);
    for (const openrider::provider::Attribute &attribute : attributes.value)
        if (attribute.key == OR_ATTRIBUTE_REMOVED)
            there.insert(attribute.outing_id);
    std::vector<std::string> missing;
    {
        std::lock_guard<std::mutex> lock(data_mutex_);
        SqliteStatement read(store_.Database(), "SELECT id FROM garmin_activity");
        while (read.Step())
            if (!there.count(read.Text(0)))
                missing.push_back(read.Text(0));
        if (!read.Ok())
            return Status::Failure(store_.Database().Error());
    }
    bool complete = true;
    for (size_t i = 0; i < missing.size() && complete; ++i) {
        if (!progress(i, missing.size(), "Checking activities no longer listed"))
            return Cancelled();
        const Result<Presence> presence = api.Ask(missing[i]);
        if (!presence.Ok())
            return Status::Failure(presence.error);
        complete = presence.value == Presence::Gone;  // else the list missed one: it tells of no removal
    }
    std::lock_guard<std::mutex> lock(data_mutex_);
    missing.insert(missing.end(), listed.begin(), listed.end());
    const Status known = store_.RecordListing(missing, false);  // a removal is told of a known one
    return known.Ok() && complete ? store_.RecordListing(listed, true) : known;
}

Status GarminAccount::SyncFiles(GarminApi &api, const Progress &progress, const std::vector<std::string> &listed)
{
    std::vector<std::pair<std::string, std::string>> wanted;  // id, name
    {
        std::lock_guard<std::mutex> lock(data_mutex_);
        const std::set<std::string> there(listed.begin(), listed.end());
        SqliteStatement read(store_.Database(),
                             "SELECT id, name FROM garmin_activity WHERE file = ? ORDER BY start_local DESC");
        read.Bind(1, kFileWanted);
        while (read.Step())
            if (there.count(read.Text(0)))
                wanted.emplace_back(read.Text(0), read.Text(1));
        if (!read.Ok())
            return Status::Failure(store_.Database().Error());
    }
    for (size_t i = 0; i < wanted.size(); ++i) {
        if (!progress(i, wanted.size(), wanted[i].second))
            return Cancelled();
        const Result<std::string> file = api.Download(wanted[i].first);
        if (!file.Ok())
            return Status::Failure(file.error);
        const Result<openrider::sdk::FitActivity> activity = openrider::sdk::DecodeFit(file.value);
        std::lock_guard<std::mutex> lock(data_mutex_);
        SqliteStatement write(store_.Database(), "UPDATE garmin_activity SET file = ?, fit_sport = ?,"
                                                 " fit_sub_sport = ?, avg_temp_c = ?, fit = ? WHERE id = ?");
        write.Bind(1, activity.Ok() ? kFileHere : kFileNone);
        write.Bind(2, activity.value.sport);
        write.Bind(3, activity.value.sub_sport);
        write.Bind(4, activity.Ok() ? activity.value.avg_temp_c : NAN);
        write.BindBytes(5, activity.Ok() ? file.value : std::string());
        write.Bind(6, wanted[i].first);
        if (!write.Run())
            return Status::Failure(store_.Database().Error());
    }
    progress(wanted.size(), wanted.size(), "Up to date");
    return Status::Success();
}

} // namespace garmin
