#include "core/outing_index.h"

#include <openrider/provider/sqlite_statement.h>
#include <openrider/provider/sqlite_transaction.h>

#include <cstdio>
#include <iterator>

namespace core {

namespace {

using openrider::provider::SqliteStatement;
using openrider::provider::SqliteTransaction;
using openrider::sdk::Result;
using openrider::sdk::Status;

// Version of the tables below; a file of another one is started afresh.
constexpr int kVersion = 1;

const char kDropSchema[] = "DROP TABLE IF EXISTS outing; DROP TABLE IF EXISTS account; DROP TABLE IF EXISTS person;";
const char kSchema[] =
    "CREATE TABLE person (id INTEGER PRIMARY KEY, name TEXT NOT NULL UNIQUE);"
    "CREATE TABLE account (id INTEGER PRIMARY KEY, person INTEGER NOT NULL REFERENCES person (id),"
    " provider TEXT NOT NULL, name TEXT NOT NULL, scan INTEGER NOT NULL DEFAULT 0, UNIQUE (provider, name));"
    "CREATE TABLE outing (account INTEGER NOT NULL REFERENCES account (id), native_id TEXT NOT NULL,"
    " id TEXT NOT NULL, position INTEGER NOT NULL, scan INTEGER NOT NULL,"
    " sport TEXT NOT NULL, sub_sport TEXT NOT NULL, tag TEXT NOT NULL,"
    " confirmed INTEGER NOT NULL, type_edited INTEGER NOT NULL, hidden INTEGER NOT NULL, removed TEXT NOT NULL,"
    " duplicate_of TEXT NOT NULL,"
    " name TEXT NOT NULL, start_local TEXT NOT NULL, fit_sport TEXT NOT NULL, fit_sub_sport TEXT NOT NULL,"
    " source_type TEXT NOT NULL, avg_hr INTEGER NOT NULL, max_hr INTEGER NOT NULL,"
    " duration_s REAL, moving_s REAL, distance_m REAL, ascent_m REAL, descent_m REAL, avg_speed_ms REAL,"
    " max_speed_ms REAL, start_lat REAL, start_lon REAL, min_alt_m REAL, max_alt_m REAL, avg_temp_c REAL,"
    " min_temp_c REAL, max_temp_c REAL, calories REAL, aerobic_te REAL, anaerobic_te REAL,"
    " PRIMARY KEY (account, native_id));"
    "CREATE INDEX outing_by_start ON outing (start_local);";

// The columns of `outing` an outing is read back from, in kSchema's order.
const char kColumns[] =
    "id, sport, sub_sport, tag, confirmed, type_edited, name, start_local, fit_sport, fit_sub_sport, source_type,"
    " avg_hr, max_hr, duration_s, moving_s, distance_m, ascent_m, descent_m, avg_speed_ms, max_speed_ms, start_lat,"
    " start_lon, min_alt_m, max_alt_m, avg_temp_c, min_temp_c, max_temp_c, calories, aerobic_te, anaerobic_te";

// or_outing's numbers, in the order of their columns.
constexpr double or_outing::*kNumbers[] = {
    &or_outing::duration_s,   &or_outing::moving_s,    &or_outing::distance_m,   &or_outing::ascent_m,
    &or_outing::descent_m,    &or_outing::avg_speed_ms, &or_outing::max_speed_ms, &or_outing::start_lat,
    &or_outing::start_lon,    &or_outing::min_alt_m,   &or_outing::max_alt_m,    &or_outing::avg_temp_c,
    &or_outing::min_temp_c,   &or_outing::max_temp_c,  &or_outing::calories,     &or_outing::aerobic_te,
    &or_outing::anaerobic_te};
constexpr int kNumberCount = static_cast<int>(std::size(kNumbers));

// Copies `text` into a field of or_outing.
template <size_t N>
void Copy(char (&field)[N], const std::string &text)
{
    std::snprintf(field, N, "%s", text.c_str());
}

} // namespace

Status OutingIndex::Open(const std::string &path)
{
    std::lock_guard<std::mutex> lock(mutex_);
    Status status = database_.Open(path);
    if (status.Ok())
        status = Ready();
    if (!status.Ok())
        database_.Close();
    return status;
}

Status OutingIndex::Ready()
{
    if (!database_.IsOpen())
        if (const Status opened = database_.Open(":memory:"); !opened.Ok())
            return opened;
    int64_t version = 0;
    {
        SqliteStatement read(database_, "PRAGMA user_version");
        version = read.Step() ? read.Integer(0) : 0;
        if (!read.Ok())
            return Status::Failure(database_.Error());
    }
    if (version == kVersion)
        return Status::Success();
    SqliteTransaction transaction(database_);
    Status status = transaction.Begun();
    if (status.Ok())
        status = database_.Exec(std::string(kDropSchema) + kSchema + "PRAGMA user_version = " + std::to_string(kVersion));
    return status.Ok() ? transaction.Commit() : status;
}

Result<int64_t> OutingIndex::AccountOf(const InputSet::Source &source)
{
    SqliteStatement person(database_, "INSERT OR IGNORE INTO person (name) VALUES (?)");
    person.Bind(1, source.person);
    SqliteStatement account(database_, "INSERT INTO account (person, provider, name)"
                                       " SELECT id, ?, ? FROM person WHERE name = ?"
                                       " ON CONFLICT (provider, name) DO UPDATE SET person = excluded.person");
    account.Bind(1, source.name);
    account.Bind(2, source.account);
    account.Bind(3, source.person);
    if (!person.Run() || !account.Run())
        return Result<int64_t>::Failure(database_.Error());
    SqliteStatement read(database_, "SELECT id FROM account WHERE provider = ? AND name = ?");
    read.Bind(1, source.name);
    read.Bind(2, source.account);
    return read.Step() ? Result<int64_t>::Success(read.Integer(0)) : Result<int64_t>::Failure(database_.Error());
}

Status OutingIndex::Replace(const InputSet &inputs, size_t source, const SourceScan &scan)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (const Status ready = Ready(); !ready.Ok())
        return ready;
    SqliteTransaction transaction(database_);
    if (!transaction.Begun().Ok())
        return transaction.Begun();
    const Result<int64_t> account = AccountOf(inputs.Sources()[source]);
    if (!account.Ok())
        return Status::Failure(account.error);
    SqliteStatement next(database_, "UPDATE account SET scan = scan + 1 WHERE id = ? RETURNING scan");
    next.Bind(1, account.value);
    const int64_t number = next.Step() ? next.Integer(0) : 0;
    if (!next.Run())
        return Status::Failure(database_.Error());

