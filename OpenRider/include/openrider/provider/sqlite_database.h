/// @file
/// A SQLite database, errors as Status.
#pragma once

#include <openrider/sdk/result.h>

#include <string>

struct sqlite3;

namespace openrider::provider {

/// One connection to a SQLite database, closed with the object. Not
/// synchronised: its owner makes sure one thread uses it at a time.
class SqliteDatabase {
public:
    SqliteDatabase() = default;
    ~SqliteDatabase();
    SqliteDatabase(const SqliteDatabase &) = delete;
    SqliteDatabase &operator=(const SqliteDatabase &) = delete;

    /// Opens `path` for reading and writing, creating the file and its
    /// folder as needed (":memory:" for a database in memory).
    sdk::Status Open(const std::string &path);

    /// Closes the connection, if open.
    void Close();

    /// A database is open.
    bool IsOpen() const { return handle_ != nullptr; }

    /// Runs `sql`: one or several statements returning nothing.
    sdk::Status Exec(const std::string &sql);

    /// The last error, prefixed with the database's path.
    std::string Error() const;

    /// The connection itself; nullptr when closed.
    sqlite3 *Handle() const { return handle_; }

private:
    std::string path_;           ///< as given to Open()
    sqlite3 *handle_ = nullptr;  ///< the connection
};

} // namespace openrider::provider
