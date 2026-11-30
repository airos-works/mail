// Mail's side of Proton Mail without a Bridge application.
//   scripted PYTHON SCRIPT DIRECTORY   the engine client against tests/proton_fixture.py
//   engine CONFIG PHASE                the whole path through the real engine helper
//                                      and a disposable local Proton API server
#include "mail/Compose.h"
#include "mail/Outbox.h"
#include "mail/Proton.h"
#include "mail/Sync.h"
#include <nlohmann/json.hpp>
#include <chrono>
#include <condition_variable>
#include <fstream>
#include <iostream>
#include <mutex>
#include <thread>

using namespace mail;
namespace {
int checks=0;
void check(bool ok,const std::string& why) {++checks;if(!ok) throw std::runtime_error(why);}
constexpr auto kPatience=std::chrono::seconds(90);
// Collects what the engine reports, for a test thread that waits for it.
struct Heard {
    std::mutex mutex; std::condition_variable changed;
    std::vector<ProtonLogin> logins; std::vector<ProtonSync> syncs; std::vector<ProtonProblem> problems; std::vector<ProtonState> states;
    ProtonListener listener()
    {
        ProtonListener l;
        l.state=[this](const ProtonState& s){{std::lock_guard<std::mutex> g(mutex);states.push_back(s);}changed.notify_all();};
        l.login=[this](const ProtonLogin& e){{std::lock_guard<std::mutex> g(mutex);logins.push_back(e);}changed.notify_all();};
        l.sync=[this](const ProtonSync& e){{std::lock_guard<std::mutex> g(mutex);syncs.push_back(e);}changed.notify_all();};
        l.problem=[this](const ProtonProblem& e){{std::lock_guard<std::mutex> g(mutex);problems.push_back(e);}changed.notify_all();};
        return l;
    }
    // The next sign-in step; earlier ones were consumed by earlier calls.
    ProtonLogin login(const std::string& why)
    {
        std::unique_lock<std::mutex> lock(mutex);
        if(!changed.wait_for(lock,kPatience,[&]{return !logins.empty();})) throw std::runtime_error("no sign-in step: "+why);
        ++checks; auto event=logins.front(); logins.erase(logins.begin()); return event;
    }
    template<class F> ProtonState state(F accept,const std::string& why)
    {
        // The accepted state stays for the next wait: it may satisfy that one too.
        std::unique_lock<std::mutex> lock(mutex); std::size_t found=0;
        auto seen=[&]{for(found=0;found<states.size();++found) if(accept(states[found])) return true; return false;};
        if(!changed.wait_for(lock,kPatience,seen)) throw std::runtime_error("no state: "+why);
        ++checks; states.erase(states.begin(),states.begin()+static_cast<std::ptrdiff_t>(found)); return states.front();
    }
    ProtonProblem problem(const std::string& why)
    {
        std::unique_lock<std::mutex> lock(mutex);
        if(!changed.wait_for(lock,kPatience,[&]{return !problems.empty();})) throw std::runtime_error("no problem report: "+why);
        ++checks; auto event=problems.front(); problems.erase(problems.begin()); return event;
    }
};
template<class F> bool fails(NetworkFailure reason,F fn)
{
    try {fn();} catch(const NetworkError& e) {return e.reason==reason;}
    return false;
}
std::string randomKey() { return "MDEyMzQ1Njc4OWFiY2RlZjAxMjM0NTY3ODlhYmNkZWY="; } // base64 of 32 fixed bytes; a fixture secret
int scripted(const std::string& python,const std::string& script,const std::string& directory)
{
    std::atomic<bool> cancelled{false};
    ProtonOptions options{python,{script,"--engine"},directory+"/settings",directory+"/cache",randomKey};
    {
        auto missing=options; missing.executable=directory+"/no-such-engine"; ProtonEngine engine(missing);
        check(fails(NetworkFailure::Unsupported,[&]{engine.start();}) && !engine.running(),"a Mail without the helper says Proton is unsupported");
        auto keyless=options; keyless.vaultKey=[]{return std::string();}; ProtonEngine locked(keyless);
        check(fails(NetworkFailure::Authentication,[&]{locked.start();}),"no key store key, no engine");
        check(fails(NetworkFailure::Connection,[&]{locked.login("basic","secret");}),"requests need a running engine");
    }
    Account stored;
    {
        ProtonEngine engine(options); Heard heard; engine.listen(heard.listener());
        auto ready=engine.waitReady(cancelled);
        check(ready.ready && ready.users.empty() && ready.imapPort==1143 && engine.running(),"a new engine is ready with nobody signed in");
        engine.start(); check(engine.running(),"starting a running engine changes nothing");
        engine.login("basic","wrong");
        auto step=heard.login("wrong password"); check(step.step=="error" && step.code=="bad-credentials" && !step.message.empty(),"a wrong password is reported with its reason");
        engine.twoFactor("123456");
        step=heard.login("stray code"); check(step.step=="error" && step.code=="no-login","a code without a sign-in is refused");
        // Authenticator code, wrong once.
        engine.login("twofactor","secret"); check(heard.login("2fa").step=="2fa","an account with an authenticator asks for its code");
        engine.twoFactor("000000"); step=heard.login("bad code"); check(step.step=="2fa" && step.code=="bad-code","a wrong code asks again");
        engine.twoFactor("123456"); step=heard.login("done"); check(step.step=="done" && step.user=="id-twofactor","the right code signs in");
        auto state=heard.state([](const ProtonState& s){auto* u=s.user("id-twofactor");return u && u->connected() && u->synced;},"signed-in user finishes its first download");
        check(engine.state().user("id-twofactor")->synced,"the engine's current state follows its events");
        {std::lock_guard<std::mutex> g(heard.mutex); check(heard.syncs.size()==2 && heard.syncs[0].progress==0.5 && heard.syncs[1].state=="finished","download progress is reported");}
        // Second password.
        engine.login("twopasswords","secret"); check(heard.login("mailbox password").step=="mailbox-password","a two-password account asks for the second");
        engine.mailboxPassword("wrong"); check(heard.login("bad mailbox password").code=="bad-mailbox-password","a wrong mailbox password asks again");
        engine.mailboxPassword("mailbox"); check(heard.login("done").step=="done","the mailbox password signs in");
        // Human verification, then the same sign-in again.
        engine.login("captcha","secret"); step=heard.login("captcha"); check(step.step=="human-verification" && step.url.find("token=fixture")!=std::string::npos,"a captcha request carries its page");
        engine.login("captcha","secret",true); check(heard.login("verified").step=="done","the verified sign-in succeeds");
        state=heard.state([](const ProtonState& s){auto* u=s.user("id-captcha");return s.users.size()==3 && u && u->synced;},"three users");
        // What Mail stores, and what it connects with.
        auto* user=state.user("id-twofactor"); stored=protonAccount(*user); stored.name="Work";
        check(stored.provider==Provider::Proton && stored.email=="twofactor@proton.test" && stored.incoming.username=="id-twofactor"
            && stored.incoming.host.empty() && stored.incoming.port==0 && stored.incoming.certificate.empty(),"the stored account names the Proton user and no server");
        validateAccount(stored); ++checks;
        Store store(directory+"/mail.db"); stored.id=store.saveAccount(stored);
        for(const auto& a:store.accounts()) if(a.id==stored.id) stored=a;
        check(stored.provider==Provider::Proton && stored.incoming.username=="id-twofactor" && stored.credentialId.size()==32,"the store keeps a Proton account");
        auto session=protonSession(state,stored);
        check(session.password=="local-twofactor" && session.account.id==stored.id && session.account.incoming.host=="127.0.0.1"
            && session.account.incoming.port==1143 && session.account.outgoing.port==1025 && session.account.incoming.security==Security::StartTLS
            && session.account.incoming.username=="twofactor@proton.test" && session.account.outgoing.certificate==state.certificate,"a session carries the engine's local servers");
        validateAccount(session.account); ++checks;
        check(sentCopyMode(stored)==SentCopyMode::Server,"Proton saves the Sent copy itself");
        auto renamed=stored; renamed.email="other@pm.test";
        check(protonSession(state,renamed).account.incoming.username=="twofactor@proton.test","the Proton user is found by its identifier");
        renamed.incoming.username="unknown"; renamed.email="TwoFactor@PM.test";
        check(protonSession(state,renamed).account.incoming.username=="twofactor@pm.test","or by any of its addresses");
        Account stranger=stored; stranger.incoming.username="nobody"; stranger.email="nobody@proton.test";
        check(fails(NetworkFailure::Authentication,[&]{protonSession(state,stranger);}),"an account without a signed-in user asks for a sign-in");
        auto imap=stored; imap.provider=Provider::Imap;
        try {protonSession(state,imap); check(false,"only Proton accounts have sessions");} catch(const std::invalid_argument&) {++checks;}
        check(deliverQueued(store,{},cancelled).sent==0,"an empty outbox needs no engine");
        // Signing out keeps the user; its account then needs a sign-in.
        engine.signOut("id-twofactor");
        state=heard.state([](const ProtonState& s){auto* u=s.user("id-twofactor");return u && u->signedOut();},"signed out");
        check(fails(NetworkFailure::Authentication,[&]{protonSession(state,stored);}),"a signed-out user asks for a sign-in");
        engine.remove("id-captcha");
        heard.state([](const ProtonState& s){return s.users.size()==2 && !s.user("id-captcha");},"removed");
        engine.stop(); check(!engine.running() && !engine.state().ready,"a stopped engine is not ready");
        {std::lock_guard<std::mutex> g(heard.mutex); check(heard.problems.empty(),"stopping on request is not a problem");}
    }
    {
        // A new Mail: the engine remembers who was signed in.
        ProtonEngine engine(options); Heard heard; int id=engine.listen(heard.listener());
        auto ready=engine.waitReady(cancelled);
        check(ready.users.size()==2 && ready.user("id-twopasswords")->connected() && ready.user("id-twofactor")->signedOut(),"sign-ins survive a restart");
        engine.login("twofactor","secret"); heard.login("2fa"); engine.twoFactor("123456"); check(heard.login("again").step=="done","signing in again reconnects the same user");
        auto state=heard.state([](const ProtonState& s){auto* u=s.user("id-twofactor");return u && u->connected();},"reconnected");
        check(protonSession(state,stored).password=="local-twofactor","the stored account works again without being edited");
        // The helper dies: Mail hears about it and the next use starts a new one.
        engine.login("crash","secret");
        auto problem=heard.problem("crash"); check(problem.fatal && problem.code=="stopped" && !problem.message.empty(),"an engine that dies is reported");
        for(int i=0;i<200 && engine.running();++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        check(!engine.running(),"a dead engine is not running");
        check(fails(NetworkFailure::Connection,[&]{engine.login("basic","secret");}),"and takes no requests");
        check(engine.waitReady(cancelled).users.size()==2 && engine.running(),"waiting for the engine starts it again");
        engine.unlisten(id); engine.login("basic","secret"); std::this_thread::sleep_for(std::chrono::milliseconds(300));
        {std::lock_guard<std::mutex> g(heard.mutex); check(heard.logins.empty(),"a removed listener hears nothing");}
        ProtonEngine second(ProtonOptions{python,{script,"--engine"},directory+"/other","/dev/null/x",randomKey});
        check(fails(NetworkFailure::Connection,[&]{second.waitReady(cancelled,std::chrono::seconds(20));}),"an engine that cannot run reports it");
    }
    {
        // Offline at start: the saved users cannot load, and Mail must not wait for long.
        setenv("PROTON_FIXTURE_OFFLINE","1",1);
        ProtonEngine engine(options); auto started=std::chrono::steady_clock::now();
        check(fails(NetworkFailure::Connection,[&]{engine.waitReady(cancelled);}) && std::chrono::steady_clock::now()-started<std::chrono::seconds(20),"offline is reported promptly");
        auto state=engine.state(); check(!state.ready && state.users.size()==3,"the saved users are still known offline");
        check(fails(NetworkFailure::Connection,[&]{protonSession(state,stored);}),"a user that is not connected yet is a connection problem, not a sign-in problem");
        unsetenv("PROTON_FIXTURE_OFFLINE");
    }
    std::cout<<"Mail Proton engine client: "<<checks<<" checks passed\n"; return 0;
}
std::vector<Message> folder(Store& store,Id account,const std::string& name)
{
    Query query; query.account=account; query.folder=name; query.includeSnoozed=true;
    std::vector<Message> result;
    for(const auto& conversation:store.conversations(query,std::time(nullptr)))
        for(auto message:store.thread(conversation.id)) if(message.account==account && message.folder==name) result.push_back(std::move(message));
    return result;
}
template<class F> void eventually(F fn,const char* why)
{
    auto end=std::chrono::steady_clock::now()+std::chrono::seconds(60);
    do {if(fn()) {check(true,why);return;} std::this_thread::sleep_for(std::chrono::milliseconds(200));} while(std::chrono::steady_clock::now()<end);
    check(false,why);
}
int real(const std::string& configPath,const std::string& phase)
{
    std::ifstream input(configPath); nlohmann::json config; input>>config;
    const auto directory=config.at("directory").get<std::string>(); const auto key=config.at("vaultKey").get<std::string>();
    std::vector<std::pair<std::string,std::string>> users;
    for(const auto& user:config.at("users")) users.emplace_back(user.at("username").get<std::string>(),user.at("password").get<std::string>());
    check(users.size()==2,"two Proton users");
    std::atomic<bool> cancelled{false};
    ProtonEngine engine(ProtonOptions{config.at("engine").get<std::string>(),{},directory+"/settings",directory+"/cache",[key]{return key;}});
    Heard heard; engine.listen(heard.listener());
    Store store(directory+"/mail.db");
    auto connected=[&](const std::string& id){return [id](const ProtonState& s){auto* u=s.user(id);return s.ready && u && u->connected() && u->synced;};};
    auto signIn=[&](std::size_t i) {
        engine.login(users[i].first,users[i].second);
        auto step=heard.login("sign-in"); check(step.step=="done" && !step.user.empty(),"Proton username and password sign in: "+step.code+" "+step.message);
        return step.user;
    };
    std::vector<Account> accounts;
    auto session=[&](const Account& a){return protonSession(engine.waitReady(cancelled),a);};
    auto sync=[&](std::size_t i) {
        auto s=session(accounts[i]); auto r=syncAccount(store,s.account,s.password,cancelled);
        if(!r.errors.empty()) throw std::runtime_error(r.errors[0]);
        return r;
    };
    auto ready=engine.waitReady(cancelled);
    if(phase=="exercise") {
        check(ready.users.empty(),"a new engine has nobody signed in");
        engine.login(users[0].first,"not the password");
        // The local API server refuses without Proton's own error code; the scripted engine covers that.
        auto step=heard.login("wrong password"); check(step.step=="error" && !step.message.empty(),"a wrong password is refused");
        for(std::size_t i=0;i<users.size();++i) {
            auto id=signIn(i); auto state=heard.state(connected(id),"the engine downloads the mailbox");
            Account a=protonAccount(*state.user(id)); a.name="Proton "+std::to_string(i+1); a.id=store.saveAccount(a);
            for(const auto& saved:store.accounts()) if(saved.id==a.id) accounts.push_back(saved);
        }
        check(accounts.size()==2 && accounts[0].email!=accounts[1].email,"each user becomes its own account");
        auto untrusted=session(accounts[0]); untrusted.account.incoming.certificate.clear();
        check(fails(NetworkFailure::Certificate,[&]{connectMail(untrusted.account,untrusted.password,cancelled)->folders();}),"the engine's certificate is not trusted by accident");
        check(fails(NetworkFailure::Authentication,[&]{connectMail(session(accounts[0]).account,"another password",cancelled)->folders();}),"the local servers need the engine's password");
        try {connectMail(accounts[0],"x",cancelled); check(false,"a stored account has no server to connect to");} catch(const std::invalid_argument&) {++checks;}
        for(std::size_t i=0;i<accounts.size();++i) {
            check(sync(i).downloaded==0,"a new mailbox is empty"); auto folders=store.remoteFolders(accounts[i].id);
            for(const char* role:{"inbox","sent","archive","trash"}) check(std::any_of(folders.begin(),folders.end(),[&](const RemoteFolder& f){return f.role==role;}),"Proton's folders are mapped");
        }
        Draft d; d.account=accounts[0].id; d.to=accounts[1].email; d.subject="Signed in once — café 🎉"; d.messageId=newMessageId(); d.text="Sent through Mail's own Proton engine.\n";
        store.enqueueDraft(store.saveDraft(d),std::time(nullptr));
        // Without a way to reach the engine the message stays queued as failed, never lost.
        auto delivery=deliverQueued(store,[](const Account&)->std::string{throw std::runtime_error("no stored password is used");},cancelled,{},session);
        check(delivery.sent==1 && !delivery.failed && !delivery.uncertain && store.outbox().empty(),"the engine's SMTP server accepts the message");
        eventually([&]{sync(0);sync(1);return folder(store,accounts[1].id,"inbox").size()==1 && folder(store,accounts[0].id,"sent").size()==1 && store.sentCopies().empty();},"delivery, and Proton's own Sent copy");
        auto received=folder(store,accounts[1].id,"inbox")[0];
        check(received.subject==d.subject && received.messageId==d.messageId && received.text.find("own Proton engine")!=std::string::npos,"the decrypted message is intact");
        store.setRead(received.id,true); store.setStarred(received.id,true); store.move(received.id,"archive"); sync(1);
        check(store.pendingChanges(accounts[1].id).empty() && store.message(received.id).folder=="archive","read, star and archive reach Proton");
        store.move(received.id,"inbox"); sync(1); check(store.pendingChanges(accounts[1].id).empty(),"so does moving back");
    } else if(phase=="reopen") {
        // A later run of Mail: nothing is typed in again.
        accounts=store.accounts(); accounts.erase(std::remove_if(accounts.begin(),accounts.end(),[](const Account& a){return a.provider!=Provider::Proton;}),accounts.end());
        check(accounts.size()==2,"the accounts are still there");
        for(const auto& a:accounts) heard.state(connected(a.incoming.username),"the engine reconnects "+a.name+" by itself");
        {std::lock_guard<std::mutex> g(heard.mutex); check(heard.logins.empty(),"without any sign-in step");}
        check(sync(0).downloaded==0 && sync(1).downloaded==0,"and nothing is downloaded twice");
        // Sign out and in again: same account, same mailbox, no second copy.
        engine.signOut(accounts[1].incoming.username);
        auto state=heard.state([&](const ProtonState& s){auto* u=s.user(accounts[1].incoming.username);return u && u->signedOut();},"signed out");
        check(fails(NetworkFailure::Authentication,[&]{protonSession(state,accounts[1]);}),"a signed-out account asks for a sign-in");
        check(signIn(1)==accounts[1].incoming.username,"signing in again finds the same Proton user");
        heard.state(connected(accounts[1].incoming.username),"reconnected");
        check(sync(1).downloaded==0,"the mailbox is the same one");
    } else throw std::runtime_error("Unknown phase");
    for(std::size_t i=0;i<accounts.size();++i) check(store.pendingChanges(accounts[i].id).empty(),"no unresolved server changes");
    auto kept=folder(store,accounts[1].id,"inbox"); check(kept.size()==1 && !kept[0].unread && kept[0].starred,"the received message, read and starred");
    check(folder(store,accounts[0].id,"sent").size()==1 && store.sentCopies().empty() && store.outbox().empty(),"one Sent copy, nothing pending");
    engine.stop(); check(!engine.running(),"the engine stops with Mail");
    std::cout<<"Mail / Proton engine: "<<checks<<" checks passed ("<<phase<<")\n"; return 0;
}
}
int main(int argc,char** argv)
{
    try {
        if(argc==5 && std::string(argv[1])=="scripted") return scripted(argv[2],argv[3],argv[4]);
        if(argc==4 && std::string(argv[1])=="engine") return real(argv[2],argv[3]);
        return 2;
    } catch(const std::exception& e) {std::cerr<<"FAIL Mail / Proton: "<<e.what()<<'\n'; return 1;}
}
