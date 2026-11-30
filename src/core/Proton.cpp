#include "mail/Proton.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cerrno>
#include <condition_variable>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <map>
#include <mutex>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

namespace mail {
namespace {
using Json=nlohmann::json;
// An engine line is a state with a certificate and a few users, never mail.
constexpr std::size_t kMaxLine=1024*1024;
constexpr auto kStopGrace=std::chrono::seconds(8);
std::string lower(std::string value)
{
    std::transform(value.begin(),value.end(),value.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});
    return value;
}
std::string text(const Json& value,const char* key)
{
    auto item=value.find(key);
    return item!=value.end() && item->is_string()?item->get<std::string>():std::string();
}
bool flag(const Json& value,const char* key,bool fallback=false)
{
    auto item=value.find(key);
    return item!=value.end() && item->is_boolean()?item->get<bool>():fallback;
}
double number(const Json& value,const char* key)
{
    auto item=value.find(key);
    return item!=value.end() && item->is_number()?item->get<double>():0;
}
ProtonState parseState(const Json& value)
{
    ProtonState state;
    state.ready=flag(value,"ready"); state.online=flag(value,"online",true);
    state.imapPort=static_cast<int>(number(value,"imapPort")); state.smtpPort=static_cast<int>(number(value,"smtpPort"));
    state.certificate=text(value,"certificate"); state.version=text(value,"version");
    auto users=value.find("users");
    if (users!=value.end() && users->is_array()) for (const auto& item : *users) {
        if (!item.is_object()) continue;
        ProtonUser user;
        user.id=text(item,"id"); user.username=text(item,"username"); user.state=text(item,"state"); user.password=text(item,"password");
        user.synced=flag(item,"synced"); user.syncing=flag(item,"syncing"); user.progress=number(item,"progress");
        auto addresses=item.find("addresses");
        if (addresses!=item.end() && addresses->is_array())
            for (const auto& address : *addresses) if (address.is_string()) user.addresses.push_back(address.get<std::string>());
        if (!user.id.empty()) state.users.push_back(std::move(user));
    }
    return state;
}
void closeDescriptor(int& fd) { if (fd>=0) { ::close(fd); fd=-1; } }
}
const ProtonUser* ProtonState::user(const std::string& id) const
{
    for (const auto& user : users) if (user.id==id) return &user;
    return nullptr;
}
const ProtonUser* ProtonState::find(const std::string& addressOrUsername) const
{
    auto wanted=lower(addressOrUsername);
    if (wanted.empty()) return nullptr;
    for (const auto& user : users) for (const auto& address : user.addresses) if (lower(address)==wanted) return &user;
    for (const auto& user : users) if (lower(user.username)==wanted) return &user;
    return nullptr;
}
struct ProtonEngine::Impl {
    ProtonOptions options;
    // lifecycle serializes start and stop; mutex guards the fields below it.
    std::mutex lifecycle;
    mutable std::mutex mutex;
    std::condition_variable changed;
    ProtonState state;
    std::string failure; // Why the engine cannot work, since its last start.
    bool alive=false,stopping=false,heard=false,closed=false;
    pid_t pid=-1;
    std::thread reader;
    std::mutex writing;
    int input=-1; // The helper's standard input.
    // Held while callbacks run, so unlisten() returns after the last one.
    std::mutex dispatching;
    std::map<int,ProtonListener> listeners;
    int nextListener=1;

