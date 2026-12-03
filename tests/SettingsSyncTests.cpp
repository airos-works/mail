// Settings sync: the portable account files, the merge, and whole exports
// and imports between "computers" (databases and key stores of their own).
#include "mail/SettingsSync.h"
#include "mail/Store.h"
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/x509.h>
#include <sqlite3.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>

using namespace mail;
namespace fs=std::filesystem;
namespace {
int checks=0;
void check(bool value,const std::string& why) { ++checks; if (!value) throw std::runtime_error(why); }
template<class F> void rejects(F f,const std::string& why) { bool rejected=false; try { f(); } catch (const std::exception&) { rejected=true; } check(rejected,why); }

std::string certificate(const char* name,bool der=false)
{
    EVP_PKEY* key=EVP_EC_gen("P-256");
    X509* x=X509_new();
    X509_set_version(x,2); ASN1_INTEGER_set(X509_get_serialNumber(x),1);
    X509_gmtime_adj(X509_getm_notBefore(x),0); X509_gmtime_adj(X509_getm_notAfter(x),86400);
    X509_NAME_add_entry_by_txt(X509_get_subject_name(x),"CN",MBSTRING_ASC,reinterpret_cast<const unsigned char*>(name),-1,-1,0);
    X509_set_issuer_name(x,X509_get_subject_name(x)); X509_set_pubkey(x,key); X509_sign(x,key,EVP_sha256());
    BIO* bio=BIO_new(BIO_s_mem());
    if (der) i2d_X509_bio(bio,x); else PEM_write_bio_X509(bio,x);
    char* data=nullptr; auto size=BIO_get_mem_data(bio,&data); std::string result(data,static_cast<std::size_t>(size));
    BIO_free(bio); X509_free(x); EVP_PKEY_free(key);
    return result;
}
void write(const std::string& path,const std::string& data) { std::ofstream(path,std::ios::binary)<<data; }
std::string read(const std::string& path) { std::ifstream file(path,std::ios::binary); std::ostringstream s; s<<file.rdbuf(); return s.str(); }
// Every file of an exported folder, by relative path.
std::map<std::string,std::string> files(const std::string& directory)
{
    std::map<std::string,std::string> result;
    if (!fs::exists(directory)) return result;
    for (const auto& entry : fs::recursive_directory_iterator(directory))
        if (entry.is_regular_file()) result[fs::relative(entry.path(),directory).string()]=read(entry.path().string());
    return result;
}

// One computer: its database and its key store.
struct Computer {
    std::string folder,database;
    std::map<std::string,std::pair<std::string,std::string>> keyring; // By credential identifier.
    int saves=0;
    SettingsSyncKeys keys;
    explicit Computer(const std::string& path) : folder(path),database(path+"/Mail/mail.db")
    {
        fs::create_directories(path+"/Mail");
        keys.find=[this](const Account& a,std::string& in,std::string& out) {
            auto found=keyring.find(a.credentialId); if (found==keyring.end()) return false;
            in=found->second.first; out=found->second.second; return true;
        };
        keys.save=[this](const Account& a,const std::string& in,const std::string& out) { ++saves; keyring[a.credentialId]={in,out}; };
        keys.remove=[this](const Account& a) { keyring.erase(a.credentialId); };
    }
    std::string exportTo(const std::string& name)
    {
        auto directory=folder+"/"+name; fs::remove_all(directory); fs::create_directories(directory);
        exportSettings(database,directory,keys); writeSettingsSyncResult(directory,"");
        check(read(directory+"/.result")=="ok\n","an export says ok last");
        return directory;
    }
    std::string importFrom(const std::string& directory) { return importSettings(database,directory,keys); }
    std::vector<Account> accounts() { Store store(database); return store.accounts(); }
    Account find(const std::string& name)
    {
        for (const auto& a : accounts()) if (a.name==name) return a;
        throw std::runtime_error("no account "+name);
    }
    bool has(const std::string& name) { for (const auto& a : accounts()) if (a.name==name) return true; return false; }
};
std::map<std::string,std::string> exported(const std::string& directory)
{
    auto result=files(directory); result.erase(".result"); return result;
}
Account imap(const std::string& name,const std::string& host,const std::string& user)
{
    Account a; a.name=name; a.email=user+"@example.com"; a.provider=Provider::Imap;
    a.incoming={host,993,Security::TLS,user,""}; a.outgoing={"smtp."+host,587,Security::StartTLS,user,""};
    return a;
}
std::string serialized(const std::string& access,const std::string& refresh,Timestamp expires)
{
    GoogleTokens tokens; tokens.client={"client.apps.googleusercontent.com","secret"}; tokens.access=access; tokens.refresh=refresh;
    tokens.expires=expires; tokens.scope=kGoogleMailScope; return serializeGoogleTokens(tokens);
}

void formatTests(const std::string& tmp)
{
    auto pem=certificate("mail.example.com");
    SyncedAccount s; s.account=imap("Work","mail.example.com","me"); s.account.credentialId=std::string(32,'a');
    s.account.incoming.certificate=pem; s.hasPasswords=true; s.incomingPassword="in"; s.outgoingPassword="out";
    auto text=encodeSyncedAccount(s);
    check(text==encodeSyncedAccount(decodeSyncedAccount(text)),"an account file reads back to the same bytes");
    check(text.find("\"email\"")<text.find("\"id\"") && text.find("\"id\"")<text.find("\"incoming\"") && text.find("\"name\"")<text.find("\"outgoing\""),"keys are sorted");
    s.account.id=42; check(encodeSyncedAccount(s)==text,"the row ID is not exported");
    auto decoded=decodeSyncedAccount(text);
    check(decoded.account.id==0 && decoded.hasPasswords && decoded.outgoingPassword=="out" && decoded.account.incoming.certificate==pem,"an account file keeps its passwords and certificate");
    rejects([&]{ decodeSyncedAccount("{\"format\":1}"); },"an incomplete file is refused");
    rejects([&]{ decodeSyncedAccount("not json"); },"a damaged file is refused");
    auto replace=[&](const std::string& from,const std::string& to) { auto copy=text; copy.replace(copy.find(from),from.size(),to); return copy; };
    rejects([&]{ decodeSyncedAccount(replace("\"format\": 1","\"format\": 2")); },"a newer format is refused");
    rejects([&]{ decodeSyncedAccount(replace("\"provider\": \"imap\"","\"provider\": \"exchange\"")); },"an unknown provider is refused");
    rejects([&]{ decodeSyncedAccount(replace(std::string(32,'a'),"../../etc/passwd")); },"an invalid identifier is refused");
    rejects([&]{ decodeSyncedAccount(replace("\"port\": 993","\"port\": 99999")); },"an invalid port is refused");
    // Proton Mail Bridge's password and certificate belong to the local Bridge.
    SyncedAccount bridge; bridge.account=imap("Bridge","127.0.0.1","me@proton.me"); bridge.account.provider=Provider::ProtonBridge;
    bridge.account.outgoing.host="127.0.0.1"; bridge.account.email="me@proton.me"; bridge.account.credentialId=std::string(32,'b'); bridge.account.incoming.certificate=pem;
    bridge.hasPasswords=true; bridge.incomingPassword="bridge-generated";
    auto bridgeText=encodeSyncedAccount(bridge);
    check(bridgeText.find("bridge-generated")==std::string::npos && bridgeText.find("BEGIN CERTIFICATE")==std::string::npos,"a Bridge account goes without its password and certificate");
    check(decodeSyncedAccount(bridgeText).account.provider==Provider::ProtonBridge,"a Bridge account file reads back");
    rejects([&]{ auto t=bridgeText; t.insert(t.rfind('}'),",\"passwords\":{\"incoming\":\"x\",\"outgoing\":\"x\"}"); decodeSyncedAccount(t); },"a Bridge account with a password is refused");
    // Google: never the access token or its expiry.
    SyncedAccount google; google.account.name="Gmail"; google.account.email="me@gmail.com"; google.account.provider=Provider::Gmail;
    google.account.credentialId=std::string(32,'c'); google.hasGoogle=true; google.google=parseGoogleTokens(serialized("ya29.secret-access","1//refresh",1999999999));
    auto googleText=encodeSyncedAccount(google);
    check(googleText.find("ya29")==std::string::npos && googleText.find("1999999999")==std::string::npos && googleText.find("1//refresh")!=std::string::npos,"a Google account goes with its refresh token only");
    google.google=parseGoogleTokens(serialized("ya29.other","1//refresh",2000000500));
    check(encodeSyncedAccount(google)==googleText,"a refreshed access token does not change the export");
    // Certificates travel as text, whatever the file.
    write(tmp+"/server.pem",pem); write(tmp+"/server.der",certificate("der.example.com",true));
    check(portableCertificate(tmp+"/server.pem")==pem,"a PEM file travels as its text");
    check(portableCertificate(tmp+"/server.der").rfind("-----BEGIN CERTIFICATE-----",0)==0,"a DER file travels as PEM");
    auto flat=pem; for (auto& c : flat) if (c=='\n') c=' ';
    check(portableCertificate(flat)==pem,"pasted text is normalized");
    rejects([&]{ portableCertificate(tmp+"/missing.pem"); },"a missing certificate file fails the export");
    check(decodeRemovedAccounts(encodeRemovedAccounts({std::string(32,'f'),std::string(32,'0')}))==std::set<std::string>{std::string(32,'0'),std::string(32,'f')},"the removed list reads back");
    rejects([&]{ decodeRemovedAccounts("{\"format\":1,\"removed\":[\"x\"]}"); },"an invalid removed identifier is refused");
}

void planTests()
{
    auto synced=[](const std::string& name,char id,const std::string& host="mail.example.com") {
        SyncedAccount s; s.account=imap(name,host,name); s.account.credentialId=std::string(32,id); return s;
    };
    auto a=synced("a",'a'),b=synced("b",'b'),c=synced("c",'c');
    // A new local account stays; a missing one that was synced stays unless removed.
    auto plan=planSettingsImport({a,b},{a},{},SettingsSyncState{{a.account.credentialId,b.account.credentialId},{},{}});
    check(plan.add.empty() && plan.update.empty() && plan.remove.empty(),"an account missing from the other computer's set is not removed without word");
    plan=planSettingsImport({a,b},{a},{b.account.credentialId},SettingsSyncState{{a.account.credentialId,b.account.credentialId},{},{}});
    check(plan.remove.size()==1 && plan.remove[0].name=="b","an account another computer removed is removed");
    auto renamed=a; renamed.account.name="a renamed";
    plan=planSettingsImport({a},{renamed,c},{},{});
    check(plan.add.size()==1 && plan.add[0].account.name=="c" && plan.update.size()==1 && plan.update[0].second.account.name=="a renamed","missing accounts are added and changed ones updated");
    // Removed here since the last export: it does not come back.
    plan=planSettingsImport({a},{a,b},{},SettingsSyncState{{a.account.credentialId,b.account.credentialId},{},{}});
    check(plan.add.empty() && plan.removed.count(b.account.credentialId),"an account removed here is not brought back");
    // The same mailbox set up on both computers becomes one account.
    auto mine=synced("b",'d');
    plan=planSettingsImport({mine},{b},{},{});
    check(plan.add.empty() && plan.update.size()==1 && plan.update[0].first.account.credentialId==mine.account.credentialId,"the same mailbox set up here is taken over, not added twice");
}

void flowTests(const std::string& tmp)
{
    Computer first(tmp+"/first"),second(tmp+"/second"),third(tmp+"/third");
    auto pem=certificate("mail.example.com");
    write(first.folder+"/ca.pem",pem);
    std::string imapId,gmailId,protonId,bridgeId;
    {
        Store store(first.database);
        Account local; local.name="On this computer"; store.saveAccount(local);
        auto work=imap("Work","mail.example.com","me"); work.incoming.certificate=first.folder+"/ca.pem"; work.sentFolder="Sent Items";
        work.id=store.saveAccount(work);
        Account gmail; gmail.name="Gmail"; gmail.email="me@gmail.com"; gmail.provider=Provider::Gmail; store.saveAccount(gmail);
        Account proton; proton.name="Proton"; proton.email="me@proton.me"; proton.provider=Provider::Proton; proton.incoming.username="proton-user-id"; store.saveAccount(proton);
        auto bridge=imap("Bridge","127.0.0.1","me@proton.me"); bridge.provider=Provider::ProtonBridge; bridge.outgoing.host="127.0.0.1"; store.saveAccount(bridge);
        Message m; m.account=work.id; m.remoteKey="imap:1"; m.messageId="<1@example.com>"; m.subject="Kept"; m.sender="x@example.com"; m.received=1; store.ingest(m);
        for (const auto& a : store.accounts()) {
            if (a.name=="Work") { imapId=a.credentialId; first.keyring[a.credentialId]={"imap-password","smtp-password"}; }
            if (a.name=="Gmail") { gmailId=a.credentialId; first.keyring[a.credentialId]={serialized("ya29.access","1//refresh",1999999999),"google-oauth-v1"}; }
            if (a.name=="Proton") protonId=a.credentialId;
            if (a.name=="Bridge") { bridgeId=a.credentialId; first.keyring[a.credentialId]={"bridge-password","bridge-password"}; }
        }
    }
    write(first.folder+"/Mail/google-client.json","{\"installed\":{\"client_id\":\"client.apps.googleusercontent.com\",\"client_secret\":\"secret\"}}");

    // Nothing to export where Mail was never used, and no database is made.
    auto empty=third.exportTo("empty");
    check(exported(empty).empty() && !fs::exists(third.database),"a computer without Mail exports nothing");

    auto out=first.exportTo("out");
    auto files1=exported(out);
    check(files1.size()==5 && files1.count("accounts/"+imapId+".json") && files1.count("accounts/"+gmailId+".json") && files1.count("accounts/"+protonId+".json")
        && files1.count("accounts/"+bridgeId+".json") && files1.count("google-client.json"),"each account but Mail's own goes in a file, with the Google client");
    for (const auto& [name,data] : files1) {
        check(data.find(first.folder)==std::string::npos,"no path of this computer goes out ("+name+")");
        check(data.find("ya29")==std::string::npos && data.find("bridge-password")==std::string::npos,"no access token or Bridge password goes out ("+name+")");
    }
    check(files1["accounts/"+imapId+".json"].find("imap-password")!=std::string::npos && files1["accounts/"+imapId+".json"].find(pem.substr(28,40))!=std::string::npos,
        "an IMAP account goes with its passwords and certificate text");
    check(exported(first.exportTo("again"))==files1,"exporting again makes the same files");

    // A new computer: everything comes over.
    check(second.importFrom(out).empty(),"the first import brings everything in");
    auto work=second.find("Work");
    check(work.credentialId==imapId && work.sentFolder=="Sent Items" && work.incoming.certificate.rfind(second.folder+"/Mail/certificates/",0)==0
        && read(work.incoming.certificate)==pem,"the IMAP account comes with its settings and a certificate file of its own");
    check(second.keyring[imapId]==std::make_pair(std::string("imap-password"),std::string("smtp-password")),"the IMAP passwords come into the key store");
    auto tokens=parseGoogleTokens(second.keyring[gmailId].first);
    check(tokens.refresh=="1//refresh" && tokens.expires==1 && second.keyring[gmailId].second=="google-oauth-v1","the Google account comes signed in, refreshing its access token at the next check");
    check(second.find("Proton").incoming.username=="proton-user-id" && !second.keyring.count(protonId),"the Proton account comes as settings only");
    check(second.has("Bridge") && !second.keyring.count(bridgeId),"the Bridge account comes without the other Bridge's password");
    check(read(second.folder+"/Mail/google-client.json")==read(first.folder+"/Mail/google-client.json"),"the Google client file comes along");
    check(second.accounts().size()==4,"Mail's own local account is not synced");
    // The same settings make the same files on either computer.
    auto back=second.exportTo("back");
    check(exported(back)==files1,"the other computer exports byte-identical files");
    // An import that changes nothing writes nothing.
    auto saves=second.saves; auto rows=second.accounts();
    check(second.importFrom(out).empty() && second.accounts().size()==4 && second.saves==saves,"importing the same set again changes nothing");
    for (std::size_t i=0;i<rows.size();++i) check(second.accounts()[i].incoming.certificate==rows[i].incoming.certificate,"not even a certificate file");
    check(exported(second.exportTo("same"))==files1,"and the export stays the same");

    // Changes on the first computer: a rename, a new refresh token, a removal.
    {
        Store store(first.database);
        for (auto a : store.accounts()) {
            if (a.name=="Gmail") { a.name="Google"; store.saveAccount(a); }
            if (a.name=="Bridge") store.removeAccount(a.id);
        }
        first.keyring[gmailId]={serialized("ya29.new","1//rotated",2000000000),"google-oauth-v1"};
    }
    // A new account on the second computer that was never synced.
    {
        Store store(second.database);
        store.saveAccount(imap("Home","imap.home.example","home"));
        for (const auto& a : store.accounts()) if (a.name=="Home") second.keyring[a.credentialId]={"home","home"};
    }
    auto changes=first.exportTo("changes");
    check(exported(changes).count("removed.json") && read(changes+"/removed.json").find(bridgeId)!=std::string::npos,"a removed account is listed as removed");
    check(second.importFrom(changes).empty(),"the changes come in");
    check(second.has("Google") && !second.has("Gmail") && parseGoogleTokens(second.keyring[gmailId].first).refresh=="1//rotated","a renamed account and a new refresh token come over");
    check(!second.has("Bridge"),"an account removed on the other computer is removed");
    check(second.has("Home") && second.keyring.size()==3,"a new account here is kept, and the removed one's key is gone");
    // The new account goes out, and the first computer gets it.
    auto merged=second.exportTo("merged");
    check(first.importFrom(merged).empty() && first.has("Home"),"the account added on the other computer comes over");
    check(exported(first.exportTo("settled"))==exported(merged),"both computers end with the same settings");

    // Removed here before the import: it does not come back, and goes out as removed.
    {
        Store store(second.database);
        for (const auto& a : store.accounts()) if (a.name=="Home") store.removeAccount(a.id);
    }
    check(second.importFrom(merged).empty() && !second.has("Home"),"an account removed here does not come back");
    auto removal=second.exportTo("removal");
    check(first.importFrom(removal).empty() && !first.has("Home"),"and its removal reaches the other computer");

    // The same mailbox, set up separately on a third computer with mail of its own.
    {
        Store store(third.database);
        auto own=imap("My work mail","MAIL.example.com","me"); own.id=store.saveAccount(own);
        Message m; m.account=own.id; m.remoteKey="imap:9"; m.messageId="<9@example.com>"; m.subject="Mine"; m.sender="x@example.com"; m.received=1; store.ingest(m);
        for (const auto& a : store.accounts()) third.keyring[a.credentialId]={"old-password","old-password"};
    }
    auto oldId=third.accounts()[0].credentialId;
    check(third.importFrom(removal).empty(),"a computer with its own accounts takes the others in");
    std::size_t works=0; for (const auto& a : third.accounts()) if (a.incoming.host=="mail.example.com" || a.incoming.host=="MAIL.example.com") ++works;
    auto adopted=third.find("Work");
    check(works==1 && adopted.credentialId==imapId,"the same mailbox is not added twice: the account here takes the other computer's identifier");
    check(third.keyring.count(imapId) && !third.keyring.count(oldId) && third.keyring[imapId].first=="imap-password","its key moves to the new identifier");
    {
        Store store(third.database); Query q; q.account=adopted.id; q.folder.clear();
        check(store.conversations(q,2).size()==1,"its downloaded mail stays");
    }

    // Damaged files change nothing.
    auto damaged=third.exportTo("damaged");
    write(damaged+"/accounts/"+imapId+".json","{");
    auto count=third.accounts().size();
    rejects([&]{ third.importFrom(damaged); },"a damaged folder is refused");
    check(third.accounts().size()==count,"and nothing changed");

    // A removed Proton account leaves its engine copy for Mail to delete.
    {
        Store store(first.database);
        for (const auto& a : store.accounts()) if (a.name=="Proton") store.removeAccount(a.id);
    }
    check(second.importFrom(first.exportTo("proton")).empty() && !second.has("Proton"),"a removed Proton account is removed");
    { Store store(second.database); check(store.settingsSyncState().protonRemovals.count("proton-user-id"),"its engine copy is to be deleted"); }

    // A database that starts over does not remove the accounts elsewhere.
    fs::remove(second.database); fs::remove(second.database+"-wal"); fs::remove(second.database+"-shm");
    { Store store(second.database); Account local; local.name="On this computer"; store.saveAccount(local); }
    auto fresh=second.exportTo("fresh");
    // An account the other computers would refuse stays here, and is not removed there.
    {
        Store store(third.database);
        auto odd=imap("Odd","odd.example.com","odd"); store.saveAccount(odd);
    }
    sqlite3* db=nullptr; sqlite3_open(third.database.c_str(),&db);
    sqlite3_exec(db,"UPDATE accounts SET incoming_host='bad host' WHERE name='Odd'",nullptr,nullptr,nullptr); sqlite3_close(db);
    auto oddId=third.find("Odd").credentialId;
    auto odd=exported(third.exportTo("odd"));
    check(!odd.count("accounts/"+oddId+".json") && odd.count("accounts/"+imapId+".json")
        && (!odd.count("removed.json") || odd["removed.json"].find(oddId)==std::string::npos),"an account the others would refuse is left out, not removed");
    auto freshFiles=exported(fresh);
    check(freshFiles.size()==1 && freshFiles.count("google-client.json"),"an empty new database exports no accounts and removes none");
}

void storeTests(const std::string& tmp)
{
    Store store(tmp+"/state.db");
    check(store.settingsSyncState()==SettingsSyncState{},"a database starts without sync state");
    SettingsSyncState state{{std::string(32,'a')},{std::string(32,'b')},{"user"}};
    store.saveSettingsSyncState(state);
    check(store.settingsSyncState()==state,"the sync state is kept");
    auto id=store.saveAccount(imap("x","mail.example.com","x"));
    store.setCredentialId(id,std::string(32,'e'));
    check(store.accounts()[0].credentialId==std::string(32,'e'),"an account takes another identifier");
    auto other=store.saveAccount(imap("y","mail.example.com","y"));
    rejects([&]{ store.setCredentialId(other,std::string(32,'e')); },"two accounts never share an identifier");
    rejects([&]{ store.setCredentialId(other,"short"); },"an invalid identifier is refused");
    // Saving the same state again does not write to the database.
    sqlite3* db=nullptr; sqlite3_open((tmp+"/state.db").c_str(),&db);
    auto changes=[&]{ sqlite3_stmt* s=nullptr; sqlite3_prepare_v2(db,"PRAGMA data_version",-1,&s,nullptr); sqlite3_step(s); auto v=sqlite3_column_int64(s,0); sqlite3_finalize(s); return v; };
    auto version=changes(); store.saveSettingsSyncState(state);
    check(changes()==version,"an unchanged state is not written");
    sqlite3_close(db);
}
}

int main()
{
    char dir[]="/tmp/mail-settings-sync-XXXXXX"; if (!mkdtemp(dir)) return 2;
    try {
        formatTests(dir); planTests(); storeTests(dir); flowTests(dir);
        fs::remove_all(dir); std::cout<<checks<<" settings sync assertions passed\n"; return 0;
    } catch (const std::exception& e) { std::cerr<<"FAIL: "<<e.what()<<'\n'; fs::remove_all(dir); return 1; }
}
