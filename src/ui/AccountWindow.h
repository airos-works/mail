#pragma once
#include "mail/Store.h"
#include "Credentials.h"
#include <Messenger.h>
#include <Window.h>
#include <memory>
#include <optional>
#include <thread>

class BListView;
class BTextControl;
class BMenuField;
class BCheckBox;
class BCardView;
class BButton;
class BStringView;
class BTextView;
class BFilePanel;
class BGroupView;
class BScrollView;
class BLayoutItem;
namespace BMobileKit {
class MetalBar;
class MetalButton;
class TableView;
class TitleView;
}
namespace mail::ui {
constexpr uint32 kAccountsChanged='macC';
constexpr uint32 kAccountsClosed='macX';
class AccountForm;
class AccountWindow : public BWindow {
public:
    AccountWindow(BWindow* owner,std::shared_ptr<Store> store,GoogleOptions google={},std::shared_ptr<ProtonEngine> proton={});
    ~AccountWindow() override;
    void MessageReceived(BMessage*) override;
    bool QuitRequested() override;
    void FrameResized(float width,float height) override;
private:
    // The touch layout (AccountWindowMobile.cpp).
    void SetMobileView(bool mobile);
    void LayoutMobile(bool force=false);
    void SyncMobile();
    bool MobileMessageReceived(BMessage*);
    struct ServerFields {
        BTextControl *host,*port,*username,*password,*certificate;
        BMenuField* security;
        BButton *choose,*fetch;
        bool outgoing;
    };
    void Reload();
    void Load(const Account&);
    void Save();
    void UpdateProvider();
    void StartGoogle(bool revoke=false);
    void FinishGoogle();
    void CommitGoogle();
    void SetGoogleBusy(bool);
    // Proton Mail: the person signs in here and Mail's engine does the rest.
    void StartProton(bool verified=false);
    void ContinueProton();
    void CancelProton();
    void ProtonLogin(BMessage*);
    void CommitProton();
    void SignOutProton();
    void SetProtonStep(int step,const std::string& status);
    void UpdateProton();
    std::string ProtonStatus() const;
    Endpoint ReadEndpoint(const ServerFields&) const;
    BView* MakeServer(const char* name,ServerFields& fields,bool outgoing);
    void SetServer(ServerFields&,const Endpoint&);
    void SetDefaultPort(ServerFields&);
    void ChooseCertificate(bool outgoing);
    void CertificateChosen(BMessage*);
    void FetchCertificate(bool outgoing);
    void FinishCertificate(BMessage*);
    void UpdateCertificateTip(ServerFields&);
    std::string TrustedCertificate(ServerFields&,const std::string& host,int port);
    int ProviderType() const;
    int MessageLimitValue() const;
    std::shared_ptr<Store> fStore;
    BMessenger fOwner;
    std::vector<Account> fAccounts;
    Account fEditing;
    BListView* fList;
    BTextControl *fName,*fEmail;
    BMenuField *fProvider,*fSentMode;
    BTextControl* fSentFolder;
    BCheckBox *fUnified,*fSamePassword;
    BTextControl* fMessageLimit;
    ServerFields fIncoming{},fOutgoing{};
    GoogleOptions fGoogle;
    BCardView* fProviderCards;
    BButton *fGoogleSignIn,*fGoogleRevoke,*fSave,*fAdd,*fRemove;
    BStringView *fNote,*fHint;
    BTextView* fGoogleStatus;
    std::thread fGoogleWorker,fCertificateWorker;
    std::atomic<bool> fCancelCertificate{false};
    std::unique_ptr<BFilePanel> fCertificatePanel;
    bool fFetching=false;
    int fProviderType=0;
    std::atomic<bool> fCancelGoogle{false};
    bool fGoogleBusy=false,fRevoking=false,fRevoked=false,fCloseAfterGoogle=false;
    Account fGoogleAccount;
    std::optional<GoogleTokens> fAuthorized;
    std::optional<GmailProfile> fGoogleProfile;
    std::string fGoogleError;
    std::shared_ptr<ProtonEngine> fProton;
    int fProtonListener=0;
    BTextControl *fProtonPassword,*fProtonCode;
    BTextView* fProtonStatus;
    BButton *fProtonSignIn,*fProtonCancel,*fProtonSignOut;
    int fProtonStep=0; // What the sign-in waits for; see AccountWindow.cpp.
    std::string fProtonUser; // Signed in; its account is saved once the engine has connected it.
    std::thread fProtonWorker;
    std::atomic<bool> fCancelProton{false};
    BGroupView *fBody=nullptr,*fListColumn=nullptr,*fButtonRow=nullptr;
    AccountForm* fForm=nullptr;
    BScrollView* fFormScroll=nullptr;
    BLayoutItem* fFormGlue=nullptr;  // under the scrolling form
    BMobileKit::MetalBar* fMobileTop=nullptr;
    BMobileKit::MetalButton *fMobileBack=nullptr,*fMobileDone=nullptr,*fMobileEdit=nullptr,*fMobileSave=nullptr;
    BMobileKit::TitleView* fMobileTitle=nullptr;
    BMobileKit::TableView* fMobileList=nullptr;
    BScrollView* fMobileListScroll=nullptr;
    std::string fMobileRows;      // what the touch list shows, to rebuild it only on change
    int fMobileLevel=0;           // a phone's page: 0 the accounts, 1 an account
    bool fMobile=false,fMobileTablet=false;
};
}
