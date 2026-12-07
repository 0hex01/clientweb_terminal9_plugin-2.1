import os
import subprocess
import tempfile
import unittest
from pathlib import Path


PLUGIN = Path(__file__).resolve().parents[1] / "clientweb-2.1-terminal9.bash"


class Terminal9PluginTests(unittest.TestCase):
    def setup_fake_tools(self, directory):
        root = Path(directory)
        launcher = root / "clientweb"
        launcher.write_text(
            "#!/bin/bash\n"
            'if [[ $1 == --normalize-target ]]; then printf "normalized:%s\\n" "$2"; '
            "else printf 'launcher'; printf ' <%s>' \"$@\"; printf '\\n'; fi\n",
            encoding="utf-8")
        launcher.chmod(0o755)
        (root / "clientweb-app.cpp").write_text("// source\n", encoding="utf-8")
        (root / "Makefile").write_text("# test fixture\n", encoding="utf-8")
        cef_dir = root / "cef"
        cef_dir.mkdir()
        (cef_dir / "cef_browser_helper.cpp").write_text(
            "// helper source\n", encoding="utf-8")
        module = root / "clientweb-native.so"
        module.write_bytes(b"test module")
        helper = root / "cef-browser-helper.bin"
        helper.write_bytes(b"test helper")
        helper.chmod(0o755)
        terminal9 = root / "terminal9"
        terminal9.write_text(
            "#!/bin/bash\n"
            'printf "plugin=%s\\nmodule_dir=%s\\nurl=%s\\nprivate=%s\\n" '
            '"$TERMINAL9_WINDOW_PLUGIN" "$TERMINAL9_NATIVE_PLUGIN_DIR" '
            '"$CLIENTWEB_INITIAL_URL" '
            '"$CLIENTWEB_INITIAL_PRIVATE"\n',
            encoding="utf-8")
        terminal9.chmod(0o755)
        return launcher, module, terminal9

    def invoke(self, *arguments, launcher=None, terminal9=None, extra_env=None):
        environment = os.environ.copy()
        for name in (
            "CLIENTWEB_PLUGIN_ROOT", "CLIENTWEB_LAUNCHER",
            "TERMINAL9_BINARY", "TERMINAL9_BIN",
            "TERMINAL9_NATIVE_PLUGIN_SUPPORTED", "TERMINAL9_PANE_SOCKET",
            "TERMINAL9_NATIVE_PLUGIN_DIR",
        ):
            environment.pop(name, None)
        environment["HOME"] = "/tmp/clientweb-terminal9-plugin-test-home"
        config = tempfile.TemporaryDirectory(prefix="clientweb-plugin-test-")
        self.addCleanup(config.cleanup)
        self.config_home = Path(config.name)
        environment["XDG_CONFIG_HOME"] = config.name
        if launcher:
            environment["CLIENTWEB_LAUNCHER"] = str(launcher)
        if terminal9:
            environment["TERMINAL9_BINARY"] = str(terminal9)
        if extra_env:
            environment.update(extra_env)
        return subprocess.run(
            ["bash", "--noprofile", "--norc", "-c",
             'source "$1"; shift; "$@"', "plugin-test", str(PLUGIN),
             *arguments],
            capture_output=True, text=True, env=environment, check=False)

    def test_clientweb_selects_native_module_and_initial_uri(self):
        with tempfile.TemporaryDirectory() as directory:
            launcher, module, terminal9 = self.setup_fake_tools(directory)
            result = self.invoke("clientweb", "https://example.com/a?b=c",
                                 launcher=launcher, terminal9=terminal9)

        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("plugin=clientweb-2.1\n", result.stdout)
        self.assertIn(
            f"module_dir={self.config_home / 'terminal9/plugins'}\n",
            result.stdout)
        self.assertIn("url=normalized:https://example.com/a?b=c\n", result.stdout)
        self.assertIn("private=0\n", result.stdout)

    def test_versioned_checkout_precedes_legacy_checkout_for_copied_launcher(self):
        with tempfile.TemporaryDirectory() as directory:
            home = Path(directory)
            copied_plugin_dir = home / ".config/terminal9/plugins"
            copied_plugin_dir.mkdir(parents=True)
            copied_launcher = copied_plugin_dir / "clientweb-2.1-terminal9.bash"
            copied_launcher.write_bytes(PLUGIN.read_bytes())

            versioned = home / "CascadeProjects/clientweb_terminal9_plugin-2.1"
            legacy = home / "CascadeProjects/clientweb_terminal9_plugin"
            for root in (versioned, legacy):
                root.mkdir(parents=True)
                launcher = root / "clientweb"
                launcher.write_text("#!/bin/bash\nexit 0\n", encoding="utf-8")
                launcher.chmod(0o755)
            (versioned / "clientweb-app.cpp").write_text("// CEF\n")
            (versioned / "cef").mkdir()
            (versioned / "cef/cef_browser_helper.cpp").write_text("// CEF\n")

            result = subprocess.run(
                ["bash", "--noprofile", "--norc", "-c",
                 'source "$1"; _terminal9_clientweb_resolve_root',
                 "plugin-test", str(copied_launcher)],
                capture_output=True, text=True,
                env={"HOME": str(home), "PATH": os.environ.get("PATH", "")},
                check=False)

        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout.strip(), str(versioned))

    def test_stale_legacy_root_override_does_not_select_legacy(self):
        with tempfile.TemporaryDirectory() as directory:
            launcher, _, terminal9 = self.setup_fake_tools(directory)
            legacy = Path(directory) / "legacy"
            legacy.mkdir()
            old_launcher = legacy / "clientweb"
            old_launcher.write_text(
                "#!/bin/bash\necho legacy\n", encoding="utf-8")
            old_launcher.chmod(0o755)
            result = self.invoke(
                "clientweb", "https://example.com", launcher=launcher,
                terminal9=terminal9,
                extra_env={"CLIENTWEB_PLUGIN_ROOT": str(legacy)})

        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("plugin=clientweb-2.1\n", result.stdout)
        self.assertNotIn("legacy", result.stdout)

    def test_private_url_uses_embedded_ephemeral_clientweb(self):
        with tempfile.TemporaryDirectory() as directory:
            launcher, module, terminal9 = self.setup_fake_tools(directory)
            result = self.invoke("url", "private", "https://example.com",
                                 launcher=launcher, terminal9=terminal9)

        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("plugin=clientweb-2.1\n", result.stdout)
        self.assertIn(
            f"module_dir={self.config_home / 'terminal9/plugins'}\n",
            result.stdout)
        self.assertIn("url=normalized:https://example.com\n", result.stdout)
        self.assertIn("private=1\n", result.stdout)

    def test_search_opens_a_graphical_duckduckgo_page(self):
        with tempfile.TemporaryDirectory() as directory:
            launcher, _, terminal9 = self.setup_fake_tools(directory)
            result = self.invoke("clientweb", "--search", "solar", "panel",
                                 "guide", launcher=launcher, terminal9=terminal9)

        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn(
            "url=https://duckduckgo.com/?q=solar+panel+guide\n", result.stdout)

    def test_empty_clientweb_opens_blank_graphical_workspace(self):
        with tempfile.TemporaryDirectory() as directory:
            launcher, _, terminal9 = self.setup_fake_tools(directory)
            result = self.invoke("clientweb", launcher=launcher,
                                 terminal9=terminal9)

        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("url=about:blank\n", result.stdout)
        self.assertIn("private=0\n", result.stdout)

    def test_old_terminal9_pane_requires_explicit_supported_binary(self):
        with tempfile.TemporaryDirectory() as directory:
            launcher, _, _ = self.setup_fake_tools(directory)
            result = self.invoke(
                "clientweb", "https://example.com", launcher=launcher,
                extra_env={"TERMINAL9_PANE_SOCKET": "/tmp/terminal9-pane.sock",
                           "TERMINAL9_BIN": "/usr/bin/terminal9",
                           "HOME": directory})

        self.assertEqual(result.returncode, 127)
        self.assertIn("Terminal9 2.8.5 or newer", result.stderr)

    def test_native_plugin_wiring_is_display_backend_agnostic(self):
        with tempfile.TemporaryDirectory() as directory:
            launcher, module, terminal9 = self.setup_fake_tools(directory)
            result = self.invoke(
                "clientweb", "https://example.com", launcher=launcher,
                terminal9=terminal9,
                extra_env={"XDG_SESSION_TYPE": "wayland",
                           "WAYLAND_DISPLAY": "wayland-test"})

        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn(
            f"module_dir={self.config_home / 'terminal9/plugins'}\n",
            result.stdout)
        self.assertTrue(
            (self.config_home /
             "terminal9/plugins/clientweb-2.1-native.so").is_file())
        self.assertTrue(
            (self.config_home / "terminal9/plugins/cef-browser-helper.bin").is_file())
        self.assertIn("url=normalized:https://example.com\n", result.stdout)

    def test_install_replaces_legacy_user_module_and_launcher(self):
        with tempfile.TemporaryDirectory() as directory:
            launcher, module, terminal9 = self.setup_fake_tools(directory)
            config_home = Path(directory) / "config"
            plugin_dir = config_home / "terminal9/plugins"
            plugin_dir.mkdir(parents=True)
            legacy_module = plugin_dir / "clientweb-native.so"
            legacy_module.write_bytes(b"legacy WebKit module")
            legacy_launcher = plugin_dir / "clientweb-terminal9.bash"
            legacy_launcher.write_text("# legacy launcher\n", encoding="utf-8")

            result = self.invoke(
                "clientweb", "https://example.com", launcher=launcher,
                terminal9=terminal9,
                extra_env={"HOME": str(Path(directory) / "home"),
                           "XDG_CONFIG_HOME": str(config_home)})

            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertIn("plugin=clientweb-2.1\n", result.stdout)
            self.assertEqual(
                (plugin_dir / "clientweb-2.1-native.so").read_bytes(),
                module.read_bytes())
            manifest = plugin_dir / "clientweb-2.1-terminal9.bash.manifest"
            self.assertIn("file cef-browser-helper.bin",
                          manifest.read_text(encoding="ascii"))
            self.assertIn("data clientweb-2.1",
                          manifest.read_text(encoding="ascii"))
            self.assertFalse(legacy_module.exists())
            self.assertFalse(legacy_launcher.exists())

    def test_install_cleans_legacy_files_before_first_launch(self):
        with tempfile.TemporaryDirectory() as directory:
            launcher, _, _ = self.setup_fake_tools(directory)
            config_home = Path(directory) / "config"
            plugin_dir = config_home / "terminal9/plugins"
            plugin_dir.mkdir(parents=True)
            (plugin_dir / "clientweb-native.so").write_bytes(b"legacy module")
            (plugin_dir / "clientweb-terminal9.bash").write_text(
                "# legacy launcher\n", encoding="utf-8")

            result = self.invoke(
                ":", launcher=launcher,
                extra_env={"HOME": str(Path(directory) / "home"),
                           "XDG_CONFIG_HOME": str(config_home)})

            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertFalse((plugin_dir / "clientweb-native.so").exists())
            self.assertFalse((plugin_dir / "clientweb-terminal9.bash").exists())
            self.assertTrue(
                (plugin_dir /
                 "clientweb-2.1-terminal9.bash.manifest").is_file())
            self.assertFalse((plugin_dir / "clientweb-2.1-native.so").exists())

    def test_install_migrates_legacy_standalone_command_link(self):
        with tempfile.TemporaryDirectory() as directory:
            launcher, _, _ = self.setup_fake_tools(directory)
            home = Path(directory) / "home"
            old_cli = home / "CascadeProjects/clientweb-1.0/clientweb"
            old_cli.parent.mkdir(parents=True)
            old_cli.write_text("#!/bin/bash\nexit 0\n", encoding="utf-8")
            old_cli.chmod(0o755)
            local_bin = home / ".local/bin"
            local_bin.mkdir(parents=True)
            command_link = local_bin / "clientweb"
            command_link.symlink_to(old_cli)
            result = self.invoke(
                ":", launcher=launcher,
                extra_env={"HOME": str(home)})

            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertEqual(
                command_link.resolve(),
                (Path(directory) / "clientweb").resolve())

    def test_built_285_binary_beats_stale_binary_override(self):
        with tempfile.TemporaryDirectory() as directory:
            launcher, module, terminal9 = self.setup_fake_tools(directory)
            home = Path(directory) / "home"
            built_binary = home / "CascadeProjects/terminal9-2.8.5/terminal9"
            built_binary.parent.mkdir(parents=True)
            built_binary.symlink_to(terminal9)
            stale_binary = Path(directory) / "terminal9-2.8.4"
            stale_binary.write_text("#!/bin/bash\necho stale-binary\n",
                                   encoding="utf-8")
            stale_binary.chmod(0o755)
            result = self.invoke(
                "clientweb", "https://example.com", launcher=launcher,
                terminal9=stale_binary, extra_env={"HOME": str(home)})

        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn(
            f"module_dir={self.config_home / 'terminal9/plugins'}\n",
            result.stdout)
        self.assertNotIn("stale-binary", result.stdout)

    def test_terminal9_288_checkout_precedes_287(self):
        with tempfile.TemporaryDirectory() as directory:
            launcher, _, stale_binary = self.setup_fake_tools(directory)
            home = Path(directory) / "home"
            for version in ("2.8.7", "2.8.8"):
                built_binary = (
                    home / "CascadeProjects" / f"terminal9-{version}" / "terminal9")
                built_binary.parent.mkdir(parents=True, exist_ok=True)
                built_binary.write_text(
                    f"#!/bin/bash\necho selected-{version}\n", encoding="utf-8")
                built_binary.chmod(0o755)
            result = self.invoke(
                "clientweb", "https://example.com", launcher=launcher,
                terminal9=stale_binary, extra_env={"HOME": str(home)})

        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("selected-2.8.8\n", result.stdout)
        self.assertNotIn("selected-2.8.7", result.stdout)
        self.assertNotIn("launcher <", result.stdout)

    def test_current_native_host_overrides_stale_binary_override(self):
        with tempfile.TemporaryDirectory() as directory:
            launcher, module, terminal9 = self.setup_fake_tools(directory)
            stale_binary = Path(directory) / "terminal9-2.8.4"
            stale_binary.write_text("#!/bin/bash\necho stale-binary\n",
                                   encoding="utf-8")
            stale_binary.chmod(0o755)
            result = self.invoke(
                "clientweb", "https://example.com", launcher=launcher,
                terminal9=stale_binary,
                extra_env={"TERMINAL9_BIN": str(terminal9),
                           "TERMINAL9_NATIVE_PLUGIN_SUPPORTED": "1"})

        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn(
            f"module_dir={self.config_home / 'terminal9/plugins'}\n",
            result.stdout)
        self.assertNotIn("stale-binary", result.stdout)

    def test_clientweb_gui_remains_available_as_standalone_graphical_mode(self):
        with tempfile.TemporaryDirectory() as directory:
            launcher, _, _ = self.setup_fake_tools(directory)
            result = self.invoke("clientweb_gui", "https://example.com",
                                 launcher=launcher)

        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout,
                         "launcher <https://example.com>\n")

    def test_clientweb_here_keeps_explicit_text_mode(self):
        with tempfile.TemporaryDirectory() as directory:
            launcher, _, _ = self.setup_fake_tools(directory)
            result = self.invoke("clientweb_here", "https://example.com",
                                 launcher=launcher)

        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout,
                         "launcher <--text> <https://example.com>\n")

    def test_cli_hash_and_hashfile_are_preserved(self):
        with tempfile.TemporaryDirectory() as directory:
            launcher, _, _ = self.setup_fake_tools(directory)
            cli = self.invoke("clientweb", "--version", launcher=launcher)
            hashfile = self.invoke("hashfile", "--algorithm", "sha3-256",
                                   "file with spaces.bin", launcher=launcher)

        self.assertEqual(cli.returncode, 0, cli.stderr)
        self.assertEqual(cli.stdout, "launcher <--version>\n")
        self.assertEqual(hashfile.returncode, 0, hashfile.stderr)
        self.assertEqual(
            hashfile.stdout,
            "launcher <hash> <--algorithm> <sha3-256> <file with spaces.bin>\n")

    def test_url_requires_a_target(self):
        result = self.invoke("url")
        self.assertEqual(result.returncode, 2)
        self.assertIn("Usage: url", result.stderr)


if __name__ == "__main__":
    unittest.main()
