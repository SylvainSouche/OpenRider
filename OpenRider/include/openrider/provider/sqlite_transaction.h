/// @file
/// A SQLite transaction, all or nothing.
#pragma once

#include <openrider/provider/sqlite_database.h>

namespace openrider::provider {

/// A write transaction begun with the object and rolled back with it unless
/// Commit() succeeded.
class SqliteTransaction {
public:
    /// Begins a transaction on `database`, which must outlive it.
    explicit SqliteTransaction(SqliteDatabase &database);
    ~SqliteTransaction();
    SqliteTransaction(const SqliteTransaction &) = delete;
    SqliteTransaction &operator=(const SqliteTransaction &) = delete;

    /// Whether the transaction began.
    const sdk::Status &Begun() const { return begun_; }

    /// Makes the changes permanent.
    sdk::Status Commit();

private:
    SqliteDatabase &database_;  ///< the database
    sdk::Status begun_;         ///< how BEGIN went
    bool open_ = false;         ///< neither committed nor rolled back
};

} // namespace openrider::provider
