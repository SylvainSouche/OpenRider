/// @file
/// A prepared SQLite statement.
#pragma once

#include <openrider/provider/sqlite_database.h>

#include <cstdint>
#include <string>

struct sqlite3_stmt;

namespace openrider::provider {

/// A prepared statement: bind its parameters (numbered from 1), run it with
/// Step() until it returns false, read its columns (numbered from 0). A
/// statement that could not be prepared does nothing and reports !Ok().
class SqliteStatement {
public:
    /// Prepares `sql` on `database`, which must outlive the statement.
    SqliteStatement(const SqliteDatabase &database, const std::string &sql);
    ~SqliteStatement();
    SqliteStatement(const SqliteStatement &) = delete;
    SqliteStatement &operator=(const SqliteStatement &) = delete;

    /// Binds a text.
    void Bind(int parameter, const std::string &value);
    /// Binds a number; NaN is stored as NULL.
    void Bind(int parameter, double value);
    /// Binds an integer.
    void Bind(int parameter, int64_t value);

    /// Binds bytes, a file's say.
    void BindBytes(int parameter, const std::string &value);

    /// Runs the statement up to its next row.
    /// @return a row is there; false at the end, or on an error (see Ok())
    bool Step();

    /// Runs a statement returning no row, then makes it ready to run again
    /// with other parameters.
    /// @return it succeeded
    bool Run();

    /// Nothing failed so far.
    bool Ok() const { return ok_; }

    /// Column `column` of the current row as text ("" for NULL).
    std::string Text(int column) const;
    /// As a number (NaN for NULL).
    double Number(int column) const;
    /// As an integer (0 for NULL).
    int64_t Integer(int column) const;

    /// As bytes ("" for NULL).
    std::string Bytes(int column) const;

private:
    sqlite3_stmt *statement_ = nullptr;  ///< the prepared statement
    bool ok_ = false;                    ///< prepared, and no error since
};

} // namespace openrider::provider
