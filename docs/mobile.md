# Mail on air/OS Mobile

Under air/OS Mobile (MobileShell) Mail uses a touch layout modelled on Mail on
the early iPhone and iPad. It uses the header-only Mobile Kit, vendored in
[`third_party/mobile-kit`](../third_party/README.md). The `MOBV` resource in
`resources/Mail.rdef` tells the shell that Mail supports the layout. Each
window calls `BMobileKit::PrepareWindow`. When the shell sends
`B_MOBILE_VIEW_CHANGED`, the window swaps between its desktop views and its
touch views. Both layouts share the same store, reader, editor and form
controls, so the open conversation, the search, a draft being written or an
account being edited stays as it is when the layout changes.

The layout is chosen from the window's width, not from the screen:

- **Phone** (narrower than 17 × `TargetSize()`, 765 px at the default 12 pt
  font): one column, with drill-down pages, a Back button and a toolbar at the
  bottom. The kit suggests about 15 targets. Mail uses 17 so that a 720 px
  phone keeps one readable column.
- **Tablet** (17 targets or wider, for example 1280 × 800): a split view. On
  the left are the mailboxes or the message list, about a third of the width.
  On the right is the open conversation, with its tools in the top bar.

The code lives in its own files:
[`MailWindowMobile.cpp`](../src/ui/MailWindowMobile.cpp),
[`ComposerWindowMobile.cpp`](../src/ui/ComposerWindowMobile.cpp) and
[`AccountWindowMobile.cpp`](../src/ui/AccountWindowMobile.cpp). The desktop
windows only name the groups that the touch layout rearranges. The `*Private.h`
headers share the message constants.

## Main window

- **Mailboxes:** a TableView in sections.
  - *Inboxes:* All Inboxes and each account's inbox, with grey unread-count
    lozenges.
  - *Mailboxes:* Unread, Starred, Snoozed, Attachments, Sent, Drafts, Archive
    and Trash.
  - *Accounts:* each account with its address. A row opens a page with that
    account's server folders.
  - Smart folders and tags, when there are any.
  - *Waiting:* Outbox, Reminders and Folder moves, when they have something to
    show.

  The bottom bar holds Accounts (on a tablet it moves to the top bar), the
  sync status and Compose.
- **Message list:** each row shows a blue unread dot, the sender in bold
  (with "(3)" for a conversation), the date, star and attachment marks, the
  subject and two lines of preview.
  - The search field sits under the top bar and searches the mailbox as you
    type.
  - Swipe a row sideways for its red Delete button, or tap Edit for minus
    buttons on every row. Delete moves the conversation to the Trash, as the
    desktop's Delete does.
  - Pull down at the top of the list, or tap the refresh button, to check for
    mail. While mail is checked, the bottom bar shows "Checking for mail…" with
    a progress line, and afterwards "Updated 01:02".
  - The title shows the mailbox and its unread count. Back returns to the
    account or to Mailboxes.
- **Conversation:** a header with the subject, the sender, the date and the
  message count, then the rendered conversation (the desktop's WebKit reader,
  moved into this page) and its attachments with touch-sized Preview and
  Save buttons.
  - On a phone the bottom bar holds refresh, Move, Trash, Reply and Compose,
    and the title shows "4 of 13". Back is labelled with the mailbox.
  - Reply opens an ActionSheet: Reply, Reply All, Forward.
  - Move opens an ActionSheet with Move to Inbox, Archive, Mark as
    Read/Unread, Star/Remove Star, Snooze for One Hour, Snooze…, Show Plain
    Text/Formatted, and Delete Permanently when the conversation is in the
    Trash.
  - On a tablet these tools sit in the top bar above the conversation, and the
    list on the left marks the conversation that is open.
- Changing layout keeps your place. With a conversation open on the desktop,
  the phone opens on that conversation. Going back to the desktop puts the
  reader back in its pane and still shows the conversation.

## Compose

The composer is a full-screen page.

- The top bar holds Cancel, Attach, a B/I/U segmented control, More (•••), the
  subject as the title ("New Message" until there is one) and Send. On a window
  narrower than 15 targets, Attach, B/I/U and More move to a bottom bar.
- Below the bar are the From menu, the To, Cc and Subject fields at touch
  height, and the body. The body shrinks above the on-screen keyboard.
- Bcc is hidden while it is empty. More → Add Bcc shows it.
- A reply starts with the cursor in the body.
- Attach opens the system file panel, which the shell shows full screen. The
  attachments list appears only when there are attachments.
