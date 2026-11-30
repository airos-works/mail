#pragma once
#include "Provider.h"
#include <chrono>
#include <functional>
#include <memory>
#include <string>
#include <vector>

// Proton Mail without a separate Bridge application. Mail runs the Bridge
// engine as a private helper process: the person signs in to Proton in Mail,
// the engine keeps the session, decrypts and synchronizes the mailbox, and
// serves it to Mail over local IMAP and SMTP. Mail asks the running engine for
// those servers' ports, certificate and password each time it connects, so
// nothing about them is typed in or stored.
namespace mail {
struct ProtonUser {
    std::string id, username, state; // state: connected, locked or signed-out
    std::vector<std::string> addresses; // The first is the primary address.
    std::string password; // For the local servers; only while connected.
    bool synced=false; // The engine has downloaded the whole mailbox once.
    bool syncing=false;
    double progress=0; // 0…1 of that first download.
    bool connected() const { return state=="connected"; }
    bool signedOut() const { return state=="signed-out"; }
};
struct ProtonState {
    bool ready=false; // The local servers listen and the saved sign-ins were loaded.
    bool online=true;
    int imapPort=0,smtpPort=0;
    std::string certificate; // PEM of the local servers' certificate.
    std::string version;
    std::vector<ProtonUser> users;
    const ProtonUser* user(const std::string& id) const;
    // The user that owns an address, or that has this username.
    const ProtonUser* find(const std::string& addressOrUsername) const;
};
// One step of a sign-in. step: 2fa, mailbox-password, human-verification
// (open url in a browser, then sign in again with verified), done or error.
// code names a failure for callers that word their own text; message is
// ready to show.
struct ProtonLogin { std::string step,username,user,url,code,message; };
struct ProtonSync { std::string user,state,message; double progress=0,remaining=0; }; // state: started, progress, finished, failed
struct ProtonProblem { std::string code,message,user; bool fatal=false; };
// Callbacks run on the engine's reader thread; marshal UI work to a looper.
struct ProtonListener {
    std::function<void(const ProtonState&)> state;
    std::function<void(const ProtonLogin&)> login;
    std::function<void(const ProtonSync&)> sync;
    std::function<void(const ProtonProblem&)> problem;
};
struct ProtonOptions {
    std::string executable; // The engine helper.
    std::vector<std::string> arguments; // Passed before the directories; tests only.
    std::string settings,cache; // Directories the engine owns.
    // Base64 of at least 32 random bytes that encrypt the engine's vault of
    // sessions. Called by start(); the caller keeps it in the system key store.
    std::function<std::string()> vaultKey;
};
class ProtonEngine {
public:
    explicit ProtonEngine(ProtonOptions);
    ~ProtonEngine();
    ProtonEngine(const ProtonEngine&)=delete;
    ProtonEngine& operator=(const ProtonEngine&)=delete;
    // Starts the helper unless it runs. Throws NetworkError when it cannot.
    void start();
    // Asks the helper to finish, waits for it, and stops it if it does not.
    void stop();
    // Stops for good: later starts fail as cancelled. For Mail's own exit,
    // where a waiting worker must not bring the helper back.
    void close();
    bool running() const;
    ProtonState state() const;
    // Starts the helper if needed and waits until it is ready.
    ProtonState waitReady(const std::atomic<bool>& cancelled,std::chrono::seconds timeout=std::chrono::seconds(90));
    void login(const std::string& username,const std::string& password,bool verified=false);
    void twoFactor(const std::string& code);
    void mailboxPassword(const std::string& password);
    void abortLogin();
    void signOut(const std::string& user); // Keeps the downloaded mailbox.
    void remove(const std::string& user); // Signs out and deletes the engine's copy.
    int listen(ProtonListener);
    void unlisten(int);
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
// A Proton account as the IMAP and SMTP code needs it right now: the local
// endpoints and password of its signed-in user. Throws NetworkError with
// Authentication when the person has to sign in again, Connection when the
// engine has not connected the user yet.
struct ProtonSession { Account account; std::string password; };
ProtonSession protonSession(const ProtonState&,const Account&);
// The stored form of a Proton account for a signed-in user. An existing
// account keeps its name and settings.
Account protonAccount(const ProtonUser&,Account existing={});
}
