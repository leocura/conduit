#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
#
# SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
#
# Build and install Conduit into a user prefix. No root, nothing outside $PREFIX
# and two files in ~/.config.

set -euo pipefail

ROOT=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
BUILD=${CONDUIT_BUILD:-$ROOT/build}
PREFIX=${CONDUIT_PREFIX:-$HOME/.local}
ENVFILE=$HOME/.config/environment.d/50-conduit-local.conf
AUTOSTART=$HOME/.config/autostart

RESTART_SHELL=0

if [ "$(id -u)" = 0 ]; then
    echo "refusing to run as root: this installs into a user prefix" >&2
    exit 1
fi

# A Debug translation unit here costs about a gigabyte, and the Ninja default of
# nproc+2 reliably OOMs a 16 GB machine - it took the desktop session with it once.
# Bound the job count by memory as well as by cores.
jobs_for_memory() {
    local cores mem_gb by_mem
    cores=$(nproc)
    mem_gb=$(awk '/MemTotal/ {printf "%d", $2/1048576}' /proc/meminfo)
    by_mem=$(( mem_gb / 3 ))
    [ "$by_mem" -lt 1 ] && by_mem=1
    if [ "$by_mem" -lt "$cores" ]; then echo "$by_mem"; else echo "$cores"; fi
}
JOBS=${CONDUIT_JOBS:-$(jobs_for_memory)}

say() { printf '\n== %s\n' "$*"; }

# cmake's own "no CMAKE_CXX_COMPILER" error is several screens below a missing-tool
# problem; say it once, up front, in the terms this script's own env vars use.
check_deps() {
    local missing=()
    for tool in cmake ninja; do
        command -v "$tool" >/dev/null || missing+=("$tool")
    done
    if [ "${#missing[@]}" -ne 0 ]; then
        printf 'missing required tool(s): %s\n' "${missing[*]}" >&2
        exit 1
    fi
}

daemon_running() { pgrep -x conduitd >/dev/null; }

stop_daemon() {
    if daemon_running; then
        pkill -x conduitd || true
        sleep 1
    fi
}

# Remove whatever the previous install left, using the manifest cmake wrote. Refuse
# to touch anything outside the directories we install into, in case the manifest is
# from another build. KDE_INSTALL_AUTOSTARTDIR deliberately points outside the prefix,
# so that one directory has to be allowed too or this rejects our own manifest.
remove_installed() {
    local manifest=$BUILD/install_manifest.txt n=0 stray
    if [ ! -f "$manifest" ]; then
        echo "   no manifest at $manifest, nothing to remove"
        return 0
    fi
    stray=$(grep -cv -e "^$PREFIX/" -e "^$AUTOSTART/" "$manifest" || true)
    if [ "$stray" -ne 0 ]; then
        echo "   manifest has $stray entries outside $PREFIX and $AUTOSTART:" >&2
        grep -v -e "^$PREFIX/" -e "^$AUTOSTART/" "$manifest" | head -5 >&2
        echo "   refusing to act on it" >&2
        return 1
    fi
    while IFS= read -r f; do
        [ -e "$f" ] && { rm -f "$f"; n=$((n + 1)); }
    done < "$manifest"
    echo "   removed $n files"
    # kpackage_install_package writes the applet outside the manifest.
    rm -rf "$PREFIX/share/plasma/plasmoids/io.github.leocura.conduit"
}

write_env() {
    mkdir -p "$(dirname "$ENVFILE")"
    cat > "$ENVFILE" <<EOF
# Written by install.sh. Conduit installs to a prefix Qt does not search, and both
# of these are load-bearing:
#
#   QT_PLUGIN_PATH  conduitd finds plugins via findPlugins("conduit"), which appends
#                   "conduit" to each Qt library path. Without it the daemon starts,
#                   loads zero plugins, and says nothing - a device pairs and has no
#                   features.
#   QML_IMPORT_PATH the applet and conduit-app import io.github.leocura.conduit.
#
# Note lib/plugins, not lib/qt6/plugins: the build sets KDE_INSTALL_USE_QT_SYS_PATHS=OFF
# so ECM keeps everything under the prefix.

QT_PLUGIN_PATH=$PREFIX/lib/plugins
QML_IMPORT_PATH=$PREFIX/lib/qml
EOF
    # environment.d only applies at login; push the same values into the running
    # session, and into the activation environment so a D-Bus-started conduitd
    # inherits them. Without the second call it activates with zero plugins.
    systemctl --user set-environment \
        "QT_PLUGIN_PATH=$PREFIX/lib/plugins" \
        "QML_IMPORT_PATH=$PREFIX/lib/qml" 2>/dev/null || true
    dbus-update-activation-environment --systemd QT_PLUGIN_PATH QML_IMPORT_PATH 2>/dev/null || true
}

# The session bus caches its service directory. A newly installed .service file
# reports "The name is not activatable" - the same message as no file at all -
# until it is told to look again.
reload_dbus() {
    gdbus call --session --dest org.freedesktop.DBus --object-path /org/freedesktop/DBus \
        --method org.freedesktop.DBus.ReloadConfig >/dev/null 2>&1 || true
}

