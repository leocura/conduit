#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
#
# SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
#
# Drive the locally built KDE Connect daemon for audiostream testing.
# There is no system kdeconnect on this machine; this build is the only one.

set -u

ROOT=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
BUILD=${CONDUIT_BUILD:-$ROOT/build}/bin
LOG=${CONDUIT_BUILD:-$ROOT/build}/conduitd.log
export QT_PLUGIN_PATH="$BUILD"

if [ ! -x "$BUILD/conduitd" ]; then
    echo "no conduitd at $BUILD - build it first, or set CONDUIT_BUILD" >&2
    exit 1
fi

cli() { "$BUILD/conduit-cli" "$@"; }

# pgrep -f would match this script's own command line, which looks exactly like a
# running daemon and is a great way to waste ten minutes.
running() { pgrep -x conduitd >/dev/null; }

# -a is "paired and reachable". Plain -l also lists remembered devices that are not
# here, and this config still holds a dead pairing for the phone's old release app -
# same name, different id - which is the one you reach for by accident.
device_list() {
    cli -a 2>/dev/null | grep -E '[0-9a-f]{32}'
}

# This used to end in `head -1`, which with two phones paired silently picked one of
# them - so `sessions` and `status` reported the wrong device and every observation
# made through this script was suspect without saying so. Ambiguity is a hard error
# now; CONDUIT_DEVICE resolves it.
device_id() {
    if [ -n "${CONDUIT_DEVICE:-}" ]; then
        printf '%s\n' "$CONDUIT_DEVICE"
        return 0
    fi

    local ids count
    ids=$(device_list | grep -oE '[0-9a-f]{32}')
    count=$(printf '%s' "$ids" | grep -c . || true)

    if [ "$count" -eq 0 ]; then
        echo "no paired and reachable device - pair one, or check the daemon is running" >&2
        return 1
    fi
    if [ "$count" -gt 1 ]; then
        {
            echo "$count reachable devices, so there is no obvious one to mean:"
            device_list | sed 's/^/  /'
            echo "choose with: CONDUIT_DEVICE=<id> $0 ${1:-<command>}"
        } >&2
        return 1
    fi

    printf '%s\n' "$ids"
}

case "${1:-status}" in
start)
    if running; then echo "already running (pid $(pgrep -x conduitd))"; exit 0; fi
    # QT_PLUGIN_PATH is mandatory: without it the daemon starts, loads zero plugins,
    # and says nothing about it. QT_FORCE_STDERR_LOGGING is too, or the log is empty.
    QT_FORCE_STDERR_LOGGING=1 \
    QT_LOGGING_RULES="conduit.plugin.audiostream.debug=true" \
        setsid "$BUILD/conduitd" >"$LOG" 2>&1 &
    sleep 3
    running && echo "started (pid $(pgrep -x conduitd)), logging to $LOG" \
            || { echo "FAILED to start, last lines of $LOG:"; tail -20 "$LOG"; exit 1; }
    ;;
stop)
    running || { echo "not running"; exit 0; }
    pkill -x conduitd && sleep 1 && echo "stopped"
    ;;
restart)
    "$0" stop; "$0" start
    ;;
status)
    if running; then echo "daemon: running (pid $(pgrep -x conduitd))"; else echo "daemon: NOT running"; fi
    echo "devices:"; cli -l 2>&1 | sed 's/^/  /'
    echo "addressed by this script:"
    if id=$(device_id status 2>/dev/null); then echo "  $id"; else echo "  ambiguous or none - run '$0 devices'"; fi
    echo "audio sink:"
    pactl list sinks short 2>/dev/null | grep conduit | sed 's/^/  /' \
        || echo "  none (no session running)"
    ;;
log)
    tail -${2:-40} "$LOG"
    ;;
watch)
    tail -f "$LOG" | grep --line-buffered -i audiostream
    ;;
start-session)
    id=$(device_id "$1") || exit 1
    gdbus call --session --dest io.github.leocura.conduit \
        --object-path "/modules/conduit/devices/$id/audiostream" \
        --method io.github.leocura.conduit.device.audiostream.start "${2:-to-peer}"
    ;;
sessions)
    id=$(device_id "$1") || exit 1
    gdbus call --session --dest io.github.leocura.conduit \
        --object-path "/modules/conduit/devices/$id/audiostream" \
        --method org.freedesktop.DBus.Properties.Get \
        io.github.leocura.conduit.device.audiostream sessions 2>/dev/null |
        python3 -c "import sys,re,json;d=sys.stdin.read();b=bytes(int(x,16) for x in re.findall(r'0x([0-9a-f]{2})',d));print(json.dumps(json.loads(b.decode() or '[]'),indent=2))"
    ;;
devices)
    echo "paired and reachable:"
    device_list | sed 's/^/  /' || echo "  none"
    echo
    echo "this script addresses one device; set CONDUIT_DEVICE=<id> when more than one is listed."
    ;;
phone)
    adb=$(command -v adb || echo "$HOME/Android/Sdk/platform-tools/adb")
    [ -x "$adb" ] || { echo "no adb found; set it on PATH" >&2; exit 1; }
    "$adb" logcat -d 2>&1 | grep -i AudioStreamPlugin | grep -v $'\tat ' | tail -${2:-20}
    ;;
*)
    cat <<'USAGE'
usage: audiostream-dev.sh <command>

  status          is the daemon up, what devices, is the audio sink there
  devices         paired and reachable devices, and how to pick one
  start           start the daemon (safe if already running)
  stop            stop it
  restart         stop then start
  log [n]         last n lines of the daemon log
  watch           follow the log, audiostream lines only
  start-session [to-peer|from-peer]
                  begin streaming to the phone
  sessions        what sessions exist, as readable JSON
  phone [n]       last n plugin lines from the phone, needs USB and adb

environment:
  CONDUIT_DEVICE  device id to address, required when two are reachable
  CONDUIT_BUILD   build directory, defaults to ./build
USAGE
    ;;
esac
