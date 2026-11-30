// Drives the real windows through a Proton sign-in. The engine is started by
// the Bridge fork's TestMailWindow, which is where this program runs from:
//   prompts ENGINE DIRECTORY USERNAME PASSWORD   an engine that asks for an authenticator code
//   mailbox ENGINE DIRECTORY USERNAME PASSWORD   the real engine against a local Proton API server
// No Proton service and no real account is involved.
#include "MailWindow.h"
#include "AccountWindow.h"
#include "Credentials.h"
#include <Alert.h>
#include <Application.h>
#include <Autolock.h>
#include <Bitmap.h>
#include <BitmapStream.h>
#include <Button.h>
#include <CardLayout.h>
#include <CardView.h>
#include <File.h>
#include <ListView.h>
#include <MenuField.h>
#include <MenuItem.h>
#include <MessageRunner.h>
#include <Screen.h>
#include <StringView.h>
#include <TextControl.h>
#include <TextView.h>
#include <TranslatorRoster.h>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <memory>

namespace {
void check(bool ok,const char* text) { if (!ok) throw std::runtime_error(text); }
template<class T> T* view(BWindow* window,const char* name)
{
    auto* result=dynamic_cast<T*>(window->FindView(name)); check(result,name); return result;
}
void capture(const std::string& path)
{
    BBitmap* bitmap=nullptr; check(BScreen().GetBitmap(&bitmap)==B_OK,"capture screen");
    BBitmapStream stream(bitmap); BFile file(path.c_str(),B_WRITE_ONLY|B_CREATE_FILE|B_ERASE_FILE);
    check(file.InitCheck()==B_OK,"open screenshot output");
    check(BTranslatorRoster::Default()->Translate(&stream,nullptr,nullptr,&file,B_PNG_FORMAT)==B_OK,"write screenshot");
}
bool contains(const char* text,const char* part) { return std::string(text).find(part)!=std::string::npos; }
class Proton : public BApplication {
public:
    Proton(char** args)
        : BApplication("application/x-vnd.air-Mail-Proton-Test"),fMode(args[1]),fDirectory(args[3]),fUsername(args[4]),fPassword(args[5])
    {
        // A fixture key: the test never touches the system key store.
        mail::ProtonOptions options{args[2],{},fDirectory+"/settings",fDirectory+"/cache",[]{return std::string("MDEyMzQ1Njc4OWFiY2RlZjAxMjM0NTY3ODlhYmNkZWY=");}};
        fEngine=std::make_shared<mail::ProtonEngine>(std::move(options));
    }
    int result=1;
    void ReadyToRun() override
    {
        try {
            fStore=std::make_shared<mail::Store>(fDirectory+"/mail.db");
            fMail=new mail::ui::MailWindow(fStore,{},fDirectory+"/mail.db",fEngine); fMail->Show(); fMail->PostMessage('macc');
            BMessage tick('test'); fTimer=std::make_unique<BMessageRunner>(BMessenger(this),&tick,200000);
        } catch (const std::exception& error) { fail(error.what()); }
    }
    void MessageReceived(BMessage* message) override
    {
        if (message->what!='test') { BApplication::MessageReceived(message); return; }
        try { check(++fTicks<900,"native Proton test timed out"); if (fMode=="prompts") prompts(); else mailbox(); }
        catch (const std::exception& error) { fail(error.what()); }
    }
private:
    template<class T> T* window()
    {
        for (int32 i=0;i<CountWindows();++i) if (auto* found=dynamic_cast<T*>(WindowAt(i))) return found;
        return nullptr;
    }
    void fail(const char* text)
    {
        std::fprintf(stderr,"FAIL Proton %s step %d: %s\n",fMode.c_str(),fStep,text);
        if (auto* accounts=window<mail::ui::AccountWindow>()) if (accounts->LockWithTimeout(500000)==B_OK) {
            std::fprintf(stderr,"  panel says: %s\n",view<BTextView>(accounts,"proton status")->Text()); accounts->Unlock();
        }
        fTimer.reset(); PostMessage(B_QUIT_REQUESTED);
    }
    void next(int step) { fStep=step; std::printf("Proton %s step %d\n",fMode.c_str(),step); std::fflush(stdout); }
    void pass(const char* summary) { result=0; fTimer.reset(); std::puts(summary); std::fflush(stdout); PostMessage(B_QUIT_REQUESTED); }
    void shot(const char* name) { if (const char* directory=std::getenv("MAIL_PROTON_SCREENSHOTS")) capture(std::string(directory)+"/"+name); }
    std::vector<mail::Account> protonAccounts()
    {
        std::vector<mail::Account> found;
        for (const auto& a:fStore->accounts()) if (a.provider==mail::Provider::Proton) found.push_back(a);
        return found;
    }
    // Chooses the Proton account type for a new account and fills in the sign-in.
    void fill(mail::ui::AccountWindow* accounts,const char* name)
    {
        view<BMenuField>(accounts,"provider")->Menu()->ItemAt(4)->SetMarked(true);
        check(contains(view<BMenuField>(accounts,"provider")->Menu()->ItemAt(4)->Label(),"Proton Mail"),"Proton Mail is an account type");
        accounts->PostMessage('acPr');
        view<BTextControl>(accounts,"account name")->SetText(name);
        view<BTextControl>(accounts,"email")->SetText(fUsername.c_str());
        view<BTextControl>(accounts,"proton password")->SetText(fPassword.c_str());
    }
    bool signedIn(mail::ui::AccountWindow* accounts)
    {
        return view<BListView>(accounts,"accounts")->CountItems()==1 && contains(view<BTextView>(accounts,"proton status")->Text(),"Signed in as")
            && std::string(view<BButton>(accounts,"proton sign in")->Label())=="Sign in again";
    }
    bool mainIdle()
    {
        BAutolock lock(fMail); return std::string(view<BButton>(fMail,"check mail")->Label())=="Check mail";
    }
    void noSecrets()
    {
        for (const char* suffix:{"","-wal"}) {
            std::ifstream file(fDirectory+"/mail.db"+suffix,std::ios::binary);
            std::string bytes((std::istreambuf_iterator<char>(file)),std::istreambuf_iterator<char>());
            check(bytes.find(fPassword)==std::string::npos && bytes.find("BEGIN CERTIFICATE")==std::string::npos,"the database holds no password and no server details");
        }
    }
    void prompts()
    {
        auto* accounts=window<mail::ui::AccountWindow>();
        if (fStep==0) {
            if (!accounts) return;
            BAutolock lock(accounts); fill(accounts,"Native Proton"); next(1);
        } else if (fStep==1) {
            BAutolock lock(accounts);
            check(view<BCardView>(accounts,"provider settings")->CardLayout()->VisibleIndex()==2,"Proton has its own sign-in panel, without server settings");
            check(view<BTextControl>(accounts,"email")->IsEnabled() && !view<BTextControl>(accounts,"proton code")->IsEnabled(),"only the address and password are asked for at first");
            check(!view<BButton>(accounts,"proton sign out")->IsEnabled() && !view<BButton>(accounts,"proton cancel")->IsEnabled(),"nothing to sign out of or cancel yet");
            shot("proton-new.png"); accounts->PostMessage('acPn'); next(2);
        } else if (fStep==2) {
            if (accounts->LockWithTimeout(0)!=B_OK) return;
            bool asked=view<BTextControl>(accounts,"proton code")->IsEnabled(); 
            if (asked) {
                check(contains(view<BTextView>(accounts,"proton status")->Text(),"authenticator"),"the panel asks for the authenticator code");
                check(!view<BTextControl>(accounts,"account name")->IsEnabled() && !view<BTextControl>(accounts,"proton password")->IsEnabled(),"the sign-in holds the rest of the window");
                check(std::string(view<BButton>(accounts,"proton sign in")->Label())=="Continue","the button continues the sign-in");
                shot("proton-code.png");
                view<BTextControl>(accounts,"proton code")->SetText("000000"); accounts->PostMessage('acPn');
            }
            accounts->Unlock(); if (asked) next(3);
        } else if (fStep==3) {
            if (accounts->LockWithTimeout(0)!=B_OK) return;
            bool again=view<BTextControl>(accounts,"proton code")->IsEnabled() && contains(view<BTextView>(accounts,"proton status")->Text(),"not correct");
            if (again) { view<BTextControl>(accounts,"proton code")->SetText("123456"); accounts->PostMessage('acPn'); }
            accounts->Unlock(); if (again) next(4);
        } else if (fStep==4) {
            if (accounts->LockWithTimeout(0)!=B_OK) return;
            bool done=signedIn(accounts);
            if (done) {
                check(view<BButton>(accounts,"proton sign out")->IsEnabled() && !view<BTextControl>(accounts,"email")->IsEnabled(),"a signed-in account can sign out and keeps its address");
                check(*view<BTextControl>(accounts,"proton password")->Text()=='\0',"the password is not kept in the window");
                shot("proton-signed-in.png");
            }
            accounts->Unlock(); if (!done) return;
            auto saved=protonAccounts(); check(saved.size()==1,"the sign-in made one account"); fAccount=saved[0];
            check(fAccount.name=="Native Proton" && fAccount.email=="mailuser@proton.local" && fAccount.incoming.username=="user-id"
                && fAccount.incoming.host.empty() && fAccount.incoming.port==0,"the account names the Proton user; no server is stored");
            noSecrets(); accounts->PostMessage('acNw'); next(5);
        } else if (fStep==5) {
            // A second sign-in, abandoned at the code.
            BAutolock lock(accounts);
            if (!view<BMenuField>(accounts,"provider")->IsEnabled()) return;
            fill(accounts,"Abandoned"); accounts->PostMessage('acPn'); next(6);
        } else if (fStep==6) {
            if (accounts->LockWithTimeout(0)!=B_OK) return;
            bool asked=view<BTextControl>(accounts,"proton code")->IsEnabled();
            if (asked) accounts->PostMessage('acPc');
            accounts->Unlock(); if (asked) next(7);
        } else if (fStep==7) {
            if (accounts->LockWithTimeout(0)!=B_OK) return;
            bool cancelled=contains(view<BTextView>(accounts,"proton status")->Text(),"cancelled");
            if (cancelled) {
                check(!view<BTextControl>(accounts,"proton code")->IsEnabled() && view<BTextControl>(accounts,"account name")->IsEnabled(),"cancelling frees the window");
                view<BListView>(accounts,"accounts")->Select(0);
            }
            accounts->Unlock(); if (!cancelled) return;
            check(protonAccounts().size()==1,"a cancelled sign-in adds nothing"); next(8);
        } else if (fStep==8) {
            BAutolock lock(accounts);
            if (view<BTextControl>(accounts,"email")->Text()!=fAccount.email) return;
            accounts->PostMessage('acRm'); next(9);
        } else if (fStep==9) {
            auto* alert=window<BAlert>(); if (!alert) return;
            BAutolock lock(alert); check(std::string(alert->Title())=="Remove account","removing asks first");
            alert->ButtonAt(1)->Invoke(); next(10);
        } else if (fStep==10) {
            // Removing the account also signs its user out of the engine.
            if (!protonAccounts().empty() || !fEngine->state().users.empty()) return;
            accounts->PostMessage(B_QUIT_REQUESTED); next(11);
        } else if (fStep==11) {
            if (accounts) return;
            pass("Native Proton passed: account type, authenticator code, wrong code, saved account, cancel, remove");
        }
    }
    void mailbox()
    {
        auto* accounts=window<mail::ui::AccountWindow>();
        if (fStep==0) {
            if (!accounts) return;
            BAutolock lock(accounts); fill(accounts,""); accounts->PostMessage('acPn'); next(1);
        } else if (fStep==1) {
            // Username and password are all this account needs.
            if (accounts->LockWithTimeout(0)!=B_OK) return;
            bool done=signedIn(accounts); 
            if (!done) check(!contains(view<BTextView>(accounts,"proton status")->Text(),"not correct"),"the engine accepts the Proton password");
            accounts->Unlock(); if (!done) return;
            auto saved=protonAccounts(); check(saved.size()==1,"the sign-in made one account"); fAccount=saved[0];
            check(fAccount.email.rfind(fUsername+"@",0)==0 && fAccount.name==fAccount.email && !fAccount.incoming.username.empty(),"the account takes Proton's address, and its name when none was given");
            noSecrets(); accounts->PostMessage(B_QUIT_REQUESTED); next(2);
        } else if (fStep==2) {
            // Closing Accounts checks mail through the engine's local servers.
            if (accounts || !mainIdle()) return;
            auto folders=fStore->remoteFolders(fAccount.id);
            if (folders.empty()) {
                BAutolock lock(fMail); std::string status=view<BStringView>(fMail,"status")->Text();
                check(status.empty() || contains(status.c_str(),"Proton Mail") || contains(status.c_str(),"Checked"),status.c_str());
                return;
            }
            for (const char* role:{"inbox","sent","archive","trash"})
                check(std::any_of(folders.begin(),folders.end(),[&](const mail::RemoteFolder& f){return f.role==role;}),"Proton's folders arrive through the engine");
            { BAutolock lock(fMail); check(contains(view<BStringView>(fMail,"status")->Text(),"Checked at") || contains(view<BStringView>(fMail,"status")->Text(),"Proton Mail"),view<BStringView>(fMail,"status")->Text()); }
            shot("proton-mailbox.png"); fMail->PostMessage('macc'); next(3);
        } else if (fStep==3) {
            if (!accounts) { if (fTicks%5==0) fMail->PostMessage('macc'); return; }
            BAutolock lock(accounts);
            if (view<BTextControl>(accounts,"email")->Text()!=fAccount.email || !view<BButton>(accounts,"proton sign out")->IsEnabled()) return;
            check(contains(view<BTextView>(accounts,"proton status")->Text(),"Signed in as"),"an existing account shows that it is signed in");
            accounts->PostMessage('acPo'); next(4);
        } else if (fStep==4) {
            auto* alert=window<BAlert>(); if (!alert) return;
            BAutolock lock(alert); check(std::string(alert->Title())=="Sign out","signing out asks first");
            alert->ButtonAt(1)->Invoke(); next(5);
        } else if (fStep==5) {
            if (accounts->LockWithTimeout(0)!=B_OK) return;
            bool out=contains(view<BTextView>(accounts,"proton status")->Text(),"Signed out of");
            if (out) {
                check(!view<BButton>(accounts,"proton sign out")->IsEnabled(),"nothing more to sign out of");
                view<BTextControl>(accounts,"proton password")->SetText(fPassword.c_str()); accounts->PostMessage('acPn');
            }
            accounts->Unlock(); if (out) next(6);
        } else if (fStep==6) {
            if (accounts->LockWithTimeout(0)!=B_OK) return;
            bool done=signedIn(accounts); accounts->Unlock(); if (!done) return;
            auto saved=protonAccounts();
            check(saved.size()==1 && saved[0].id==fAccount.id && saved[0].credentialId==fAccount.credentialId,"signing in again reconnects the same account");
            accounts->PostMessage(B_QUIT_REQUESTED); next(7);
        } else if (fStep==7) {
            if (accounts || !mainIdle()) return;
            BAutolock lock(fMail); std::string status=view<BStringView>(fMail,"status")->Text();
            if (!contains(status.c_str(),"Checked at")) { check(status.empty() || contains(status.c_str(),"Proton Mail"),status.c_str()); return; }
            pass("Native Proton passed: sign-in with a Proton password alone, mail check through the engine, sign out, sign in again");
        }
    }
    std::string fMode,fDirectory,fUsername,fPassword;
    std::shared_ptr<mail::ProtonEngine> fEngine;
    std::shared_ptr<mail::Store> fStore;
    mail::ui::MailWindow* fMail=nullptr;
    mail::Account fAccount;
    std::unique_ptr<BMessageRunner> fTimer;
    int fStep=0,fTicks=0;
};
}
int main(int argc,char** argv)
{
    if (argc!=6) return 2;
    int result; { Proton app(argv); app.Run(); result=app.result; }
    return result;
}
