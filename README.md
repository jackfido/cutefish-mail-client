# Cutefish Mail (v2)

Native email client for Cutefish, built on `cutefish-toolkit` (C++20, Wayland, Skia).

## Architecture

```text
core/   (no UI dependencies; tested separately)
  net        sockets + TLS (OpenSSL), STARTTLS, certificate and hostname verification
  mime       RFC 5322/2047/2231 parsing and construction, multipart, attachments, HTML-to-text
  imap       IMAP client: LIST, SELECT, FETCH, STORE, MOVE/COPY, EXPUNGE, APPEND, UTF-7
  smtp       sending with STARTTLS/TLS, AUTH PLAIN/LOGIN, dot-stuffing
  database   SQLite cache (folders, headers, bodies, attachments, flags)
  account    accounts (~/.config/cutefish/mail/accounts.conf, mode 0600) + libsecret keyring
  service    worker thread: synchronization, message bodies, flags, deletion, sending, connection testing
src/    (interface with cutefish-toolkit)
  app_controller   connects the core to the UI
  mail_app         main window, application menu, shortcuts, compose windows
  sidebar / message_list / reader / compose_window / account_dialog
tests/  core_test (unit tests + integration tests against a real IMAP/SMTP server)
```

## What's new in v2

- **HTML viewer with cutefish-webkit** (optional, detected automatically). HTML is sanitized before display: no JavaScript, `<script>`, `<iframe>`, `<object>`, or `<form>` elements, or `on*` handlers; a Content-Security-Policy blocks all remote resources; embedded `cid:` images are supported; and the web session is ephemeral (no cookies or cache). The page **never navigates on its own**: clicking a link only passes it to the application, which opens `http(s)` in the browser (`xdg-open`, without a shell) or `mailto:` in the compose window. Remote images (trackers) are blocked per message until you click “Load images.” Includes a button to view the message as text.
- **Connection diagnostics**: logs are written to `~/.local/state/cutefish/mail/mail.log` (without passwords), and `cutefish-mail --debug` prints them to stderr. Network, TLS, and authentication errors now explain the cause and possible remedy (port/security settings, certificate, app password, OAuth2).
- **No keyring service available**: if libsecret does not respond or fails, the app offers—with explicit consent—to save the password in `~/.config/cutefish/mail/secrets.conf` (0600, **unencrypted**). libsecret can no longer freeze the UI (8-second timeout).
- **SMTP authentication based on server capabilities** (PLAIN or LOGIN). Fixes servers that only offer `AUTH LOGIN`, such as `smtp.infinitummail.com`, where the initial v2 failed with “Connection lost.”
- **Wrong ports**: a POP3 server (995/110) or SMTP server entered where IMAP is expected is detected and explained. The form validates ports and adjusts security when you enter 993/143/465/587.
- Form fields are trimmed (whitespace removed), connection timeouts are capped at 10 seconds, and if OpenSSL cannot find the system CAs, common Debian, Fedora, openSUSE, and Alpine paths are tried.

## What's new in v3

- **Full POP3 support** (in addition to IMAP): SSL/TLS (995) and STARTTLS/STLS (110), CAPA, UIDL, RETR, DELE. Select the protocol in the account form. POP3 only has an inbox, so **Sent, Drafts, and Trash are local folders** in this app (they are not shared with Thunderbird or other devices).
  - “Leave a copy of messages on the server” is enabled by default, as in Thunderbird. Previously downloaded messages are tracked by UIDL, so **nothing is downloaded twice**, even if you delete it locally. When this option is disabled, each message is deleted from the server after being saved.
  - Deleting a message moves it to the local Trash; deleting it from there permanently removes it *only from this app* (when “Leave a copy” is enabled, the server is not affected).
  - Each synchronization downloads at most the 500 most recent new messages; the rest arrive in subsequent syncs.
  - If the server does not support UIDL, leaving copies on the server cannot be done without creating duplicates. The app warns you and suggests disabling the option or using IMAP.
- **Fixed a `std::bad_alloc` crash when switching folders** (e.g., Trash): clicking an action reloaded the list and destroyed the callback that was currently running, leaving a dangling reference. Parameters are now passed by value, and rows copy their callback before invoking it.
- Existing databases are migrated automatically (existing IMAP messages are preserved).

## What's new in v5

- Languages (English by default, plus Spanish) and a **Settings...** menu (see “Languages”).

## What's new in v4

- **`std::bad_alloc` crash when opening Trash**: the first fix (passing parameters by value and copying callbacks) was insufficient. The underlying issue was that **invalid UTF-8 from the data path was being passed to text widgets** (raw spam subjects and sender names, commonly found in Trash). All network and cached text now passes through `sanitizeUtf8` (invalid bytes → U+FFFD; disallowed control characters removed) and is length-limited with `clampUtf8`: subjects to 500 B, names to 200 B; impossible dates are discarded; bodies over 2 MB are truncated when displayed. Cache entries created by earlier versions are also sanitized when read.
- **Automatic crash reporting**: if the app exits because of an exception or fatal signal, it writes a stack trace (with function names) to the terminal and to `~/.local/state/cutefish/mail/mail.log`. To investigate a reproducible crash, also run:
  `gdb -batch -ex run -ex bt --args ./build/cutefish-mail`
- **Icon**: a mailbox with a little fish, in `data/icons/hicolor` (SVG + PNG from 16 to 512 px), installed by CMake and linked from the `.desktop` file.

## Languages

