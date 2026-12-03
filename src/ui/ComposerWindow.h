#pragma once
#include "mail/Store.h"
#include <Messenger.h>
#include <Window.h>
#include <memory>
#include <map>
class BTextControl;
class BMenuField;
class BListView;
class BStringView;
class BFilePanel;
class BMessageRunner;
class BButton;
class BMenuItem;
class BMenuBar;
class BScrollView;
namespace BMobileKit { class MetalBar; class MetalButton; class SegmentedControl; class TitleView; }
namespace mail::ui {
constexpr uint32 kDraftChanged='mdch',kSendQueued='msnd',kComposeActivate='mcac';
class DraftEditor;
class ComposerSession;
class ComposerWindow : public BWindow {
public:
    ComposerWindow(BWindow*,std::shared_ptr<Store>,Draft);
    ~ComposerWindow() override;
    bool QuitRequested() override;
    void MessageReceived(BMessage*) override;
    void MenusBeginning() override;
    void FrameResized(float width,float height) override;
private:
    // The touch layout under air/OS Mobile (ComposerWindowMobile.cpp).
    void SetMobileView(bool mobile);
    void LayoutMobile(bool force=false);
    void SyncMobile();
    bool MobileMessageReceived(BMessage*);
    void Save();
    void Attach(BMessage*);
    void ReceiveAttachment(BMessage*);
    void RefreshFiles();
    void Error(const std::string&);
    std::shared_ptr<Store> fStore;
    Draft fDraft;
    std::unique_ptr<ComposerSession> fSession;
    std::string fPreviewKey;
    BMessenger fOwner;
    BMenuField* fFrom;
    BTextControl *fTo,*fCc,*fBcc,*fSubject;
    DraftEditor* fEditor;
    BListView* fFiles;
    BStringView* fStatus;
    BButton *fPreview,*fRemove,*fInline;
    BMenuItem *fUndoItem,*fRedoItem;
    std::unique_ptr<BFilePanel> fPanel;
    std::unique_ptr<BMessageRunner> fTimer;
    struct PendingDrop { bool inlineImage; bigtime_t started; int64 position; };
    std::map<std::string,PendingDrop> fPendingDrops;
    bool fDirty=false,fCommitted=false;
    uint64 fSavedEditorChanges=0;
    // The desktop's rows, hidden in the touch layout.
    BMenuBar* fMenuBar=nullptr;
    BView *fButtonRow=nullptr,*fFileButtonRow=nullptr,*fStatusRow=nullptr;
    BScrollView *fEditorScroll=nullptr,*fFilesScroll=nullptr;
    BMobileKit::MetalBar *fMobileTop=nullptr,*fMobileBottom=nullptr;
    BMobileKit::TitleView* fMobileTitle=nullptr;
    BMobileKit::MetalButton *fMobileAttach=nullptr,*fMobileMore=nullptr;
    BMobileKit::SegmentedControl* fMobileFormat=nullptr;
    BMessenger fMobileSheet;
    bool fMobile=false,fMobileTablet=false,fMobileBcc=false;
};
}