- More opens an ActionSheet: for the selected attachment, Preview Image, Insert
  in Message or Keep as Attachment, and Remove; then Add Bcc, Insert Link…,
  Preview Message and Saved Versions.
- Cancel opens an ActionSheet: Delete Draft (red) or Save Draft. Drafts are
  saved as on the desktop.

## Accounts

The accounts window is laid out like Settings → Mail.

- **Account list:** a TableView of the accounts, each with its address, and
  an Add Account row. Edit shows minus buttons. Delete uses the desktop's
  Remove, with the same warning.
- **Account page:** the desktop's account form (type, name, address, the
  Incoming and Outgoing server tabs, sent copies and the password notes) in a
  scrolling page. Back returns to Accounts.
  - Save is in the top bar. When the save succeeds, Mail shows a "Saved" toast
    and returns to the list.
  - Google and Proton sign-ins keep their own flow.
- On a tablet the list and the account page sit side by side. Done closes the
  window.

## How to test

Never use real accounts. These instructions use the shared mobile test VMs
(`/mnt/HaikuWork/build/mobile/vm`, see its brief).

1. Run a throwaway IMAP/SMTP server on the host. Mail was tested with
   GreenMail in Docker, using a self-signed certificate whose SAN is
   `IP:10.0.2.2` (the host as the guest sees it):

   ```
   docker run -d --rm --name mail-mobile-fake -v "$PWD/certs:/certs:ro" \
     -p 127.0.0.1:39993:3993 -p 127.0.0.1:39465:3465 \
     -e GREENMAIL_OPTS='-Dgreenmail.setup.test.all -Dgreenmail.hostname=0.0.0.0
       -Dgreenmail.users=alice:fakepass123@example.test -Dgreenmail.users.login=email
       -Dgreenmail.tls.keystore.file=/certs/greenmail.p12 -Dgreenmail.tls.keystore.password=changeit' \
     greenmail/standalone:2.1.3
   ```

   Seed it over IMAP `APPEND` with a dozen or so messages: HTML, an image and
   a PDF attachment, a thread and emoji subjects. Copy the certificate's PEM
   into the guest and set it as the account's trusted certificate. GreenMail
   keeps mail in memory, so seed it again after a restart. A message sent to
   any address creates that mailbox (login and password are the address), so
   you can check sent mail over IMAP.
2. Build with `tools/cross-build.sh` (or the existing `build-haiku` tree).
   Quit the installed Mail. Copy `build-haiku/Mail` to
   `~/config/non-packaged/apps/Mail` in the guest and start it.
3. Add the account on the desktop (IMAP 10.0.2.2:39993 TLS, SMTP
   10.0.2.2:39465 TLS) and open a conversation.
4. Start `/Data/MobileShell` at 720 × 1280.
   - Check that the conversation is still open.
   - Go back to the list and the mailboxes, and open an account's folder.
   - Swipe-delete a row, delete one in Edit mode, search, and pull to refresh.
   - Open the Reply and Move sheets.
   - Compose with the keyboard: attach a file, send, then cancel a second
     message and delete its draft.
   - Open Accounts, open the account, save it, and try Edit.
5. `screenmode -q 1280 800` and repeat on the tablet layout.
6. Quit the shell with a conversation open and check the desktop window.

Run the unit tests as usual (`cmake -S . -B build-host -G Ninja && cmake
--build build-host && ctest --test-dir build-host`). They do not cover the
touch layout, which needs the shell.

## Not done yet

- The Outbox, Reminders, Folder moves, Organize (rules, smart folders, tags),
  Snooze and Draft-review windows have no touch layout. They open as the
  shell's capped desktop windows.
- There are no up/down arrows to step between conversations on the message
  page. Use Back and the list.
- Empty Trash, Import mail and Draft synchronization are reached only from the
  desktop menus.
- Account-page text fields keep their desktop height. Buttons are touch-sized.
- An ActionSheet opened while the keyboard is up stays where it opened after
  the keyboard hides. This is a Mobile Kit limitation: the sheet does not
  follow its owner's resize.
- A dialog that is already open when the shell starts (for example Accounts)
  is not adopted until it is reopened. The kit only announces windows as they
  are created.
- After a reply is sent the list loses its selection. The desktop does the
  same, because the conversation's id changes when the sent copy joins it.
- Dark mode was not tested.
