// The accounts window's touch layout under air/OS Mobile, after Settings >
// Mail on the early iPhone and iPad: a table of accounts with Add Account at
// its foot and Edit to delete, and each account's settings on a page of its
// own (beside the table on a tablet) with Save in the bar. The settings form
// and its fields are the desktop window's own. See docs/mobile.md.
#include "AccountWindow.h"
#include "AccountWindowPrivate.h"
#include "Icons.h"
#include <MobileKit.h>
#include <Alert.h>
#include <Button.h>
#include <GroupLayout.h>
#include <ListView.h>
#include <ScrollBar.h>
#include <ScrollView.h>
#include <SpaceLayoutItem.h>
#include <StringView.h>
#include <algorithm>
#include <cmath>

using namespace BMobileKit;

namespace mail::ui {
namespace {
void ShowView(BView* view,bool show)
{
    if (!view) return;
    if (show && view->IsHidden(view)) view->Show();
    else if (!show && !view->IsHidden(view)) view->Hide();
}
}

BSize AccountForm::MinSize()
{
    BSize size=BGroupView::MinSize();
    if (fScrolling) size.height=TargetSize()*2;
    return size;
}

void AccountForm::DoLayout()
{
    BGroupView::DoLayout();
    BScrollBar* bar=ScrollBar(B_VERTICAL);
    if (!fScrolling || !bar) return;
    float content=BGroupView::MinSize().height+1,visible=Bounds().Height()+1;
    bar->SetRange(0,std::max(0.0f,content-visible));
    bar->SetProportion(std::min(1.0f,visible/std::max(1.0f,content)));
    bar->SetSteps(TargetSize()/2,visible);
}

void AccountWindow::SetMobileView(bool mobile)
{
    if (mobile==fMobile) return;
    fMobile=mobile;
    auto* window=dynamic_cast<BGroupLayout*>(GetLayout());
    BButton* buttons[]={fGoogleSignIn,fGoogleRevoke,fProtonSignIn,fProtonCancel,fProtonSignOut,
        fIncoming.choose,fIncoming.fetch,fOutgoing.choose,fOutgoing.fetch};
    if (mobile && !fMobileTop) {
        fMobileTop=new MetalBar("mobile accounts bar",B_MOBILE_TOP_BAR);
        fMobileBack=new MetalButton("mobile accounts back","Accounts",new BMessage(kMobileBack),B_BACK_BUTTON);
        fMobileDone=new MetalButton("mobile accounts done","Done",new BMessage(B_QUIT_REQUESTED));
        fMobileEdit=new MetalButton("mobile accounts edit","Edit",new BMessage(kMobileEdit));
        fMobileTitle=new TitleView("mobile accounts title","Accounts");
        fMobileSave=new MetalButton("mobile accounts save","Save",new BMessage(kSave));
        fMobileSave->SetHighlighted(true);
        BLayoutBuilder::Group<>(fMobileTop->GroupLayout()).Add(fMobileBack).Add(fMobileDone)
            .Add(fMobileTitle,1).Add(fMobileEdit).Add(fMobileSave);
        fMobileTop->SetExplicitMinSize(BSize(TargetSize()*6,B_SIZE_UNSET));
        fMobileList=new TableView("mobile accounts");
        fMobileListScroll=Scroll("mobile accounts scroll",fMobileList);
        fMobileListScroll->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED,B_SIZE_UNLIMITED));
        window->AddView(0,fMobileTop);
        fBody->GroupLayout()->AddView(0,fMobileListScroll,1);
    }
    if (mobile) {
        ShowView(fMobileTop,true); ShowView(fMobileListScroll,true);
        ShowView(fListColumn,false); ShowView(fButtonRow,false);
        window->SetInsets(0,0,0,0); window->SetSpacing(0); fBody->GroupLayout()->SetSpacing(0);
        // The form scrolls, with the password notes at its foot.
        fForm->RemoveSelf(); fForm->ScrollTo(0,0); fForm->SetScrolling(true);
        fForm->GroupLayout()->SetInsets(B_USE_WINDOW_SPACING);
        for (BView* note:{static_cast<BView*>(fNote),static_cast<BView*>(fHint)}) { note->RemoveSelf(); fForm->GroupLayout()->AddView(note); }
        fFormGlue=BSpaceLayoutItem::CreateGlue(); fForm->GroupLayout()->AddItem(fFormGlue);
        fFormScroll=Scroll("account form scroll",fForm);
        fFormScroll->SetExplicitMinSize(BSize(TargetSize()*6,B_SIZE_UNSET));
        fFormScroll->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED,B_SIZE_UNLIMITED));
        fBody->GroupLayout()->AddView(fFormScroll,3);
        for (auto* button:buttons) TouchTarget(button);
        // The server tabs keep their height; the form scrolls instead.
        if (BView* tabs=FindView("servers")) tabs->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED,tabs->MinSize().height));
        fMobileRows.clear();
        // A new person starts on the new account's page.
        fMobileLevel=fAccounts.empty()?1:0;
        fMobileTablet=false;
        SyncMobile();
        LayoutMobile(true);
    } else {
        fMobileList->SetEditing(false);
        ShowView(fMobileTop,false); ShowView(fMobileListScroll,false);
        fForm->RemoveSelf(); fFormScroll->RemoveSelf(); delete fFormScroll; fFormScroll=nullptr;
        fForm->ScrollTo(0,0); fForm->SetScrolling(false); fForm->GroupLayout()->SetInsets(0,0,0,0);
        for (BView* note:{static_cast<BView*>(fNote),static_cast<BView*>(fHint)}) note->RemoveSelf();
        if (fFormGlue) { fForm->GroupLayout()->RemoveItem(fFormGlue); delete fFormGlue; fFormGlue=nullptr; }
        fBody->GroupLayout()->AddView(fForm,3);
        window->AddView(window->IndexOfView(fButtonRow),fNote); window->AddView(window->IndexOfView(fButtonRow),fHint);
        window->SetInsets(B_USE_WINDOW_INSETS,B_USE_WINDOW_INSETS,B_USE_WINDOW_INSETS,B_USE_WINDOW_INSETS);
        window->SetSpacing(B_USE_DEFAULT_SPACING); fBody->GroupLayout()->SetSpacing(B_USE_DEFAULT_SPACING);
        ShowView(fListColumn,true); ShowView(fButtonRow,true);
        if (BView* tabs=FindView("servers")) tabs->SetExplicitMaxSize(BSize(B_SIZE_UNSET,B_SIZE_UNSET));
        for (auto* button:buttons) {
            button->SetExplicitMinSize(BSize(B_SIZE_UNSET,B_SIZE_UNSET)); button->SetExplicitMaxSize(BSize(B_SIZE_UNSET,B_SIZE_UNSET));
        }
    }
    InvalidateLayout(true);
}

