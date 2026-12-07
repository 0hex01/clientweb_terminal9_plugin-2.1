# ClientWeb 2.0 Chromium Port

This tree is the isolated 2.1 port. The 1.0 standalone and plugin trees remain
unchanged.

The latest incident log, `debug-3402832.log`, confirms that WebKitGTK marked
the private page's content process unresponsive. GTK continued receiving input;
the watchdog terminated the WebKit process and the page loaded again. This is
a renderer stall, not a lost desktop pointer.

## Engine choice

Chrome itself is not an embeddable library. Chrome uses Blink, and the
Chromium Embedded Framework (CEF) exposes that engine to native applications.
This port targets CEF 156 / Chromium 156, matching the installed Chromium
version. CEF runs its browser process in ClientWeb and uses
`cef-browser-helper.bin` for Chromium subprocesses. Browser pixels are
delivered through CEF windowless rendering and painted into GTK drawing areas
with Cairo, rather than embedding a native child window. GPU acceleration is
disabled by default because it crashes on this host; set
`CLIENTWEB_ENABLE_GPU=1` to opt in.

The 1.0 WebKitGTK projects remain as source checkouts, but 2.1 does not
silently fall back to WebKit. The CEF SDK stays in the user cache. The plugin
launcher installs the subprocess helper alongside `clientweb-2.1-native.so`,
removes the old user-installed module and Bash launcher, and uses the distinct
native plugin ID `clientweb-2.1`.

## Port status

The CEF backend is connected to the existing GTK/VTE application. It currently
implements:

- Normal contexts and shared in-memory private contexts.
- Navigation, tabs, history, reload/recovery, per-site zoom, and video seeking.
- Downloads, page title/status, user-initiated popups, and link/image context
  actions that open ClientWeb windows.
- GTK pointer, keyboard, and clipboard input, plus the existing terminal,
  menus, titlebar controls, and native plugin ABI.

The app and native plugin build, and the regression suite covers versioned
module selection and legacy-install cleanup.
Before replacing 1.0, live-test Terminal9 takeover, private data isolation,
downloads, popup/context-menu behavior, video seeking, and renderer recovery.
Wayland operation and concurrent persistent-profile behavior also need
additional validation.

CEF binary distributions are kept in the user cache, not copied into this
source tree. The SDK checksum and build are verified separately.
