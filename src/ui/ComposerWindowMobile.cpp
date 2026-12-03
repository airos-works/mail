// The composer's touch layout under air/OS Mobile, after Mail on the early
// iPhone and iPad: a full-screen sheet with Cancel and Send in its top bar,
// the address fields and the body below, and the attach and formatting tools
// in a bar at the bottom (on a tablet, in the top bar). The fields, editor and
// draft are the desktop composer's own. See docs/mobile.md.
#include "ComposerWindow.h"
#include "ComposerWindowPrivate.h"
#include "DraftEditor.h"
#include "DraftWindow.h"
#include "PreviewTransfer.h"
#include <MobileKit.h>
#include <GroupLayout.h>
#include <ListView.h>
#include <MenuBar.h>
#include <MenuField.h>
#include <ScrollView.h>
#include <StringView.h>
#include <TextControl.h>

using namespace BMobileKit;

namespace mail::ui {
namespace {
void ShowView(BView* view,bool show)
{
    if (!view) return;
    if (show && view->IsHidden(view)) view->Show();
    else if (!show && !view->IsHidden(view)) view->Hide();
}
void ResetSize(BView* view)
{
    view->SetExplicitMinSize(BSize(B_SIZE_UNSET,B_SIZE_UNSET));
    view->SetExplicitMaxSize(BSize(B_SIZE_UNSET,B_SIZE_UNSET));
}
}

void ComposerWindow::SetMobileView(bool mobile)
{
    if (mobile==fMobile) return;
    fMobile=mobile;
    if (fMobileSheet.IsValid()) fMobileSheet.SendMessage(B_QUIT_REQUESTED);
    if (mobile && !fMobileTop) {
        fMobileTop=new MetalBar("mobile compose bar",B_MOBILE_TOP_BAR);
        fMobileTitle=new TitleView("mobile compose title","New Message");
        BLayoutBuilder::Group<>(fMobileTop->GroupLayout())
            .Add(new MetalButton("mobile compose cancel","Cancel",new BMessage(kMobileCancel)))
            .Add(fMobileTitle,1)
            .Add(new MetalButton("mobile compose send","Send",new BMessage(kSend)));
        fMobileBottom=new MetalBar("mobile compose tools",B_MOBILE_BOTTOM_BAR);
        fMobileAttach=new MetalButton("mobile attach","Attach",new BMessage(kAttach),B_ROUNDED_BUTTON,B_GLYPH_ADD);
        fMobileFormat=new SegmentedControl("mobile format",nullptr,true);
        fMobileFormat->AddSegment("B",B_GLYPH_NONE,new BMessage(kBold));
        fMobileFormat->AddSegment("I",B_GLYPH_NONE,new BMessage(kItalic));
        fMobileFormat->AddSegment("U",B_GLYPH_NONE,new BMessage(kUnderline));
        fMobileFormat->SetExplicitMinSize(BSize(TargetSize()*3.6f,B_SIZE_UNSET));
        fMobileMore=new MetalButton("mobile compose more",nullptr,new BMessage(kMobileMore),B_PLAIN_BUTTON,B_GLYPH_MORE);
        BLayoutBuilder::Group<>(fMobileBottom->GroupLayout()).Add(fMobileAttach).AddGlue().Add(fMobileFormat).AddGlue().Add(fMobileMore);
        auto* layout=dynamic_cast<BGroupLayout*>(GetLayout());
        layout->AddView(0,fMobileTop);
        layout->AddView(fMobileBottom);
        // The bars never hold the window wider than the shell's area.
        fMobileTop->SetExplicitMinSize(BSize(TargetSize()*6,B_SIZE_UNSET));
        fMobileBottom->SetExplicitMinSize(BSize(TargetSize()*6,B_SIZE_UNSET));
    }
    if (mobile) {
        for (BView* view:{static_cast<BView*>(fMenuBar),fButtonRow,fFileButtonRow,fStatusRow}) ShowView(view,false);
        ShowView(fMobileTop,true);
        // Touch-sized fields, and an editor that may shrink above the keyboard.
        for (BView* field:{static_cast<BView*>(fFrom),static_cast<BView*>(fTo),static_cast<BView*>(fCc),
                static_cast<BView*>(fBcc),static_cast<BView*>(fSubject)}) {
            field->SetExplicitMinSize(BSize(TargetSize()*4,TargetSize()));
            field->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED,TargetSize()));
        }
        fEditorScroll->SetExplicitMinSize(BSize(TargetSize()*4,TargetSize()*2));
        fFilesScroll->SetExplicitMinSize(BSize(TargetSize()*4,TargetSize()*1.2f));
        fMobileTablet=false;
        LayoutMobile(true);
        // A reply starts in the body, as on the phone.
        if (CurrentFocus()==fTo->TextView() && fTo->Text()[0]) fEditor->MakeFocus();
    } else {
        ShowView(fMobileTop,false); ShowView(fMobileBottom,false);
        for (BView* view:{static_cast<BView*>(fMenuBar),fButtonRow,fFileButtonRow,fStatusRow,
                static_cast<BView*>(fFilesScroll),static_cast<BView*>(fBcc)})
            ShowView(view,true);
        ResetSize(fFrom);
        for (auto* field:{fTo,fCc,fBcc,fSubject}) {
            ResetSize(field); field->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED,B_SIZE_UNSET));
        }
        fEditorScroll->SetExplicitMinSize(BSize(500,240));
        fFilesScroll->SetExplicitMinSize(BSize(150,45));
    }
    SyncMobile();
    InvalidateLayout(true);
}