void AccountWindow::FrameResized(float width,float height)
{
    BWindow::FrameResized(width,height);
    if (fMobile) LayoutMobile();
}

// A phone shows the accounts or one account; a tablet shows both side by side.
void AccountWindow::LayoutMobile(bool force)
{
    if (!fMobile) return;
    bool tablet=Bounds().Width()>=TargetSize()*17;
    if (tablet!=fMobileTablet || force) {
        fMobileTablet=tablet;
        float width=tablet?std::clamp(std::floor(Bounds().Width()*0.34f),TargetSize()*6,TargetSize()*9):B_SIZE_UNLIMITED;
        fMobileListScroll->SetExplicitMinSize(BSize(TargetSize()*5,B_SIZE_UNSET));
        fMobileListScroll->SetExplicitMaxSize(BSize(width,B_SIZE_UNLIMITED));
    }
    bool account=!tablet && fMobileLevel==1;
    ShowView(fMobileListScroll,tablet || !account);
    ShowView(fFormScroll,tablet || account);
    ShowView(fMobileBack,account && !fAccounts.empty());
    ShowView(fMobileDone,(!account || fAccounts.empty()) && !fMobileList->IsEditing());
    ShowView(fMobileEdit,!account && !fAccounts.empty());
    ShowView(fMobileSave,tablet || account);
    std::string title="Accounts";
    if (account || tablet) title=fEditing.id?(fEditing.name.empty()?"Account":fEditing.name):"New Account";
    fMobileTitle->SetTitle(title.c_str());
    fMobileEdit->SetLabel(fMobileList->IsEditing()?"Done":"Edit");
    fMobileEdit->SetHighlighted(fMobileList->IsEditing());
}

