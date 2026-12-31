// Test support: a provider plugin over an imaginary cloud, using the whole
// provider ABI -- it replicates the cloud into its own tables, serves
// outings and points from them, and keeps edits. What the Garmin and Suunto
// plugins will be, without the network.
#pragma once

#include <openrider/input.h>
#include <openrider/provider/provider_abi.h>
#include <openrider/provider/provider_store.h>
#include <openrider/provider/sqlite_statement.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

namespace fake {

/// A workout as the cloud has it, in a shape of its own.
struct Workout {
    std::string start;     ///< "YYYY-MM-DD HH:MM:SS"
    std::string activity;  ///< the cloud's type key
    double metres = 0.0;   ///< distance
    int revision = 1;      ///< goes up when the user changes it there
};

/// One user's cloud. The tests change it between syncs.
struct Cloud {
    std::map<std::string, Workout> workouts;  ///< by id
    int fail_after = -1;                      ///< the network drops after this many downloads; -1: never
    int downloads = 0;                        ///< workouts downloaded so far
};

/// The clouds, by the "user" of the plugin's configuration.
inline std::map<std::string, Cloud> &Clouds()
{
    static std::map<std::string, Cloud> clouds;
    return clouds;
}

/// An open account.
struct Handle {
    Cloud *cloud = nullptr;
    openrider::provider::ProviderStore store;
};

inline int Fail(char *err, size_t errlen, const std::string &message)
{
    std::snprintf(err, errlen, "%s", message.c_str());
    return 1;
}

inline void *Open(const char *config, char *err, size_t errlen)
{
    Handle *h = new Handle;
    h->cloud = &Clouds()[openrider::provider::ConfigText(config, "user")];
    h->store.SetPath(openrider::provider::ConfigText(config, "store"));
    const openrider::sdk::Status ready = h->store.Migrate(
        {"CREATE TABLE workout (id TEXT PRIMARY KEY, revision INTEGER, start TEXT, activity TEXT, metres REAL);"});
    if (ready.Ok())
        return h;
    Fail(err, errlen, ready.error);
    delete h;
    return nullptr;
}

inline void Close(void *handle) { delete static_cast<Handle *>(handle); }

inline int List(void *handle, or_outing_cb cb, void *user, char *err, size_t errlen)
{
    openrider::provider::SqliteDatabase &db = static_cast<Handle *>(handle)->store.Database();
    openrider::provider::SqliteStatement read(
        db, "SELECT id, start, activity, metres, count(*) OVER () FROM workout ORDER BY start");
    for (size_t i = 0; read.Step(); ++i) {
        or_outing o{};
        std::snprintf(o.id, sizeof o.id, "%s", read.Text(0).c_str());
        std::snprintf(o.start_local, sizeof o.start_local, "%s", read.Text(1).c_str());
        std::snprintf(o.source_type, sizeof o.source_type, "%s", read.Text(2).c_str());
        o.distance_m = read.Number(3);
        o.calories = std::nan("");
        if (cb(user, &o, i, static_cast<size_t>(read.Integer(4))) != 0)
            break;
    }
    return read.Ok() ? 0 : Fail(err, errlen, db.Error());
}

inline int Points(void *handle, const char *outing_id, or_point_cb cb, void *user, char *err, size_t errlen)
{
    openrider::provider::SqliteStatement read(static_cast<Handle *>(handle)->store.Database(),
                                              "SELECT metres FROM workout WHERE id = ?");
    read.Bind(1, std::string(outing_id));
    if (!read.Step())
        return Fail(err, errlen, std::string("no workout ") + outing_id);
    or_point p{};
    p.dist_m = read.Number(0);
    cb(user, &p);
    return 0;
}

inline int Attributes(void *handle, or_attribute_cb cb, void *user, char *err, size_t errlen)
{
    return openrider::provider::ListAttributes(static_cast<Handle *>(handle)->store, cb, user, err, errlen);
}

inline int SetEdit(void *handle, const char *id, const char *key, const char *value, char *err, size_t errlen)
{
    return openrider::provider::SetEdit(static_cast<Handle *>(handle)->store, id, key, value, err, errlen);
}

inline int Sync(void *handle, or_sync_cb cb, void *user, char *err, size_t errlen)
{
    Handle *h = static_cast<Handle *>(handle);
    openrider::provider::SqliteDatabase &db = h->store.Database();
    std::vector<std::string> listed;
    size_t done = 0;
    int fetched = 0;
    for (const auto &[id, workout] : h->cloud->workouts) {
        if (cb(user, done++, h->cloud->workouts.size(), id.c_str()) != 0)
            return h->store.RecordListing(listed, false).Ok() ? Fail(err, errlen, "cancelled") : 1;
        listed.push_back(id);
        openrider::provider::SqliteStatement have(db, "SELECT revision FROM workout WHERE id = ?");
        have.Bind(1, id);
        if (have.Step() && have.Integer(0) == workout.revision)
            continue;  // unchanged: not downloaded again
        if (h->cloud->fail_after >= 0 && fetched >= h->cloud->fail_after) {
            h->store.RecordListing(listed, false);
            return Fail(err, errlen, "network down");
        }
        ++fetched;
        ++h->cloud->downloads;
        openrider::provider::SqliteStatement write(db, "INSERT OR REPLACE INTO workout VALUES (?, ?, ?, ?, ?)");
        write.Bind(1, id);
        write.Bind(2, int64_t{workout.revision});
        write.Bind(3, workout.start);
        write.Bind(4, workout.activity);
        write.Bind(5, workout.metres);
        if (!write.Run())
            return Fail(err, errlen, db.Error());
    }
    const openrider::sdk::Status recorded = h->store.RecordListing(listed, true);
    return recorded.Ok() ? 0 : Fail(err, errlen, recorded.error);
}

/// The plugin's functions.
inline const or_input_vtable kVtable = {sizeof(or_input_vtable), Open, Close, List, Points, Attributes, SetEdit, Sync};

} // namespace fake