do_install() {
    check_deps

    say "configuring (prefix $PREFIX)"
    # KDE_INSTALL_USE_QT_SYS_PATHS=OFF: ECM turns it on when the prefix matches Qt's
    #   own and then caches it, which sends plugins to /usr and fails on permissions.
    # KDE_INSTALL_AUTOSTARTDIR: the default lands in $PREFIX/etc/xdg/autostart, which
    #   no session reads, so the daemon would never start at login.
    # Default build type is Release, not the Debug used for development in CLAUDE.md's
    # own build command: this script is how a build ends up running day to day, and an
    # unoptimized daemon on the realtime audio path is not what "installed" should mean.
    # BUILD_TESTING is off for the same reason - a package has no use for test binaries.
    cmake -B "$BUILD" -S "$ROOT" -G Ninja \
        -DCMAKE_BUILD_TYPE="${CONDUIT_BUILD_TYPE:-Release}" \
        -DBUILD_TESTING="${CONDUIT_BUILD_TESTING:-OFF}" \
        -DCMAKE_INSTALL_PREFIX="$PREFIX" \
        -DCMAKE_INSTALL_RPATH="$PREFIX/lib" \
        -DKDE_INSTALL_USE_QT_SYS_PATHS=OFF \
        -DKDE_INSTALL_LIBDIR=lib \
        -DKDE_INSTALL_AUTOSTARTDIR="$AUTOSTART" >/dev/null

    say "building with -j$JOBS"
    cmake --build "$BUILD" -j "$JOBS"

    say "stopping the running daemon"
    stop_daemon

    say "removing the previous install"
    remove_installed

    say "installing"
    cmake --install "$BUILD" >/dev/null

    say "wiring the session"
    write_env
    reload_dbus
    echo "   $ENVFILE"
    echo "   autostart -> $AUTOSTART/io.github.leocura.conduit.daemon.desktop"

    if [ "$RESTART_SHELL" = 1 ] && pgrep -x plasmashell >/dev/null; then
        say "restarting plasmashell"
        systemctl --user restart plasma-plasmashell.service || true
    fi

    do_status

    if [ "$RESTART_SHELL" != 1 ] && pgrep -x plasmashell >/dev/null; then
        cat <<EOF

plasmashell is still running with the old environment, so the Conduit widget will
fail to load with 'module "io.github.leocura.conduit" is not installed'. Either log
out and back in, or:

    systemctl --user restart plasma-plasmashell.service
EOF
    fi
}

do_uninstall() {
    say "stopping the daemon"
    stop_daemon
    say "removing the install"
    remove_installed
    rm -f "$ENVFILE" "$AUTOSTART/io.github.leocura.conduit.daemon.desktop"
    reload_dbus
    echo "   removed $ENVFILE and the autostart entry"
    echo
    echo "left alone on purpose: ~/.config/conduit holds your pairings."
}

do_status() {
    say "status"
    printf '   daemon      : '
    if daemon_running; then
        printf 'running (pid %s)\n' "$(pgrep -x conduitd)"
    else
        printf 'not running (D-Bus will start it on demand)\n'
    fi

    printf '   binaries    : '
    ls "$PREFIX/bin" 2>/dev/null | grep -c '^conduit' | tr -d '\n'; echo " in $PREFIX/bin"

    printf '   plugins     : '
    ls "$PREFIX/lib/plugins/conduit" 2>/dev/null | wc -l | tr -d '\n'; echo ""

    printf '   applet      : '
    kpackagetool6 --type Plasma/Applet --list 2>/dev/null | grep -q io.github.leocura.conduit \
        && echo "registered" || echo "NOT registered"

    printf '   activation  : '
    [ -f "$PREFIX/share/dbus-1/services/io.github.leocura.conduit.service" ] \
        && echo "installed" || echo "MISSING"

    printf '   autostart   : '
    [ -f "$AUTOSTART/io.github.leocura.conduit.daemon.desktop" ] \
        && echo "enabled" || echo "NOT enabled"

    printf '   discovery   : '
    if command -v avahi-browse >/dev/null; then
        # One announcement per interface and protocol, so count distinct device ids
        # (field 4) rather than lines, or a single host looks like three peers.
        timeout 4 avahi-browse -pt _conduit._udp 2>/dev/null \
            | awk -F';' '/^\+/ {seen[$4]=1} END {print length(seen)}' | tr -d '\n'
        echo " device(s) visible on _conduit._udp (including this one)"
    else
        echo "(avahi-browse not installed)"
    fi
}

case "${1:-install}" in
--restart-shell) RESTART_SHELL=1; do_install ;;
install)
    shift || true
    [ "${1:-}" = "--restart-shell" ] && RESTART_SHELL=1
    do_install
    ;;
uninstall) do_uninstall ;;
status) do_status ;;
*)
    cat <<'USAGE'
usage: install.sh [command]

  install [--restart-shell]   build, install into ~/.local, wire up the session
  uninstall                   remove it again, keeping ~/.config/conduit
  status                      what is installed and whether it is working

environment:
  CONDUIT_PREFIX        install prefix (default ~/.local)
  CONDUIT_BUILD         build directory (default ./build)
  CONDUIT_JOBS          parallel jobs (default: bounded by RAM, ~1 per 3 GB)
  CONDUIT_BUILD_TYPE    cmake build type (default Release; use Debug for development)
  CONDUIT_BUILD_TESTING build test binaries too (default OFF)
USAGE
    ;;
esac