void AccountWindow::SyncMobile()
{
    if (!fMobile) return;
    // The table: each account with its address, then Add Account.
    std::string rows;
    for (const auto& a:fAccounts) rows+=a.name+'\n'+a.email+'\n';
    if (rows!=fMobileRows || fMobileList->CountItems()==0) {
        fMobileRows=rows;
        fMobileList->RemoveRows();
        for (std::size_t i=0;i<fAccounts.size();++i) {
            const auto& a=fAccounts[i];
            auto* open=new BMessage(kMobileOpen); open->AddInt32("account",static_cast<int32>(i));
            auto* row=new TableRow(a.name.c_str(),a.email.c_str(),open);
            if (const auto* icon=MailIcon("account",24)) row->SetIcon(icon);
            row->SetAccessory(B_ROW_CHEVRON);
            auto* remove=new BMessage(kMobileDelete); remove->AddInt32("account",static_cast<int32>(i));
            row->SetDeleteMessage(remove);
            fMobileList->AddItem(row);
        }
        auto* add=new TableRow("Add Account",nullptr,new BMessage(kMobileAdd));
        add->SetGlyph(B_GLYPH_ADD); add->SetAccessory(B_ROW_CHEVRON);
        fMobileList->AddItem(add);
    }
    if (fAccounts.empty()) fMobileList->SetEditing(false);
    LayoutMobile();
}

bool AccountWindow::MobileMessageReceived(BMessage* message)
{
    switch (message->what) {
        case B_MOBILE_VIEW_CHANGED: SetMobileView(message->GetBool("mobile",false)); return true;
        case kMobileOpen: {
            int32 index=message->GetInt32("account",-1);
            if (index<0 || index>=fList->CountItems()) return true;
            fList->Select(index);
            fMobileLevel=1; LayoutMobile();
            return true;
        }
        case kMobileAdd:
            PostMessage(kNew);
            fMobileLevel=1; LayoutMobile();
            return true;
        case kSave: {
            // As in Settings: a saved account goes back to the list. An
            // account made by signing in (Google, Proton) saves itself later.
            if (!fMobile || fGoogleBusy || fProtonStep!=0) return false;
            try {
                Save();
            } catch (const std::exception& error) {
                (new BAlert("Mail accounts",error.what(),"OK",nullptr,nullptr,B_WIDTH_AS_USUAL,B_WARNING_ALERT))->Go();
                return true;
            }
            if (fEditing.id && !fGoogleBusy && fProtonStep==0) {
                ShowToast(this,"Saved");
                if (!fMobileTablet) fMobileLevel=0;
            }
            SyncMobile();
            return true;
        }
        case kMobileBack:
            fMobileLevel=0; LayoutMobile();
            return true;
        case kMobileEdit:
            fMobileList->SetEditing(!fMobileList->IsEditing()); LayoutMobile();
            return true;
        case kMobileDelete: {
            // The desktop's Remove, with its warning, for that account.
            int32 index=message->GetInt32("account",-1);
            if (index<0 || index>=fList->CountItems()) return true;
            fList->Select(index); PostMessage(kRemove);
            return true;
        }
    }
    return false;
}
}
