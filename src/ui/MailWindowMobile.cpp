// The main window's touch layout under air/OS Mobile, after Mail on the early
// iPhone and iPad: Mailboxes, then a mailbox's messages, then a conversation.
// A phone shows one page at a time with a bar at the top and the bottom; a
// tablet shows the mailboxes or messages in a column beside the conversation,
// with bars at the top only. Everything acts on the desktop window's own model:
// the conversation list (fConversations) keeps the selection, and the reader
// moves into the touch layout while it is shown. See docs/mobile.md.
#include "MailWindow.h"
#include "MailWindowPrivate.h"
#include "Emoji.h"
#include "Icons.h"
#include "OutboxWindow.h"
#include "MoveWindow.h"
#include "ReaderView.h"
#include "SnoozeWindow.h"
#include <MobileKit.h>
#include <Bitmap.h>
#include <CardLayout.h>
#include <CardView.h>
#include <GroupLayout.h>
#include <GroupView.h>
#include <LayoutBuilder.h>
#include <ListView.h>
#include <OutlineListView.h>
#include <ScrollBar.h>
#include <ScrollView.h>
#include <Shape.h>
#include <StatusBar.h>
#include <StringView.h>
#include <TextControl.h>
#include <algorithm>
#include <cmath>
#include <ctime>

using namespace BMobileKit;