- **English by default**, with Spanish included. Change it in **Mail > Settings... (Ctrl+,) > Language**. The selection is saved in `~/.config/cutefish/mail/settings.conf` and takes effect **after restarting** (the app offers to restart immediately).
- All visible text is translated: menus, buttons, forms, alerts, network/TLS/IMAP/POP3/SMTP error messages, and the text generated by “Reply” and “Forward” (including headers and date formats). The diagnostic log (`mail.log`) is always in English.
- `cutefish-mail --lang=es` (or `--lang=en`) forces the language for that run only, without changing the settings.
- **Adding a language**: source strings are in English inside `tr("...")`. Copy `core/i18n_es.cpp` to `core/i18n_xx.cpp`, translate it, and register it in `core/i18n.h` (the `Language` enum), `core/i18n.cpp` (`spanish()`, `code`, `nativeName`, `available`), and `CMakeLists.txt`. The `%1` and `%2` placeholders allow the word order to vary.
- `python3 tools/check_translations.py` (also a CTest test named `translations`) fails if any `tr("...")` string in the code lacks a translation or if its placeholders do not match.
- The internal names of POP3 accounts’ local folders (`Enviados`, `Borradores`, `Papelera`) are storage keys and do not change; the displayed names are translated according to their function (Sent, Drafts, Trash).

## Passwords

Passwords are **never saved to disk**: they are stored in the keyring (libsecret).

The app refuses to send a password over an unencrypted connection unless you explicitly enable this for the account.

## Dependencies

The Cutefish toolkit must be built and installed, along with `libssl-dev libsqlite3-dev libsecret-1-dev cmake pkg-config` (and `cutefish-webkit` if you want the HTML viewer; use `-DCUTEFISH_MAIL_WITH_WEBKIT=ON|OFF|AUTO`).

## Build

```shell
# 1) toolkit (once)
cd cutefish-toolkit && scripts/fetch-skia.sh
cmake -B build -DCMAKE_INSTALL_PREFIX=$HOME/.local && cmake --build build -j$(nproc)
cmake --install build

# 2) mail client
cd cutefish-mail
cmake -B build -DCMAKE_PREFIX_PATH=$HOME/.local
cmake --build build -j$(nproc)
# Run from source
./build/cutefish-mail          # use --dark for dark theme
# Install system-wide
cmake --install build
```

Build only the core and its tests (without the toolkit):

```shell
cmake -B build -DCUTEFISH_MAIL_BUILD_APP=OFF && cmake --build build && ctest --test-dir build
```

## Configuration and usage

- On first launch, **Add account** opens. Entering an email address fills in the servers for Gmail, Outlook, iCloud, and Yahoo; for other domains, `imap.domain` / `smtp.domain` are suggested.
- **Test connection** validates IMAP and SMTP without saving anything.
- **Mail** menu: add an account and edit the current account’s settings (servers, ports, security, signature, certificates). The **Mailbox** and **Message** menus contain actions and shortcuts.
- Shortcuts: Ctrl+N compose, F5 sync, Ctrl+R reply, Ctrl+Shift+R reply all, Ctrl+Shift+F forward, Ctrl+Shift+U mark read/unread, Ctrl+Shift+L star/unstar, Delete delete, Ctrl+Enter send (in the compose window).
- Right-click a message to open its context menu.
- Deleting a message moves it to Trash; deleting it from Trash permanently removes it (after confirmation).
- Syncs on startup and every 3 minutes.

## Integration tests

In addition to unit tests, `core_test` runs a full workflow if you set `MAILTEST_HOST` (IMAP on 11993 TLS and 1143 STARTTLS, SMTP on 2525; account `tester`/`secret`).

Tested with Dovecot 2.3 and a test SMTP server.

## Tests

- `core_test`: MIME, HTML sanitization (with a hostile email), accounts, password fallback, and—when `MAILTEST_HOST` is set—the full workflow against real IMAP/SMTP servers, **including strict certificate verification** (`MAILTEST_STRICT=1` and `SSL_CERT_FILE=<ca.pem>`): IMAP TLS + SMTP STARTTLS (587), and IMAP STARTTLS + SMTP TLS (465).
- `glib_bridge_test`: checks against the toolkit’s actual `EventLoop` that GLib timeouts, idle callbacks, file descriptors, and nested sources are serviced (required by WebKit).

## First run with WebKit: things to check

The viewer was built against the actual cutefish-webkit headers but **has not been run** (WebKit takes about 13 hours of CPU time to build, and no Cutefish desktop was available for testing). If something looks wrong, the most likely issues are:

1. **Vertically flipped image**: start with `CUTEFISH_MAIL_WEB_MIRROR=1`.
2. **Mouse wheel scrolling in the wrong direction**: the direction is passed through as-is (Wayland convention); if it is reversed, negate `deltaY` in `HtmlView::scroll`.
3. **White screen**: run with `--debug` and check that `bubblewrap` and `xdg-dbus-proxy` are installed and user namespaces are enabled (WebKit sandbox requirements).
4. **Copying text**: the viewer’s clipboard depends on what the port exposes; the “View as text” button always allows copying.

## Known limitations

- **Gmail/Outlook/Yahoo/iCloud** currently require app passwords. OAuth2 is not implemented.
- Without cutefish-webkit, HTML is converted to text. With WebKit, JavaScript is disabled by design, and the viewer has no built-in text selection or context menu.
- No IMAP IDLE (polling is used), no conversation threads, no contact autocomplete, no automatic drafts, and no desktop notifications.
- Original attachments are not included when forwarding.
- With POP3, flags (read/starred) and folders are local; status is not synchronized with the server.
- The latest 200 message headers are downloaded per folder (configurable per account via `syncWindow`), and up to 1,000 messages are listed.
- The UI was reviewed against the toolkit’s actual headers but **has not been run** on a Cutefish desktop; layout adjustments may be needed.
