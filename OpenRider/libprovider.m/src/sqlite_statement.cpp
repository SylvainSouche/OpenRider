#include <openrider/provider/sqlite_statement.h>

#include <sqlite3.h>

#include <cmath>

namespace openrider::provider {

SqliteStatement::SqliteStatement(const SqliteDatabase &database, const std::string &sql)
{
    ok_ = database.IsOpen() &&
          sqlite3_prepare_v2(database.Handle(), sql.c_str(), -1, &statement_, nullptr) == SQLITE_OK;
}

SqliteStatement::~SqliteStatement() { sqlite3_finalize(statement_); }

void SqliteStatement::Bind(int parameter, const std::string &value)
{
    ok_ = ok_ && sqlite3_bind_text(statement_, parameter, value.c_str(), static_cast<int>(value.size()),
                                   SQLITE_TRANSIENT) == SQLITE_OK;
}

void SqliteStatement::Bind(int parameter, double value)
{
    ok_ = ok_ && (std::isnan(value) ? sqlite3_bind_null(statement_, parameter)
                                    : sqlite3_bind_double(statement_, parameter, value)) == SQLITE_OK;
}

void SqliteStatement::Bind(int parameter, int64_t value)
{
    ok_ = ok_ && sqlite3_bind_int64(statement_, parameter, value) == SQLITE_OK;
}

void SqliteStatement::BindBytes(int parameter, const std::string &value)
{
    ok_ = ok_ && sqlite3_bind_blob(statement_, parameter, value.data(), static_cast<int>(value.size()),
                                   SQLITE_TRANSIENT) == SQLITE_OK;
}

bool SqliteStatement::Step()
{
    if (!ok_)
        return false;
    const int rc = sqlite3_step(statement_);
    ok_ = rc == SQLITE_ROW || rc == SQLITE_DONE;
    return rc == SQLITE_ROW;
}

bool SqliteStatement::Run()
{
    while (Step()) {
    }
    if (ok_)
        ok_ = sqlite3_reset(statement_) == SQLITE_OK;
    return ok_;
}

std::string SqliteStatement::Text(int column) const
{
    const unsigned char *text = sqlite3_column_text(statement_, column);
    return text ? reinterpret_cast<const char *>(text) : "";
}

double SqliteStatement::Number(int column) const
{
    return sqlite3_column_type(statement_, column) == SQLITE_NULL ? std::nan("")
                                                                  : sqlite3_column_double(statement_, column);
}

int64_t SqliteStatement::Integer(int column) const { return sqlite3_column_int64(statement_, column); }

std::string SqliteStatement::Bytes(int column) const
{
    const void *bytes = sqlite3_column_blob(statement_, column);  // before its size
    const int size = sqlite3_column_bytes(statement_, column);
    return bytes ? std::string(static_cast<const char *>(bytes), static_cast<size_t>(size)) : std::string();
}

} // namespace openrider::provider