namespace mail::ui {
namespace {
enum : uint32 {
    kMobileMailbox='mmMB',      // "key": a mailbox's view key
    kMobileAccount='mmAC',      // "account": show an account's folders
    kMobileMailboxBack='mmMK',  // from an account's folders to Mailboxes
    kMobileListBack='mmLK',     // from a mailbox to Mailboxes
    kMobileMessageBack='mmGK',  // from a conversation to its mailbox
    kMobileOpen='mmOP',         // "id": read a conversation
    kMobileDelete='mmDL',       // "id": delete a conversation
    kMobileArchive='mmAR', kMobileFavourite='mmFV', kMobileTrash='mmTR',
    kMobileUndo='mmUN', kMobileCommit='mmCM',
    kMobileEdit='mmED',
    kMobileSearch='mmSR',       // "text"
    kMobileReplySheet='mmRS',
    kMobileMoveSheet='mmMS',
    kMobilePull='mmPL'          // the list was pulled down at its top
};

Timestamp now() { return static_cast<Timestamp>(std::time(nullptr)); }

BMessage* NewMessage(uint32 what) { return new BMessage(what); }

// Drawing for the toolbar symbols the kit lacks, in the kit's manner.
enum class MailGlyph { Builtin, Compose, Trash, Reply };
void DrawMailGlyph(BView* view,MailGlyph glyph,BRect box,rgb_color color)
{
    view->PushState();
    view->SetDrawingMode(B_OP_ALPHA);
    view->SetBlendingMode(B_CONSTANT_ALPHA,B_ALPHA_OVERLAY);
    view->SetHighColor(color);
    view->SetLineMode(B_ROUND_CAP,B_ROUND_JOIN);
    float w=box.Width(),h=box.Height();
    float pen=std::max(1.5f,std::round(w/11));
    view->SetPenSize(pen);
    switch (glyph) {
        case MailGlyph::Compose: {
            // A sheet with a pencil writing across its corner.
            BRect sheet(box.left+pen/2,box.top+h*0.2f,box.left+w*0.78f,box.bottom-pen/2);
            BShape outline;
            outline.MoveTo(BPoint(sheet.left+w*0.42f,sheet.top));
            outline.LineTo(BPoint(sheet.left,sheet.top));
            outline.LineTo(BPoint(sheet.left,sheet.bottom));
            outline.LineTo(BPoint(sheet.right,sheet.bottom));
            outline.LineTo(BPoint(sheet.right,sheet.top+h*0.4f));
            view->MovePenTo(B_ORIGIN); view->StrokeShape(&outline);
            BShape pencil;
            BPoint tip(box.left+w*0.38f,box.top+h*0.66f);
            float along=w*0.62f,thick=w*0.13f;
            BPoint direction(std::sqrt(0.5f),-std::sqrt(0.5f)),normal(std::sqrt(0.5f),std::sqrt(0.5f));
            BPoint base=tip+BPoint(direction.x*w*0.16f,direction.y*w*0.16f);
            BPoint end=tip+BPoint(direction.x*along,direction.y*along);
            pencil.MoveTo(tip);
            pencil.LineTo(base+BPoint(normal.x*thick/2,normal.y*thick/2));
            pencil.LineTo(end+BPoint(normal.x*thick/2,normal.y*thick/2));
            pencil.LineTo(end-BPoint(normal.x*thick/2,normal.y*thick/2));
            pencil.LineTo(base-BPoint(normal.x*thick/2,normal.y*thick/2));
            pencil.Close();
            view->MovePenTo(B_ORIGIN); view->FillShape(&pencil);
            break;
        }
        case MailGlyph::Trash: {
            // A bin with a lid and a handle.
            float lid=box.top+h*0.2f;
            view->StrokeLine(BPoint(box.left+w*0.1f,lid),BPoint(box.right-w*0.1f,lid));
            view->StrokeRect(BRect(box.left+w*0.38f,box.top+h*0.04f,box.right-w*0.38f,lid));
            BShape bin;
            bin.MoveTo(BPoint(box.left+w*0.2f,lid+pen*1.2f));
            bin.LineTo(BPoint(box.left+w*0.27f,box.bottom-pen/2));
            bin.LineTo(BPoint(box.right-w*0.27f,box.bottom-pen/2));
            bin.LineTo(BPoint(box.right-w*0.2f,lid+pen*1.2f));
            view->MovePenTo(B_ORIGIN); view->StrokeShape(&bin);
            view->SetPenSize(std::max(1.0f,pen*0.7f));
            for (float x:{0.4f,0.6f}) view->StrokeLine(BPoint(box.left+w*x,lid+h*0.2f),BPoint(box.left+w*x,box.bottom-h*0.16f));
            break;
        }
        case MailGlyph::Reply: {
            // An arrow curving back to the left.
            BShape head;
            float middle=box.top+h*0.42f;
            head.MoveTo(BPoint(box.left+w*0.05f,middle));
            head.LineTo(BPoint(box.left+w*0.42f,box.top+h*0.1f));
            head.LineTo(BPoint(box.left+w*0.42f,box.top+h*0.74f));
            head.Close();
            view->MovePenTo(B_ORIGIN); view->FillShape(&head);
            BShape tail;
            tail.MoveTo(BPoint(box.left+w*0.4f,middle));
            BPoint curve[3]={BPoint(box.left+w*0.8f,middle),BPoint(box.right-w*0.04f,box.top+h*0.62f),
                BPoint(box.right-w*0.08f,box.bottom-h*0.08f)};
            tail.BezierTo(curve);
            view->SetPenSize(pen*1.6f);
            view->MovePenTo(B_ORIGIN); view->StrokeShape(&tail);
            break;
        }
        case MailGlyph::Builtin: break;
    }
    view->PopState();
}
}

// A glyph cut into a bar: one of the kit's, or one of Mail's own above.
class MailGlyphButton : public MetalButton {
public:
    MailGlyphButton(const char* name,uint32 what,MailGlyph glyph,Glyph builtin=B_GLYPH_NONE)
        :MetalButton(name,nullptr,NewMessage(what),B_PLAIN_BUTTON,builtin),fGlyph(glyph) {}
    void Draw(BRect update) override
    {
        MetalButton::Draw(update);
        if (fGlyph==MailGlyph::Builtin) return;
        const Skin& skin=CurrentSkin();
        BRect plate=VisibleRect(Bounds());
        float size=std::floor(plate.Height()*0.62f);
        float left=std::floor((plate.left+plate.right-size)/2),top=std::floor((plate.top+plate.bottom-size)/2);
        BRect box(left,top,left+size,top+size);
        rgb_color text=skin.controlText; if (!IsEnabled()) text.alpha=90;
        DrawMailGlyph(this,fGlyph,box.OffsetByCopy(0,1),skin.controlEmboss);
        DrawMailGlyph(this,fGlyph,box,text);
    }
private:
    MailGlyph fGlyph;
};

// A line of status text in a bar ("Updated 10:42"), or under a tablet's list.
class BarLabel : public BView {
public:
    explicit BarLabel(const char* name) : BView(name,B_WILL_DRAW|B_FULL_UPDATE_ON_RESIZE) { SetViewColor(B_TRANSPARENT_COLOR); }
    void SetText(const std::string& text) { if (text==fText) return; fText=text; Invalidate(); }
    BSize MinSize() override { return BLayoutUtils::ComposeSize(ExplicitMinSize(),BSize(TargetSize(),std::ceil(be_plain_font->Size()*1.8f))); }
    BSize MaxSize() override { return BLayoutUtils::ComposeSize(ExplicitMaxSize(),BSize(B_SIZE_UNLIMITED,TargetSize())); }
    void Draw(BRect update) override
    {
        const Skin& skin=CurrentSkin();
        FillBarBehind(this,update);
        BFont font(be_plain_font); font.SetSize(std::ceil(be_plain_font->Size()*0.92f)); SetFont(&font);
        bool inBar=false;
        for (BView* parent=Parent();parent;parent=parent->Parent()) if (dynamic_cast<MetalBar*>(parent)) inBar=true;
        rgb_color text=inBar?skin.controlText:ui_color(B_PANEL_TEXT_COLOR);
        rgb_color emboss=inBar?skin.controlEmboss:make_color(0,0,0,0);
        DrawCentered(this,fText.c_str(),Bounds().InsetByCopy(2,0),text,emboss);
    }
private:
    std::string fText;
};

// The conversation's subject and sender above the reader.
class MessageHeader : public BView {
public:
    MessageHeader() : BView("mobile message header",B_WILL_DRAW|B_FULL_UPDATE_ON_RESIZE) {}
    void SetContent(const std::string& subject,const std::string& detail)
    {
        if (subject==fSubject && detail==fDetail) return;
        fSubject=subject; fDetail=detail; Invalidate();
    }
    BSize MinSize() override { return BLayoutUtils::ComposeSize(ExplicitMinSize(),BSize(TargetSize(),std::ceil(be_plain_font->Size()*4.6f))); }
    BSize MaxSize() override { return BLayoutUtils::ComposeSize(ExplicitMaxSize(),BSize(B_SIZE_UNLIMITED,std::ceil(be_plain_font->Size()*4.6f))); }
    void Draw(BRect) override
    {
        BRect bounds=Bounds();
        rgb_color background=ui_color(B_DOCUMENT_BACKGROUND_COLOR),text=ui_color(B_DOCUMENT_TEXT_COLOR);
        SetHighColor(background); FillRect(bounds);
        float size=be_plain_font->Size(),left=bounds.left+size,width=bounds.Width()-2*size;
        BFont subject(be_bold_font); subject.SetSize(std::ceil(size*1.25f));
        font_height heading; subject.GetHeight(&heading);
        BFont detail(be_plain_font); font_height small; detail.GetHeight(&small);
        float block=heading.ascent+heading.descent+size*0.3f+small.ascent+small.descent;
        float y=std::floor((bounds.top+bounds.bottom-block)/2+heading.ascent);
        SetDrawingMode(B_OP_ALPHA); SetLowColor(background);
        SetHighColor(text);
        DrawEmojiText(*this,singleLine(fSubject),subject,BPoint(left,y),width);
        y+=heading.descent+size*0.3f+small.ascent;
        SetHighColor(MixColors(background,text,0.6f));
        DrawEmojiText(*this,singleLine(fDetail),detail,BPoint(left,y),width);
        SetHighColor(MixColors(background,text,0.18f));
        StrokeLine(bounds.LeftBottom(),bounds.RightBottom());
        SetDrawingMode(B_OP_COPY);
    }
private:
    std::string fSubject,fDetail;
};

class MessageRow;
// The touch list of conversations: a finger swiped sideways across a row
// offers to delete it, and pulling the top of the list down checks for mail.
class MessageTable : public TableView {
public:
    MessageTable() : TableView("mobile conversations") {}
    // The tablet keeps the conversation being read marked in the list.
    void SetCurrent(Id id) { if (id==fCurrent) return; fCurrent=id; Invalidate(); }
    Id Current() const { return fCurrent; }
    void MessageReceived(BMessage* message) override
    {
        float x=0,y=0;
        if (message->what==B_MOUSE_WHEEL_CHANGED && message->FindFloat("be:wheel_pixel_delta_x",&x)==B_OK
            && message->FindFloat("be:wheel_pixel_delta_y",&y)==B_OK) {
            int32 phase=message->GetInt32("be:wheel_phase",Detail::kWheelPhaseNone);
            bool ended=phase==Detail::kWheelPhaseEnded || phase==Detail::kWheelPhaseNone;
            if (phase==Detail::kWheelPhaseBegan) Reset();
            // Leave horizontal gestures and their stable row identity to the kit.
            if (std::fabs(y)>std::fabs(x) && Bounds().top<=0 && y<0) {
                fPull-=y;
                if (!fPulled && fPull>TargetSize()*2) { fPulled=true; Window()->PostMessage(kMobilePull); }
            } else if (y>0) fPull=0;
            if (ended) Reset();
        }
        TableView::MessageReceived(message);
    }
private:
    void Reset() { fPull=0; fPulled=false; }
    Id fCurrent=0;
    bool fPulled=false;
    float fPull=0;
};

// A conversation in the touch list, after the iPhone's: an unread dot, the
// sender and date, the subject and two lines of the message.
class MessageRow : public TableRow {
public:
    MessageRow(const Conversation& value,const std::string& folder) : TableRow("",nullptr,nullptr),conversation(value)
    {
        auto* open=new BMessage(kMobileOpen); open->AddInt64("id",conversation.id); SetMessage(open);
        auto action=[&](uint32 what) {
            auto* message=new BMessage(what);
            message->AddInt64("id",conversation.id);
            return message;
        };
        // Drafts and permanent deletion retain their confirmation flow.
        if (conversation.id<=0 || folder=="trash") {
            SetDeleteMessage(action(kMobileDelete));
            return;
        }
        SetDeleteMessage(action(kMobileTrash));
        SetSwipeToDismiss(true);
        if (folder!="archive") AddArchiveAction("Archive",action(kMobileArchive));
        AddFavouriteAction(conversation.starred?"Unstar":"Star",action(kMobileFavourite));
    }
    void Update(BView* owner,const BFont* font) override
    {
        TableRow::Update(owner,font);
        font_height height; be_plain_font->GetHeight(&height);
        float line=std::ceil(height.ascent+height.descent+height.leading);
        SetHeight(std::max(TargetSize(),std::ceil(line*4+be_plain_font->Size()*1.4f)));
    }
    void DrawItem(BView* owner,BRect frame,bool complete) override
    {
        // The kit draws the row's background, highlight, separator and the
        // editing controls; the text is Mail's own.
        TableRow::DrawItem(owner,frame,complete);
        auto* table=dynamic_cast<MessageTable*>(owner);
        const Skin& skin=CurrentSkin();
        float size=be_plain_font->Size();
        rgb_color background=ui_color(B_LIST_BACKGROUND_COLOR),text=ui_color(B_LIST_ITEM_TEXT_COLOR);
        bool selected=IsSelected();
        int32 index=table?table->IndexOf(this):-1;
        bool editing=table && table->IsEditing() && DeleteMessage();
        bool confirming=table && table->ConfirmingRow()==index;
        owner->PushState();
        if (!selected && !confirming && table && table->Current()==conversation.id) {
            // The conversation on show beside the list.
            BRect fill=frame; fill.bottom-=1;
            owner->SetHighColor(MixColors(background,skin.fillBottom,0.16f)); owner->FillRect(fill);
        }
        if (selected) text=make_color(255,255,255);
        rgb_color muted=selected?text:MixColors(background,text,0.55f);
        float left=frame.left+size*1.9f,right=frame.right-size;
        if (editing) left=table->MinusRect(frame).right+size*0.8f;
        if (confirming) {
            // The kit draws all swipe buttons. Leave room for the innermost.
            int32 count=CountSwipeActions();
            BRect button=count?table->SwipeActionRect(frame,this,count-1):table->DeleteButtonRect(frame);
            if (Detail::IsRightToLeft()) left=button.right+size*0.5f;
            else right=button.left-size*0.5f;
            if (right-left<size*4) { owner->PopState(); return; }
        }
        font_height height; be_plain_font->GetHeight(&height);
        float line=std::ceil(height.ascent+height.descent+height.leading);
        float y=frame.top+size*0.7f+height.ascent;
        bool unread=conversation.unread>0;
        owner->SetDrawingMode(B_OP_ALPHA);
        if (unread && !editing) {
            // The blue dot of an unread message.
            float radius=std::max(3.0f,std::round(size*0.36f));
            BPoint centre(frame.left+size*0.95f,y-height.ascent*0.4f);
            BRect dot(centre.x-radius,centre.y-radius,centre.x+radius,centre.y+radius);
            if (selected) { owner->SetHighColor(text); owner->FillEllipse(dot); }
            else FillGradient(owner,dot,make_color(110,170,250),make_color(30,100,220),radius);
        }
        BFont bold(be_bold_font); bold.SetSize(std::ceil(size*1.08f));
        BFont plain(be_plain_font);
        BFont small(be_plain_font); small.SetSize(std::ceil(size*0.92f));
        if (!confirming) {
            auto when=shortDate(conversation.latest);
            float whenWidth=small.StringWidth(when.c_str());
            owner->SetFont(&small);
            owner->SetHighColor(selected?text:skin.fillBottom);
            owner->DrawString(when.c_str(),BPoint(right-whenWidth,y));
            float markers=right-whenWidth-size*0.5f;
            auto marker=[&](const char* name) {
                if (auto* icon=MailIcon(name)) {
                    markers-=icon->Bounds().Width()+1;
                    owner->DrawBitmap(icon,BPoint(markers,y-height.ascent));
                    markers-=size*0.3f;
                }
            };
            if (conversation.starred) marker("star");
            if (conversation.attachments) marker("attachment");
            senderRight=markers-size*0.4f;
        } else senderRight=right;
        std::string sender=conversation.id<0?"Draft":senderName(conversation.sender);
        if (conversation.count>1) sender+=" ("+std::to_string(conversation.count)+")";
        owner->SetHighColor(conversation.id<0 && !selected?ui_color(B_FAILURE_COLOR):text);
        DrawEmojiText(*owner,singleLine(sender),bold,BPoint(left,y),std::max(0.0f,senderRight-left));
        y+=line;
        owner->SetHighColor(text);
        DrawEmojiText(*owner,singleLine(conversation.subject.empty()?"(No subject)":conversation.subject),
            plain,BPoint(left,y),std::max(0.0f,right-left));
        // Two lines of the message, broken between words.
        owner->SetHighColor(muted);
        std::string preview=singleLine(conversation.preview);
        float width=std::max(0.0f,right-left);
        std::size_t cut=preview.size();
        if (plain.StringWidth(preview.c_str())>width) {
            std::size_t fit=0;
            for (std::size_t space=preview.find(' ');space!=std::string::npos;space=preview.find(' ',space+1)) {
                if (plain.StringWidth(preview.substr(0,space).c_str())>width) break;
                fit=space;
            }
            cut=fit?fit:preview.size();
        }
        y+=line;
        DrawEmojiText(*owner,preview.substr(0,cut),plain,BPoint(left,y),width);
        if (cut<preview.size()) {
            y+=line;
            std::size_t next=preview.find_first_not_of(' ',cut);
            if (next!=std::string::npos) DrawEmojiText(*owner,preview.substr(next),plain,BPoint(left,y),width);
        }
        owner->PopState();
    }
    Conversation conversation;
private:
    float senderRight=0;
};

// A mailbox with its unread count in a grey lozenge, as on the iPhone.
class MailboxRow : public TableRow {
public:
    MailboxRow(const char* title,BMessage* message,std::size_t count) : TableRow(title,nullptr,message),fCount(count) {}
    void DrawItem(BView* owner,BRect frame,bool complete) override
    {
        TableRow::DrawItem(owner,frame,complete);
        if (!fCount || IsHeader()) return;
        float size=be_plain_font->Size();
        BFont bold(be_bold_font); bold.SetSize(std::ceil(size*0.95f));
        auto count=std::to_string(fCount);
        float width=std::max(size*2.2f,bold.StringWidth(count.c_str())+size*1.2f),height=std::ceil(size*1.7f);
        float right=frame.right-size*(Accessory()==B_ROW_CHEVRON?2.8f:1.0f);
        BRect lozenge(right-width,std::floor((frame.top+frame.bottom-height)/2),right,std::floor((frame.top+frame.bottom+height)/2));
        owner->PushState();
        owner->SetDrawingMode(B_OP_ALPHA);
        rgb_color background=ui_color(B_LIST_BACKGROUND_COLOR),text=ui_color(B_LIST_ITEM_TEXT_COLOR);
        owner->SetHighColor(IsSelected()?make_color(255,255,255):MixColors(background,text,0.45f));
        owner->FillRoundRect(lozenge,height/2,height/2);
        owner->SetFont(&bold);
        DrawCentered(owner,count.c_str(),lozenge,IsSelected()?make_color(40,100,210):make_color(255,255,255),make_color(0,0,0,0));
        owner->PopState();
    }
private:
    std::size_t fCount;
};

namespace {
TableRow* Header(const char* title) { auto* row=new TableRow(title); row->SetHeader(true); return row; }
BView* Glue() { auto* view=new BView("glue",0); view->SetExplicitMinSize(BSize(0,0)); view->SetViewColor(B_TRANSPARENT_COLOR); return view; }
void ShowView(BView* view,bool show)
{
    if (!view) return;
    if (show && view->IsHidden(view)) view->Show();
    else if (!show && !view->IsHidden(view)) view->Hide();
}
}

void MailWindow::BuildMobile()
{
    auto& ui=*fMobileUI;
    float target=TargetSize();
    // Mailboxes: the unified inboxes and views, then the accounts.
    ui.mailboxTop=new MetalBar("mobile mailboxes bar",B_MOBILE_TOP_BAR);
    ui.mailboxBack=new MetalButton("mobile mailboxes back","Mailboxes",NewMessage(kMobileMailboxBack),B_BACK_BUTTON);
    ui.accounts=new MetalButton("mobile accounts","Accounts",NewMessage(kAccounts));
    ui.mailboxTitle=new TitleView("mobile mailboxes title","Mailboxes");
    ui.mailboxCompose=new MailGlyphButton("mobile mailboxes compose",kCompose,MailGlyph::Compose);
    BLayoutBuilder::Group<>(ui.mailboxTop->GroupLayout()).Add(ui.mailboxBack).Add(ui.mailboxTitle,1);
    ui.mailboxes=new TableView("mobile mailboxes");
    ui.mailboxBottom=new MetalBar("mobile mailboxes bottom",B_MOBILE_BOTTOM_BAR);
    ui.mailboxStatus=new BarLabel("mobile mailboxes status");
    BLayoutBuilder::Group<>(ui.mailboxBottom->GroupLayout()).Add(ui.accounts).Add(ui.mailboxStatus,1).Add(ui.mailboxCompose);
    ui.mailboxPage=new BGroupView("mobile mailboxes page",B_VERTICAL,0);
    BLayoutBuilder::Group<>(ui.mailboxPage).Add(ui.mailboxTop).Add(Scroll("mobile mailboxes scroll",ui.mailboxes),1).Add(ui.mailboxBottom);

    // A mailbox's conversations, with a search field above them.
    ui.listTop=new MetalBar("mobile list bar",B_MOBILE_TOP_BAR);
    ui.listBack=new MetalButton("mobile list back","Mailboxes",NewMessage(kMobileListBack),B_BACK_BUTTON);
    ui.listTitle=new TitleView("mobile list title","Inbox");
    ui.edit=new MetalButton("mobile edit","Edit",NewMessage(kMobileEdit));
    BLayoutBuilder::Group<>(ui.listTop->GroupLayout()).Add(ui.listBack).Add(ui.listTitle,1).Add(ui.edit);
    ui.searchBar=new MetalBar("mobile search bar",B_MOBILE_TOP_BAR);
    ui.search=new SearchField("mobile search","Search",NewMessage(kMobileSearch));
    ui.searchBar->GroupLayout()->AddView(ui.search);
    ui.list=new MessageTable();
    ui.listBottom=new MetalBar("mobile list bottom",B_MOBILE_BOTTOM_BAR);
    ui.listRefresh=new MailGlyphButton("mobile refresh",kCheckMail,MailGlyph::Builtin,B_GLYPH_RELOAD);
    ui.listStatus=new BarLabel("mobile list status");
    ui.listCompose=new MailGlyphButton("mobile list compose",kCompose,MailGlyph::Compose);
    BLayoutBuilder::Group<>(ui.listBottom->GroupLayout()).Add(ui.listRefresh).Add(ui.listStatus,1).Add(ui.listCompose);
    auto* tabletStatus=new BarLabel("mobile tablet status"); ui.tabletStatus=tabletStatus;
    ui.listPage=new BGroupView("mobile list page",B_VERTICAL,0);
    BLayoutBuilder::Group<>(ui.listPage).Add(ui.listTop).Add(ui.searchBar).Add(Scroll("mobile list scroll",ui.list),1)
        .Add(ui.tabletStatus).Add(ui.listBottom);

    auto* left=new BCardView("mobile left"); ui.left=left;
    ui.leftCards=left->CardLayout();
    ui.leftCards->AddView(ui.mailboxPage); ui.leftCards->AddView(ui.listPage);

    // A conversation: its subject and sender, the reader, its attachments.
    ui.messageTop=new MetalBar("mobile message bar",B_MOBILE_TOP_BAR);
    ui.messageBack=new MetalButton("mobile message back","Inbox",NewMessage(kMobileMessageBack),B_BACK_BUTTON);
    ui.messageTitle=new TitleView("mobile message title","");
    ui.tabletRefresh=new MailGlyphButton("mobile tablet refresh",kCheckMail,MailGlyph::Builtin,B_GLYPH_RELOAD);
    ui.tabletMove=new MailGlyphButton("mobile tablet move",kMobileMoveSheet,MailGlyph::Builtin,B_GLYPH_FOLDER);
    ui.tabletTrash=new MailGlyphButton("mobile tablet trash",kTrash,MailGlyph::Trash);
    ui.tabletReply=new MailGlyphButton("mobile tablet reply",kMobileReplySheet,MailGlyph::Reply);
    ui.tabletCompose=new MailGlyphButton("mobile tablet compose",kCompose,MailGlyph::Compose);
    BLayoutBuilder::Group<>(ui.messageTop->GroupLayout()).Add(ui.messageBack).Add(ui.tabletRefresh).Add(ui.messageTitle,1)
        .Add(ui.tabletMove).Add(ui.tabletTrash).Add(ui.tabletReply).Add(ui.tabletCompose);
    ui.header=new MessageHeader();
    ui.messageBottom=new MetalBar("mobile message bottom",B_MOBILE_BOTTOM_BAR);
    ui.move=new MailGlyphButton("mobile move",kMobileMoveSheet,MailGlyph::Builtin,B_GLYPH_FOLDER);
    ui.trash=new MailGlyphButton("mobile trash",kTrash,MailGlyph::Trash);
    ui.reply=new MailGlyphButton("mobile reply",kMobileReplySheet,MailGlyph::Reply);
    ui.compose=new MailGlyphButton("mobile compose",kCompose,MailGlyph::Compose);
    auto* refresh=new MailGlyphButton("mobile message refresh",kCheckMail,MailGlyph::Builtin,B_GLYPH_RELOAD);
    BLayoutBuilder::Group<>(ui.messageBottom->GroupLayout()).Add(refresh).Add(Glue(),1).Add(ui.move).Add(Glue(),1)
        .Add(ui.trash).Add(Glue(),1).Add(ui.reply).Add(Glue(),1).Add(ui.compose);
    ui.messagePage=new BGroupView("mobile message page",B_VERTICAL,0);
    BLayoutBuilder::Group<>(ui.messagePage).Add(ui.messageTop).Add(ui.header).Add(ui.messageBottom);

    ui.divider=new BView("mobile divider",B_WILL_DRAW);
    ui.divider->SetViewUIColor(B_PANEL_BACKGROUND_COLOR,B_DARKEN_3_TINT);
    ui.divider->SetExplicitMinSize(BSize(0,0)); ui.divider->SetExplicitMaxSize(BSize(0,B_SIZE_UNLIMITED));
    ui.root=new BGroupView("mobile mail",B_HORIZONTAL,0);
    BLayoutBuilder::Group<>(ui.root).Add(ui.left,1).Add(ui.divider).Add(ui.messagePage,2);
    // The bars never hold the window wider than the shell's area.
    for (BView* view:{static_cast<BView*>(ui.left),static_cast<BView*>(ui.messagePage)})
        view->SetExplicitMinSize(BSize(target*5,B_SIZE_UNSET));
    GetLayout()->AddView(ui.root);
    ui.built=true;
}

void MailWindow::SetMobileView(bool mobile)
{
    if (mobile==fMobile) return;
    if (!fMobileUI) fMobileUI=std::make_unique<MobileUI>();
    auto& ui=*fMobileUI;
    fMobile=mobile;
    if (mobile) {
        fDesktopFrame=Frame();
        if (!ui.built) BuildMobile();
        // The reader and its attachments move into the conversation page, so
        // the engine's page and its scroll position stay as they are.
        ui.readerLayout=dynamic_cast<BGroupLayout*>(fReader->Parent()->GetLayout());
        ui.readerIndex=ui.readerLayout?ui.readerLayout->IndexOfView(fReader):-1;
        ui.attachmentIndex=ui.readerLayout?ui.readerLayout->IndexOfView(fAttachmentBox):-1;
        if (ui.readerLayout && ui.readerIndex>=0 && ui.attachmentIndex>=0) {
            fAttachmentBox->RemoveSelf(); fReader->RemoveSelf();
            auto* page=ui.messagePage->GroupLayout();
            page->AddView(page->IndexOfView(ui.header)+1,fReader,1);
            page->AddView(page->IndexOfView(fReader)+1,fAttachmentBox,0);
        }
        // Attachments: touch-sized buttons, and no talk of dragging.
        if (auto* title=dynamic_cast<BStringView*>(FindView("attachment title"))) title->SetText("Attachments");
        for (auto* button:{fAttachmentPreview,fAttachmentSave}) TouchTarget(button);
        ShowView(fDesktop,false);
        ShowView(ui.root,true);
        ui.account=0;
        ui.search->SetText(fSearch->Text());
        RefreshMobileMailboxes(); RefreshMobileList();
        // Open where the desktop was: the conversation being read, or its mailbox.
        bool reading=fConversations->CurrentSelection()>=0;
        ui.level=reading?2:1;
        LayoutMobile(true);
    } else {
        if (ui.sheet.IsValid()) ui.sheet.SendMessage(B_QUIT_REQUESTED);
        ShowView(ui.root,false);
        if (ui.readerLayout && ui.readerIndex>=0) {
            fAttachmentBox->RemoveSelf(); fReader->RemoveSelf();
            ui.readerLayout->AddView(ui.readerIndex,fReader,1);
            ui.readerLayout->AddView(ui.attachmentIndex,fAttachmentBox,1);
            ui.readerLayout=nullptr;
        }
        if (auto* title=dynamic_cast<BStringView*>(FindView("attachment title"))) title->SetText("Attachments — drag to Tracker to save a copy");
        for (auto* button:{fAttachmentPreview,fAttachmentSave}) {
            button->SetExplicitMinSize(BSize(B_SIZE_UNSET,B_SIZE_UNSET)); button->SetExplicitMaxSize(BSize(B_SIZE_UNSET,B_SIZE_UNSET));
        }
        ShowView(fDesktop,true);
        if (fConversations->CurrentSelection()>=0) fConversations->ScrollToSelection();
    }
    InvalidateLayout(true);
}

void MailWindow::FrameResized(float width,float height)
{
    BWindow::FrameResized(width,height);
    if (fMobile) LayoutMobile();
}

// A phone or a tablet, from the window's width rather than the screen's.
void MailWindow::LayoutMobile(bool force)
{
    auto& ui=*fMobileUI;
    // Two readable columns need a little more than the kit's usual phone
    // width (15 targets): a 720 pixel phone stays a phone.
    bool tablet=Bounds().Width()>=TargetSize()*17;
    if (tablet==ui.tablet && !force) { ShowMobileLevel(ui.level); return; }
    ui.tablet=tablet;
    if (tablet) {
        // About a third of the width; never so wide it holds the window
        // wider than the shell's area.
        float width=std::clamp(std::floor(Bounds().Width()*0.36f),TargetSize()*7,TargetSize()*10);
        ui.left->SetExplicitMinSize(BSize(TargetSize()*5,B_SIZE_UNSET));
        ui.left->SetExplicitMaxSize(BSize(width,B_SIZE_UNLIMITED));
    } else {
        ui.left->SetExplicitMinSize(BSize(TargetSize()*5,B_SIZE_UNSET));
        ui.left->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED,B_SIZE_UNLIMITED));
    }
    // A tablet has bars at the top only: its message bar carries the tools.
    for (BView* view:{static_cast<BView*>(ui.tabletRefresh),static_cast<BView*>(ui.tabletMove),static_cast<BView*>(ui.tabletTrash),
            static_cast<BView*>(ui.tabletReply),static_cast<BView*>(ui.tabletCompose),ui.tabletStatus,static_cast<BView*>(ui.divider)})
        ShowView(view,tablet);
    for (BView* view:{static_cast<BView*>(ui.mailboxBottom),static_cast<BView*>(ui.listBottom),static_cast<BView*>(ui.messageBottom),
            static_cast<BView*>(ui.messageBack)})
        ShowView(view,!tablet);
    // Accounts move to the top bar when there is no bottom bar.
    ui.accounts->RemoveSelf();
    if (tablet) ui.mailboxTop->GroupLayout()->AddView(ui.accounts);
    else ui.mailboxBottom->GroupLayout()->AddView(0,ui.accounts);
    ShowMobileLevel(ui.level);
}

