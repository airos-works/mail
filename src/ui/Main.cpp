#include "Credentials.h"
#include "MailWindow.h"
#include "SnoozeWindow.h"
#include "ReaderView.h"
#include "RepairWindow.h"
#include "mail/Repair.h"
#include "mail/SettingsSync.h"
#include <Alert.h>
#include <Application.h>
#include <Directory.h>
#include <Entry.h>
#include <MessageRunner.h>
#include <FindDirectory.h>
#include <Path.h>
#include <sys/stat.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <deque>
#include <strings.h>
#include <thread>
#include <vector>
#include <stdexcept>

namespace {
constexpr uint32 kSettingsSyncDone='mssd';
// The cloud storage server's settings sync (mail/SettingsSync.h): it starts
// Mail with --settings-sync-export DIR or --settings-sync-import DIR.
struct SyncRequest {
    bool import=false; std::string directory;
    bool operator==(const SyncRequest& o) const { return import==o.import && directory==o.directory; }
};
struct Arguments { std::string database; bool reminders=false; BMessage files{B_REFS_RECEIVED}; std::vector<std::string> links; std::vector<SyncRequest> sync; };
bool hasSyncArgument(int argc,char** argv)
{
    for(int i=1;i<argc;++i) if(std::strncmp(argv[i],"--settings-sync-",16)==0) return true;
    return false;
}
Arguments parse(int argc,char** argv)
{
    Arguments result;
    for(int i=1;i<argc;++i) {
        auto arg=std::string(argv[i]);
        if(arg=="--reminders") result.reminders=true;
        else if(arg=="--database" && i+1<argc) { BPath path(argv[++i],nullptr,true); if(path.InitCheck()!=B_OK) throw std::invalid_argument("Invalid database path."); result.database=path.Path(); }
        else if((arg=="--settings-sync-export" || arg=="--settings-sync-import") && i+1<argc) {
            BPath path(argv[++i],nullptr,true);
            if(path.InitCheck()!=B_OK || !BEntry(path.Path()).IsDirectory()) throw std::invalid_argument("Invalid settings sync folder.");
            result.sync.push_back({arg=="--settings-sync-import",path.Path()});
        }
        else if (strncasecmp(argv[i],"mailto:",7)==0) result.links.push_back(arg);
        else if (entry_ref ref; arg.rfind("-",0)!=0 && get_ref_for_path(argv[i],&ref)==B_OK && BEntry(&ref).IsFile()) result.files.AddRef("refs",&ref);
        else throw std::invalid_argument("Usage: Mail [--database PATH] [--reminders] [MESSAGE FILE…] [mailto:ADDRESS]\n"
            "       Mail [--database PATH] --settings-sync-export|--settings-sync-import FOLDER");
    }
    return result;
}
void RunSettingsSync(const SyncRequest& request,const std::string& database)
{
    std::string result;
    try {
        auto keys=mail::ui::SettingsSyncKeyStore();
        if(request.import) result=mail::importSettings(database,request.directory,keys);
        else mail::exportSettings(database,request.directory,keys);
    } catch(const std::exception& error) {
        result=*error.what()?error.what():"Mail could not read or write its accounts.";
    }
    if(!result.empty()) std::fprintf(stderr,"Mail settings sync (%s): %s\n",request.import?"import":"export",result.c_str());
    try { mail::writeSettingsSyncResult(request.directory,result); }
    catch(const std::exception& error) { std::fprintf(stderr,"Mail settings sync: %s\n",error.what()); }
}
std::string DefaultDatabase(bool create)
{
    BPath path;
    if (find_directory(B_USER_SETTINGS_DIRECTORY,&path)!=B_OK) throw std::runtime_error("Could not find your settings folder.");
    path.Append("Mail");
    if (create) {
        if (create_directory(path.Path(),0700)!=B_OK) throw std::runtime_error("Could not create your Mail folder.");
        chmod(path.Path(),0700);
    }
    path.Append("mail.db");
    return path.Path();
}
class MailApplication : public BApplication {
public:
    explicit MailApplication(Arguments args) : BApplication("application/x-vnd.air-Mail"), fDatabase(std::move(args.database)),fOpenReminders(args.reminders),fFiles(args.files),fLinks(args.links),
        fStartupSync(args.sync)
    {
        // Started only to export or import settings: no window, and Mail
        // quits when done, unless the person opens it meanwhile.
        fHeadless=!args.sync.empty() && !args.reminders && !args.files.HasRef("refs") && args.links.empty();
    }
    void ArgvReceived(int32 argc,char** argv) override
    {
        bool sync=hasSyncArgument(argc,argv);
        try {
            auto args=parse(argc,argv);
            // At launch, the arguments that main() read arrive here as well.
            for(const auto& request:args.sync)
                if(fReady || std::find(fStartupSync.begin(),fStartupSync.end(),request)==fStartupSync.end()) fJobs.push_back(request);
            if(fReady) StartSettingsSync();
            if(fHeadless && (args.reminders || args.files.HasRef("refs") || !args.links.empty())) fWantWindow=true;
            if(!fWindow && !fRepairing) { if(!args.database.empty()) fDatabase=args.database; fOpenReminders|=args.reminders; }
            else if(!args.database.empty() && args.database!=fDatabase) throw std::invalid_argument("Mail is already using another database. Close it before opening this database.");
            else if(!fWindow) fOpenReminders|=args.reminders;
            else if(args.reminders) fWindow->PostMessage(mail::ui::kReminders);
            if(args.files.HasRef("refs")) { if(fWindow) fWindow->PostMessage(&args.files); else fFiles=args.files; }
            if(fWindow) for(const auto& link:args.links) OpenLink(link);
            else fLinks=args.links;
        } catch(const std::exception& e) {
            // Settings sync runs without anyone watching: no alert.
            if(sync) std::fprintf(stderr,"%s\n",e.what());
            else (new BAlert("Mail",e.what(),"OK"))->Go();
        }
    }
    void ReadyToRun() override
    {
        fReady=true;
        for(const auto& request:fStartupSync) fJobs.push_back(request);
        if (fHeadless) {
            try { if (fDatabase.empty()) fDatabase=DefaultDatabase(false); }
            catch (const std::exception& error) { for(const auto& request:fJobs) Finish(request,error.what()); fJobs.clear(); }
            StartSettingsSync();
            if (!fSyncing) SettingsSyncDone();
            return;
        }
        Start();
        StartSettingsSync();
    }
    void Start()
    {
        try {
            if (fDatabase.empty()) fDatabase=DefaultDatabase(true);
            // Without the web engine, messages are shown as plain text.
            mail::ui::InitializeReaderEngine();
            // Damage found during an earlier run is repaired before opening.
            if (mail::StoreNeedsRepair(fDatabase)) Repair();
            else OpenWindow();
        } catch (const std::exception& error) { Fail(error.what()); }
    }
    void RefsReceived(BMessage* message) override
    {
        if (fWindow) fWindow->PostMessage(message);
        else if (fHeadless) { fFiles=*message; fWantWindow=true; }
    }
    void MessageReceived(BMessage* message) override
    {
        // Lets scripts and other apps ask for these as they would from the menu.
        switch (message->what) {
            case 'macc': case 'mchk': case 'mnew': if (fWindow) fWindow->PostMessage(message); return;
            case mail::ui::kRepairDone: Repaired(message); return;
            case kSettingsSyncDone: SettingsSyncDone(); return;
            case B_SILENT_RELAUNCH:
                // Opened while it exported or imported settings.
                if (fHeadless) { fWantWindow=true; if (!fSyncing) SettingsSyncDone(); return; }
                break;
        }
        BApplication::MessageReceived(message);
    }
    bool QuitRequested() override
    {
        // An export or import finishes first; it takes seconds.
        if (fSyncing) { fQuitAfterSync=true; return false; }
        // Close the windows, release the web engine, then keep the loop running
        // until its helper processes have finished (at most a few seconds).
        if (!BApplication::QuitRequested()) return false;
        fWindow=nullptr;
        if (!fReleased) { fReleased=true; mail::ui::ShutdownReaderEngine(); }
        if (mail::ui::ReaderEngineBusy() && ++fWaits<50) { RetryQuit(); return false; }
        if (!fDrained) { fDrained=true; RetryQuit(); return false; }
        return true;
    }
private:
    // One request at a time, on a thread of its own, against another
    // connection to the database.
    void StartSettingsSync()
    {
        while (!fSyncing && !fJobs.empty()) {
            auto request=fJobs.front(); fJobs.pop_front();
            // Accounts are brought in while Mail is closed (the server waits
            // for that): its windows and checks use them.
            if (request.import && (fWindow || fRepairing)) { Finish(request,"Quit Mail to bring in the accounts from your other computer."); continue; }
            fSyncing=true;
            fSyncThread=std::thread([request,database=fDatabase,target=BMessenger(this)] {
                RunSettingsSync(request,database); target.SendMessage(kSettingsSyncDone);
            });
        }
    }
    void SettingsSyncDone()
    {
        if (fSyncThread.joinable()) fSyncThread.join();
        fSyncing=false;
        StartSettingsSync();
        if (fSyncing) return;
        if (fQuitAfterSync) { PostMessage(B_QUIT_REQUESTED); return; }
        if (!fHeadless) return;
        if (fWantWindow) { fHeadless=false; Start(); }
        else PostMessage(B_QUIT_REQUESTED);
    }
    static void Finish(const SyncRequest& request,const std::string& result)
    {
        try { mail::writeSettingsSyncResult(request.directory,result); } catch (const std::exception&) {}
    }
    void OpenWindow()
    {
        try {
            fWindow=new mail::ui::MailWindow(std::make_shared<mail::Store>(fDatabase),{},fDatabase);
        } catch (const mail::StoreDamaged&) {
            fWindow=nullptr;
            if (!fRepaired) { Repair(); return; }
            throw;
        }
        fWindow->Show();
        if(fOpenReminders) fWindow->PostMessage(mail::ui::kReminders);
        if(fFiles.HasRef("refs")) fWindow->PostMessage(&fFiles);
        for(const auto& link:fLinks) OpenLink(link);
    }
    void Repair()
    {
        fRepairing=true;
        (new mail::ui::RepairWindow(fDatabase,BMessenger(this)))->Show();
    }
    void Repaired(BMessage* message)
    {
        fRepairing=false; fRepaired=true;
        try {
            if (const char* error; message->FindString("error",&error)==B_OK) {
                std::string text=std::string("Mail could not repair its database.\n\n")+error
                    +"\n\nYou can quit and leave the damaged database as it is, or set it aside and start with an empty database. "
                    "Mail would then need your accounts added again.";
                if ((new BAlert("Mail",text.c_str(),"Start over","Quit",nullptr,B_WIDTH_AS_USUAL,B_STOP_ALERT))->Go()!=0) { PostMessage(B_QUIT_REQUESTED); return; }
                auto aside=mail::SetAsideStore(fDatabase);
                OpenWindow();
                Notify("Mail started with an empty database. The damaged one was kept at:\n"+aside);
                return;
            }
            OpenWindow();
            // Messages on lost pages download again with the next check.
            fWindow->PostMessage('mchk');
            Notify("Mail repaired its damaged database and kept "+std::to_string(message->GetInt64("messages",0))
                +" messages. Anything that could not be recovered downloads again while Mail checks your accounts.\n\n"
                "The damaged copy was kept at:\n"+message->GetString("copy",""));
        } catch (const std::exception& error) { Fail(error.what()); }
    }
    void Notify(const std::string& text) { (new BAlert("Mail",text.c_str(),"OK",nullptr,nullptr,B_WIDTH_AS_USUAL,B_INFO_ALERT))->Go(nullptr); }
    void Fail(const char* error)
    {
        (new BAlert("Mail",error,"Quit",nullptr,nullptr,B_WIDTH_AS_USUAL,B_STOP_ALERT))->Go();
        PostMessage(B_QUIT_REQUESTED);
    }
    void OpenLink(const std::string& url) { BMessage link(mail::ui::kReaderLink); link.AddString("url",url.c_str()); fWindow->PostMessage(&link); }
    void RetryQuit() { BMessage quit(B_QUIT_REQUESTED); BMessageRunner::StartSending(BMessenger(this),&quit,100000,1); }
    bool fReleased=false,fDrained=false;
    int fWaits=0;
    std::string fDatabase;
    bool fOpenReminders=false,fRepairing=false,fRepaired=false;
    BMessage fFiles;
    std::vector<std::string> fLinks;
    std::vector<SyncRequest> fStartupSync;
    std::deque<SyncRequest> fJobs;
    std::thread fSyncThread;
    bool fReady=false,fHeadless=false,fWantWindow=false,fSyncing=false,fQuitAfterSync=false;
    mail::ui::MailWindow* fWindow=nullptr;
};
}
int main(int argc,char** argv)
{
    // Separate data location supports disposable native smoke tests.
    umask(0077);
    try { MailApplication app(parse(argc,argv)); app.Run(); return 0; }
    catch(const std::exception& e) { std::fprintf(stderr,"%s\n",e.what()); return 2; }
}
