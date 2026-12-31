#include <openrider/provider/sqlite_database.h>

#include <sqlite3.h>

#include <filesystem>
#include <system_error>

namespace openrider::provider {

SqliteDatabase::~SqliteDatabase() { Close(); }

sdk::Status SqliteDatabase::Open(const std::string &path)
{
    Close();
    path_ = path;
    const std::filesystem::path folder = std::filesystem::path(path).parent_path();
    std::error_code ec;  // a failure shows when SQLite opens the file
    if (path != ":memory:" && !folder.empty())
        std::filesystem::create_directories(folder, ec);
    if (sqlite3_open_v2(path.c_str(), &handle_, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr) != SQLITE_OK) {
        const std::string error = Error();
        Close();
        return sdk::Status::Failure(error);
    }
    // Another OpenRider may be writing: wait for it rather than fail.
    sqlite3_busy_timeout(handle_, 5000);
    return sdk::Status::Success();
}

void SqliteDatabase::Close()
{
    sqlite3_close(handle_);
    handle_ = nullptr;
}

sdk::Status SqliteDatabase::Exec(const std::string &sql)
{
    if (!handle_)
        return sdk::Status::Failure(Error());
    if (sqlite3_exec(handle_, sql.c_str(), nullptr, nullptr, nullptr) != SQLITE_OK)
        return sdk::Status::Failure(Error());
    return sdk::Status::Success();
}

std::string SqliteDatabase::Error() const
{
    return path_ + ": " + (handle_ ? sqlite3_errmsg(handle_) : "database not open");
}

} // namespace openrider::provider
