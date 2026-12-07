# CLIentWeb

<https://terminal9.neocities.org/clientweb.html>

ClientWeb is a desktop terminal/browser workspace built around Chromium 156
through CEF. Its embedded Blink engine renders ordinary CSS, images,
JavaScript, forms, media, and responsive layouts without launching an external
browser.

## Install

Install the Terminal9 plugin from a Terminal9 pane:

```sh
plugin "/path/to/clientweb-2.1-terminal9.bash"
```

Run the standalone terminal/browser window by executing the built binary:

```sh
./clientweb-app
```

Install it system-wide by copying it into `/usr/local/bin` together with its
CEF helper, which must sit next to the binary:

```sh
sudo cp clientweb-app cef-browser-helper.bin /usr/local/bin/
```

## Run

```sh
./clientweb https://example.com
./clientweb example.com
./clientweb "how do solar panels work"
./clientweb --search "how do solar panels work"
clientweb help
clientweb hash --algorithm sha256 ./archive.tar
```

##Commands

```sh
url https://example.com
url private https://example.com
add bookmark
bookmarks
bookmarks 2
hashfile --algorithm sha512 Downloads/archive.tar
help
history
history 5
back
forward
reload
private
private off
hide
unhide
clear history
close
exit
```

`hashfile [--algorithm TYPE] FILE...` and `clientweb hash` calculate file
digests; the default is SHA-256. Supported types are MD5, SHA-1,
SHA-224/256/384/512, SHA3-224/256/384/512, and BLAKE2b/BLAKE2s. MD5 and SHA-1
are provided for legacy compatibility, not security-sensitive integrity checks.

## Terminal9 Plugin

`clientweb-2.1-terminal9.bash` integrates ClientWeb with Terminal9's interactive
Bash shell. Terminal9 2.8.5's native GTK plugin ABI gives ClientWeb the full
window content area while preserving Terminal9's native window, titlebar,
File/Edit/View/Help menus, and window controls. ClientWeb contributes its Edit
and Web menus to the host menu bar; its browser controls and keyboard shortcuts
remain native.
Load the shell commands from a Terminal9 pane with:
(first download or clone repository)

```sh
plugin "/path/to/clientweb-2.1-terminal9.bash"
```

The `plugin` command loads the Bash functions in the current pane and saves a
copy for new panes. `clientweb <address>` and `url <address or search terms>`
open a new Terminal9 window in native-plugin takeover mode. ClientWeb fills the
window's application area, with its terminal prompt and interactive Chromium page
below it; Terminal9 retains its own window chrome and integrates ClientWeb's
Web menu into the host menu bar. Downloads, private contexts, browser tabs,
zoom, history, bookmarks, shortcuts, and hashing remain available.

The GTK module uses CEF windowless rendering instead of native child-window
embedding. Build it with `make clientweb-native-plugin`; the Bash command
builds it when needed and installs `clientweb-2.1-native.so` and
`cef-browser-helper.bin` to
`${XDG_CONFIG_HOME:-$HOME/.config}/terminal9/plugins` before launching
Terminal9 2.8.5 or newer. It removes the previous user-installed
`clientweb-native.so` and `clientweb-terminal9.bash`, and refuses to fall back
to a legacy WebKit checkout.
Legacy user launcher/module cleanup runs when the Bash launcher is loaded,
before the first browser launch. It also updates a known legacy
`~/.local/bin/clientweb` symlink to this checkout.

Terminal9 2.8.8 supports the cleanup manifest installed by this launcher.
Selecting it in `delete plugins` removes the installed Bash launcher, native
module, CEF helper, cleanup manifest, and registered Terminal9 plugin-data
directories. Source checkouts, the standalone command link, browser data under
the XDG data directory, logs, downloads, and the cached CEF SDK are retained.
Close running browser windows before uninstalling; loaded shell definitions
remain until the pane closes.

`clientweb_gui <address>` explicitly opens that standalone graphical app;
`clientweb_here <address>` is the optional text-only mode for the current pane.
`url private <address>` embeds a private ClientWeb workspace.
`hashfile [--algorithm TYPE] FILE...` hashes files in the current pane.

