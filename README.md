# Lumen

<p align="center">
  <img src="docs/images/lumen-mascot.png" alt="Lumen's lantern-moth mascot, a watchful guardian for agent sessions and human control" width="360">
</p>

Lumen hosts Qt applications for agents and gives the human a live, controllable
view of the same session. It **is** the compositor: every session is a nested
Wayland client of Lumen, so its surface and its input belong to Lumen directly.
There is no screen capture, no input injection and no network surface — an agent
reaches Lumen over a unix socket in the user's runtime directory.

## How it fits together

- **Daemon** — `lumen-daemon` owns the compositor, every session, the
  accessibility walk, the feedback store and the agent socket. It runs with no
  window and is a systemd user service, so sessions keep running when the viewer
  is closed.
- **Viewer** — `lumen` renders the active session's frames and forwards human
  input. It owns no sessions; closing it ends nothing but the view.
- **Agent CLI** — `lumen-cli` speaks JSON lines to the daemon's socket:
  `ensure`, `status`, `stop`, `click`, `type`, `frame`, `accessibility`,
  `tree`, `feedback`, `ack`.
- **Input** — the human's click and an agent's click travel the *same* route:
  the daemon's seat. They cannot diverge.
- **Feedback** — humans drag a rectangle over the frame and type a note; it lands
  in SQLite with the annotated pixels and the agent picks it up with one command.

## Install

You need Linux with a Wayland session, Qt 6 (base, declarative and the Wayland
compositor modules), a C++ compiler and CMake. Nothing is containerised and
nothing listens on the network.

```bash
git clone http://vigilance:3002/blackopsrepl/lumen.git
cd lumen
make install
```

`make install` builds the three binaries, installs them to `~/.local/bin`,
installs the `lumen.service` systemd **user** unit and starts it. The daemon
comes up enabled, so it starts with your login and survives a logout.

```bash
systemctl --user status lumen.service   # or: make service
lumen-cli status                        # sessions, live
```

The viewer shows the daemon's state in **Settings**, behind the gear in the
toolbar: start, stop, and enable-at-login are all there.

## Run a Qt application

A session is one Qt application plus its own private D-Bus and AT-SPI registry,
hosted by Lumen's compositor. The command is an absolute program plus arguments:

```bash
lumen-cli ensure gitnaga "/opt/gitnaga/bin/gitnaga" --owner desktop-agent
```

The application publishes its controls on its private accessibility bus, and a
probe Lumen loads into it (a Qt plugin; the application is not modified) serves
its complete item tree. An agent reads structure instead of guessing from pixels,
in the same frame coordinates `click` takes:

```bash
lumen-cli accessibility gitnaga            # named controls: role, name, bounds
lumen-cli tree gitnaga                     # every item: geometry, clipping, text, font, colour
lumen-cli click gitnaga 240 160
lumen-cli type  gitnaga "hello"
lumen-cli frame gitnaga /tmp/gitnaga.png   # the composited frame the viewer shows
```

### Hosting Lumen inside Lumen

The viewer is itself a Qt application, so it can be hosted as a session of its
own daemon — a useful end-to-end exercise:

```bash
lumen-cli ensure lumen-self "$(command -v lumen)" --owner you
```

The nested viewer finds the daemon because the daemon publishes its own socket
paths in the environment; a client inside a session cannot derive them from its
private `XDG_RUNTIME_DIR`.

## Watch and steer as a human

The viewer opens with the sidebar hidden. Click the panel icon at the top left
or press **Ctrl+B** to switch sessions or read feedback. Lumen remembers your
choice the next time you open it.

![Lumen showing a live KCharSelect search for stars with the sidebar hidden](docs/images/viewer.png)

| Switch sessions | Take control |
| --- | --- |
| [![Two sessions with owner labels and one pending note](docs/images/feedback.png)](docs/images/feedback.png) | [![Active control button and the Escape reminder](docs/images/control.png)](docs/images/control.png) |
| Choose a session on the left. Drag the divider to give its notes more room. | Click **Take control** to send clicks and typing to the app. **Esc** hands it back to the agent. |

| Leave a note | Inspect pixels |
| --- | --- |
| [![Note for the agent with the search field selected](docs/images/note.png)](docs/images/note.png) | [![Character details at 100 percent zoom](docs/images/zoom.png)](docs/images/zoom.png) |
| Click **Leave a note**, drag over the frame, write your comment and press **Ctrl+Enter**. The agent gets the comment and a crop of the selected pixels with `lumen-cli feedback`. | Use **+** and **−** to zoom, **Ctrl+0** for actual size and **Ctrl+9** to fit. The full-screen button expands the viewer. |

[Open the settings screenshot](docs/images/settings.png) to see the daemon and
login controls behind the gear. Closing the viewer leaves sessions running.
The stop button ends the selected session.

### See what the agent is doing

While you watch, everything the agent does to the session is drawn over the
frame as it happens. A click lands as a small square with a ripple and leaves a
faint crosshair where the agent's pointer is parked. Typed text highlights the
field that holds focus with a ghost of what was sent. A read of the frame or of
the item tree sweeps the frame once. Your own clicks and typing, sent while you
hold control, are never drawn — the overlay shows the agent, not you.

## Operate

| make target | what it does |
| --- | --- |
| `make build` | configure and build every target |
| `make test` | the unit and integration suite |
| `make install` | install the binaries and the daemon service |
| `make service` | daemon service state |
| `make logs` | follow the daemon's logs |
| `make clean` | remove the build tree |

Session profiles are ephemeral. Each session gets a private directory under
`<data_dir>/run`, created mode `0700` and removed when the session ends — on
stop, on a crash, and at the next start. The feedback database at
`<data_dir>/feedback.db` persists. Run `lumen-cli feedback` to see pending notes
across all sessions, including stopped ones. Use `lumen-cli ack <name> --id <id>`
with the returned session and note ID. `--consume` requires a session name.

Upgrading:

```bash
git pull
make install     # stops the running daemon, replaces the binaries, restarts it
```

## Security

There is no network surface at all. The daemon listens on two unix sockets in
the user's runtime directory: one for agents, one for the viewer's frame stream.

A session's command is an absolute executable plus arguments. Lumen validates
that the program is absolute, exists and is executable — which keeps a typo from
starting something unintended — but the program runs with the daemon's
privileges. Lumen is not a sandbox for what a session does.

## Layout

```
src/compositor.*       the Wayland compositor: output, seat, one view per session
src/session*           one session: process, private bus, AT-SPI registry
src/agentserver.*      the agent socket (JSON lines)
src/framestream.*      the viewer's frame socket (length-prefixed JPEG)
src/accessibility.*    the AT-SPI tree walk
src/itemtree.*         queries the probes and places their windows in the frame
src/probe/             the item probe, a Qt plugin loaded into every session
src/feedbackstore.*    the SQLite note store
src/daemon/            the daemon entry point
src/viewer/            the viewer: client, controls, frame provider, palette
src/cli/               the agent CLI
qml/                   the viewer's QML
packaging/lumen.service the systemd user unit
bin/install.sh         install and restart
tests/                 unit, integration and frame-render tests
```

## License

Lumen is free software under the GNU General Public License, version 3 or (at
your option) any later version. See [`LICENSE`](LICENSE) for the full text.