    std::string sql = "INSERT OR REPLACE INTO outing (account, native_id, position, scan, hidden, removed, duplicate_of, " +
                      std::string(kColumns) + ") VALUES (?";
    constexpr int kFirst = 8;  // the first of kColumns
    for (int i = 1; i < kFirst - 1 + 13 + kNumberCount; ++i)
        sql += ", ?";
    SqliteStatement write(database_, sql + ")");
    int64_t position = 0;
    auto put = [&](const Outing &outing, const std::string &native_id, const std::string &duplicate_of) {
        const or_outing &raw = outing.raw;
        write.Bind(1, account.value);
        write.Bind(2, native_id);
        write.Bind(3, position++);
        write.Bind(4, number);
        write.Bind(5, int64_t{outing.hidden});
        write.Bind(6, outing.removed);
        write.Bind(7, duplicate_of);
        int column = kFirst;
        for (const std::string &text : {std::string(raw.id), outing.type.sport, outing.type.sub_sport, outing.type.tag})
            write.Bind(column++, text);
        write.Bind(column++, int64_t{outing.confirmed});
        write.Bind(column++, int64_t{outing.type_edited});
        for (const char *text : {raw.name, raw.start_local, raw.fit_sport, raw.fit_sub_sport, raw.source_type})
            write.Bind(column++, std::string(text));
        write.Bind(column++, int64_t{raw.avg_hr});
        write.Bind(column++, int64_t{raw.max_hr});
        for (double or_outing::*value : kNumbers)
            write.Bind(column++, raw.*value);
        return write.Run();
    };
    bool written = true;
    for (const std::vector<Outing> *outings : {&scan.outings, &scan.withheld})
        for (const Outing &outing : *outings)
            written = written && put(outing, inputs.NativeId(outing.raw.id), "");
    for (const DuplicateOuting &duplicate : scan.duplicates)  // never assigned: its id is the native one
        written = written && put(duplicate.outing, duplicate.outing.raw.id, duplicate.kept);
    if (!written)
        return Status::Failure(database_.Error());
    if (scan.complete) {
        SqliteStatement gone(database_, "DELETE FROM outing WHERE account = ? AND scan <> ?");
        gone.Bind(1, account.value);
        gone.Bind(2, number);
        if (!gone.Run())
            return Status::Failure(database_.Error());
    }
    return transaction.Commit();
}