Set `CLIENTWEB_PLUGIN_ROOT` or `CLIENTWEB_LAUNCHER` to the 2.1 CEF checkout if
you move the ClientWeb files; legacy WebKit paths are never selected. Set
`TERMINAL9_BINARY` to the Terminal9 2.8.5 executable when using a custom build
or launching from outside Terminal9. Terminal9's shell history
remains separate from ClientWeb's website history.

In graphical ClientWeb mode, the webpage renders directly beneath the ClientWeb
terminal prompt in the Terminal9 window, with
no browser chrome around the page. It is an actual embedded browser page, not a
screenshot: links, forms, JavaScript, scrolling, and page controls remain
interactive. The terminal prompt stays visible above it. Press Ctrl+Shift+H or
run `hide` to hide the page while preserving its state; press Ctrl+Shift+O or
run `unhide` to restore it. Ctrl+Shift+T opens a browser-only tab.
New windows start with a three-row terminal above a browser that fills the
remaining space.
Ctrl+Shift+U is reserved by GTK/VTE for Unicode input. Press Ctrl+L while the
page is shown to enter another address. Use `back` and `forward` to navigate
this pane's page history; Alt+Left/Right provides the same navigation. `reload`
or F5 reloads the active browser page.
Right-click a link to open it in the current tab or choose **Open Link in New
ClientWeb Window**. Right-clicking an image offers **Open Image in New
ClientWeb Window**. Website-created tabs and user-initiated popups are routed
to browser-only tabs inside the existing browser section; the terminal pane
stays in place.
Website-created tabs preserve their opener/session relationship, similar to
Firefox. Automatic JavaScript pop-ups without a user action are blocked; the
click-opened links still work. This does not block in-page or video pre-roll
ads, which need an ad-filter ruleset.
If Chromium reports an unresponsive renderer, ClientWeb waits three seconds
for it to recover, then restarts the renderer and reloads the page once.
Press F5 to recover immediately. A reload can discard unsaved page state.
**Open Link in Private Window** to open a separate ClientWeb window with an
ephemeral browser context. All private tabs and windows in the running
ClientWeb session share the memory-only context, so site cookies can carry
across them; it is discarded when the private session ends. Tabs opened there
remain private, and its terminal prompt is pink.

In the terminal, use Ctrl+Shift+C / Ctrl+Shift+V or Ctrl+Insert / Shift+Insert
to copy and paste. Ctrl+Shift+A selects all terminal text. Ctrl+Shift+C copies
selected text; Ctrl+C interrupts the foreground process when no text is selected.
Browser pages and the address field retain their normal browser editing shortcuts.
Shift+Arrow extends a visible selection from the terminal cursor, wrapping
across rows; Ctrl+Shift+C copies it and Esc clears it.
Right-click the terminal for Copy, Paste, Select All, and Clear Selection. Use
the title-bar File, Edit, View, and Help menus for common actions. Choose
**Help → Keyboard Shortcuts** for the shortcut reference window.
Ctrl+T opens a terminal tab, Ctrl+Shift+T opens a browser tab, Ctrl+W opens a
new window, and Ctrl+Q closes the current window. Ctrl+Shift+Q closes all
ClientWeb windows; Ctrl+X closes all other windows, while Ctrl+Shift+X closes
child windows of the current window.
The titlebar has minimize, maximize/restore, and fullscreen controls. A compact
control strip remains available in fullscreen; exiting fullscreen restores the
window's prior size or maximized state. F11 toggles fullscreen too.
For the active webpage, Ctrl++ zooms in, Ctrl+- zooms out, and Ctrl+0 restores
the original zoom. Zoom is adjusted in 10% steps and bounded between 50% and
300%. Zoom settings are remembered per website origin across pages and tabs
for the lifetime of the running ClientWeb session. Left and right arrows seek
the focused or hovered HTML5 video by five seconds; editable fields retain
their normal arrow-key behavior.
Drag local files or folders onto the terminal to insert shell-quoted paths at
the current input cursor; the paths are not executed.

After a page finishes loading, its current address appears in a status line
below the terminal and above the browser pane. It stays separate from shell
output, so new prompts appear above it and it never enters Bash history or
terminal scrollback. Private-tab addresses remain in that tab's memory and
disappear when it closes.

