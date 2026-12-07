#!/usr/bin/python3
"""Live GTK/CEF regression test (X11 desktop, xdotool, GI Gtk/Atspi required).

Usage: /usr/bin/python3 tests/browser_smoke.py /path/to/terminal9
Build clientweb-native-plugin first. Uses a local HTTP fixture, temporary HOME
and profiles, and closes only its own test process. It briefly uses the pointer
and keyboard, so avoid interacting with the test window while it runs.
"""
import collections
import http.server
import json
import os
from pathlib import Path
import socket
import subprocess
import sys
import tempfile
import threading
import time

import gi
gi.require_version("Atspi", "2.0")
gi.require_version("Gtk", "3.0")
gi.require_version("Gdk", "3.0")
from gi.repository import Atspi, Gdk, GLib, Gtk

ROOT = Path(__file__).resolve().parents[1]
PAGE = b"""<!doctype html><title>Browser regression fixture</title>
<style>body{margin:20px;font:20px sans-serif}input{font:24px sans-serif;
width:500px}a{display:block;margin:20px 0}#space{height:2400px}</style>
<input id="text"><a href="/target">Navigation link</a>
<a href="/download">Download fixture</a><div id="space"></div>
<script>
const box=document.querySelector('input');
function report(){fetch('/state',{method:'POST',body:JSON.stringify({
path:location.pathname,value:box.value,focus:document.activeElement.id,
scroll:scrollY,cookie:document.cookie,ratio:devicePixelRatio})})}
box.oninput=report;window.onscroll=report;window.onkeyup=report;
report();
</script>"""
STATE = {}
VISITS = collections.Counter()
DOWNLOAD = b"CLIentWeb download regression fixture\n"


