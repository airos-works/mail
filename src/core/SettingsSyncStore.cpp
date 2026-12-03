#include "mail/Store.h"
#include "StoreSql.h"

#include <sqlite3.h>
#include <stdexcept>

namespace mail {
using namespace storage;
namespace {
// Kept in a table of its own that older versions of Mail leave alone, so
// that the schema version stays as it is.
constexpr const char* kCreate="CREATE TABLE IF NOT EXISTS settings_sync(kind TEXT NOT NULL,value TEXT NOT NULL,PRIMARY KEY(kind,value))";
bool hasTable(sqlite3* db)
{
    Statement s(db,"SELECT 1 FROM sqlite_schema WHERE type='table' AND name='settings_sync'"); return s.step();
}
std::set<std::string>* part(SettingsSyncState& state,const std::string& kind)
{
    if (kind=="synced") return &state.synced;
    if (kind=="removed") return &state.removed;
    if (kind=="proton-remove") return &state.protonRemovals;
    return nullptr;
}
SettingsSyncState read(sqlite3* db)
{
    SettingsSyncState state;
    if (!hasTable(db)) return state;
    Statement s(db,"SELECT kind,value FROM settings_sync");
    while (s.step()) if (auto* set=part(state,s.text(0))) set->insert(s.text(1));
    return state;
}
}
SettingsSyncState Store::settingsSyncState()
{
    std::lock_guard<std::mutex> guard(mutex_);
    return read(db_);
}
void Store::saveSettingsSyncState(const SettingsSyncState& state)
{
    std::lock_guard<std::mutex> guard(mutex_);
    // An unchanged database does not ask the server for another export.
    if (read(db_)==state) return;
    Transaction transaction(db_);
    exec(db_,kCreate);
    exec(db_,"DELETE FROM settings_sync");
    for (const auto& [kind,values] : {std::pair<const char*,const std::set<std::string>*>{"synced",&state.synced},
            {"removed",&state.removed},{"proton-remove",&state.protonRemovals}}) {
        for (const auto& value : *values) {
            Statement row(db_,"INSERT INTO settings_sync(kind,value) VALUES(?,?)");
            row.bind(1,std::string(kind)); row.bind(2,value); row.step();
        }
    }
    transaction.commit();
}
void Store::setCredentialId(Id account,const std::string& credentialId)
{
    std::lock_guard<std::mutex> guard(mutex_);
    if (!validSyncId(credentialId)) throw std::invalid_argument("This account identifier is invalid.");
    Transaction transaction(db_);
    Statement used(db_,"SELECT 1 FROM accounts WHERE credential_id=? AND id<>?"); used.bind(1,credentialId); used.bind(2,account);
    if (used.step()) throw std::invalid_argument("Another account already has this identifier.");
    Statement update(db_,"UPDATE accounts SET credential_id=? WHERE id=?"); update.bind(1,credentialId); update.bind(2,account); update.step();
    if (sqlite3_changes(db_)!=1) throw std::invalid_argument("This account was removed.");
    transaction.commit();
}
}