void MailWindow::ShowMobileLevel(int level)
{
    auto& ui=*fMobileUI;
    if (level==2 && fConversations->CurrentSelection()<0) level=1;
    if (level<0) level=0;
    ui.level=level;
    if (level<2) ui.list->ClearSwipe();
    ui.leftCards->SetVisibleItem(level==0?int32(0):int32(1));
    if (ui.tablet) {
        ShowView(ui.left,true); ShowView(ui.messagePage,true);
    } else {
        ShowView(ui.left,level<2); ShowView(ui.messagePage,level==2);
    }
    if (level==1 && !ui.tablet) ui.list->MakeFocus(false);
    SyncMobile();
}

void MailWindow::RefreshMobileMailboxes()
{
    if (!fMobileUI || !fMobileUI->built) return;
    auto& ui=*fMobileUI;
    float scroll=0; if (auto* bar=ui.mailboxes->ScrollBar(B_VERTICAL)) scroll=bar->Value();
    ui.mailboxes->RemoveRows();
    std::string current=fViewName;
    auto row=[&](const MailboxItem* item,const std::string& title) {
        auto* message=new BMessage(kMobileMailbox); message->AddString("key",fViewKeys[item->View()].c_str());
        auto* result=new MailboxRow(title.c_str(),message,item->Count());
        if (const auto* icon=item->Icon()?MailIcon(item->Icon(),24):nullptr) result->SetIcon(icon);
        result->SetAccessory(B_ROW_CHEVRON);
        ui.mailboxes->AddItem(result);
    };
    // The sidebar's outline, flattened: sections become headers, and an
    // account's folders get a page of their own.
    std::vector<MailboxItem*> items;
    for (int32 i=0;i<fSidebar->FullListCountItems();++i) items.push_back(static_cast<MailboxItem*>(fSidebar->FullListItemAt(i)));
    if (ui.account) {
        bool found=false;
        for (std::size_t i=0;i<items.size();++i) {
            auto* item=items[i];
            if (item->View()<0 || fViewKeys[item->View()]!="account:"+std::to_string(ui.account)) continue;
            found=true;
            ui.mailboxTitle->SetTitle(item->Text());
            row(item,"Inbox");
            for (std::size_t j=i+1;j<items.size() && items[j]->OutlineLevel()>item->OutlineLevel();++j) row(items[j],items[j]->Text());
            break;
        }
        if (!found) ui.account=0; else { ShowView(ui.mailboxBack,true); }
    }
    if (!ui.account) {
        ui.mailboxTitle->SetTitle("Mailboxes");
        ShowView(ui.mailboxBack,false);
        // Inboxes first: all of them, then each account's.
        ui.mailboxes->AddItem(Header("Inboxes"));
        std::vector<std::pair<const MailboxItem*,Id>> accounts;
        for (auto* item:items) {
            if (item->Header() || item->View()<0) continue;
            const auto& key=fViewKeys[item->View()];
            if (key.rfind("account:",0)==0) accounts.push_back({item,std::stoll(key.substr(8))});
        }
        for (auto* item:items) if (item->View()>=0 && fViewKeys[item->View()]=="builtin:All inboxes") row(item,"All Inboxes");
        for (const auto& [item,id]:accounts) row(item,item->Text());
        ui.mailboxes->AddItem(Header("Mailboxes"));
        for (auto* item:items)
            if (item->OutlineLevel()==0 && !item->Header() && item->View()>=0 && fViewKeys[item->View()]!="builtin:All inboxes") row(item,item->Text());
        if (!accounts.empty()) {
            ui.mailboxes->AddItem(Header("Accounts"));
            for (const auto& [item,id]:accounts) {
                auto* message=new BMessage(kMobileAccount); message->AddInt64("account",id);
                std::string detail;
                for (const auto& a:fStore->accounts()) if (a.id==id) detail=a.email;
                auto* result=new TableRow(item->Text(),detail.c_str(),message);
                if (const auto* icon=item->Icon()?MailIcon(item->Icon(),24):nullptr) result->SetIcon(icon);
                result->SetAccessory(B_ROW_CHEVRON);
                ui.mailboxes->AddItem(result);
            }
        }
        // Smart folders and tags keep their sections.
        const char* section=nullptr;
        for (auto* item:items) {
            if (item->Header()) { section=item->Text(); continue; }
            if (!section || strcmp(section,"ACCOUNTS")==0 || item->View()<0) continue;
            if (section) { std::string title=section; std::transform(title.begin()+1,title.end(),title.begin()+1,::tolower);
                ui.mailboxes->AddItem(Header(title.c_str())); section=""; }
            row(item,item->Text());
        }
        // Work that needs the person: unsent mail, reminders, folder moves.
        auto summary=fStore->outboxSummary(); auto copies=fStore->sentCopies();
        auto moves=fStore->moveReviews(); auto reminders=fStore->reminders(now());
        if (summary.total() || !copies.empty() || !moves.empty() || !reminders.empty()) {
            ui.mailboxes->AddItem(Header("Waiting"));
            if (summary.total() || !copies.empty()) {
                std::string detail=std::to_string(summary.total())+" to send";
                if (summary.attention()) detail+=" · "+std::to_string(summary.attention())+" need attention";
                if (!copies.empty()) detail+=" · "+std::to_string(copies.size())+" Sent copies";
                auto* outbox=new TableRow("Outbox",detail.c_str(),new BMessage(kOutbox));
                if (const auto* icon=MailIcon("send",24)) outbox->SetIcon(icon);
                outbox->SetAccessory(B_ROW_CHEVRON); ui.mailboxes->AddItem(outbox);
            }
            if (!reminders.empty()) {
                auto* row=new TableRow("Reminders",(std::to_string(reminders.size())+" due").c_str(),new BMessage(kReminders));
                if (const auto* icon=MailIcon("snooze",24)) row->SetIcon(icon);
                row->SetAccessory(B_ROW_CHEVRON); ui.mailboxes->AddItem(row);
            }
            if (!moves.empty()) {
                auto* row=new TableRow("Folder moves",(std::to_string(moves.size())+" to review").c_str(),new BMessage(kFolderMoves));
                if (const auto* icon=MailIcon("folder",24)) row->SetIcon(icon);
                row->SetAccessory(B_ROW_CHEVRON); ui.mailboxes->AddItem(row);
            }
        }
    }
    if (auto* bar=ui.mailboxes->ScrollBar(B_VERTICAL)) bar->SetValue(scroll);
    (void)current;
}

