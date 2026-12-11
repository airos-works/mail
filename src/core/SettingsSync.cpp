#include "mail/SettingsSync.h"
#include "mail/Certificates.h"
#include "mail/Provider.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <fstream>
#include <map>
#include <sstream>
#include <stdexcept>

namespace mail {
namespace {
using Json=nlohmann::json;
constexpr int kFormat=1;
constexpr std::size_t kMaxFile=1024*1024;
void require(bool ok,const std::string& why) { if (!ok) throw std::invalid_argument(why); }
std::string lower(std::string text)
{
    for (char& c : text) if (c>='A' && c<='Z') c=static_cast<char>(c-'A'+'a');
    return text;
}
const std::map<Provider,const char*>& providerNames()
{
    static const std::map<Provider,const char*> names{{Provider::Imap,"imap"},{Provider::Pop3,"pop3"},{Provider::Gmail,"gmail"},
        {Provider::ProtonBridge,"proton-bridge"},{Provider::Proton,"proton"}};
    return names;
}
const char* sentModeName(SentCopyMode mode)
{
    switch (mode) {
        case SentCopyMode::Automatic: return "automatic";
        case SentCopyMode::Upload: return "upload";
        case SentCopyMode::Server: return "server";
        case SentCopyMode::Local: return "local";
    }
    throw std::invalid_argument("Unknown Sent copy setting.");
}
Json endpoint(const Endpoint& e)
{
    return Json{{"host",e.host},{"port",e.port},{"security",e.security==Security::TLS?"tls":"starttls"},
        {"username",e.username},{"certificate",e.certificate}};
}
// Strict readers: a file that does not look exactly like one Mail wrote is
// refused rather than guessed at.
const Json& field(const Json& object,const char* key)
{
    auto item=object.find(key);
    require(item!=object.end(),std::string("The account settings have no “")+key+"”.");
    return *item;
}
std::string text(const Json& object,const char* key,std::size_t max=4096)
{
    const auto& value=field(object,key);
    require(value.is_string(),std::string("The account setting “")+key+"” is not text.");
    auto result=value.get<std::string>();
    require(result.size()<=max && result.find('\0')==std::string::npos,std::string("The account setting “")+key+"” is too long.");
    return result;
}
bool flag(const Json& object,const char* key)
{
    const auto& value=field(object,key);
    require(value.is_boolean(),std::string("The account setting “")+key+"” is not true or false.");
    return value.get<bool>();
}
Endpoint readEndpoint(const Json& object,const char* key)
{
    const auto& value=field(object,key);
    require(value.is_object(),std::string("The account setting “")+key+"” is not a server.");
    Endpoint e;
    e.host=text(value,"host",253); e.username=text(value,"username");
    const auto& port=field(value,"port");
    require(port.is_number_integer() && port.get<long long>()>=0 && port.get<long long>()<=65535,"An account has an invalid port.");
    e.port=port.get<int>();
    auto security=text(value,"security",16);
    require(security=="tls" || security=="starttls","An account has an invalid security setting.");
    e.security=security=="tls"?Security::TLS:Security::StartTLS;
    e.certificate=text(value,"certificate",kMaxFile);
    if (!e.certificate.empty()) {
        require(isPemText(e.certificate),"An account's certificate is not PEM text.");
        e.certificate=normalizePem(e.certificate);
    }
    return e;
}
// Google's tokens as they are stored, with an access token that has expired:
// the next check refreshes it.
GoogleTokens expiredTokens(GoogleTokens tokens)
{
    tokens.access="expired"; tokens.expires=1;
    serializeGoogleTokens(tokens); // Validates the client, token and scope.
    return tokens;
}
}

bool validSyncId(const std::string& id)
{
    return id.size()==32 && id.find_first_not_of("0123456789abcdef")==std::string::npos;
}
bool settingsSyncable(const Account& account)
{
    return account.provider!=Provider::Local && providerNames().count(account.provider) && validSyncId(account.credentialId);
}
std::string portableCertificate(const std::string& stored)
{
    if (stored.empty()) return {};
    if (isPemText(stored)) return normalizePem(stored);
    std::ifstream file(stored,std::ios::binary);
    std::ostringstream bytes;
    if (file) bytes<<file.rdbuf();
    if (!file || bytes.str().empty()) throw std::runtime_error("Mail could not read the trusted certificate “"+stored+"”. Open Accounts and choose it again.");
    auto data=bytes.str();
    require(data.size()<=kMaxFile,"The trusted certificate “"+stored+"” is too large.");
    // PEM files may hold a chain: keep every certificate. DER holds one.
    return isPemText(data)?normalizePem(data):describeCertificate(data).pem;
}
SyncedAccount portableAccount(const SyncedAccount& local)
{
    SyncedAccount result=local;
    result.account.id=0;
    if (result.account.provider==Provider::ProtonBridge) {
        // The Bridge on each computer makes its own password and certificate.
        result.hasPasswords=false; result.incomingPassword.clear(); result.outgoingPassword.clear();
        result.account.incoming.certificate.clear(); result.account.outgoing.certificate.clear();
    }
    if (result.account.provider!=Provider::Imap && result.account.provider!=Provider::Pop3) {
        result.hasPasswords=false; result.incomingPassword.clear(); result.outgoingPassword.clear();
    }
    if (result.account.provider!=Provider::Gmail) result.hasGoogle=false;
    if (result.hasGoogle) {
        result.google.access.clear(); result.google.expires=0;
    } else result.google={};
    return result;
}
std::string encodeSyncedAccount(const SyncedAccount& input)
{
    auto synced=portableAccount(input);
    const auto& a=synced.account;
    require(settingsSyncable(a),"This account cannot be synced.");
    Json json{{"format",kFormat},{"id",a.credentialId},{"provider",providerNames().at(a.provider)},
        {"name",a.name},{"email",a.email},{"unified",a.unified},{"sent_mode",sentModeName(a.sentMode)},
        {"sent_folder",a.sentFolder},{"max_message_mib",a.maxMessageMiB},
        {"incoming",endpoint(a.incoming)},{"outgoing",endpoint(a.outgoing)}};
    if (synced.hasPasswords) json["passwords"]=Json{{"incoming",synced.incomingPassword},{"outgoing",synced.outgoingPassword}};
    if (synced.hasGoogle) {
        expiredTokens(synced.google);
        json["google"]=Json{{"client_id",synced.google.client.id},{"client_secret",synced.google.client.secret},
            {"refresh_token",synced.google.refresh},{"scope",synced.google.scope}};
    }
    // Object keys are sorted; the same account makes the same bytes anywhere.
    try { return json.dump(1,'\t')+"\n"; }
    catch (const Json::exception&) { throw std::invalid_argument("The account “"+a.name+"” has text Mail cannot save for other computers."); }
}
SyncedAccount decodeSyncedAccount(const std::string& data)
{
    require(data.size()<=kMaxFile,"The account settings are too large.");
    Json json;
    try { json=Json::parse(data); } catch (const Json::exception&) { throw std::invalid_argument("The account settings are damaged."); }
    require(json.is_object(),"The account settings are damaged.");
    const auto& format=field(json,"format");
    require(format.is_number_integer() && format.get<long long>()==kFormat,"The account settings come from a newer version of Mail. Update Mail on this computer.");
    SyncedAccount result;
    auto& a=result.account;
    a.credentialId=text(json,"id",32);
    require(validSyncId(a.credentialId),"An account has an invalid identifier.");
    auto provider=text(json,"provider",32); bool known=false;
    for (const auto& [value,name] : providerNames()) if (provider==name) { a.provider=value; known=true; }
    require(known,"An account uses a kind of mail service this version of Mail does not know. Update Mail on this computer.");
    a.name=text(json,"name"); a.email=text(json,"email",320); a.unified=flag(json,"unified");
    auto sent=text(json,"sent_mode",16); known=false;
    for (auto mode : {SentCopyMode::Automatic,SentCopyMode::Upload,SentCopyMode::Server,SentCopyMode::Local})
        if (sent==sentModeName(mode)) { a.sentMode=mode; known=true; }
    require(known,"An account has an invalid Sent copy setting.");
    a.sentFolder=text(json,"sent_folder",1024);
    if (auto item=json.find("max_message_mib"); item!=json.end()) {
        require(item->is_number_integer(),"An account has an invalid message size limit.");
        a.maxMessageMiB=static_cast<int>(item->get<long long>());
    }
    a.incoming=readEndpoint(json,"incoming"); a.outgoing=readEndpoint(json,"outgoing");
    if (auto item=json.find("passwords"); item!=json.end()) {
        require(item->is_object(),"An account's passwords are damaged.");
        result.hasPasswords=true;
        result.incomingPassword=text(*item,"incoming"); result.outgoingPassword=text(*item,"outgoing");
    }
    if (auto item=json.find("google"); item!=json.end()) {
        require(item->is_object(),"An account's Google sign-in is damaged.");
        result.hasGoogle=true;
        result.google.client={text(*item,"client_id",512),text(*item,"client_secret",512)};
        result.google.refresh=text(*item,"refresh_token",16384); result.google.scope=text(*item,"scope");
        try { expiredTokens(result.google); } catch (const std::exception&) { throw std::invalid_argument("An account's Google sign-in is damaged."); }
    }
    validateAccount(a);
    // Only what this computer would export itself.
    require(portableAccount(result).hasPasswords==result.hasPasswords && portableAccount(result).hasGoogle==result.hasGoogle
        && (a.provider!=Provider::ProtonBridge || (a.incoming.certificate.empty() && a.outgoing.certificate.empty())),
        "An account has settings that do not belong to its kind of mail service.");
    return result;
}
std::string encodeRemovedAccounts(const std::set<std::string>& removed)
{
    Json list=Json::array();
    for (const auto& id : removed) { require(validSyncId(id),"An invalid account identifier."); list.push_back(id); }
    return Json{{"format",kFormat},{"removed",list}}.dump(1,'\t')+"\n";
}
std::set<std::string> decodeRemovedAccounts(const std::string& data)
{
    require(data.size()<=kMaxFile,"The list of removed accounts is too large.");
    Json json;
    try { json=Json::parse(data); } catch (const Json::exception&) { throw std::invalid_argument("The list of removed accounts is damaged."); }
    require(json.is_object(),"The list of removed accounts is damaged.");
    const auto& format=field(json,"format");
    require(format.is_number_integer() && format.get<long long>()==kFormat,"The account settings come from a newer version of Mail. Update Mail on this computer.");
    const auto& list=field(json,"removed");
    require(list.is_array(),"The list of removed accounts is damaged.");
    std::set<std::string> result;
    for (const auto& id : list) {
        require(id.is_string() && validSyncId(id.get<std::string>()),"The list of removed accounts is damaged.");
        result.insert(id.get<std::string>());
    }
    return result;
}
std::string settingsSyncKey(const Account& a)
{
    switch (a.provider) {
        case Provider::Proton: return "proton\n"+a.incoming.username; // Proton's user identifier.
        case Provider::Gmail: return "gmail\n"+lower(a.email);
        case Provider::ProtonBridge: return "bridge\n"+lower(a.incoming.username);
        case Provider::Imap: return "imap\n"+lower(a.incoming.host)+"\n"+lower(a.incoming.username);
        case Provider::Pop3: return "pop3\n"+lower(a.incoming.host)+"\n"+lower(a.incoming.username);
        case Provider::Local: break;
    }
    return {};
}
std::set<std::string> settingsSyncRemoved(const std::vector<SyncedAccount>& local,const SettingsSyncState& state)
{
    std::set<std::string> here;
    for (const auto& a : local) here.insert(a.account.credentialId);
    auto removed=state.removed;
    for (const auto& id : state.synced) if (!here.count(id)) removed.insert(id);
    for (const auto& id : here) removed.erase(id);
    return removed;
}
SettingsSyncPlan planSettingsImport(const std::vector<SyncedAccount>& local,const std::vector<SyncedAccount>& incoming,
    const std::set<std::string>& incomingRemoved,const SettingsSyncState& state)
{
    SettingsSyncPlan plan;
    // Removed on another computer, or here since the last export.
    plan.removed=settingsSyncRemoved(local,state);
    plan.removed.insert(incomingRemoved.begin(),incomingRemoved.end());
    std::set<std::string> incomingIds;
    for (const auto& a : incoming) incomingIds.insert(a.account.credentialId);
    std::map<std::string,std::size_t> byId;
    for (std::size_t i=0;i<local.size();++i) byId.emplace(local[i].account.credentialId,i);
    std::vector<bool> matched(local.size(),false);
    auto sorted=incoming;
    std::sort(sorted.begin(),sorted.end(),[](const SyncedAccount& a,const SyncedAccount& b) { return a.account.credentialId<b.account.credentialId; });
    for (const auto& theirs : sorted) {
        const auto& id=theirs.account.credentialId;
        if (plan.removed.count(id)) continue; // Removed somewhere: it does not come (back).
        if (auto found=byId.find(id); found!=byId.end()) {
            matched[found->second]=true;
            if (encodeSyncedAccount(local[found->second])!=encodeSyncedAccount(theirs)) plan.update.emplace_back(local[found->second],theirs);
            continue;
        }
        // The same mailbox, set up here before this computer synced it.
        auto key=settingsSyncKey(theirs.account); bool adopted=false;
        for (std::size_t i=0;i<local.size() && !key.empty();++i) {
            const auto& mine=local[i].account;
            if (matched[i] || incomingIds.count(mine.credentialId) || plan.removed.count(mine.credentialId) || settingsSyncKey(mine)!=key) continue;
            matched[i]=true; adopted=true; plan.update.emplace_back(local[i],theirs); break;
        }
        if (!adopted) plan.add.push_back(theirs);
    }
    for (std::size_t i=0;i<local.size();++i)
        if (!matched[i] && plan.removed.count(local[i].account.credentialId)) plan.remove.push_back(local[i].account);
    return plan;
}
}