class Handler(http.server.BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_GET(self):
        VISITS[self.path] += 1
        self.send_response(200)
        if self.path == "/download":
            self.send_header("Content-Type", "application/octet-stream")
            self.send_header("Content-Disposition", 'attachment; filename="fixture.txt"')
            body = DOWNLOAD
        else:
            self.send_header("Content-Type", "text/html")
            body = PAGE
        self.end_headers()
        self.wfile.write(body)

    def do_POST(self):
        value = json.loads(self.rfile.read(int(self.headers["Content-Length"])))
        STATE[value["path"]] = value
        self.send_response(204)
        self.end_headers()


def wait(check, description):
    deadline = time.monotonic() + 15
    while time.monotonic() < deadline:
        context = GLib.MainContext.default()
        while context.pending():
            context.iteration(False)
        result = check()
        if result:
            return result
        time.sleep(.1)
    raise AssertionError("Timed out: " + description)


def xdo(*args):
    return subprocess.check_output(["xdotool", *map(str, args)], text=True).strip()


def walk(node):
    yield node
    for i in range(node.get_child_count()):
        child = node.get_child_at_index(i)
        if child:
            yield from walk(child)


def rect(node):
    return node.get_component_iface().get_extents(Atspi.CoordType.SCREEN)


def visible(node):
    r = rect(node)
    return r.x >= 0 and r.y >= 0 and r.width > 1 and r.height > 1


def main(host):
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    base = f"http://127.0.0.1:{server.server_port}"
    with tempfile.TemporaryDirectory(prefix="clientweb-smoke-") as tmp:
        home = Path(tmp)
        env = os.environ.copy()
        env.update(HOME=tmp, XDG_CONFIG_HOME=str(home / "config"),
                   XDG_DATA_HOME=str(home / "data"), XDG_STATE_HOME=str(home / "state"),
                   TERMINAL9_WINDOW_PLUGIN="clientweb-2.1",
                   TERMINAL9_NATIVE_PLUGIN_DIR=str(ROOT),
                   CLIENTWEB_CEF_HELPER=str(ROOT / "cef-browser-helper.bin"),
                   CLIENTWEB_INITIAL_URL=base + "/normal",
                   CLIENTWEB_INITIAL_PRIVATE="0", CLIENTWEB_DEBUG="1",
                   GTK_MODULES="gail:atk-bridge", NO_AT_BRIDGE="0")
        with (home / "stderr.log").open("w") as log:
            process = subprocess.Popen([host], env=env, stdout=log, stderr=log)
            try:
                desktop = Atspi.get_desktop(0)
                def find_app():
                    for i in range(desktop.get_child_count()):
                        item = desktop.get_child_at_index(i)
                        if item.get_process_id() == process.pid:
                            return item
                app = wait(find_app, "GTK application")
                wait(lambda: "/normal" in STATE, "initial page")
                window = xdo("search", "--onlyvisible", "--pid", process.pid).splitlines()[0]
                xdo("windowactivate", "--sync", window)
                runtime = Path(os.environ.get("XDG_RUNTIME_DIR", "/run/user/" + str(os.getuid())))
                control = wait(lambda: next(runtime.glob(f"clientweb-{process.pid}-1-*.sock"), None),
                               "control socket")

                def ipc(message):
                    with socket.socket(socket.AF_UNIX) as connection:
                        connection.settimeout(3)
                        connection.connect(str(control))
                        connection.sendall((message + "\n").encode())
                        if message.startswith("__CLIENTWEB_PRIVATE_MODE"):
                            assert connection.recv(256) == b"OK\n"

                def find(role, name=None):
                    return next((n for n in walk(app)
                                 if n.get_role_name() == role
                                 and (name is None or n.get_name() == name)
                                 and visible(n)), None)

                def click_view(x, y, button=1):
                    view = wait(lambda: find("drawing area"), "browser drawing area")
                    r = rect(view)
                    xdo("mousemove", r.x + x, r.y + y, "click", button)

                def type_check(path, text):
                    wait(lambda: path in STATE, path)
                    click_view(90, 35)
                    xdo("key", "--clearmodifiers", "ctrl+a")
                    xdo("type", "--clearmodifiers", "--delay", 25, text)
                    wait(lambda: STATE.get(path, {}).get("value") == text, "typing " + path)

                type_check("/normal", "Normal text")
                ipc("__CLIENTWEB_PRIVATE_MODE_ON__")
                ipc(base + "/private")
                type_check("/private", "Private text")
                ipc("__CLIENTWEB_PRIVATE_MODE_OFF__")
                ipc(base + "/returned")
                type_check("/returned", "Back to normal")
                print("PASS typing before, during, and after private mode", flush=True)

                # Copy/paste and address shortcuts must reach the right handler.
                xdo("key", "--clearmodifiers", "ctrl+a", "ctrl+c", "End", "ctrl+v")
                wait(lambda: STATE["/returned"]["value"] == "Back to normalBack to normal",
                     "browser copy/paste")
                xdo("key", "--clearmodifiers", "ctrl+l")
                address = wait(lambda: find("text"), "address bar shortcut")
                xdo("type", "--clearmodifiers", base + "/address")
                xdo("key", "Return")
                wait(lambda: "/address" in STATE, "address navigation")
                print("PASS clipboard and address bar", flush=True)

                def menu(label, y=95):
                    click_view(100, y, 3)
                    item = wait(lambda: find("menu item", label), label)
                    r = rect(item)
                    xdo("mousemove", r.x + r.width // 2, r.y + r.height // 2, "click", 1)

                menu("Copy Link Address")
                clipboard = Gtk.Clipboard.get(Gdk.SELECTION_CLIPBOARD)
                wait(lambda: clipboard.wait_for_text() == base + "/target", "copy link action")
                menu("Open Link in This Tab")
                wait(lambda: "/target" in STATE, "current-tab action")
                before = VISITS["/target"]
                menu("Open in New Tab")
                wait(lambda: VISITS["/target"] > before, "new-tab action")
                print("PASS link copy, current tab, new tab menu actions", flush=True)

                click_view(600, 200)
                xdo("click", "--repeat", 4, "--delay", 80, 5)
                wait(lambda: STATE["/target"]["scroll"] > 0, "page scrolling")
                xdo("key", "--clearmodifiers", "ctrl+Home")
                wait(lambda: STATE["/target"]["scroll"] == 0, "scroll to top")
                menu("Save Link As...", 145)
                wait(lambda: find("file chooser", "Save Download"), "save dialog")
                xdo("key", "--clearmodifiers", "ctrl+l")
                destination = home / "saved.txt"
                xdo("type", "--clearmodifiers", str(destination))
                xdo("key", "Return")
                wait(lambda: destination.exists() and destination.read_bytes() == DOWNLOAD,
                     "saved download bytes")
                print("PASS scrolling and Save Link As download", flush=True)
            except Exception:
                for path in (home / "state/clientweb").glob("*.log"):
                    print(path.read_text()[-5000:], file=sys.stderr)
                print((home / "stderr.log").read_text()[-2000:], file=sys.stderr)
                raise
            finally:
                process.terminate()
                try:
                    process.wait(timeout=8)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait()
                server.shutdown()


if __name__ == "__main__":
    if len(sys.argv) != 2:
        raise SystemExit(__doc__)
    main(str(Path(sys.argv[1]).resolve()))