void MailWindow::RefreshMobileList()
{
    if (!fMobileUI || !fMobileUI->built) return;
    auto& ui=*fMobileUI;
    float scroll=0; if (auto* bar=ui.list->ScrollBar(B_VERTICAL)) scroll=bar->Value();
    ui.list->ClearSwipe();
    ui.list->RemoveRows();
    for (int32 i=0;i<fConversations->CountItems();++i) {
        const auto& conversation=static_cast<ConversationItem*>(fConversations->ItemAt(i))->conversation;
        if (!ui.pending.count(conversation.id)) ui.list->AddItem(new MessageRow(conversation,fQuery.folder));
    }
    ui.list->SetEmptyText(!fQuery.text.empty()?"No Matches":fStore->accounts().size()<2?"No Mail · Tap Accounts to add one":"No Mail");
    if (auto* bar=ui.list->ScrollBar(B_VERTICAL)) bar->SetValue(scroll);
    std::string title;
    if (auto* item=dynamic_cast<MailboxItem*>(fSidebar->ItemAt(fSidebar->CurrentSelection()))) title=item->Text();
    if (fViewName=="builtin:All inboxes") title="All Inboxes";
    else if (fViewName.rfind("account:",0)==0) title="Inbox";
    std::size_t unread=0;
    for (int32 i=0;i<fConversations->CountItems();++i) unread+=static_cast<ConversationItem*>(fConversations->ItemAt(i))->conversation.unread>0;
    ui.listTitle->SetTitle((unread?title+" ("+std::to_string(unread)+")":title).c_str());
    ui.messageBack->SetLabel(title.c_str());
    // Back from a mailbox goes to the page it was chosen on.
    std::string back="Mailboxes";
    if (ui.account) for (const auto& a:fStore->accounts()) if (a.id==ui.account) back=a.name;
    ui.listBack->SetLabel(back.c_str());
}

