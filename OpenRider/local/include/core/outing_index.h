/// @file
/// The combined table: every outing of every account, whatever its provider.
#pragma once

#include "core/input_set.h"
#include "core/outing.h"
#include "core/source_scan.h"

#include <openrider/provider/sqlite_database.h>
#include <openrider/sdk/result.h>

#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace core {

// @impl 0f87-6b36-9001-7de9
/// The table standing in front of the providers' own: for each outing its
/// account (a person's, at a provider), its id there and a copy of its
/// summary, enough to list, sort and filter without asking a plugin. Points
/// stay with the plugins. It holds nothing of its own: a scan rebuilds it,
/// and a file of another version is started afresh. Thread-safe.
class OutingIndex {
public:
    /// Opens (or creates) the index at `path`. Never opened, or not opened
    /// successfully, it is kept in memory.
    openrider::sdk::Status Open(const std::string &path);

    /// Records a scan of source `source` of `inputs`. After a complete scan
    /// the outings the source no longer has leave the index; after one cut
    /// short they stay, but Outings() returns only the scan's.
    openrider::sdk::Status Replace(const InputSet &inputs, size_t source, const SourceScan &scan);

    /// The outings to show of an account, as its last scan read them, in
    /// the order its plugin gave: neither duplicates of another's, nor
    /// hidden, nor gone from the provider.
    /// @param source the account
    /// @param index its index in the InputSet, given to the outings
    openrider::sdk::Result<std::vector<Outing>> Outings(const InputSet::Source &source, size_t index);

    /// Records the type settled for outing `native_id` of account `source`.
    openrider::sdk::Status SetType(const InputSet::Source &source, const std::string &native_id,
                                   const ActivityType &type);

    /// Takes outing `native_id` of account `source` out (an import undone).
    openrider::sdk::Status Forget(const InputSet::Source &source, const std::string &native_id);

private:
    /// Opens the database in memory if none is open, and creates its tables.
    openrider::sdk::Status Ready();

    /// The key of `source`'s account, created as needed; the mutex held.
    openrider::sdk::Result<int64_t> AccountOf(const InputSet::Source &source);

    std::mutex mutex_;                             ///< one call at a time
    openrider::provider::SqliteDatabase database_;  ///< the index
};

} // namespace core
