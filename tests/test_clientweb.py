import importlib.util
from importlib.machinery import SourceFileLoader
import contextlib
import hashlib
import io
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest
from unittest.mock import patch


SCRIPT = Path(__file__).resolve().parents[1] / "clientweb"
PROJECT = SCRIPT.parent
loader = SourceFileLoader("clientweb", str(SCRIPT))
spec = importlib.util.spec_from_loader("clientweb", loader)
clientweb = importlib.util.module_from_spec(spec)
spec.loader.exec_module(clientweb)


class TargetTests(unittest.TestCase):
    def test_v2_backend_uses_cef_windowless_rendering(self):
        source = (PROJECT / "clientweb-app.cpp").read_text(encoding="utf-8")
        makefile = (PROJECT / "Makefile").read_text(encoding="utf-8")
        self.assertIn("CefInitialize", source)
        self.assertIn("windowless_rendering_enabled", source)
        self.assertIn("SetAsWindowless", source)
        self.assertIn("GDK_KEY_PRESS_MASK | GDK_KEY_RELEASE_MASK", source)
        self.assertIn("bool ClientWebCefView::RunContextMenu", source)
        self.assertIn("gtk_menu_popup_at_pointer", source)
        self.assertIn("TakeContextMenuTriggerEvent", source)
        self.assertIn("gdk_event_copy", source)
        self.assertIn("append_gtk_context_command", source)
        self.assertIn('"Open Link in This Tab"', source)
        self.assertIn('"Save Link As..."', source)
        self.assertIn("is_direct_video_file_url", source)
        self.assertIn("StartDownload(url)", source)
        self.assertIn("void ClientWebCefView::OnPaint", source)
        self.assertIn("cef-browser-helper.bin", source)
        self.assertIn('"clientweb-2.0"', source)
        self.assertIn("CLIENTWEB_ENABLE_GPU", source)
        self.assertNotIn('dlopen("libwebkit2gtk-4.1.so.0"', source)
        self.assertIn("-lcef", makefile)

    def test_clientweb_help_lists_embedded_commands_and_shortcuts(self):
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            self.assertEqual(clientweb.main(["help"]), 0)
        for command in ("url <address>", "url private <address>", "history",
                        "add bookmark", "bookmarks", "clear history", "close",
                        "hide", "unhide",
                        "back", "forward",
                        "Open link in this tab or a new browser tab",
                        "Copy link address",
                        "private", "private off",
                        "Open link in a private window",
                        "hashfile [--algorithm TYPE] FILE...",
                        "exit", "Ctrl+L", "Ctrl+Shift+H", "Ctrl+Shift+O",
                        "Ctrl+Shift+C", "Ctrl+Shift+V",
                        "Ctrl+Shift+A", "Shift+Insert", "Drag local files",
                        "Shift+Arrow", "Esc", "Ctrl+R", "F5",
                        "Ctrl++", "Ctrl+-", "Ctrl+0"):
            self.assertIn(command, output.getvalue())

    def test_hash_command_defaults_to_sha256_and_accepts_standard_types(self):
        payload = b"ClientWeb file hashing test\n"
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "file with spaces.bin"
            path.write_bytes(payload)
            for requested, algorithm in (
                    (None, "sha256"),
                    ("md5", "md5"),
                    ("sha-1", "sha1"),
                    ("sha3_256", "sha3_256"),
                    ("blake2s", "blake2s")):
                with self.subTest(algorithm=requested or "default"):
                    args = ["hash"]
                    if requested:
                        args.extend(["--algorithm", requested])
                    args.append(str(path))
                    output = io.StringIO()
                    with contextlib.redirect_stdout(output):
                        self.assertEqual(clientweb.main(args), 0)
                    expected = hashlib.new(algorithm, payload).hexdigest()
                    self.assertIn(expected, output.getvalue())

    def test_hash_command_continues_after_missing_path(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "available.txt"
            path.write_text("available", encoding="utf-8")
            output = io.StringIO()
            errors = io.StringIO()
            with contextlib.redirect_stdout(output), \
                 contextlib.redirect_stderr(errors):
                status = clientweb.main(
                    ["hash", str(Path(directory) / "missing.txt"), str(path)])
            self.assertEqual(status, 1)
            self.assertIn(hashlib.sha256(b"available").hexdigest(),
                          output.getvalue())
            self.assertIn("cannot hash", errors.getvalue())

    def test_https_host_and_local_http(self):
        self.assertEqual(clientweb.normalize_target("example.com"),
                         "https://example.com")
        self.assertEqual(clientweb.normalize_target("localhost:8080"),
                         "http://localhost:8080")

    def test_search_and_local_file(self):
        self.assertEqual(clientweb.normalize_target("some useful topic"),
                         "https://duckduckgo.com/?q=some+useful+topic")
        self.assertEqual(clientweb.normalize_target("./page.html"),
                         (Path("./page.html").resolve()).as_uri())

    def test_rejects_unsafe_or_malformed_targets(self):
        with self.assertRaises(ValueError):
            clientweb.normalize_target("javascript:alert(1)")
        with self.assertRaises(ValueError):
            clientweb.normalize_target("https://user:password@example.com")
        with self.assertRaises(ValueError):
            clientweb.normalize_target("https:///missing-host")

    def test_gui_launches_the_embedded_terminal_browser_app(self):
        with patch.dict(os.environ, {"DISPLAY": ":99"}), \
             patch.object(clientweb, "ensure_app", return_value=True), \
             patch.object(clientweb.subprocess, "Popen") as launch:
            status = clientweb.launch_app("https://example.com")
        self.assertEqual(status, 0)
        self.assertEqual(launch.call_args.args[0],
                         [str(clientweb.APP_BINARY), "https://example.com"])
        self.assertTrue(launch.call_args.kwargs["start_new_session"])

    def test_gui_launch_explains_missing_display(self):
        with patch.dict(os.environ, {}, clear=True), \
             patch.object(clientweb, "ensure_app") as ensure:
            status = clientweb.launch_app("https://example.com")
        self.assertEqual(status, 1)
        ensure.assert_not_called()

    def test_cli_command_sends_url_into_the_current_clientweb_window(self):
        class FakeSocket:
            def __init__(self):
                self.message = None

            def __enter__(self):
                return self

            def __exit__(self, *_args):
                return False

            def connect(self, path):
                self.path = path

            def sendall(self, message):
                self.message = message

        fake_socket = FakeSocket()
        with patch.dict(os.environ, {"CLIENTWEB_SOCKET": "/tmp/clientweb.sock"}), \
             patch.object(clientweb.socket, "socket", return_value=fake_socket):
            status = clientweb.open_target("https://example.com")
        self.assertEqual(status, 0)
        self.assertEqual(fake_socket.message, b"https://example.com\n")

    def test_private_url_uses_private_ipc_message(self):
        class FakeSocket:
            def __enter__(self):
                return self

            def __exit__(self, *_args):
                return False

            def connect(self, _path):
                pass

            def sendall(self, message):
                self.message = message

        fake_socket = FakeSocket()
        with patch.dict(os.environ, {"CLIENTWEB_SOCKET": "/tmp/clientweb.sock"}), \
             patch.object(clientweb.socket, "socket", return_value=fake_socket):
            status = clientweb.open_target("https://example.com", private=True)
        self.assertEqual(status, 0)
        self.assertEqual(fake_socket.message,
                         b"__CLIENTWEB_PRIVATE__\thttps://example.com\n")

    def test_regular_url_from_private_pane_uses_selected_pane_socket(self):
        class FakeSocket:
            def __enter__(self):
                return self

            def __exit__(self, *_args):
                return False

            def connect(self, _path):
                pass

            def sendall(self, message):
                self.message = message

        fake_socket = FakeSocket()
        with patch.dict(os.environ, {
                "CLIENTWEB_PRIVATE_MODE": "1",
                "CLIENTWEB_SOCKET": "/tmp/clientweb-private-pane.sock"}), \
             patch.object(clientweb.socket, "socket",
                          return_value=fake_socket), \
             patch.object(clientweb, "launch_app") as launch:
            status = clientweb.open_target("https://example.com")
        self.assertEqual(status, 0)
        self.assertEqual(fake_socket.message, b"https://example.com\n")
        launch.assert_not_called()

    def test_private_url_launches_with_private_flag_without_existing_app(self):
        with patch.dict(os.environ, {}, clear=True), \
             patch.object(clientweb, "launch_app", return_value=0) as launch:
            status = clientweb.open_target("https://example.com", private=True)
        self.assertEqual(status, 0)
        launch.assert_called_once_with("https://example.com", private=True)

    def test_private_pane_socket_failure_does_not_open_another_window(self):
        with patch.dict(os.environ, {
                "CLIENTWEB_PRIVATE_MODE": "1",
                "CLIENTWEB_SOCKET": "/tmp/missing-clientweb.sock"}), \
             patch.object(clientweb.socket, "socket",
                          side_effect=OSError("socket unavailable")), \
             patch.object(clientweb, "launch_app") as launch:
            status = clientweb.open_target("https://example.com")
        self.assertEqual(status, 1)
        launch.assert_not_called()

    def test_close_command_sends_hide_page_control(self):
        class FakeSocket:
            def __enter__(self):
                return self

            def __exit__(self, *_args):
                return False

            def connect(self, _path):
                pass

            def sendall(self, message):
                self.message = message

        fake_socket = FakeSocket()
        with patch.dict(os.environ, {"CLIENTWEB_SOCKET": "/tmp/clientweb.sock"}), \
             patch.object(clientweb.socket, "socket", return_value=fake_socket):
            status = clientweb.main(["--close"])
        self.assertEqual(status, 0)
        self.assertEqual(fake_socket.message, b"__CLIENTWEB_CLOSE__\n")

    def test_hide_and_unhide_preserve_the_current_page_control_path(self):
        class FakeSocket:
            def __enter__(self):
                return self

            def __exit__(self, *_args):
                return False

            def connect(self, _path):
                pass

            def sendall(self, message):
                self.message = message

        for option, expected in (
                ("--hide", b"__CLIENTWEB_HIDE__\n"),
                ("--unhide", b"__CLIENTWEB_UNHIDE__\n")):
            with self.subTest(option=option):
                fake_socket = FakeSocket()
                with patch.dict(os.environ,
                                {"CLIENTWEB_SOCKET": "/tmp/clientweb.sock"}), \
                     patch.object(clientweb.socket, "socket",
                                  return_value=fake_socket):
                    status = clientweb.main([option])
                self.assertEqual(status, 0)
                self.assertEqual(fake_socket.message, expected)

    def test_back_and_forward_commands_send_pane_navigation_requests(self):
        class FakeSocket:
            def __enter__(self):
                return self

            def __exit__(self, *_args):
                return False

            def connect(self, _path):
                pass

            def sendall(self, message):
                self.message = message

        for option, expected in (
                ("--back", b"__CLIENTWEB_BACK__\n"),
                ("--forward", b"__CLIENTWEB_FORWARD__\n")):
            with self.subTest(option=option):
                fake_socket = FakeSocket()
                with patch.dict(os.environ,
                                {"CLIENTWEB_SOCKET": "/tmp/clientweb-tab.sock"}), \
                     patch.object(clientweb.socket, "socket",
                                  return_value=fake_socket):
                    self.assertEqual(clientweb.main([option]), 0)
                self.assertEqual(fake_socket.message, expected)

    def test_reload_command_waits_for_socket_acknowledgement(self):
        class FakeSocket:
            def __enter__(self):
                return self

            def __exit__(self, *_args):
                return False

            def connect(self, _path):
                pass

            def settimeout(self, seconds):
                self.timeout = seconds

            def sendall(self, message):
                self.message = message

            def recv(self, _size):
                return b"OK\n"

        fake_socket = FakeSocket()
        with patch.dict(os.environ,
                        {"CLIENTWEB_SOCKET": "/tmp/clientweb-tab.sock"}), \
             patch.object(clientweb.socket, "socket",
                          return_value=fake_socket):
            self.assertEqual(clientweb.main(["--reload"]), 0)
        self.assertEqual(fake_socket.message, b"__CLIENTWEB_RELOAD__\n")
        self.assertEqual(fake_socket.timeout, 3)

    def test_private_mode_commands_wait_for_and_confirm_pane_changes(self):
        class FakeSocket:
            def __enter__(self):
                return self

            def __exit__(self, *_args):
                return False

            def connect(self, _path):
                pass

            def settimeout(self, _seconds):
                pass

            def sendall(self, message):
                self.message = message

            def recv(self, _size):
                return b"OK\n"

        for option, expected in (
                ("--private-mode-on", b"__CLIENTWEB_PRIVATE_MODE_ON__\n"),
                ("--private-mode-off", b"__CLIENTWEB_PRIVATE_MODE_OFF__\n")):
            with self.subTest(option=option):
                fake_socket = FakeSocket()
                with patch.dict(os.environ,
                                {"CLIENTWEB_SOCKET": "/tmp/clientweb-tab.sock"}), \
                     patch.object(clientweb.socket, "socket",
                                  return_value=fake_socket):
                    self.assertEqual(clientweb.main([option]), 0)
                self.assertEqual(fake_socket.message, expected)

    @unittest.skipUnless(shutil.which("lynx"), "Lynx is not installed")
    def test_dump_renders_a_local_html_page(self):
        with tempfile.TemporaryDirectory() as directory:
            page = Path(directory) / "page.html"
            page.write_text(
                "<title>ClientWeb fixture</title><h1>Readable heading</h1>"
                "<p>Terminal rendering works.</p>",
                encoding="utf-8",
            )
            result = subprocess.run(
                [str(SCRIPT), "--dump", str(page)],
                check=True, capture_output=True, text=True,
            )
        self.assertIn("Readable heading", result.stdout)
        self.assertIn("Terminal rendering works.", result.stdout)

    def test_website_history_lists_newest_first_and_deletes_by_number(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "history.txt"
            with patch.object(clientweb, "history_file", return_value=path):
                clientweb.write_history(["https://one.example",
                                         "https://two.example",
                                         "https://three.example"])
                output = io.StringIO()
                with contextlib.redirect_stdout(output):
                    self.assertEqual(clientweb.handle_history("list"), 0)
                self.assertEqual(output.getvalue().splitlines(),
                                 ["1\thttps://three.example",
                                  "2\thttps://two.example",
                                  "3\thttps://one.example"])
                self.assertEqual(clientweb.handle_history("delete", 2), 0)
                self.assertEqual(clientweb.read_history(),
                                 ["https://one.example", "https://three.example"])
                self.assertEqual(clientweb.handle_history("clear"), 0)
                self.assertEqual(clientweb.read_history(), [])

    def test_bookmarks_list_newest_first_and_open_by_number(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "bookmarks.tsv"
            with patch.object(clientweb, "bookmarks_file", return_value=path):
                clientweb.save_bookmark("First", "https://one.example")
                clientweb.save_bookmark("Second", "https://two.example")
                output = io.StringIO()
                with contextlib.redirect_stdout(output):
                    entries = clientweb.list_bookmarks()
                self.assertEqual(entries[0], ("Second", "https://two.example"))
                self.assertIn("1\tSecond\thttps://two.example", output.getvalue())
                with patch.object(clientweb, "open_target", return_value=0) as opener:
                    self.assertEqual(clientweb.open_bookmark(1), 0)
                opener.assert_called_once_with("https://two.example")

    def test_add_bookmark_saves_current_page_from_app_reply(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "bookmarks.tsv"
            with patch.object(clientweb, "bookmarks_file", return_value=path), \
                 patch.object(clientweb, "request_current_app",
                              return_value="OK\tExample Domain\thttps://example.com"):
                self.assertEqual(clientweb.add_current_bookmark(), 0)
                self.assertEqual(clientweb.read_bookmarks(),
                                 [("Example Domain", "https://example.com")])

    def test_bookmarks_command_opens_selected_entry(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "bookmarks.tsv"
            with patch.object(clientweb, "bookmarks_file", return_value=path), \
                 patch.object(clientweb, "open_target", return_value=0) as opener:
                clientweb.save_bookmark("Example", "https://example.com")
                self.assertEqual(clientweb.main(["bookmarks", "1"]), 0)
            opener.assert_called_once_with("https://example.com")


if __name__ == "__main__":
    unittest.main()