    void write(const Json& request)
    {
        auto line=request.dump()+'\n';
        std::lock_guard<std::mutex> guard(writing);
        if (input<0) throw NetworkError(NetworkFailure::Connection,"Proton Mail is not running in Mail. Check mail to start it again.");
        std::size_t done=0;
        while (done<line.size()) {
            auto count=::write(input,line.data()+done,line.size()-done);
            if (count<0 && errno==EINTR) continue;
            if (count<=0) throw NetworkError(NetworkFailure::Connection,"Proton Mail stopped in Mail. Check mail to start it again.");
            done+=static_cast<std::size_t>(count);
        }
    }
    template<class Event,class Member> void dispatch(Member member,const Event& event)
    {
        std::lock_guard<std::mutex> guard(dispatching);
        for (const auto& entry : listeners) if (entry.second.*member) (entry.second.*member)(event);
    }
    void handle(const std::string& line)
    {
        Json value;
        try { value=Json::parse(line); } catch (const Json::exception&) { return; }
        if (!value.is_object()) return;
        auto event=text(value,"event");
        if (event=="state") {
            auto parsed=parseState(value);
            { std::lock_guard<std::mutex> guard(mutex); state=parsed; heard=true; }
            changed.notify_all(); dispatch(&ProtonListener::state,parsed);
        } else if (event=="login") {
            dispatch(&ProtonListener::login,ProtonLogin{text(value,"step"),text(value,"username"),text(value,"user"),text(value,"url"),
                text(value,"code"),text(value,"message")});
        } else if (event=="sync") {
            ProtonSync sync{text(value,"user"),text(value,"state"),text(value,"message"),number(value,"progress"),number(value,"remaining")};
            {
                std::lock_guard<std::mutex> guard(mutex);
                for (auto& user : state.users) if (user.id==sync.user) {
                    user.syncing=sync.state=="started" || sync.state=="progress"; user.progress=sync.progress;
                    if (sync.state=="finished") user.synced=true;
                }
            }
            dispatch(&ProtonListener::sync,sync);
        } else if (event=="error") {
            ProtonProblem problem{text(value,"code"),text(value,"message"),text(value,"user"),flag(value,"fatal")};
            if (problem.fatal) { std::lock_guard<std::mutex> guard(mutex); failure=problem.message; }
            changed.notify_all(); dispatch(&ProtonListener::problem,problem);
        }
    }
    void read(int output)
    {
        std::string buffer; char chunk[8192];
        for (;;) {
            auto count=::read(output,chunk,sizeof chunk);
            if (count<0 && errno==EINTR) continue;
            if (count<=0) break;
            buffer.append(chunk,static_cast<std::size_t>(count));
            std::size_t start=0;
            for (auto end=buffer.find('\n',start);end!=std::string::npos;end=buffer.find('\n',start)) {
                handle(buffer.substr(start,end-start)); start=end+1;
            }
            buffer.erase(0,start);
            if (buffer.size()>kMaxLine) break; // Not our protocol.
        }
        ::close(output);
        { std::lock_guard<std::mutex> guard(writing); closeDescriptor(input); }
        pid_t child;
        { std::lock_guard<std::mutex> guard(mutex); child=pid; }
        // A helper that stopped talking without exiting must not linger.
        if (child>0) { int status=0; ::kill(child,SIGTERM); while (::waitpid(child,&status,0)<0 && errno==EINTR) {} }
        bool unexpected;
        ProtonProblem problem{"stopped","Proton Mail stopped unexpectedly in Mail. Check mail to start it again.","",true};
        {
            std::lock_guard<std::mutex> guard(mutex);
            unexpected=!stopping; alive=false; pid=-1; state=ProtonState{}; heard=false;
            if (unexpected && failure.empty()) failure=problem.message;
            else if (unexpected) problem.message=failure;
        }
        changed.notify_all();
        if (unexpected) dispatch(&ProtonListener::problem,problem);
    }
    void spawn()
    {
        if (options.executable.empty() || ::access(options.executable.c_str(),X_OK)!=0)
            throw NetworkError(NetworkFailure::Unsupported,"This copy of Mail does not include Proton Mail support.");
        auto key=options.vaultKey?options.vaultKey():std::string();
        if (key.empty()) throw NetworkError(NetworkFailure::Authentication,"Mail could not get its Proton Mail key from the system key store.");
        std::vector<std::string> words{options.executable};
        words.insert(words.end(),options.arguments.begin(),options.arguments.end());
        for (const char* word : {"--settings",options.settings.c_str(),"--cache",options.cache.c_str()}) words.emplace_back(word);
        std::vector<char*> argv;
        for (auto& word : words) argv.push_back(word.data());
        argv.push_back(nullptr);
        // Writing to a helper that has just exited must fail, not end Mail.
        std::signal(SIGPIPE,SIG_IGN);
        int toChild[2]={-1,-1},fromChild[2]={-1,-1},status[2]={-1,-1};
        auto closeAll=[&] { for (int* pair : {toChild,fromChild,status}) { closeDescriptor(pair[0]); closeDescriptor(pair[1]); } };
        if (::pipe(toChild)!=0 || ::pipe(fromChild)!=0 || ::pipe(status)!=0) {
            closeAll(); throw NetworkError(NetworkFailure::Connection,"Mail could not start Proton Mail: no pipes are available.");
        }
        for (int fd : {toChild[1],fromChild[0],status[0],status[1]}) ::fcntl(fd,F_SETFD,FD_CLOEXEC);
        bool quiet=std::getenv("MAIL_PROTON_TRACE")==nullptr;
        long limit=::sysconf(_SC_OPEN_MAX); if (limit<0 || limit>4096) limit=4096;
        auto child=::fork();
        if (child<0) { closeAll(); throw NetworkError(NetworkFailure::Connection,"Mail could not start Proton Mail."); }
        if (child==0) {
            // Only async-signal-safe calls from here: other threads hold locks.
            ::dup2(toChild[0],STDIN_FILENO); ::dup2(fromChild[1],STDOUT_FILENO);
            if (quiet) { int null=::open("/dev/null",O_WRONLY); if (null>=0) ::dup2(null,STDERR_FILENO); }
            // Mail's database, sockets and key material stay with Mail.
            for (int fd=STDERR_FILENO+1;fd<limit;++fd) if (fd!=status[1]) ::close(fd);
            ::execv(argv[0],argv.data());
            int error=errno; auto ignored=::write(status[1],&error,sizeof error); (void)ignored;
            ::_exit(127);
        }
        ::close(toChild[0]); ::close(fromChild[1]); ::close(status[1]);
        int error=0; ssize_t got;
        while ((got=::read(status[0],&error,sizeof error))<0 && errno==EINTR) {}
        ::close(status[0]);
        if (got>0) {
            ::close(toChild[1]); ::close(fromChild[0]);
            int ignored=0; while (::waitpid(child,&ignored,0)<0 && errno==EINTR) {}
            throw NetworkError(NetworkFailure::Connection,std::string("Mail could not start Proton Mail: ")+std::strerror(error));
        }
        {
            std::lock_guard<std::mutex> guard(mutex);
            pid=child; alive=true; stopping=false; heard=false; failure.clear(); state=ProtonState{};
        }
        { std::lock_guard<std::mutex> guard(writing); input=toChild[1]; }
        reader=std::thread([this,output=fromChild[0]] { read(output); });
        try { write({{"op","start"},{"vaultKey",key}}); } catch (const NetworkError&) {}
    }
};
ProtonEngine::ProtonEngine(ProtonOptions options) : impl_(std::make_unique<Impl>()) { impl_->options=std::move(options); }
ProtonEngine::~ProtonEngine() { close(); }
void ProtonEngine::close()
{
    { std::lock_guard<std::mutex> guard(impl_->mutex); impl_->closed=true; }
    impl_->changed.notify_all(); stop();
}
void ProtonEngine::start()
{
    std::lock_guard<std::mutex> lifecycle(impl_->lifecycle);
    {
        std::lock_guard<std::mutex> guard(impl_->mutex);
        if (impl_->closed) throw NetworkError(NetworkFailure::Cancelled,"Mail is closing.");
        if (impl_->alive) return;
    }
    if (impl_->reader.joinable()) impl_->reader.join();
    impl_->spawn();
}
void ProtonEngine::stop()
{
    std::lock_guard<std::mutex> lifecycle(impl_->lifecycle);
    {
        std::lock_guard<std::mutex> guard(impl_->mutex);
        if (impl_->alive) impl_->stopping=true;
    }
    if (!impl_->reader.joinable()) return;
    try { impl_->write({{"op","quit"}}); } catch (const NetworkError&) {}
    { std::lock_guard<std::mutex> guard(impl_->writing); closeDescriptor(impl_->input); }
    {
        std::unique_lock<std::mutex> lock(impl_->mutex);
        if (!impl_->changed.wait_for(lock,kStopGrace,[&]{return !impl_->alive;}) && impl_->pid>0) ::kill(impl_->pid,SIGKILL);
    }
    impl_->reader.join();
}
bool ProtonEngine::running() const { std::lock_guard<std::mutex> guard(impl_->mutex); return impl_->alive; }
ProtonState ProtonEngine::state() const { std::lock_guard<std::mutex> guard(impl_->mutex); return impl_->state; }
ProtonState ProtonEngine::waitReady(const std::atomic<bool>& cancelled,std::chrono::seconds timeout)
{
    start();
    auto deadline=std::chrono::steady_clock::now()+timeout;
    std::unique_lock<std::mutex> lock(impl_->mutex);
    for (;;) {
        if (impl_->closed) throw NetworkError(NetworkFailure::Cancelled,"Mail is closing.");
        if (impl_->state.ready) return impl_->state;
        if (!impl_->alive) throw NetworkError(NetworkFailure::Connection,
            impl_->failure.empty()?"Proton Mail could not start in Mail.":impl_->failure);
        if (cancelled) throw NetworkError(NetworkFailure::Cancelled,"Connection cancelled.");
        // Saved sign-ins load only with a connection to Proton.
        if (impl_->heard && !impl_->state.online) throw NetworkError(NetworkFailure::Connection,
            "Proton Mail cannot reach Proton's servers. Check the network connection.");
        if (std::chrono::steady_clock::now()>=deadline) throw NetworkError(NetworkFailure::Connection,
            "Proton Mail is not ready yet. Check the network connection; Mail will try again.");
        impl_->changed.wait_for(lock,std::chrono::milliseconds(100));
    }
}
void ProtonEngine::login(const std::string& username,const std::string& password,bool verified)
{
    Json request{{"op","login"},{"username",username},{"password",password}};
    if (verified) request["verified"]=true;
    impl_->write(request);
}
void ProtonEngine::twoFactor(const std::string& code) { impl_->write({{"op","2fa"},{"code",code}}); }
void ProtonEngine::mailboxPassword(const std::string& password) { impl_->write({{"op","mailbox-password"},{"password",password}}); }
void ProtonEngine::abortLogin() { impl_->write({{"op","abort"}}); }
void ProtonEngine::signOut(const std::string& user) { impl_->write({{"op","logout"},{"user",user}}); }
void ProtonEngine::remove(const std::string& user) { impl_->write({{"op","remove"},{"user",user}}); }
int ProtonEngine::listen(ProtonListener listener)
{
    std::lock_guard<std::mutex> guard(impl_->dispatching);
    impl_->listeners[impl_->nextListener]=std::move(listener);
    return impl_->nextListener++;
}
void ProtonEngine::unlisten(int id)
{
    std::lock_guard<std::mutex> guard(impl_->dispatching);
    impl_->listeners.erase(id);
}
ProtonSession protonSession(const ProtonState& state,const Account& account)
{
    if (account.provider!=Provider::Proton) throw std::invalid_argument("This is not a Proton Mail account.");
    // The user's Proton identifier survives a changed primary address.
    auto* user=state.user(account.incoming.username);
    if (!user) user=state.find(account.email);
    if (!user || user->signedOut()) throw NetworkError(NetworkFailure::Authentication,
        "Open Accounts and sign in to Proton Mail again for "+account.name+".");
    if (!user->connected() || user->password.empty() || !state.imapPort || !state.smtpPort) throw NetworkError(NetworkFailure::Connection,
        "Proton Mail has not connected "+account.name+" yet. Check the network connection; Mail will try again.");
    ProtonSession session{account,user->password};
    // In the engine's combined mode every address of the user signs in to the same mailbox.
    auto login=user->addresses.empty()?account.email:user->addresses.front();
    for (const auto& address : user->addresses) if (lower(address)==lower(account.email)) login=address;
    session.account.incoming={"127.0.0.1",state.imapPort,Security::StartTLS,login,state.certificate};
    session.account.outgoing={"127.0.0.1",state.smtpPort,Security::StartTLS,login,state.certificate};
    return session;
}
Account protonAccount(const ProtonUser& user,Account account)
{
    if (user.addresses.empty()) throw NetworkError(NetworkFailure::Protocol,"Proton did not report an email address for this account.");
    account.provider=Provider::Proton;
    account.email=user.addresses.front();
    if (account.name.empty()) account.name=account.email;
    // Nothing about the local servers is stored: it changes with every run.
    account.incoming={}; account.outgoing={};
    account.incoming.username=user.id;
    return account;
}
}
