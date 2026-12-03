#pragma once
#include "mail/Gmail.h"
#include "mail/Proton.h"
#include "mail/SettingsSync.h"

namespace mail::ui {
struct Credentials { std::string incoming; std::string outgoing; };
Credentials LoadCredentials(const Account&);
// False when the account has no key (LoadCredentials says to enter it).
bool FindCredentials(const Account&,Credentials&);
// The key store as settings sync reads and writes it (mail/SettingsSync.h).
SettingsSyncKeys SettingsSyncKeyStore();
void SaveCredentials(const Account&,const Credentials&);
void RemoveCredentials(const Account&);
// Production uses Google's fixed endpoints and the system browser. Tests can
// supply an isolated HTTPS fixture without persisting endpoint overrides.
struct GoogleOptions {
    GoogleClient client;
    GoogleEndpoints endpoints;
    std::function<void(const std::string&)> launchBrowser;
};
GoogleClient ReadGoogleClient();
void OpenGoogleBrowser(const std::string&);
// Mail's own Proton engine: the helper beside Mail or in its package, its data
// in a "proton" folder beside the database (the cache folder for the default
// database), and its vault key in the system key store. Nothing starts until
// the engine is first used.
std::shared_ptr<ProtonEngine> MakeProtonEngine(const std::string& database);
// Sends a request to the engine from a worker of its own, starting the engine
// if needed. Returns at once; a request that cannot be made is dropped.
void AskProtonEngine(std::shared_ptr<ProtonEngine>,std::function<void(ProtonEngine&)>);
GoogleTokens LoadGoogleTokens(const Account&);
void SaveGoogleTokens(const Account&,const GoogleTokens&);
std::unique_ptr<GmailApi> ConnectGmail(const Account&,const std::atomic<bool>& cancelled,const GoogleEndpoints& = {});
void RevokeGoogleAccess(const Account&,const std::atomic<bool>& cancelled,const GoogleEndpoints& = {});
}
