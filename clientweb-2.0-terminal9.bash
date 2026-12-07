# ClientWeb integration for Terminal9's interactive Bash panes.
[[ ${BASH_VERSION-} ]] || return 0

_terminal9_clientweb_plugin_source=${BASH_SOURCE[0]}
_terminal9_clientweb_plugin_dir=${_terminal9_clientweb_plugin_source%/*}
[[ $_terminal9_clientweb_plugin_dir == "$_terminal9_clientweb_plugin_source" ]] &&
    _terminal9_clientweb_plugin_dir=.
_terminal9_clientweb_plugin_dir=$(
    cd -- "$_terminal9_clientweb_plugin_dir" 2>/dev/null && pwd -P
)
[[ -n $_terminal9_clientweb_plugin_dir ]] ||
    _terminal9_clientweb_plugin_dir=$HOME/CascadeProjects/clientweb_terminal9_plugin-2.0
unset _terminal9_clientweb_plugin_source

_terminal9_clientweb_resolve_root() {
    local candidate="" launcher_root=${CLIENTWEB_LAUNCHER:-}
    if [[ -n $launcher_root ]]; then
        launcher_root=${launcher_root%/*}
        [[ $launcher_root == "${CLIENTWEB_LAUNCHER:-}" ]] && launcher_root=.
    fi
    for candidate in \
        "${CLIENTWEB_PLUGIN_ROOT:-}" \
        "$launcher_root" \
        "$_terminal9_clientweb_plugin_dir" \
        "$HOME/CascadeProjects/clientweb_terminal9_plugin-2.0"; do
        [[ -n $candidate ]] || continue
        if [[ -x $candidate/clientweb &&
              -f $candidate/clientweb-app.cpp &&
              -f $candidate/cef/cef_browser_helper.cpp ]]; then
            (cd -- "$candidate" 2>/dev/null && pwd -P)
            return
        fi
    done
}

_terminal9_clientweb_resolve_launcher() {
    local root launcher_root
    root=$(_terminal9_clientweb_resolve_root)
    [[ -n $root ]] || return 1
    if [[ -n ${CLIENTWEB_LAUNCHER:-} ]]; then
        launcher_root=${CLIENTWEB_LAUNCHER%/*}
        [[ $launcher_root == "$CLIENTWEB_LAUNCHER" ]] && launcher_root=.
        launcher_root=$(cd -- "$launcher_root" 2>/dev/null && pwd -P)
        if [[ -x $CLIENTWEB_LAUNCHER && $launcher_root == "$root" ]]; then
            printf '%s\n' "$CLIENTWEB_LAUNCHER"
            return
        fi
    fi
    printf '%s\n' "$root/clientweb"
}

_terminal9_clientweb_check_launcher() {
    local root launcher
    root=$(_terminal9_clientweb_resolve_root)
    if [[ -z $root ]]; then
        printf 'ClientWeb 2.0: CEF checkout not found; refusing to fall back to the legacy WebKit version. Set CLIENTWEB_PLUGIN_ROOT to the 2.0 checkout.\n' >&2
        return 127
    fi
    launcher=$(_terminal9_clientweb_resolve_launcher)
    if [[ -z $launcher || ! -x $launcher ]]; then
        printf 'ClientWeb 2.0: launcher not found in the CEF checkout %s.\n' "$root" >&2
        return 127
    fi
    printf '%s\n' "$launcher"
}

_terminal9_clientweb_remove_legacy_user_launcher() {
    local legacy_launcher
    legacy_launcher=${XDG_CONFIG_HOME:-$HOME/.config}/terminal9/plugins/clientweb-terminal9.bash
    if [[ -d $legacy_launcher && ! -L $legacy_launcher ]]; then
        printf 'ClientWeb 2.0: refusing to remove a directory at %s.\n' \
            "$legacy_launcher" >&2
        return 1
    fi
    if [[ -e $legacy_launcher || -L $legacy_launcher ]]; then
        if ! rm -f -- "$legacy_launcher"; then
            printf 'ClientWeb 2.0: could not remove the installed legacy launcher %s.\n' \
                "$legacy_launcher" >&2
            return 1
        fi
    fi
}

_terminal9_clientweb_remove_legacy_user_module() {
    local plugin_dir=${XDG_CONFIG_HOME:-$HOME/.config}/terminal9/plugins
    local legacy_module=$plugin_dir/clientweb-native.so
    [[ -d $plugin_dir ]] || return 0
    if [[ -d $legacy_module && ! -L $legacy_module ]]; then
        printf 'ClientWeb 2.0: refusing to remove a directory at %s.\n' \
            "$legacy_module" >&2
        return 1
    fi
    if [[ -e $legacy_module || -L $legacy_module ]]; then
        if ! rm -f -- "$legacy_module"; then
            printf 'ClientWeb 2.0: could not remove the installed legacy module %s.\n' \
                "$legacy_module" >&2
            return 1
        fi
    fi
}

_terminal9_clientweb_migrate_legacy_cli() {
    local root legacy_cli legacy_target
    root=$(_terminal9_clientweb_resolve_root)
    legacy_cli=$HOME/.local/bin/clientweb
    [[ -n $root && -L $legacy_cli ]] || return 0
    legacy_target=$(readlink -f -- "$legacy_cli" 2>/dev/null) || return 0
    case $legacy_target in
        "$HOME/CascadeProjects/clientweb-1.0/clientweb"|\
        "$HOME/CascadeProjects/clientweb_terminal9_plugin/clientweb")
            if [[ ! -x $root/clientweb ]]; then
                printf 'ClientWeb 2.0: cannot update legacy command link; 2.0 launcher is missing.\n' >&2
                return 1
            fi
            if ! ln -sfn -- "$root/clientweb" "$legacy_cli"; then
                printf 'ClientWeb 2.0: could not update the legacy command link %s.\n' \
                    "$legacy_cli" >&2
                return 1
            fi
            ;;
    esac
}

_terminal9_clientweb_write_cleanup_manifest() {
    local plugin_dir=${XDG_CONFIG_HOME:-$HOME/.config}/terminal9/plugins
    local manifest=$plugin_dir/clientweb-2.0-terminal9.bash.manifest
    local temporary
    if [[ -L $plugin_dir || ( -e $plugin_dir && ! -d $plugin_dir ) ||
          -L $manifest || -d $manifest ]]; then
        printf 'ClientWeb 2.0: unsafe plugin cleanup manifest path: %s\n' \
            "$manifest" >&2
        return 1
    fi
    mkdir -p -m 700 -- "$plugin_dir" || return 1
    temporary=$(mktemp "$plugin_dir/.clientweb-2.0-cleanup.XXXXXX") || return 1
    if ! {
        printf 'terminal9-plugin-cleanup-v1\n'
        printf 'file clientweb-2.0-native.so\n'
        printf 'file clientweb-native.so\n'
        printf 'file cef-browser-helper.bin\n'
        printf 'data clientweb-2.0\n'
        printf 'data clientweb\n'
    } > "$temporary" ||
       ! chmod 600 -- "$temporary" ||
       ! mv -f -- "$temporary" "$manifest"; then
        rm -f -- "$temporary"
        printf 'ClientWeb 2.0: could not register the plugin cleanup manifest.\n' >&2
        return 1
    fi
}

if _terminal9_clientweb_check_launcher >/dev/null; then
    _terminal9_clientweb_migrate_legacy_cli || return 1
    _terminal9_clientweb_remove_legacy_user_launcher || return 1
    _terminal9_clientweb_remove_legacy_user_module || return 1
    _terminal9_clientweb_write_cleanup_manifest || return 1
else
    return 1
fi

_terminal9_clientweb_resolve_terminal9() {
    if [[ ${TERMINAL9_NATIVE_PLUGIN_SUPPORTED:-} == 1 &&
            -n ${TERMINAL9_BIN:-} && -x $TERMINAL9_BIN ]]; then
        # Prefer the running native-capable host over a stale user override.
        printf '%s\n' "$TERMINAL9_BIN"
    elif [[ -x $HOME/CascadeProjects/terminal9-2.8.8/terminal9 ]]; then
        printf '%s\n' "$HOME/CascadeProjects/terminal9-2.8.8/terminal9"
    elif [[ -x $HOME/CascadeProjects/terminal9-2.8.7/terminal9 ]]; then
        printf '%s\n' "$HOME/CascadeProjects/terminal9-2.8.7/terminal9"
    elif [[ -x $HOME/CascadeProjects/terminal9-2.8.6/terminal9 ]]; then
        printf '%s\n' "$HOME/CascadeProjects/terminal9-2.8.6/terminal9"
    elif [[ -x $HOME/CascadeProjects/terminal9-2.8.5/terminal9 ]]; then
        printf '%s\n' "$HOME/CascadeProjects/terminal9-2.8.5/terminal9"
    elif [[ -n ${TERMINAL9_BINARY:-} && -x $TERMINAL9_BINARY ]]; then
        printf '%s\n' "$TERMINAL9_BINARY"
    elif [[ -n ${TERMINAL9_PANE_SOCKET:-} ]]; then
        return 0
    fi
}

clientweb_gui() {
    local launcher
    launcher=$(_terminal9_clientweb_check_launcher) || return
    "$launcher" "$@"
}

# Explicit text mode remains available; graphical embedding is the default.
clientweb_here() {
    local launcher
    launcher=$(_terminal9_clientweb_check_launcher) || return
    "$launcher" --text "$@"
}

_terminal9_clientweb_open_native_window() {
    local target=${1-}
    local private_mode=${2:-0}
    local search=${3:-0}
    local launcher root module helper terminal9_bin native_plugin_dir
    local installed_module installed_helper legacy_module
    launcher=$(_terminal9_clientweb_check_launcher) || return
    root=$(_terminal9_clientweb_resolve_root)
    if [[ -z $root ]]; then
        printf 'ClientWeb: plugin root not found; set CLIENTWEB_PLUGIN_ROOT.\n' >&2
        return 127
    fi

    if [[ $search == 1 ]]; then
        target=$(python3 -c \
            'import sys, urllib.parse; print("https://duckduckgo.com/?" + urllib.parse.urlencode({"q": sys.argv[1]}))' \
            "$target") || return
    elif [[ -n $target ]]; then
        target=$("$launcher" --normalize-target "$target") || return
    else
        target=about:blank
    fi

    module=$root/clientweb-native.so
    helper=$root/cef-browser-helper.bin
    if [[ ! -f $module || ! -x $helper ||
          $root/Makefile -nt $module || $root/Makefile -nt $helper ||
          $root/clientweb-app.cpp -nt $module ||
          $root/cef/cef_browser_helper.cpp -nt $helper ]]; then
        if ! make -C "$root" clientweb-native-plugin; then
            printf 'ClientWeb: could not build the native Chromium plugin.\n' >&2
            return 1
        fi
    fi
    if [[ ! -f $module || ! -x $helper ]]; then
        printf 'ClientWeb: plugin build did not produce the native module and CEF helper in %s.\n' \
            "$root" >&2
        return 1
    fi
    native_plugin_dir=${XDG_CONFIG_HOME:-$HOME/.config}/terminal9/plugins
    installed_module=$native_plugin_dir/clientweb-2.0-native.so
    installed_helper=$native_plugin_dir/cef-browser-helper.bin
    legacy_module=$native_plugin_dir/clientweb-native.so
    if [[ -d $legacy_module && ! -L $legacy_module ]]; then
        printf 'ClientWeb 2.0: refusing to remove a directory at %s.\n' \
            "$legacy_module" >&2
        return 1
    fi
    if [[ -e $legacy_module || -L $legacy_module ]]; then
        if ! rm -f -- "$legacy_module"; then
            printf 'ClientWeb 2.0: could not remove the installed legacy module %s.\n' \
                "$legacy_module" >&2
            return 1
        fi
    fi
    if [[ ! -f $installed_module ]] || ! cmp -s "$module" "$installed_module"; then
        if ! install -Dm755 "$module" "$installed_module"; then
            printf 'ClientWeb: could not install the native plugin to %s.\n' \
                "$native_plugin_dir" >&2
            return 1
        fi
    fi
    if [[ ! -x $installed_helper ]] || ! cmp -s "$helper" "$installed_helper"; then
        if ! install -Dm755 "$helper" "$installed_helper"; then
            printf 'ClientWeb: could not install the CEF helper to %s.\n' \
                "$native_plugin_dir" >&2
            return 1
        fi
    fi
    terminal9_bin=$(_terminal9_clientweb_resolve_terminal9)
    if [[ -z $terminal9_bin ]]; then
        printf 'ClientWeb: native plugins require Terminal9 2.8.5 or newer. Set TERMINAL9_BINARY to its executable.\n' >&2
        return 127
    fi

    TERMINAL9_WINDOW_PLUGIN=clientweb-2.0 \
        TERMINAL9_NATIVE_PLUGIN_DIR="$native_plugin_dir" \
        CLIENTWEB_INITIAL_URL="$target" \
        CLIENTWEB_INITIAL_PRIVATE="$private_mode" \
        "$terminal9_bin"
}

clientweb_window() {
    _terminal9_clientweb_open_native_window "${*}" 0 0
}

clientweb() {
    if [[ $# -eq 0 ]]; then
        clientweb_window
        return
    fi
    case $1 in
        --gui)
            shift
            clientweb_gui "$@"
            ;;
        --text)
            shift
            clientweb_here "$@"
            ;;
        --private)
            shift
            if [[ $# -eq 0 ]]; then
                printf 'Usage: clientweb --private <address or search terms>\n' >&2
                return 2
            fi
            _terminal9_clientweb_open_native_window "$*" 1 0
            ;;
        --search)
            shift
            if [[ $# -eq 0 ]]; then
                printf 'Usage: clientweb --search <search terms>\n' >&2
                return 2
            fi
            _terminal9_clientweb_open_native_window "$*" 0 1
            ;;
        --dump|hash|help|--help|-h|--version|--normalize-target|--history-list|--history-clear|--history-get|--history-delete|--bookmark-add|--close|--back|--forward|--private-mode-on|--private-mode-off|--hide|--unhide)
            local launcher
            launcher=$(_terminal9_clientweb_check_launcher) || return
            "$launcher" "$@"
            ;;
        -*)
            local launcher
            launcher=$(_terminal9_clientweb_check_launcher) || return
            "$launcher" "$@"
            ;;
        *)
            clientweb_window "$*"
            ;;
    esac
}

hashfile() {
    if [[ $# -eq 0 ]]; then
        printf 'Usage: hashfile [--algorithm TYPE] FILE...\n' >&2
        return 2
    fi
    local launcher
    launcher=$(_terminal9_clientweb_check_launcher) || return
    "$launcher" hash "$@"
}

url() {
    if [[ $# -eq 0 ]]; then
        printf 'Usage: url [private] <address or search terms>\n' >&2
        return 2
    fi
    if [[ $1 == private ]]; then
        shift
        if [[ $# -eq 0 ]]; then
            printf 'Usage: url private <address or search terms>\n' >&2
            return 2
        fi
        _terminal9_clientweb_open_native_window "$*" 1 0
    else
        clientweb_window "$*"
    fi
}