Run `hide` to remove the browser section while retaining its loaded page,
scroll position, form state, and private mode. Run `unhide` to restore that
same page without reloading it. `close` also hides the browser and returns to
the full terminal, but ends a one-off private context. Browser-only tabs and
terminal/browser tabs each have an `x` close button. Typing `exit` closes the
current terminal tab; if it is the last tab, it closes the ClientWeb window.
`private` switches every browser tab in the current terminal pane to ephemeral
contexts and turns that pane's prompt pink; `private off` returns those tabs to
normal contexts and restores the default prompt color. Other terminal panes
are unaffected. While private mode is on, URLs, bookmarks, address-bar
navigation, and links stay out of website history. Bash history recording is
paused for that pane until `private off`; the `private` command itself is
removed when enabling the mode. `url private <address>` remains available for
a single private navigation and removes its URL command from Bash history.
Browser tabs opened in a private window inherit private mode by default.
Private windows stay private; `private off` is available in normal windows and
only changes the current terminal pane's browser tabs.
Ephemeral site data is memory-backed, but Linux may swap memory and downloaded
files are saved to disk.

Downloads open a Save dialog, defaulting to `~/Downloads`; ClientWeb creates
that directory if needed and prompts before overwriting a file. Download
progress appears in a status line below the terminal. Downloads remain on disk
even when started in private mode.

`history` lists normal website visits, newest first. `history 5` deletes entry
5 and its matching legacy URL command from Bash history. `clear history`
removes website history and clears the embedded Bash history file; it does not
modify `.bashrc`. Normal website visits are stored in
`~/.local/share/clientweb/history.txt` with owner-only permissions. Private
browsing does not hide your network activity from websites or your network.

`add bookmark` saves the currently displayed normal page. Private pages cannot
be bookmarked. `bookmarks` shows a numbered list and prompts for a selection;
press Enter to cancel. `bookmarks 2` opens bookmark 2 directly. Bookmarks are
stored separately in `~/.local/share/clientweb/bookmarks.tsv`.
You can also run `clientweb https://example.com` from a regular terminal to
start ClientWeb with that page already displayed.

The native Terminal9 plugin enables interaction diagnostics by default; the
standalone build enables them with `CLIENTWEB_DEBUG=1`. Logs have UTC
timestamps, monotonic timestamps, PID, and severity. They record page-load and
Chromium renderer responsiveness/recovery transitions, first-frame rendering,
key-triggered reloads, and
rate-limited pointer, click, scroll, focus, hover, and GTK-grab observations.
Normal-page logs include only scheme/host/port; private page origins are
redacted, and paths, queries, and fragments are not logged. Files are created
with mode `0600` under `$XDG_STATE_HOME/clientweb/` (normally
`~/.local/state/clientweb/`). Set `CLIENTWEB_DEBUG_LOG=/path/to/file` to choose
a log path. If file setup or writes fail, diagnostics fall back to stderr.
Set `CLIENTWEB_DEBUG=0` to disable debug-level events; errors still go to
stderr.

For stability, ClientWeb uses CEF windowless software rendering by default.
Set `CLIENTWEB_ENABLE_GPU=1` to opt into Chromium GPU acceleration; this caused
GPU-process crashes on the current host and may be less reliable here.

For a text-only session inside the terminal, use Lynx:

```sh
./clientweb --text https://example.com
./clientweb --dump https://example.com
```

## Requirements

- Python 3
- `g++`, Make, pkg-config, GTK 3, and VTE development files
- CEF 156 / Chromium 156 runtime files (the project Makefile expects the
  distribution under `~/.cache/clientweb/cef/`)
- Optional: Lynx for `--text` and `--dump` (`sudo apt install lynx`)

On Debian or Ubuntu, install the build/runtime packages with:

```sh
sudo apt install build-essential pkg-config libgtk-3-dev libvte-2.91-dev
```

No clientweb account, API key, or tracking service is used. URLs are passed
to the embedded Chromium engine.

The native app is built automatically on first launch. To build it manually,
run `make`.

The `url`, `private`, `private off`, `add bookmark`, `bookmarks`, `history`,
`back`, `forward`, `reload`, `clear history`, and `close` commands are available in
ClientWeb's embedded Bash shell. The Bash `exit` command closes the current tab
or the window when it is the last tab. `--text` opens a Lynx session instead
of the graphical app.