void ComposerWindow::FrameResized(float width,float height)
{
    BWindow::FrameResized(width,height);
    if (fMobile) LayoutMobile();
}

// A narrow window keeps the tools in a bottom bar; from a 720 px phone up
// they fit in the top bar beside Cancel and Send.
void ComposerWindow::LayoutMobile(bool force)
{
    bool tablet=Bounds().Width()>=TargetSize()*15;
    if (tablet==fMobileTablet && !force) return;
    fMobileTablet=tablet;
    for (BView* view:{static_cast<BView*>(fMobileAttach),static_cast<BView*>(fMobileFormat),static_cast<BView*>(fMobileMore)}) view->RemoveSelf();
    BGroupLayout* bottom=fMobileBottom->GroupLayout();
    while (BLayoutItem* item=bottom->RemoveItem(int32(0))) delete item;
    if (tablet) {
        BGroupLayout* top=fMobileTop->GroupLayout();
        top->AddView(1,fMobileAttach); top->AddView(2,fMobileFormat);
        top->AddView(top->CountItems()-1,fMobileMore);
    } else {
        BLayoutBuilder::Group<>(bottom).Add(fMobileAttach).AddGlue().Add(fMobileFormat).AddGlue().Add(fMobileMore);
    }
    ShowView(fMobileBottom,!tablet);
}

void ComposerWindow::SyncMobile()
{
    if (!fMobile || !fMobileTitle) return;
    std::string subject=fSubject->Text();
    fMobileTitle->SetTitle(subject.empty()?"New Message":subject.c_str());
    // The attachments' list and an empty Bcc field take room only when used.
    ShowView(fFilesScroll,fFiles->CountItems()>0);
    ShowView(fBcc,fMobileBcc || fBcc->Text()[0]);
}

bool ComposerWindow::MobileMessageReceived(BMessage* message)
{
    switch (message->what) {
        case BMobileKit::B_MOBILE_VIEW_CHANGED: SetMobileView(message->GetBool("mobile",false)); return true;
        case kMobileCancel: {
            // As on the phone: delete the draft, or keep it in Drafts.
            auto* sheet=new ActionSheet(this,nullptr);
            sheet->AddAction("Delete Draft",BMessage(kDiscardNow),B_ACTION_DESTRUCTIVE);
            sheet->AddAction("Save Draft",BMessage(B_QUIT_REQUESTED));
            fMobileSheet=BMessenger(sheet); sheet->Open();
            return true;
        }
        case kDiscardNow:
            fStore->removeDraft(fDraft.id,fDraft.revision); fCommitted=true; PostMessage(B_QUIT_REQUESTED);
            return true;
        case kMobileBcc:
            fMobileBcc=true; SyncMobile(); fBcc->MakeFocus();
            return true;
        case kMobileMore: {
            auto* sheet=new ActionSheet(this,nullptr);
            int32 index=fFiles->CurrentSelection();
            if (const auto* file=fEditor->AttachmentAt(index)) {
                bool image=file->mediaType.rfind("image/",0)==0;
                if (image) {
                    sheet->AddAction("Preview Image",BMessage(kPreview));
                    sheet->AddAction(fEditor->IsInline(index)?"Keep as Attachment":"Insert in Message",BMessage(kInline));
                }
                sheet->AddAction(("Remove "+file->name).c_str(),BMessage(kRemove),B_ACTION_DESTRUCTIVE);
            }
            if (fBcc->IsHidden(fBcc)) sheet->AddAction("Add Bcc",BMessage(kMobileBcc));
            sheet->AddAction("Insert Link…",BMessage(kLink));
            sheet->AddAction("Preview Message",BMessage(kPreviewRefresh));
            sheet->AddAction("Saved Versions",BMessage(kDraftReview));
            fMobileSheet=BMessenger(sheet); sheet->Open();
            return true;
        }
    }
    return false;
}
}
