// Settings sync: the exchanged folder (see SettingsSync.h).
#include "mail/SettingsSync.h"
#include "mail/Certificates.h"
#include "mail/Repair.h"
#include "mail/Store.h"
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <stdexcept>

namespace mail {
namespace {
namespace fs=std::filesystem;
constexpr const char* kGoogleClient="google-client.json";
constexpr const char* kGoogleOutgoing="google-oauth-v1"; // What Mail stores as a Google account's outgoing secret.
constexpr std::uintmax_t kMaxFile=1024*1024;
std::string parent(const std::string& path)
{
    auto folder=fs::path(path).parent_path();
    return folder.empty()?std::string("."):folder.string();
}
bool exists(const std::string& path) { std::error_code ec; return fs::exists(path,ec); }
std::string readFile(const std::string& path)
{
    std::error_code ec; auto size=fs::file_size(path,ec);
    if (ec || size>kMaxFile) throw std::runtime_error("Mail could not read “"+path+"”.");
    std::ifstream file(path,std::ios::binary); std::ostringstream data;
    if (!file || !(data<<file.rdbuf())) {
        if (size==0) return {};
        throw std::runtime_error("Mail could not read “"+path+"”.");
    }
    return data.str();
}
// Written beside its name, flushed, then renamed over it: a reader sees the
// old file or the new one.
void writeFile(const std::string& path,const std::string& data)
{
    auto pending=path+".new";
    int fd=::open(pending.c_str(),O_WRONLY|O_CREAT|O_TRUNC,0600);
    bool ok=fd>=0;
    for (std::size_t done=0;ok && done<data.size();) {
        auto n=::write(fd,data.data()+done,data.size()-done);
        if (n<=0) ok=false; else done+=static_cast<std::size_t>(n);
    }
    if (fd>=0) { ok=::fsync(fd)==0 && ok; ok=::close(fd)==0 && ok; }
    if (!ok || ::rename(pending.c_str(),path.c_str())!=0) {
        ::unlink(pending.c_str());
        throw std::runtime_error("Mail could not write “"+path+"”.");
    }
}
void makeFolder(const std::string& path)
{
    if (::mkdir(path.c_str(),0700)!=0 && errno!=EEXIST) throw std::runtime_error("Mail could not create the folder “"+path+"”.");
}
struct Local {
    std::vector<SyncedAccount> accounts; // Certificates as PEM text.
    std::map<std::string,Account> stored; // By identifier, as the database has them.
};
// strict: a certificate file that cannot be read fails the export rather than
// telling the other computers the account trusts no certificate. The import
// goes on without it: the incoming version replaces it.
Local localAccounts(Store& store,const SettingsSyncKeys& keys,bool strict)
{
    Local local;
    for (const auto& a : store.accounts()) {
        if (!settingsSyncable(a)) continue;
        SyncedAccount s; s.account=a;
        if (a.provider!=Provider::ProtonBridge) for (auto* e : {&s.account.incoming,&s.account.outgoing}) {
            try { e->certificate=portableCertificate(e->certificate); }
            catch (const std::exception& error) {
                if (strict) throw std::runtime_error("“"+a.name+"”: "+error.what());
                e->certificate="unreadable:"+e->certificate; // Never equal to an incoming certificate.
            }
        }
        std::string incoming,outgoing;
        if ((a.provider==Provider::Imap || a.provider==Provider::Pop3 || a.provider==Provider::Gmail) && keys.find(a,incoming,outgoing)) {
            if (a.provider==Provider::Gmail) {
                try { s.google=parseGoogleTokens(incoming); s.hasGoogle=true; } catch (const std::exception&) {}
            } else { s.hasPasswords=true; s.incomingPassword=incoming; s.outgoingPassword=outgoing; }
        }
        local.stored[a.credentialId]=a;
        local.accounts.push_back(std::move(s));
    }
    return local;
}
std::string certificateName(const std::string& host,int port)
{
    std::string name;
    for (unsigned char c : host) name+=std::isalnum(c) || c=='.' || c=='-'?static_cast<char>(c):'_';
    if (name.empty()) name="server";
    return name+"-"+std::to_string(port);
}
// As Accounts saves a trusted certificate: a file in certificates/ beside the
// database. An existing file with the same certificate is used again.
std::string saveCertificate(const std::string& folder,const std::string& pem,const std::string& host,int port)
{
    if (pem.empty()) return {};
    auto directory=folder+"/certificates"; makeFolder(directory);
    auto base=certificateName(host,port);
    for (int n=1;n<100;++n) {
        auto path=directory+"/"+base+(n==1?std::string():"-"+std::to_string(n))+".pem";
        if (exists(path)) {
            try { if (portableCertificate(path)==pem) return path; } catch (const std::exception&) {}
            continue;
        }
        writeFile(path,pem); return path;
    }
    throw std::runtime_error("Mail could not save the trusted certificate for "+host+".");
}
bool sameSettings(const Account& a,const Account& b)
{
    auto same=[](const Endpoint& x,const Endpoint& y) {
        return x.host==y.host && x.port==y.port && x.security==y.security && x.username==y.username && x.certificate==y.certificate;
    };
    return a.name==b.name && a.email==b.email && a.provider==b.provider && a.unified==b.unified && a.sentMode==b.sentMode
        && a.sentFolder==b.sentFolder && a.maxMessageMiB==b.maxMessageMiB && same(a.incoming,b.incoming) && same(a.outgoing,b.outgoing);
}
bool sameGoogle(const SyncedAccount& a,const SyncedAccount& b)
{
    return a.google.client.id==b.google.client.id && a.google.client.secret==b.google.client.secret
        && a.google.refresh==b.google.refresh && a.google.scope==b.google.scope;
}
// The incoming secrets, when they differ from this computer's.
void saveSecrets(const SettingsSyncKeys& keys,const Account& account,const SyncedAccount* mine,const SyncedAccount& theirs)
{
    if (theirs.hasPasswords && !(mine && mine->hasPasswords && mine->incomingPassword==theirs.incomingPassword && mine->outgoingPassword==theirs.outgoingPassword))
        keys.save(account,theirs.incomingPassword,theirs.outgoingPassword);
    if (theirs.hasGoogle && !(mine && mine->hasGoogle && sameGoogle(*mine,theirs))) {
        // The access token stays behind; the next check gets one.
        auto tokens=theirs.google; tokens.access="expired"; tokens.expires=1;
        keys.save(account,serializeGoogleTokens(tokens),kGoogleOutgoing);
    }
}
}

void exportSettings(const std::string& database,const std::string& directory,const SettingsSyncKeys& keys)
{
    // Mail has not been used here: there is nothing to give the others.
    if (!exists(database)) return;
    if (StoreNeedsRepair(database)) throw std::runtime_error("Open Mail first: it has to repair its database.");
    Store store(database);
    auto local=localAccounts(store,keys,true);
    auto state=store.settingsSyncState();
    auto removed=settingsSyncRemoved(local.accounts,state);
    std::set<std::string> ids;
    if (!local.accounts.empty()) makeFolder(directory+"/accounts");
    for (const auto& a : local.accounts) {
        ids.insert(a.account.credentialId);
        // Only what the other computers can read back: an account that this
        // version of Mail would refuse there stays here (and is not removed
        // there either).
        std::string text;
        try { text=encodeSyncedAccount(a); decodeSyncedAccount(text); }
        catch (const std::exception& error) {
            std::fprintf(stderr,"Mail settings sync: “%s” stays on this computer: %s\n",a.account.name.c_str(),error.what());
            continue;
        }
        writeFile(directory+"/accounts/"+a.account.credentialId+".json",text);
    }
    if (!removed.empty()) writeFile(directory+"/removed.json",encodeRemovedAccounts(removed));
    auto client=parent(database)+"/"+kGoogleClient;
    if (exists(client)) writeFile(directory+"/"+kGoogleClient,readFile(client));
    state.synced=ids; state.removed=removed;
    store.saveSettingsSyncState(state);
}

std::string importSettings(const std::string& database,const std::string& directory,const SettingsSyncKeys& keys)
{
    // Everything is read and checked before anything here changes.
    std::vector<SyncedAccount> incoming;
    auto accounts=directory+"/accounts";
    if (exists(accounts)) {
        for (const auto& entry : fs::directory_iterator(accounts)) {
            auto name=entry.path().filename().string();
            if (name.size()!=37 || name.compare(32,5,".json")!=0 || !validSyncId(name.substr(0,32))) continue;
            auto account=decodeSyncedAccount(readFile(entry.path().string()));
            if (account.account.credentialId!=name.substr(0,32)) throw std::invalid_argument("The account settings from the other computer are damaged.");
            incoming.push_back(std::move(account));
        }
    }
    std::set<std::string> removed;
    if (exists(directory+"/removed.json")) removed=decodeRemovedAccounts(readFile(directory+"/removed.json"));
    std::string client;
    bool hasClient=exists(directory+"/"+kGoogleClient);
    if (hasClient) {
        client=readFile(directory+"/"+kGoogleClient);
        try { parseGoogleClient(client); } catch (const std::exception&) { throw std::invalid_argument("The Google client file from the other computer is damaged."); }
    }

    // Nothing to bring to a computer where Mail is not set up.
    if (incoming.empty() && !hasClient && !exists(database)) return {};
    auto folder=parent(database);
    makeFolder(folder); ::chmod(folder.c_str(),0700);
    if (StoreNeedsRepair(database)) throw std::runtime_error("Open Mail first: it has to repair its database.");
    if (hasClient) {
        auto path=folder+"/"+kGoogleClient;
        if (!exists(path) || readFile(path)!=client) writeFile(path,client);
    }
    Store store(database);
    auto local=localAccounts(store,keys,false);
    auto state=store.settingsSyncState();
    auto plan=planSettingsImport(local.accounts,incoming,removed,state);
    std::vector<std::string> problems;
    auto materialize=[&](Account a,const Account* stored) {
        if (a.provider==Provider::ProtonBridge) {
            // The local Bridge's own certificate stays.
            a.incoming.certificate=stored?stored->incoming.certificate:""; a.outgoing.certificate=stored?stored->outgoing.certificate:"";
            return a;
        }
        for (auto [theirs,mine] : {std::pair<Endpoint*,const Endpoint*>{&a.incoming,stored?&stored->incoming:nullptr},{&a.outgoing,stored?&stored->outgoing:nullptr}}) {
            std::string current="\x01"; // Matches nothing: no account here, or its certificate cannot be read.
            if (mine) { try { current=portableCertificate(mine->certificate); } catch (const std::exception&) {} }
            if (current==theirs->certificate) theirs->certificate=mine->certificate;
            else theirs->certificate=saveCertificate(folder,theirs->certificate,theirs->host,theirs->port);
        }
        return a;
    };
    for (const auto& theirs : plan.add) {
        auto a=materialize(theirs.account,nullptr); a.id=0; a.credentialId.clear();
        try {
            a.id=store.saveAccount(a);
            try { store.setCredentialId(a.id,theirs.account.credentialId); }
            catch (...) { store.removeAccount(a.id); throw; }
        } catch (const std::invalid_argument& error) {
            problems.push_back("Mail could not add “"+theirs.account.name+"”: "+error.what());
            continue;
        }
        a.credentialId=theirs.account.credentialId;
        saveSecrets(keys,a,nullptr,theirs);
    }
    for (const auto& [mine,theirs] : plan.update) {
        const auto& stored=local.stored.at(mine.account.credentialId);
        auto a=materialize(theirs.account,&stored); a.id=stored.id;
        if (stored.credentialId!=theirs.account.credentialId) {
            // Set up here separately: it takes the other computer's identifier,
            // and its key moves along.
            store.setCredentialId(a.id,theirs.account.credentialId);
            std::string incomingKey,outgoingKey;
            if (keys.find(stored,incomingKey,outgoingKey)) { keys.save(a,incomingKey,outgoingKey); keys.remove(stored); }
        }
        if (!sameSettings(a,stored)) {
            try { store.saveAccount(a); }
            catch (const std::invalid_argument& error) {
                problems.push_back("Mail kept “"+stored.name+"” as it is on this computer: "+error.what());
            }
        }
        saveSecrets(keys,a,&mine,theirs);
    }
    for (const auto& account : plan.remove) {
        try { store.removeAccount(account.id); }
        catch (const std::invalid_argument& error) {
            problems.push_back("Mail could not remove “"+account.name+"”: "+error.what());
            continue;
        }
        // A Proton account's mailbox is the engine's: Mail asks it to delete
        // its copy when it next runs. Other accounts have a key.
        if (account.provider==Provider::Proton) state.protonRemovals.insert(account.incoming.username);
        else try { keys.remove(account); } catch (const std::exception&) {}
    }
    state.synced.clear();
    for (const auto& a : store.accounts()) {
        if (settingsSyncable(a)) state.synced.insert(a.credentialId);
        // Signed in again under the same Proton user: its mailbox stays.
        if (a.provider==Provider::Proton) state.protonRemovals.erase(a.incoming.username);
    }
    state.removed=plan.removed;
    store.saveSettingsSyncState(state);
    if (problems.empty()) return {};
    auto result=problems.front();
    if (problems.size()>1) result+=" (and "+std::to_string(problems.size()-1)+" more)";
    return result;
}

void writeSettingsSyncResult(const std::string& directory,const std::string& result)
{
    std::string line=result.empty()?std::string("ok"):result;
    for (char& c : line) if (c=='\n' || c=='\r') c=' ';
    writeFile(directory+"/.result",line+"\n");
}
}