// Brings the touch layout's status, header and buttons up to date with the
// desktop window's state. Cheap: called after each message the window handles.
void MailWindow::SyncMobile()
{
    if (!fMobile || !fMobileUI || !fMobileUI->built) return;
    auto& ui=*fMobileUI;
    // Status: the check in progress, otherwise the desktop's status line.
    std::string status=fStatus->Text();
    float progress=-1;
    if (fSyncing && !fProgress->IsHidden()) {
        status="Checking for mail…";
        if (fProgress->MaxValue()>0) progress=std::max(0.02f,fProgress->CurrentValue()/fProgress->MaxValue());
    } else if (fSending) status="Sending…";
    else if (status.rfind("Checked at ",0)==0) status="Updated "+status.substr(11,5);
    else if (status.find("File → Accounts")!=std::string::npos || status.find("File → Import")!=std::string::npos)
        status="Tap Accounts to add an account.";
    ui.mailboxStatus->SetText(status); ui.listStatus->SetText(status);
    static_cast<BarLabel*>(ui.tabletStatus)->SetText(status);
    if (!fSyncing) progress=-1;
    ui.listTop->SetProgress(progress); ui.mailboxTop->SetProgress(progress);
    for (auto* button:{ui.listRefresh,ui.tabletRefresh}) button->SetHighlighted(fSyncing);
    // The conversation on show.
    auto* item=static_cast<ConversationItem*>(fConversations->ItemAt(fConversations->CurrentSelection()));
    int32 count=0; for (int32 i=0;fConversations->CurrentSelection(i)>=0;++i) ++count;
    bool received=item && item->conversation.id>0 && count==1;
    if (item && count==1) {
        const auto& c=item->conversation;
        std::string detail=c.id<0?"Draft":senderName(c.sender);
        if (c.latest) detail+="  ·  "+shortDate(c.latest);
        if (c.count>1) detail+="  ·  "+std::to_string(c.count)+" messages";
        ui.header->SetContent(c.subject.empty()?"(No subject)":c.subject,detail);
        int32 index=fConversations->CurrentSelection();
        ui.messageTitle->SetTitle(ui.tablet?"":(std::to_string(index+1)+" of "+std::to_string(fConversations->CountItems())).c_str());
        ui.list->SetCurrent(ui.tablet?c.id:0);
    } else {
        ui.header->SetContent(count>1?std::to_string(count)+" conversations":"No Message Selected","");
        ui.messageTitle->SetTitle("");
        ui.list->SetCurrent(0);
        if (!ui.tablet && ui.level==2) { ui.level=1; ShowMobileLevel(1); return; }
    }
    for (auto* button:{ui.move,ui.trash,ui.reply,ui.tabletMove,ui.tabletTrash,ui.tabletReply}) button->SetEnabled(received);
    ui.edit->SetLabel(ui.list->IsEditing()?"Done":"Edit");
    ui.edit->SetHighlighted(ui.list->IsEditing());
}

