# Proton Mail in Mail

Mail signs in to Proton itself. There is no Bridge application to install, no
generated password to copy and no certificate to export: you enter your Proton
email address and password once, and Mail keeps the mailbox synchronized from
then on.

Proton offers mail-client access with its paid plans. A free account is refused
at sign-in with a message saying so.

## Add the account

1. Open **File → Accounts → Add** and choose the account type **Proton Mail**.
2. Enter your Proton email address and password, and optionally a name for the
   account. Choose **Sign in**.
3. If Proton asks for more, Mail asks you next:
   - **Authenticator code**: the 6-digit code of your two-factor app.
   - **Mailbox password**: only for accounts in Proton's two-password mode.
   - **A check that you are a person**: Mail opens Proton's verification page
     in your browser. Complete it, then choose **Continue** in Mail.
4. When Mail shows **Signed in as …**, close Accounts. Mail checks mail at once.

The first time, Mail's Proton engine downloads and decrypts the whole mailbox.
For a large mailbox this takes a while; the status line shows its progress,
messages appear as they arrive, and you can keep using Mail. Later starts need
no download and no sign-in.

The system key store may ask once whether Mail may use it. Mail keeps one key
there, which locks the saved Proton session. Your Proton password is passed to
Proton to sign in and is not stored.

## What Mail remembers and updates

Mail stores only which Proton user an account belongs to. Everything needed to
connect is asked from the running engine each time mail is checked or sent, so
there are no ports, passwords or certificates to keep up to date:

- The Proton session survives restarts of Mail and of the computer.
- New addresses and a changed primary address are picked up by themselves.
- Sent mail is saved by Proton; Mail shows that copy rather than adding one.

If Proton ends the session (for example after a password change, or when you
sign the device out in your Proton account's security settings), Mail's status
line says that the account was signed out. Open **File → Accounts**, select the
account, enter the password and choose **Sign in again**. The account, its
downloaded mail and your organization stay as they were.

## Sign out or remove

**Sign out…** in the account's settings ends the Proton session and keeps the
account and its downloaded mail on this computer. **Remove…** removes the
account from Mail and deletes the engine's copy of the mailbox too. Neither
changes anything in your Proton account.

## If something does not work

| Mail says | What to do |
| --- | --- |
| The username or password is not correct | Check both. Use the account password, not a Bridge password. |
| Proton offers mail-client access with its paid plans only | The account needs a paid Proton plan. |
| This account signs in with a security key only | Add an authenticator app as a second sign-in method in your Proton account; security keys are not supported here yet. |
| That code is not correct | Enter the current code; codes change every 30 seconds. Check the computer's clock. |
| Proton Mail cannot reach Proton's servers | Check the network connection. Mail tries again by itself; downloaded mail stays readable. |
| Proton no longer accepts this version | Update Mail (System Updater); the update brings a newer engine. |
| This copy of Mail does not include Proton Mail support | The package was built without the engine helper. Install the air/OS Mail package. |

The engine's log is in `~/config/settings/Mail/proton/data/logs`. It records
what the engine did, not passwords or message text.

## How it works

Mail includes the engine of Proton Mail Bridge, built from the
[air/OS port](https://github.com/airos-works/proton-bridge) without its window
and tray icon, as the helper `lib/mail/ProtonEngine`. Mail starts the helper
when a Proton account is used and stops it on exit. The helper holds the Proton
session, decrypts and encrypts mail with the account's keys, and serves the
mailbox to Mail over IMAP and SMTP on the loopback interface only, with TLS and
a random password that Mail reads from the helper over a private pipe.

| Where | What |
| --- | --- |
| `~/config/settings/Mail/proton` | The encrypted vault of Proton sessions, the engine's mail database and logs |
| `~/config/cache/Mail/proton` | Data the engine can download again |
| System key store, `proton-engine-vault` | The key of the vault |
| `~/config/settings/Mail/mail.db` | Mail's own cache, as for every account |

The helper is a separate program under the GNU General Public License,
version 3 or later; Mail itself stays under the MIT license. The package
carries the helper's license, third-party notices and exact source revision in
`documentation/packages/airos_mail/third_party/proton-bridge`.

A separately installed Proton Mail Bridge still works with the account type
**Proton Mail Bridge (separate app)**; see [Bridge setup](BRIDGE_SETUP.md). The
two do not share sessions or data, so an account should use one or the other.

## Build and test

`bash tools/build-proton-engine.sh` builds the helper from the adjacent
`proton-bridge` checkout (`MAIL_BRIDGE_SOURCE`) into `.cache/proton-engine`.
Pass it to the build with `MAIL_PROTON_ENGINE` and `MAIL_PROTON_SOURCE` (see
`tools/cross-build.sh`); a development build also finds a file named
`ProtonEngine` beside `Mail`.

- `mail_proton` (host CTest): Mail's engine client against a scripted engine,
  `tests/proton_fixture.py`: start, every sign-in step and failure, state,
  restart, a helper that dies, offline start.
- The Bridge fork's `internal/mailengine` tests cover the helper: its protocol
  against a scripted Bridge, and the real Bridge against a local Proton API
  server. With `MAIL_PROTON_CLIENT=…/mail_proton_tests` they also run Mail's
  IMAP, SMTP and store code through the helper: sign-in with a Proton password
  alone, synchronization, sending, flags and moves, and a second process that
  finds everything remembered. With `MAIL_PROTON_UI_CLIENT=…/mail_native_proton`
  (on air/OS) they drive Mail's real windows through both kinds of sign-in.

`bash tools/build-proton-fixture.sh` builds the fork's test binary for air/OS
and `python3 tools/test-native-proton.py` runs both of those in the Mail VM,
like the other native fixtures; the log and screenshots are saved under
`.cache/vm`.

No test uses Proton's service or a real account. A paid Proton account is
needed for the one check they cannot make: signing in to Proton itself.