Result<std::vector<Outing>> OutingIndex::Outings(const InputSet::Source &source, size_t index)
{
    using Outings = Result<std::vector<Outing>>;
    std::lock_guard<std::mutex> lock(mutex_);
    if (const Status ready = Ready(); !ready.Ok())
        return Outings::Failure(ready.error);
    SqliteStatement read(database_, "SELECT " + std::string(kColumns) +
                                        " FROM outing WHERE account ="
                                        " (SELECT id FROM account WHERE provider = ?1 AND name = ?2)"
                                        " AND scan = (SELECT scan FROM account WHERE provider = ?1 AND name = ?2)"
                                        " AND hidden = 0 AND removed = '' AND duplicate_of = '' ORDER BY position");
    read.Bind(1, source.name);
    read.Bind(2, source.account);
    std::vector<Outing> outings;
    while (read.Step()) {
        Outing outing{};
        or_outing &raw = outing.raw;
        int column = 0;
        Copy(raw.id, read.Text(column++));
        outing.type.sport = read.Text(column++);
        outing.type.sub_sport = read.Text(column++);
        outing.type.tag = read.Text(column++);
        outing.confirmed = read.Integer(column++) != 0;
        outing.type_edited = read.Integer(column++) != 0;
        Copy(raw.name, read.Text(column++));
        Copy(raw.start_local, read.Text(column++));
        Copy(raw.fit_sport, read.Text(column++));
        Copy(raw.fit_sub_sport, read.Text(column++));
        Copy(raw.source_type, read.Text(column++));
        raw.avg_hr = static_cast<int32_t>(read.Integer(column++));
        raw.max_hr = static_cast<int32_t>(read.Integer(column++));
        for (double or_outing::*value : kNumbers)
            raw.*value = read.Number(column++);
        outing.source = index;
        outings.push_back(outing);
    }
    return read.Ok() ? Outings::Success(std::move(outings)) : Outings::Failure(database_.Error());
}

Status OutingIndex::SetType(const InputSet::Source &source, const std::string &native_id, const ActivityType &type)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (const Status ready = Ready(); !ready.Ok())
        return ready;
    SqliteStatement write(database_, "UPDATE outing SET sport = ?, sub_sport = ?, tag = ?, confirmed = 1, type_edited = 1"
                                     " WHERE native_id = ? AND account ="
                                     " (SELECT id FROM account WHERE provider = ? AND name = ?)");
    write.Bind(1, type.sport);
    write.Bind(2, type.sub_sport);
    write.Bind(3, type.tag);
    write.Bind(4, native_id);
    write.Bind(5, source.name);
    write.Bind(6, source.account);
    return write.Run() ? Status::Success() : Status::Failure(database_.Error());
}

Status OutingIndex::Forget(const InputSet::Source &source, const std::string &native_id)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (const Status ready = Ready(); !ready.Ok())
        return ready;
    SqliteStatement drop(database_, "DELETE FROM outing WHERE native_id = ? AND account ="
                                    " (SELECT id FROM account WHERE provider = ? AND name = ?)");
    drop.Bind(1, native_id);
    drop.Bind(2, source.name);
    drop.Bind(3, source.account);
    return drop.Run() ? Status::Success() : Status::Failure(database_.Error());
}

} // namespace core