void MailWindow::SelectMobileConversation(Id id)
{
    for (int32 i=0;i<fConversations->CountItems();++i) if (static_cast<ConversationItem*>(fConversations->ItemAt(i))->conversation.id==id) {
        if (fConversations->CurrentSelection()!=i || fConversations->CurrentSelection(1)>=0) fConversations->Select(i);
        fConversations->ScrollToSelection();
        ShowConversation();
        return;
    }
}

void MailWindow::OpenMobileSheet(uint32 what)
{
    auto* item=static_cast<ConversationItem*>(fConversations->ItemAt(fConversations->CurrentSelection()));
    if (!item || item->conversation.id<=0) return;
    auto* sheet=new ActionSheet(this,nullptr);
    if (what==kMobileReplySheet) {
        sheet->AddAction("Reply",BMessage(kReply));
        sheet->AddAction("Reply All",BMessage(kReplyAll));
        sheet->AddAction("Forward",BMessage(kForward));
    } else {
        bool unread=item->conversation.unread>0;
        if (fQuery.folder!="inbox" || fQuery.unread || fQuery.starred) sheet->AddAction("Move to Inbox",BMessage(kInbox));
        if (fQuery.folder!="archive") sheet->AddAction("Archive",BMessage(kArchive));
        sheet->AddAction(unread?"Mark as Read":"Mark as Unread",BMessage(unread?kRead:kUnread));
        sheet->AddAction(item->conversation.starred?"Remove Star":"Star",BMessage(kStar));
        sheet->AddAction("Snooze for One Hour",BMessage(kQuickSnooze));
        sheet->AddAction("Snooze…",BMessage(kSnooze));
        if (fReader->CanFormat()) sheet->AddAction(fReader->Plain()?"Show Formatted":"Show Plain Text",BMessage(kPlainText));
        if (fQuery.folder=="trash") sheet->AddAction("Delete Permanently",BMessage(kTrash),B_ACTION_DESTRUCTIVE);
    }
    fMobileUI->sheet=BMessenger(sheet);
    sheet->Open();
}

