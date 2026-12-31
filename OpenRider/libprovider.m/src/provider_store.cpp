#include <openrider/provider/provider_store.h>

#include <openrider/input.h>
#include <openrider/provider/sqlite_statement.h>
#include <openrider/provider/sqlite_transaction.h>

#include <cstdlib>
#include <filesystem>
#include <system_error>

namespace openrider::provider {

namespace {

// Version of the store's own tables.
constexpr int kStoreVersion = 1;
// The or_state entries holding the versions of the store's and the plugin's
// tables.
const char kStoreVersionName[] = "or.store_version";
const char kPluginVersionName[] = "or.plugin_version";

const char kSchema[] =
    "CREATE TABLE IF NOT EXISTS or_state (name TEXT PRIMARY KEY, value TEXT NOT NULL);"
    "CREATE TABLE IF NOT EXISTS or_edit (outing_id TEXT NOT NULL, key TEXT NOT NULL, value TEXT NOT NULL,"
    " PRIMARY KEY (outing_id, key));"
    "CREATE TABLE IF NOT EXISTS or_known (outing_id TEXT PRIMARY KEY, removed TEXT);";

} // namespace

sdk::Status ProviderStore::Ready(bool for_writing)
{
    if (database_.IsOpen())
        return sdk::Status::Success();
    if (path_.empty())
        return for_writing ? sdk::Status::Failure("no store configured") : sdk::Status::Success();
    std::error_code ec;
    if (!for_writing && !std::filesystem::exists(path_, ec))
        return sdk::Status::Success();
    sdk::Status status = database_.Open(path_);
    if (status.Ok())
        status = database_.Exec(kSchema);
    if (status.Ok()) {
        const sdk::Result<std::string> version = ReadState(kStoreVersionName);
        if (!version.Ok())
            status = sdk::Status::Failure(version.error);
        else if (version.value.empty())
            status = WriteState(kStoreVersionName, std::to_string(kStoreVersion));
        else if (std::atoi(version.value.c_str()) > kStoreVersion)
            status = sdk::Status::Failure(path_ + ": written by a newer OpenRider");
    }
    if (!status.Ok())
        database_.Close();
    return status;
}

sdk::Status ProviderStore::WriteState(const std::string &name, const std::string &value)
{
    SqliteStatement write(database_, "INSERT OR REPLACE INTO or_state VALUES (?, ?)");
    write.Bind(1, name);
    write.Bind(2, value);
    return write.Run() ? sdk::Status::Success() : sdk::Status::Failure(database_.Error());
}

sdk::Result<std::string> ProviderStore::ReadState(const std::string &name)
{
    if (!database_.IsOpen())
        return sdk::Result<std::string>::Success("");
    SqliteStatement read(database_, "SELECT value FROM or_state WHERE name = ?");
    read.Bind(1, name);
    const std::string value = read.Step() ? read.Text(0) : "";
    return read.Ok() ? sdk::Result<std::string>::Success(value) : sdk::Result<std::string>::Failure(database_.Error());
}

sdk::Status ProviderStore::SetEdit(const std::string &outing_id, const std::string &key, const char *value)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (key == OR_ATTRIBUTE_REMOVED)
        return sdk::Status::Failure("\"" + key + "\" is the provider's to say, not an edit");
    if (const sdk::Status ready = Ready(value != nullptr); !ready.Ok())
        return ready;
    if (!database_.IsOpen())
        return sdk::Status::Success();  // an edit taken back, none ever made
    SqliteStatement write(database_, value ? "INSERT OR REPLACE INTO or_edit VALUES (?, ?, ?)"
                                           : "DELETE FROM or_edit WHERE outing_id = ? AND key = ?");
    write.Bind(1, outing_id);
    write.Bind(2, key);
    if (value)
        write.Bind(3, std::string(value));
    return write.Run() ? sdk::Status::Success() : sdk::Status::Failure(database_.Error());
}

sdk::Result<std::vector<Attribute>> ProviderStore::Attributes()
{
    using Attributes = sdk::Result<std::vector<Attribute>>;
    std::lock_guard<std::mutex> lock(mutex_);
    if (const sdk::Status ready = Ready(false); !ready.Ok())
        return Attributes::Failure(ready.error);
    std::vector<Attribute> attributes;
    if (!database_.IsOpen())
        return Attributes::Success(attributes);
    SqliteStatement read(database_, "SELECT outing_id, key, value FROM or_edit"
                                    " UNION ALL SELECT outing_id, '" OR_ATTRIBUTE_REMOVED "', removed FROM or_known"
                                    " WHERE removed IS NOT NULL ORDER BY 1, 2");
    while (read.Step())
        attributes.push_back({read.Text(0), read.Text(1), read.Text(2)});
    return read.Ok() ? Attributes::Success(std::move(attributes)) : Attributes::Failure(database_.Error());
}

sdk::Status ProviderStore::RecordListing(const std::vector<std::string> &outing_ids, bool complete)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (const sdk::Status ready = Ready(true); !ready.Ok())
        return ready;
    SqliteTransaction transaction(database_);
    if (!transaction.Begun().Ok())
        return transaction.Begun();
    sdk::Status status = database_.Exec("CREATE TEMP TABLE IF NOT EXISTS or_listed (outing_id TEXT PRIMARY KEY);"
                                        "DELETE FROM or_listed;");
    if (!status.Ok())
        return status;
    SqliteStatement list(database_, "INSERT OR IGNORE INTO or_listed VALUES (?)");
    for (const std::string &id : outing_ids) {
        list.Bind(1, id);
        if (!list.Run())
            return sdk::Status::Failure(database_.Error());
    }
    status = database_.Exec("INSERT INTO or_known SELECT outing_id, NULL FROM or_listed WHERE true"
                            " ON CONFLICT (outing_id) DO UPDATE SET removed = NULL;");
    if (status.Ok() && complete)
        status = database_.Exec("UPDATE or_known SET removed = datetime('now') WHERE removed IS NULL"
                                " AND outing_id NOT IN (SELECT outing_id FROM or_listed);");
    return status.Ok() ? transaction.Commit() : status;
}

sdk::Status ProviderStore::SetState(const std::string &name, const std::string &value)
{
    std::lock_guard<std::mutex> lock(mutex_);
    const sdk::Status ready = Ready(true);
    return ready.Ok() ? WriteState(name, value) : ready;
}

sdk::Result<std::string> ProviderStore::State(const std::string &name)
{
    std::lock_guard<std::mutex> lock(mutex_);
    const sdk::Status ready = Ready(false);
    return ready.Ok() ? ReadState(name) : sdk::Result<std::string>::Failure(ready.error);
}

sdk::Status ProviderStore::Migrate(const std::vector<std::string> &steps)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (const sdk::Status ready = Ready(true); !ready.Ok())
        return ready;
    const sdk::Result<std::string> version = ReadState(kPluginVersionName);
    if (!version.Ok())
        return sdk::Status::Failure(version.error);
    const size_t from = static_cast<size_t>(std::strtoul(version.value.c_str(), nullptr, 10));
    if (from > steps.size())
        return sdk::Status::Failure(path_ + ": written by a newer version of the plugin");
    for (size_t step = from; step < steps.size(); ++step) {
        SqliteTransaction transaction(database_);
        sdk::Status status = transaction.Begun();
        if (status.Ok())
            status = database_.Exec(steps[step]);
        if (status.Ok())
            status = WriteState(kPluginVersionName, std::to_string(step + 1));
        if (status.Ok())
            status = transaction.Commit();
        if (!status.Ok())
            return status;
    }
    return sdk::Status::Success();
}

} // namespace openrider::provider
