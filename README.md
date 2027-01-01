# Cutefish Mail

A native, macOS-style mail client for the **Cutefish** desktop, built on `cutefish-toolkit` (C++20, Wayland, Skia).
It speaks IMAP, POP3 and SMTP, caches mail in SQLite, stores passwords in the system keyring, shows HTML mail through
`cutefish-webkit`, and ships in English (default) and Spanish.

> Spanish version: [README.es.md](README.es.md). The [version history](#version-history) at the end lists, in order,
> what each release added or fixed.

## Contents

1. [Features](#features)
2. [Architecture](#architecture)
3. [Installing](#installing)
4. [Building from source](#building-from-source)
5. [Using it](#using-it)
6. [Testing](#testing)
7. [Troubleshooting](#troubleshooting)
8. [Known limitations](#known-limitations)
9. [Version history](#version-history)
10. [Screenshots](#screenshots)

## Features

- **macOS Mail look**: translucent window with a blurred sidebar, sectioned sidebar (Favorites + one section per account),
  unified mailboxes (All Inboxes, Flagged, All Drafts, All Sent), four-line message rows with previews, avatar header,
  icon toolbar with tooltips and search.
- **IMAP and POP3** (SSL/TLS or STARTTLS), **SMTP** with PLAIN/LOGIN negotiated from what the server advertises.
- Multiple accounts, signatures, attachments, reply / reply all / forward, flags, read/unread, delete-to-trash, search.
- **HTML mail** rendered with `cutefish-webkit`, sanitized: no JavaScript, no remote content until you allow it, inline images,
  links never navigate by themselves.
- Passwords in the keyring (libsecret), never on disk (an explicit, opt-in file fallback exists for desktops without a keyring).
- English by default, Spanish included; language switch in **Settings…** (Ctrl+,).
- Diagnostics: connection log, `--debug`, automatic crash stack traces.

## Architecture

```
core/   no UI dependencies; tested on its own
  net        TCP + TLS sockets (OpenSSL), STARTTLS, certificate and hostname verification, CA-bundle fallbacks
  mime       RFC 5322/2047/2231 parsing and building, multipart, attachments, HTML→text, previews, UTF-8 sanitizing
  html       HTML sanitizer for the viewer (CSP, no scripts, remote content blocked, cid: images inlined)
  imap       IMAP client: LIST, SELECT, FETCH (headers + preview), STORE, MOVE/COPY, EXPUNGE, APPEND, modified UTF-7
  pop3       POP3 client: CAPA, STLS, UIDL, RETR, DELE
  smtp       SMTP client: STARTTLS/TLS, AUTH PLAIN/LOGIN, dot-stuffing
  database   SQLite cache: folders, headers, bodies, previews, attachments, POP3 local mail; cross-account queries
  account    accounts file (~/.config/cutefish/mail/accounts.conf, mode 0600) + keyring / file secret stores
  service    worker thread: sync, bodies, flags, delete, send, connection tests (IMAP and POP3 paths)
  i18n       tr() with English source strings and the Spanish catalog; saved language setting
  log        diagnostic log + crash handler with stack traces
src/    UI (cutefish-toolkit)
  app_controller   glue between core and UI: current view, sidebar entries, refresh across accounts
  mail_app         window, menus, shortcuts, dialogs, compose windows, link opening, restart prompt
  sidebar / message_list / reader / panes     the three columns and shared pieces (opaque panes, 52 px bands, avatar)
  compose_window / account_dialog / settings_dialog / icon_button / glyphs
  html_view + glib_bridge     WebKit viewer and the GLib↔toolkit event-loop bridge (optional, needs cutefish-webkit)
tests/  core_test (unit + integration against real IMAP/POP3/SMTP servers), glib_bridge_test
tools/  check_translations.py, check_glyphs.py
```

## Installing

Cutefish Mail is distributed as Debian packages from the
[GitHub releases](https://github.com/jackfido/cutefish-mail-client/releases). It targets **Cutefish 1.0**
(Debian 13 "trixie" base) and runs only under the Cutefish session: the UI is a `cutefish-compositor`
Wayland client, so other desktops are not supported. There is no Flatpak: a Flatpak sandbox cannot use
the toolkit installed by the desktop, and bundling half the desktop inside the bundle would add
nothing for a Cutefish-only application.

Two packages are published per release; pick one (installing one replaces the other):

| Package | HTML mail | Extra dependency |
|---|---|---|
| `cutefish-mail_<version>_amd64.deb` | Rendered with `cutefish-webkit`, sanitized | `cutefish-webkit` (installed automatically) |
| `cutefish-mail-lite_<version>_amd64.deb` | Shown as plain text | none |

```shell
sudo apt install ./cutefish-mail_0.2.0-2_amd64.deb
```

`cutefish-toolkit` is already part of the desktop; apt pulls `cutefish-webkit` and the remaining
libraries from the Cutefish repository. Launch it from the application menu or run `cutefish-mail`.
To switch variants later, install the other `.deb` the same way.

## Building from source

On Cutefish 1.0 the toolkit (and `cutefish-webkit`) are already installed system-wide: skip step 1 and
configure mail directly. Step 1 is only needed on other systems or to test an unreleased toolkit.

Toolkit: https://github.com/cutefishos/cutefish-toolkit.git
Webkit: https://github.com/cutefishos/cutefish-webkit.git

Requirements: C++20 compiler (tested with GCC 13 and 14), CMake ≥ 3.22, `pkg-config`,
`libssl-dev libsqlite3-dev libsecret-1-dev`, the Cutefish toolkit built and installed, and optionally `cutefish-webkit`.

```shell
# 1) toolkit (once)
cd cutefish-toolkit && scripts/fetch-skia.sh
cmake -B build -DCMAKE_INSTALL_PREFIX=$HOME/.local && cmake --build build -j$(nproc)
cmake --install build

# 2) mail
cd cutefish-mail
cmake -B build -DCMAKE_PREFIX_PATH=$HOME/.local -DCMAKE_INSTALL_PREFIX=$HOME/.local
cmake --build build -j$(nproc)
cmake --install build
```

`cmake --install` puts the executable in `<prefix>/bin`, the launcher in `<prefix>/share/applications/` and the icons in
`<prefix>/share/icons/hicolor/`. The `.desktop` file is generated at configure time from `data/cutefish-mail.desktop.in`
with the **absolute path** of the installed executable, so the launcher works even if `~/.local/bin` is not in `PATH`.

Options: `-DCUTEFISH_MAIL_WITH_WEBKIT=AUTO|ON|OFF` (HTML viewer; AUTO uses `cutefish-webkit` if pkg-config finds it, otherwise
HTML mail is shown as text), `-DCUTEFISH_MAIL_BUILD_APP=OFF` (build only `core` and its tests, no toolkit needed),
`-DCUTEFISH_MAIL_BUILD_TESTS=OFF`.

Command line: `cutefish-mail [--dark] [--debug] [--lang=en|es]`.

### Packaging and releases

`debian/` builds both variants in one pass (`cutefish-mail` with WebKit, `cutefish-mail-lite` without):

```shell
sudo apt install debhelper
dpkg-buildpackage -us -uc -b
```

Dependencies on `cutefish-toolkit` and `cutefish-webkit` are deliberately unversioned: the Cutefish
repository rebuilds them nightly, and a version pin taken from the build machine would break installs
on machines updated at a different time.

GitHub Actions (`.github/workflows/cutefish-mail.yml`) builds in a `debian:13` container with the
Cutefish nightly repository and uploads both `.deb` as artifacts. Pushing a tag `v*` additionally
publishes them as a GitHub release.

## Using it

### Accounts and providers

On first start the *Add Account* sheet opens. Typing the email address fills the server settings for well-known providers.
**Test Connection** checks both the incoming and outgoing servers without saving anything. The form scrolls; the buttons stay
fixed at the bottom.

| Provider | Status | How |
|---|---|---|
| **Gmail (personal)** | Works | Enable 2-Step Verification, create an *app password* at `myaccount.google.com/apppasswords` and paste it (spaces are removed automatically). Servers: `imap.gmail.com:993`, `smtp.gmail.com:465` (SSL/TLS) or `587` (STARTTLS); the username is the full address. |
| Google Workspace (work/school) | No | Google does not allow app passwords there: OAuth2 only. |
| **Outlook.com / Hotmail / Microsoft 365** | No | Microsoft requires OAuth2 for IMAP/SMTP. |
| **Yahoo, iCloud** | Works | App-specific password from the account's security settings. |
| Any other IMAP/POP3 server (Fastmail, your own hosting…) | Works | Regular or app password. |

Gmail saves its own copy of anything sent through its SMTP into *Sent*, so the client does **not** upload a second copy over IMAP.

**POP3** accounts have a single mailbox on the server, so *Sent*, *Drafts* and *Trash* are local to this application.
"Leave a copy of messages on the server" is on by default; downloaded messages are remembered by UIDL and are never downloaded
twice, even if you delete them locally. Each sync downloads at most the 500 newest new messages.

### The window

- **Sidebar** (translucent, resizable): *Favorites* — All Inboxes (with unread count), Flagged, All Drafts, All Sent — followed by one
  section per account with its folders. The app opens in *All Inboxes*.
- **Message list**: title and counts ("52 messages, 13 unread") with a refresh button; rows show sender (or recipient in Sent/Drafts),
  origin ("Inbox – account") in unified views, date, subject, a two-line preview, and flag / attachment icons. Right-click for a menu.
- **Reader**: toolbar (mark read/unread, new message, reply, reply all, forward, flag, delete, search), then avatar, sender, subject,
  recipients, date, attachments and the body. HTML mail can be switched to text; remote images load per message on request.
- Minimum window size is 1120 × 600.

### Languages

English is the default. **Mail ▸ Settings… (Ctrl+,) ▸ Language** switches to Spanish (or back); the choice is stored in
`~/.config/cutefish/mail/settings.conf` and applied after a restart (the app offers to restart immediately).
`--lang=es` forces a language for one run. Everything visible is translated, including network errors and the text generated by
Reply and Forward. The diagnostic log is always in English.

To add a language: copy `core/i18n_es.cpp` to `core/i18n_xx.cpp`, translate it, and register it in `core/i18n.h` (`Language`),
`core/i18n.cpp` and `CMakeLists.txt`. `%1`, `%2` placeholders allow word-order changes. `tools/check_translations.py` (also the
`translations` CTest) fails if any `tr("…")` in the code lacks a translation or placeholders differ.

### Icons

Cutefish's icon theme has no mail action icons (no reply, forward, send, attachment, inbox…), so `src/glyphs.cpp` defines 25
stroke glyphs (24×24, SF-Symbols style) embedded in the executable. The toolkit tints them with the theme colour (light, dark,
disabled, selected). `IconButton` is a toolkit `Button` with an icon. `tools/check_glyphs.py` fails if code uses an icon that does
not exist. To add one: a line in `src/glyphs.cpp` with `currentColor` strokes on a 24×24 grid.

### Shortcuts

Ctrl+N new message · F5 refresh · Ctrl+R reply · Ctrl+Shift+R reply all · Ctrl+Shift+F forward · Ctrl+Shift+U read/unread ·
Ctrl+Shift+L flag · Del delete · Ctrl+, settings · Ctrl+Q quit · Ctrl+Enter send (in the composer).

## Testing

```shell
cmake -B build -DCUTEFISH_MAIL_BUILD_APP=OFF && cmake --build build && ctest --test-dir build
```

CTest runs `core_unit` (MIME, HTML sanitizer, previews, cross-account queries, accounts, secrets, languages, relaunch), `translations`
and `glyphs`. With `MAILTEST_HOST` set, `core_test` also runs full integration scenarios against real servers (Dovecot IMAP/POP3
and test SMTP servers): TLS and STARTTLS, **strict certificate verification** (`MAILTEST_STRICT=1`, `SSL_CERT_FILE=<ca.pem>`),
SMTP servers that only offer `AUTH LOGIN`, POP3 with UIDL de-duplication, and previews delivered with the sync.
`MAILTEST_LANG=es` repeats everything in Spanish. `glib_bridge_test` (built with the app) checks the GLib event-loop bridge against the
toolkit's real `EventLoop`. The sources also compile cleanly with GCC 14.

## Troubleshooting

- **Log**: `~/.local/state/cutefish/mail/mail.log` (protocol and TLS details, never passwords). `--debug` mirrors it to stderr.
  Connection errors explain the likely cause (wrong port or security type, certificate, app password, OAuth2).
- **Crashes** write a stack trace (with function names) to the terminal and to the log. Otherwise:
  `gdb -batch -ex run -ex bt --args ./build/cutefish-mail`.
- **No keyring service**: the account form offers, with your consent, to keep the password in `~/.config/cutefish/mail/secrets.conf`
  (mode 0600, **not encrypted**).
- **WebKit first run**: if the image is upside down start with `CUTEFISH_MAIL_WEB_MIRROR=1`; if the wheel scrolls the wrong way flip
  the sign of `deltaY` in `HtmlView::scroll`; a white page usually means `bubblewrap`/`xdg-dbus-proxy` are missing.

## Known limitations

- **OAuth2** is not implemented, so Gmail Workspace, Outlook, Hotmail and Microsoft 365 cannot sign in. It would need a flow with PKCE
  and a loopback redirect, SASL XOAUTH2 for IMAP/SMTP, token refresh stored in the keyring, and a client ID that you register:
  *Google* — Cloud Console desktop client with the restricted scope `https://mail.google.com/` (in *Testing* mode refresh tokens
  expire after 7 days; distributing to more than 100 users requires Google's verification); *Microsoft* — Entra public client with
  `IMAP.AccessAsUser.All`, `SMTP.Send` and `offline_access` (reports exist of new Outlook.com accounts refusing SMTP even with OAuth).
- No IMAP IDLE (polling every 3 minutes and on refresh), no conversation threading, no contact autocomplete, no draft autosave,
  no desktop notifications. Forwarding does not include the original attachments. Per folder, the latest 200 headers are fetched
  (`syncWindow`) and up to 1000 messages are listed.
- IMAP previews cover the first 4 KB of each message body; messages whose text starts later (large HTML preambles) may have an empty preview.
- POP3 flags and folders are local; there is no state sync with the server.
- The UI was checked against the real toolkit headers and its behaviour tested below the UI (controller, services, database) under
  AddressSanitizer, but the window itself could only be compile-checked outside a Cutefish session.

## Version history

### v1 — First prototype
- Three-pane window (sidebar, message list, reader) on `cutefish-toolkit` with sample data, and a CMake project consuming
  `Cutefish::Toolkit`. (An early Qt/QML proposal was dropped once it became clear the toolkit is C++/Skia, not Qt.) Superseded by v2.

### v2 — Real mail backend, HTML and diagnostics
- New `core` library: TLS sockets (OpenSSL, STARTTLS), MIME parser/builder, IMAP and SMTP clients, SQLite cache, accounts file,
  libsecret keyring, and a worker-thread service.
- UI: account dialog (servers, ports, security, signature, connection test), composer window (To/Cc/Bcc, attachments, signature),
  application menu with shortcuts, context menu, reply / reply all / forward, delete to trash, flags and search.
- **HTML viewer with `cutefish-webkit`**: sanitized HTML (no scripts, Content-Security-Policy, remote content blocked by default,
  `cid:` images inlined, links opened externally); GLib event-loop bridge, which WebKit requires.
- **Diagnostics**: `mail.log`, `--debug`, explanatory errors; opt-in file fallback when there is no keyring (libsecret calls can no
  longer freeze the UI); form fields trimmed; CA-bundle fallbacks; 10 s connect timeout.
- **SMTP authentication follows what the server advertises** (fixes servers that only offer `AUTH LOGIN`, e.g. Infinitum);
  wrong-port detection (POP3/SMTP answering where IMAP was expected) with form validation.
- Verified against real Dovecot IMAP/SMTP, including strict certificate verification.

### v3 — POP3
- Full **POP3** (SSL/TLS 995, STLS 110; CAPA, UIDL, RETR, DELE) with local Sent/Drafts/Trash, "leave a copy on the server", UIDL
  de-duplication (nothing downloaded twice, even after local deletion) and at most 500 new messages per sync.
- Automatic migration of existing databases.
- First fix attempt for a crash when opening Trash (parameters by value, callback copies) — it turned out to be insufficient (see v4).

### v4 — Stability and identity
- **Root cause of the Trash crash (`std::bad_alloc`)**: invalid UTF-8 from spam headers and cached mail reached the toolkit's text
  widgets. All network and cached text is now sanitized and clamped; old caches are cleaned when read; impossible dates dropped;
  huge bodies truncated for display.
- **Automatic crash stack traces** (terminal and log) with function names.
- **App icon**: a mailbox with a little fish, SVG plus PNG 16–512 in the hicolor theme.
- Build fixes for stricter compilers: missing `#include`s audited across the whole project and verified with GCC 14.

### v5 — Languages
- **English by default, Spanish included**; **Mail ▸ Settings… (Ctrl+,)** to switch; saved in `settings.conf`; restart applies it
  (the new instance does not inherit the old Wayland connection). `--lang=` for one-off runs.
- All visible text goes through `tr()` with `%1` placeholders, including network errors and Reply/Forward text; connection-loss
  detection no longer depends on the language; language-aware date formats.
- `tools/check_translations.py` and tests run the whole suite in both languages.

### v6 — Icons, scrolling, installer and Gmail
- **Icons**: 25 custom glyphs (the Cutefish theme has no mail icons), `IconButton`, folder and message icons; icon-only toolbar buttons
  with tooltips; **X** and **floppy-disk** icons on Cancel/Save; `tools/check_glyphs.py`.
- **Account form scrolls** (sheet-style: scrolling fields, fixed buttons).
- **Installer**: `include(GNUInstallDirs)`, and the `.desktop` file is generated with the absolute executable path.
- **Gmail**: no duplicate copy in *Sent* (Gmail already saves it), app-password spaces removed; provider guide and OAuth2 roadmap.

### v7 — macOS Mail redesign
- **Translucent window with compositor blur**; only the sidebar shows the blurred backdrop, while the list and the reader are
  opaque panes. Falls back to an opaque grey sidebar if the compositor offers no blur.
- **Sectioned sidebar** (*Favorites*, then one section per account) with accent-coloured icons, unread badges and a soft selection;
  the toolkit's window buttons sit above it.
- **Unified mailboxes**: All Inboxes (opens by default), Flagged, All Drafts, All Sent.
- **List**: header with title and "N messages, M unread" (or "Syncing…"); four-line rows with sender, origin ("Inbox – account"), date,
  subject and a **two-line preview** fetched at sync time (first 4 KB over IMAP, computed locally for POP3); blue selection card,
  unread dot, flag and attachment icons.
- **Reader**: icon toolbar with tooltips and search, avatar with initials, "No Message Selected" state.
- **Refresh syncs every account** (folder list, inbox and the folder being viewed). Database migration adds the `preview` column.
- Controller tested under AddressSanitizer with unified-view navigation; new tests cover previews and cross-account queries.

## Screenshots

Without webkit (.deb Lite version)
<img width="1920" height="1080" alt="Screenshot 2026-12-25 at 20 06 00" src="./screenshots/Sin web kit ligth.png" />

<img width="1920" height="1080" alt="Screenshot 2026-12-25 at 20 06 00" src="./screenshots/Sin web kit dark.png" />

<img width="1384" height="924" alt="Screenshot 2026-12-25 at 20 01 37" src="./screenshots/Sin web kit expandida.png" />

With webkit
<img width="1384" height="924" alt="Screenshot 2026-12-25 at 20 02 43" src="./screenshots/Con webkit sin imagenes ligth.png" />

<img width="1384" height="924" alt="Screenshot 2026-12-25 at 20 02 43" src="./screenshots/Con webkit sin imagenes dark.png" />

<img width="1384" height="924" alt="Screenshot 2026-12-25 at 20 02 43" src="./screenshots/Con webkit sin imagenes expandida.png" />

<img width="1384" height="924" alt="Screenshot 2026-12-25 at 20 02 43" src="./screenshots/Con webkit con imagenes cargadas ligth.png" />