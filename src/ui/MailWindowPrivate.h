#pragma once
// Shared by the main window's desktop (MailWindow.cpp) and touch
// (MailWindowMobile.cpp) layouts: its messages, list items and helpers.
#include "mail/Store.h"
#include <ListItem.h>
#include <Messenger.h>
#include <string>
#include <map>

class BCardLayout;
class BGroupLayout;
class BGroupView;
class BView;
namespace BMobileKit {
class MetalBar;
class MetalButton;
class SearchField;
class TableView;
class TitleView;
}
namespace mail::ui {
enum : uint32 {
    kImport='mimp', kImported='mimD', kView='mviw', kSelect='msel', kSearch='msch',
    kArchive='marc', kTrash='mtrs', kInbox='minb', kRead='mred', kUnread='munr',
    kStar='mstr', kSnooze='msnz',kQuickSnooze='ms1h', kWake='mwak', kTick='mtik', kTag='mtag',
    kSaveSmart='msmt', kSaveFilter='mflt', kEditDone='medt', kSaveAttachment='matt', kAttachmentSaved='masv',
    kAccounts='macc', kCheckMail='mchk', kSyncProgress='msyp', kSyncDone='msyd',kDraftTick='mdtk',
    kCompose='mnew',kReply='mrpl',kReplyAll='mrpa',kForward='mfwd',kOutbox='mout',kSendDone='msdd',
    kAttachmentSelected='masl',kPreviewAttachment='mapr',kManageRules='mmrl',kManageSmart='mmsf',kManageTags='mmtg',kRemoveTag='mrtg',kFormatted='mfmt',
    kToggleRead='mtrd',kPlainText='mplt',kMarkShownRead='mrdt',kMakeDefault='mdef',
    kDeleteForever='mdel',kEmptyTrash='memt',
    kProtonSync='mpsy',kProtonProblem='mppr',kProtonChanged='mpch'
};
// Today's mail shows its time, this week's its weekday, older mail its date.
std::string shortDate(Timestamp time);
std::string singleLine(std::string s);
// The display name of an address such as "Ann Example <ann@example.test>".
std::string senderName(const std::string& sender);

// A mailbox, account or section in the sidebar. Its text stays the plain
// mailbox name; the icon and unread count are drawn beside it.
class MailboxItem : public BStringItem {
public:
    MailboxItem(const char* text,const char* icon,int32 view,uint32 level=0,bool header=false)
        :BStringItem(text,level),fIcon(icon),fView(view),fHeader(header) {}
    void Update(BView* owner,const BFont* font) override;
    void DrawItem(BView* owner,BRect bounds,bool) override;
    void SetCount(std::size_t count) { fCount=count; }
    std::size_t Count() const { return fCount; }
    int32 View() const { return fView; }
    bool Header() const { return fHeader; }
    const char* Icon() const { return fIcon; }
private:
    const char* fIcon;
    int32 fView;
    bool fHeader;
    std::size_t fCount=0;
};
// A conversation in the desktop list: sender, date, subject and preview.
class ConversationItem : public BListItem {
public:
    explicit ConversationItem(Conversation value) : conversation(std::move(value)) {}
    void Update(BView* owner,const BFont* font) override;
    void DrawItem(BView* owner,BRect frame,bool) override;
    Conversation conversation;
};

class BarLabel;
class MailGlyphButton;
class MessageHeader;
class MessageTable;
// The touch layout's views and state (MailWindowMobile.cpp). The window owns
// the views; this only points at them.
struct MobileUI {
    // A swipe hides the conversation locally during Undo. The timer never
    // carries a folder name or message IDs supplied by an external sender.
    struct Move {
        int64 token;
        std::string destination;
        std::map<Id,std::string> folders;
    };
    std::map<Id,Move> pending;
    int64 serial=0;
    BGroupView* root=nullptr;           // the left column, a divider and the message page
    BView* left=nullptr;                // the mailboxes page or the list page (a card view)
    BCardLayout* leftCards=nullptr;
    BView* divider=nullptr;
    BGroupView *mailboxPage=nullptr,*listPage=nullptr,*messagePage=nullptr;
    BMobileKit::MetalBar *mailboxTop=nullptr,*mailboxBottom=nullptr,*listTop=nullptr,*searchBar=nullptr,
        *listBottom=nullptr,*messageTop=nullptr,*messageBottom=nullptr;
    BMobileKit::MetalButton *mailboxBack=nullptr,*accounts=nullptr,*listBack=nullptr,*edit=nullptr,*messageBack=nullptr;
    // Toolbar glyphs: the phone's bottom bars, and the tablet's message bar.
    MailGlyphButton *mailboxCompose=nullptr,*listRefresh=nullptr,*listCompose=nullptr;
    MailGlyphButton *move=nullptr,*trash=nullptr,*reply=nullptr,*compose=nullptr;
    MailGlyphButton *tabletRefresh=nullptr,*tabletMove=nullptr,*tabletTrash=nullptr,*tabletReply=nullptr,*tabletCompose=nullptr;
    BMobileKit::TitleView *mailboxTitle=nullptr,*listTitle=nullptr,*messageTitle=nullptr;
    BMobileKit::TableView* mailboxes=nullptr;
    MessageTable* list=nullptr;
    BMobileKit::SearchField* search=nullptr;
    BarLabel *mailboxStatus=nullptr,*listStatus=nullptr;
    BView* tabletStatus=nullptr;        // under the list on a tablet, which has no bottom bars
    MessageHeader* header=nullptr;
    // Where the reader and its attachments live on the desktop.
    BGroupLayout* readerLayout=nullptr;
    int32 readerIndex=-1,attachmentIndex=-1;
    int level=0;                        // 0 mailboxes, 1 a mailbox's list, 2 a conversation
    Id account=0;                       // the account whose folders the mailboxes page shows
    bool tablet=false;
    bool built=false;
    BMessenger sheet;                   // an open ActionSheet
};
}
