#pragma once
// Shared by the accounts window's desktop (AccountWindow.cpp) and touch
// (AccountWindowMobile.cpp) layouts.
#include <GroupView.h>
#include <SupportDefs.h>

namespace mail::ui {
enum : uint32 { kSelect='acSl',kNew='acNw',kSave='acSv',kRemove='acRm',kProvider='acPr',kGoogle='acGo',kGoogleDone='acGd',kRevoke='acRv',
    kSecurity='acSc',kChooseCertificate='acCc',kCertificateChosen='acCh',kFetchCertificate='acFc',kCertificateFetched='acFd',
    kProton='acPn',kProtonCancel='acPc',kProtonSignOut='acPo',kProtonLogin='acPl',kProtonState='acPs',
    // The touch layout: open an account ("index"), add one, back to the
    // list, Edit, and delete an account ("index").
    kMobileOpen='acMO',kMobileAdd='acMA',kMobileBack='acMB',kMobileEdit='acME',kMobileDelete='acMD' };

// The account's settings. In the touch layout it scrolls: it asks for little
// height and lays its fields out at their full height inside a scroll view.
class AccountForm : public BGroupView {
public:
    AccountForm() : BGroupView("account form",B_VERTICAL,B_USE_DEFAULT_SPACING) {}
    void SetScrolling(bool scrolling) { fScrolling=scrolling; InvalidateLayout(); }
    BSize MinSize() override;
    void DoLayout() override;
private:
    bool fScrolling=false;
};
}
