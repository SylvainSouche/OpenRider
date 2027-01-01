/// @file
/// The database an input plugin keeps for one account.
#pragma once

#include <openrider/provider/sqlite_database.h>

#include <mutex>
#include <string>
#include <vector>

namespace openrider::provider {

/// An attribute of an outing (OR_ATTRIBUTE_* in openrider/input.h).
struct Attribute {
    std::string outing_id;  ///< the outing's id at the provider
    std::string key;        ///< e.g. "type"
    std::string value;      ///< e.g. "hiking/generic"
};

// @impl 0f87-6b36-9000-120e
/// One account's database. It holds, in tables of its own ("or_..."):
///  - the user's edits, never touched by a sync;
///  - which outings the provider had, and since when some are gone;
///  - named values telling where a sync got to.
///
/// The provider's data itself goes in tables the plugin defines, with
/// Migrate() and Database(): each provider's data keeps its own shape.
///
/// The file is created by the first write: a plugin whose user edits nothing
/// leaves nothing on disk. Thread-safe, but for the use of Database().
class ProviderStore {
public:
    /// Names the database file; "" for no store (writes then fail, reads
    /// find nothing).
    void SetPath(const std::string &path) { path_ = path; }

    /// Records the edit `key` of an outing; a null `value` takes it back.
    sdk::Status SetEdit(const std::string &outing_id, const std::string &key, const char *value);

    /// The edits of every outing, and "removed" for those gone from the
    /// provider.
    sdk::Result<std::vector<Attribute>> Attributes();

    /// Records the outings the provider lists now. Only a `complete`
    /// listing tells that an outing is gone: known before and not in
    /// `outing_ids`, it becomes "removed"; listed again, it no longer is.
    sdk::Status RecordListing(const std::vector<std::string> &outing_ids, bool complete);

    /// Keeps `value` under `name`, for the next sync.
    sdk::Status SetState(const std::string &name, const std::string &value);

    /// The value kept under `name`; "" if none.
    sdk::Result<std::string> State(const std::string &name);

    /// Creates or upgrades the plugin's own tables: `steps[i]` is the SQL
    /// taking them from version i to i + 1. Steps already run are skipped;
    /// each is all or nothing. Steps are only ever added at the end.
    sdk::Status Migrate(const std::vector<std::string> &steps);

    /// The database, open once Migrate() succeeded, for the plugin's own
    /// tables. The plugin synchronises its use of it.
    SqliteDatabase &Database() { return database_; }

private:
    /// Opens the database if it is not yet. For a read, a missing file is
    /// no error and stays missing: the database is then left closed.
    sdk::Status Ready(bool for_writing);

    /// SetState() with the database open and the mutex held.
    sdk::Status WriteState(const std::string &name, const std::string &value);

    /// State() with the mutex held; "" when the database is closed.
    sdk::Result<std::string> ReadState(const std::string &name);

    std::string path_;         ///< the file, "" for no store
    std::mutex mutex_;         ///< one call at a time
    SqliteDatabase database_;  ///< opened by Ready()
};

} // namespace openrider::provider
