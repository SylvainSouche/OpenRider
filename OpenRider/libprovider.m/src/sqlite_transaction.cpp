#include <openrider/provider/sqlite_transaction.h>

namespace openrider::provider {

SqliteTransaction::SqliteTransaction(SqliteDatabase &database)
    : database_(database), begun_(database.Exec("BEGIN IMMEDIATE")), open_(begun_.Ok())
{
}

SqliteTransaction::~SqliteTransaction()
{
    if (open_)
        database_.Exec("ROLLBACK");
}

sdk::Status SqliteTransaction::Commit()
{
    if (!open_)
        return begun_.Ok() ? sdk::Status::Failure("transaction already ended") : begun_;
    sdk::Status committed = database_.Exec("COMMIT");
    open_ = !committed.Ok();  // a refused commit is rolled back
    return committed;
}

} // namespace openrider::provider
