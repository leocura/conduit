# Conduit

A device-integration app for the desktop and its Android client, built around **`audiostream`**: a
low-latency bidirectional audio link between the two, as an alternative to SoundWire. Desktop audio
appears as a routable virtual sink, so individual applications are sent to the phone from any
standard mixer; the reverse direction is a virtual microphone. The media socket is authenticated by
the pairing the user already did.

Descended from [kdeconnect-kde](https://invent.kde.org/network/kdeconnect-kde) and
[kdeconnect-android](https://invent.kde.org/network/kdeconnect-android), and no longer syncing from
either. **Conduit is a separate app: it cannot see, or be seen by, stock KDE Connect.**

| Path | |
|---|---|
| `desktop/` | Qt6/KF6, C++20. Daemon, plugins, Plasma applet. The reference implementation of the protocol |
| `android/` | Kotlin, `minSdk` 23. The client |
| `docs/PROTOCOL.md` | the wire contract, binding on both halves |
| `docs/ROADMAP.md` | what is done, what is next |
| `docs/MEASUREMENTS.md` | every number, with the conditions it was taken under |
| `CLAUDE.md` | build, run, test, and the traps that cost time |

## State

Desktop: complete, all seven phases. Phone: receives and plays desktop audio, through 4 of 6
milestones. Latency 47 ms on the `low` profile desktop to desktop; four hours and 1.44 M packets
with nothing lost; audio survives 15% packet loss without a dropout. What v1 still needs is two
desktop-side items, both in [ROADMAP.md](docs/ROADMAP.md).

## Quickstart

```bash
cmake -B desktop/build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DBUILD_TESTING=ON && cmake --build desktop/build -j 4
```

```bash
QT_PLUGIN_PATH=$PWD/desktop/build/bin ./desktop/build/bin/conduitd
```

`QT_PLUGIN_PATH` is mandatory - without it the daemon loads zero plugins and says nothing about it.
For the GUI, `desktop/install.sh` (never `sudo make install`). For the phone, `./gradlew installDebug`
in `android/`. Read [CLAUDE.md](CLAUDE.md) before any of it.

Licensed GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL, as its ancestors are.

This software was produced with AI tooling. If that offends you, please do not use this software.