bool MailWindow::MobileMessageReceived(BMessage* message)
{
    if (message->what==B_MOBILE_VIEW_CHANGED) { SetMobileView(message->GetBool("mobile",false)); return true; }
    if (message->what==kMobileUndo || message->what==kMobileCommit) {
        if (!fMobileUI || message->IsSourceRemote()) return true;
        Id id=message->GetInt64("id",0);
        auto& pending=fMobileUI->pending;
        auto it=pending.find(id);
        if (it==pending.end() || it->second.token!=message->GetInt64("token",-1)) return true;
        auto move=std::move(it->second);
        pending.erase(it);
        if (message->what==kMobileCommit) {
            // Don't move new replies or messages moved elsewhere during Undo.
            for (const auto& item:fStore->thread(id)) {
                auto before=move.folders.find(item.id);
                if (before!=move.folders.end() && before->second==item.folder)
                    fStore->move(item.id,move.destination);
            }
            Refresh();
            ShowConversation();
        }
        RefreshMobileList();
        return true;
    }
    if (!fMobile || !fMobileUI || !fMobileUI->built) return false;
    auto& ui=*fMobileUI;
    switch (message->what) {
        case kMobileMailbox: {
            ui.list->SetEditing(false);
            std::string key=message->GetString("key","");
            fSearch->SetText(""); ui.search->SetText("");
            if (key==fViewName) { fQuery.text=""; Refresh(); } else SelectView(key);
            fConversations->DeselectAll(); fConversations->ScrollTo(0,0);
            if (auto* bar=ui.list->ScrollBar(B_VERTICAL)) bar->SetValue(0);
            RefreshMobileList();
            ShowMobileLevel(1);
            return true;
        }
        case kMobileAccount: ui.account=message->GetInt64("account",0); RefreshMobileMailboxes(); ShowMobileLevel(0); return true;
        case kMobileMailboxBack: ui.account=0; RefreshMobileMailboxes(); ShowMobileLevel(0); return true;
        case kMobileListBack: ui.list->SetEditing(false); RefreshMobileMailboxes(); ShowMobileLevel(0); return true;
        case kMobileMessageBack: ShowMobileLevel(1); return true;
        case kMobileOpen: {
            if (ui.list->IsEditing()) return true;
            Id id=message->GetInt64("id",0);
            if (id<0) {
                // A draft opens in the composer.
                SelectMobileConversation(id); Compose(kOpenDraft,-id); return true;
            }
            SelectMobileConversation(id);
            ShowMobileLevel(2);
            return true;
        }
        case kMobileTrash: case kMobileArchive: case kMobileFavourite: {
            Id id=message->GetInt64("id",0);
            if (id<=0 || message->IsSourceRemote() || ui.pending.count(id)) return true;
            const auto thread=fStore->thread(id);
            if (thread.empty()) return true;
            if (message->what==kMobileFavourite) {
                bool starred=std::any_of(thread.begin(),thread.end(),[](const auto& m) { return m.starred; });
                for (const auto& item:thread) fStore->setStarred(item.id,!starred);
                Refresh(); ShowConversation();
                return true;
            }
            bool archive=message->what==kMobileArchive;
            MobileUI::Move move{++ui.serial,archive?"archive":"trash",{}};
            for (const auto& item:thread) move.folders[item.id]=item.folder;
            BMessage commit(kMobileCommit);
            commit.SetInt64("id",id);
            commit.SetInt64("token",move.token);
            if (BMessageRunner::StartSending(BMessenger(this),&commit,6200000,1)!=B_OK) return true;
            ui.pending.emplace(id,std::move(move));
            RefreshMobileList();
            commit.what=kMobileUndo;
            ShowToast(this,archive?"Conversation archived":"Moved to Trash",BMessenger(this),commit);
            return true;
        }
        case kMobileDelete: {
            Id id=message->GetInt64("id",0);
            if (id<0) {
                // Drafts are removed with the same confirmation as the composer's.
                SelectMobileConversation(id); Compose(kOpenDraft,-id); return true;
            }
            SelectMobileConversation(id);
            bool reading=ui.level==2;
            Apply(kTrash);
            // Deleting from a phone's list stays in the list; a tablet shows
            // the next conversation beside it, as the desktop does.
            if (!reading && !ui.tablet) fConversations->DeselectAll();
            ShowMobileLevel(reading?2:1);
            return true;
        }
        case kMobileEdit: ui.list->ClearSwipe(); ui.list->SetEditing(!ui.list->IsEditing()); SyncMobile(); return true;
        case kMobileSearch: {
            const char* text=message->GetString("text","");
            fSearch->SetText(text); fQuery.text=text; Refresh();
            return true;
        }
        case kMobilePull:
            if (!fSyncing) { CheckMail(); ShowToast(this,"Checking for mail",B_GLYPH_RELOAD); }
            return true;
        case kMobileReplySheet: case kMobileMoveSheet: OpenMobileSheet(message->what); return true;
    }
    return false;
}
}
