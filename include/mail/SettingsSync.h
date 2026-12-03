#pragma once
#include "GoogleOAuth.h"
#include "Model.h"
#include <functional>
#include <set>
#include <string>
#include <utility>
#include <vector>

// Settings sync: air/OS's cloud_storage_server keeps Mail's accounts the same
// on all of a person's computers. It runs Mail with --settings-sync-export DIR
// or --settings-sync-import DIR (src/ui/Main.cpp handles them); this is the
// part that needs no Haiku: the portable form of an account and the merge.
//
// The portable form is the same on every computer for the same settings, so
// the server can tell changes by hashing it: an account is identified by its
// credential identifier (random, made when the account was added, and carried
// to the other computers), and holds no row IDs, paths, sync positions or
// access tokens. Certificates travel as their PEM text.
namespace mail {
struct SyncedAccount {
    Account account; // id: the local row, 0 for an incoming account.
    // IMAP and POP3: the passwords from the key store.
    bool hasPasswords=false;
    std::string incomingPassword,outgoingPassword;
    // Google: the client and refresh token (never the access token, which
    // changes every hour; the next check gets one).
    bool hasGoogle=false;
    GoogleTokens google;
};
// Accounts that go to the other computers: not Mail's own "On this computer".
bool settingsSyncable(const Account&);
// A certificate as it travels: the normalized PEM of the stored text or of the
// file the stored path names (empty stays empty). Throws when the file cannot
// be read or holds no certificate.
std::string portableCertificate(const std::string& stored);
// The portable form of a local account. The certificates must already be
// PEM text (portableCertificate). Drops what belongs to this computer only: a
// Proton Mail Bridge account's password and certificate are the local
// Bridge's own.
SyncedAccount portableAccount(const SyncedAccount&);
// One account's file, and back. decode validates everything and throws
// std::invalid_argument for a damaged or foreign file.
std::string encodeSyncedAccount(const SyncedAccount&);
SyncedAccount decodeSyncedAccount(const std::string&);
// The list of removed accounts' identifiers, sorted, and back.
std::string encodeRemovedAccounts(const std::set<std::string>&);
std::set<std::string> decodeRemovedAccounts(const std::string&);
bool validSyncId(const std::string&);
// What the server knows of an account regardless of its identifier: two
// accounts with the same key are the same mailbox.
std::string settingsSyncKey(const Account&);
// The two sets settings sync keeps in Mail's database: the identifiers of the
// accounts in the set this computer last exported or imported, and those of
// accounts removed on some computer after they were synced.
struct SettingsSyncState {
    std::set<std::string> synced,removed;
    std::set<std::string> protonRemovals; // Proton users whose engine copy Mail still has to delete.
    bool operator==(const SettingsSyncState& o) const { return synced==o.synced && removed==o.removed && protonRemovals==o.protonRemovals; }
};
// The removed accounts to export: those removed before, and the synced ones
// that are no longer here (removed on this computer since).
std::set<std::string> settingsSyncRemoved(const std::vector<SyncedAccount>& local,const SettingsSyncState&);
// The merge of another computer's accounts into this computer's.
struct SettingsSyncPlan {
    std::vector<SyncedAccount> add;
    // The local account (with its row ID) and the incoming version. When the
    // identifiers differ, the local account was set up here separately and
    // becomes the incoming one (its mail stays).
    std::vector<std::pair<SyncedAccount,SyncedAccount>> update;
    std::vector<Account> remove;
    std::set<std::string> removed; // The removed identifiers to keep.
};
// Adds the missing accounts and updates the changed ones. Removes a local
// account only when another computer removed it: when it is in incomingRemoved
// (another computer had it, so it was synced). An account that was never
// synced stays and goes out with the next export. An account removed here
// does not come back.
SettingsSyncPlan planSettingsImport(const std::vector<SyncedAccount>& local,const std::vector<SyncedAccount>& incoming,
    const std::set<std::string>& incomingRemoved,const SettingsSyncState&);

// The key store, as the export and import use it (the application passes
// BKeyStore; tests a map). find returns false when the account has no key.
struct SettingsSyncKeys {
    std::function<bool(const Account&,std::string& incoming,std::string& outgoing)> find;
    std::function<void(const Account&,const std::string& incoming,const std::string& outgoing)> save;
    std::function<void(const Account&)> remove;
};
// The exchanged folder:
//   accounts/<identifier>.json  one per account (encodeSyncedAccount)
//   removed.json                accounts removed after they were synced
//   google-client.json          the Google desktop client, when there is one
// google-client.json and certificates/ are beside the database (for the
// default database ~/config/settings/Mail). Without a database nothing is
// exported: Mail is not set up here.
void exportSettings(const std::string& database,const std::string& directory,const SettingsSyncKeys&);
// Merges a folder that exportSettings wrote on another computer. Returns an
// empty string, or a line for the person when something could not be
// brought in (the rest is). Throws when nothing could be.
std::string importSettings(const std::string& database,const std::string& directory,const SettingsSyncKeys&);
// Writes directory/.result: "ok" or one line saying what failed. Last.
void writeSettingsSyncResult(const std::string& directory,const std::string& result);
}
