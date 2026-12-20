---
name: lumen
description: Use when you need to drive a Qt desktop application as an agent — read its controls, click them, type into it — or to leave and read human feedback on a session, or to run a GUI app in a hosted session on a Linux desktop. Covers the lumen-cli commands (ensure, status, click, type, frame, accessibility, tree, feedback).
---

# Lumen

Lumen hosts Qt applications for agents and gives the human a live view of the
same session. It **is** the compositor: every session is a nested Wayland client
of Lumen's own daemon, so its pixels and its input belong to Lumen directly.
There is no screen capture, no input injection, and no network surface — you
reach it over a unix socket in the user's runtime directory.

Three binaries:

- `lumen-daemon` — owns the compositor and every session. Runs with no window
  and is a systemd user service, so sessions keep running when no viewer is open.
- `lumen` — the viewer. Renders the active session and forwards human input.
- `lumen-cli` — what you drive.

Every session is one Qt application plus its own private D-Bus and AT-SPI
registry. Any Qt application is hosted — Qt Widgets, QML, and **Quickshell**
configurations, panels included. There is no browser and no terminal.

## The commands

    lumen-cli status                      # every session: name, state, title, owner
    lumen-cli ensure <name> "<command>" --owner <you>
    lumen-cli stop <name>
    lumen-cli accessibility <name>        # the named controls, in frame coordinates
    lumen-cli tree <name> [--all]         # every item, with geometry and properties
    lumen-cli click <name> <x> <y>        # a point in the session's frame
    lumen-cli type  <name> "<text>"
    lumen-cli frame <name> <out.png>      # the session's frame, as the human sees it
    lumen-cli feedback                    # all pending notes, including ended sessions
    lumen-cli feedback <name>             # pending human notes
    lumen-cli feedback <name> --consume   # read and acknowledge them
    lumen-cli ack <name> --id <id>        # acknowledge one note

The command is an absolute program plus arguments, quoted as **one** argument,
because the CLI takes exactly one positional for it:

    lumen-cli ensure gitnaga "/opt/gitnaga/bin/gitnaga" --owner desktop-agent

## Working with a Qt application

    lumen-cli ensure <your-session-name> "/absolute/app --flag" --owner <your-agent>
    lumen-cli accessibility <your-session-name>

The tree is JSON. Each node has `ref`, `role`, `name`, `description`, `states`,
optional `bounds` (`x`, `y`, `width`, `height`) and `children`, plus a `stats`
object (`applications`, `nodes`, `named`, `interior`, `max_depth`) so you can
tell a populated tree from an empty one without guessing. `coordinates` is
`frame` when the bounds were moved onto the session's frame — the coordinates
`click` takes — and `window` when Lumen could not place the window (no probe
answered); window bounds are only right for a window at the frame's origin.
Controls that are not on screen report 0x0 bounds.

Quickshell panels publish this tree too: every `Button`, field and label with an
accessible name. Find a control there and click the centre of its bounds.

## The item tree

    lumen-cli tree <your-session-name>          # visible items
    lumen-cli tree <your-session-name> --all    # hidden items and windows too

Lumen loads a probe into every Qt process of the session (a Qt plugin; the
application is not modified), so this is the application's own view of itself:
every item of every window, including what the accessibility tree leaves out —
plain `Rectangle`s, unnamed `Text`, layouts, delegates. Each window has `pid`,
`title`, `size`, `mapped` and `origin` (where its content sits in the frame);
each item has:

- `type` (`Text`, `Rectangle`, or the QML component's name), `id` (its QML id),
  `objectName`;
- `rect`: `[x, y, width, height]` in frame coordinates when the window is
  mapped — click the centre of it;
- `visible: false`, `opacity`, `z`, `clip`, `enabled: false` when they differ
  from the default;
- `props`: `text`, `color`, `font` (`family`, `pixelSize`/`pointSize`, `bold`),
  `elide`, `wrapMode`, `truncated`, `contentWidth`/`contentHeight`,
  `implicitWidth`/`implicitHeight`, `checked`, `currentIndex`, `radius`,
  `spacing`, `padding` — whichever the item has;
- `clipped`: the id (or type) of the clipping ancestor, or `window`, that cuts
  part of the item off;
- `overflow: [dx, dy]`: text larger than its box by that many pixels, not
  elided; `elided: true` when Qt shortened it.

Read layout defects here instead of measuring pixels: text that overflows its
card, an item clipped by a `ListView`, a button that is `enabled: false`, two
siblings whose rects overlap. `hidden` counts the invisible items left out
(use `--all` to see them). The frame stays the verdict for how it *looks*
(colour, rendering); the tree is the verdict for where things *are*.

`tree` fails with exit 1 when no Qt process answers: the session is still
starting, has exited, or runs no Qt application.

Click by coordinate, in the session's frame:

    lumen-cli click <your-session-name> 240 160
    lumen-cli type  <your-session-name> "hello world"

The frame is everything the application has on screen, composited the way the
human sees it: windows at the top-left corner, dialogs and menus over them,
Quickshell panels where their anchors put them on a 1920x1080 output. A click
goes to whatever is on top at that point, so a menu you just opened takes the
next click, and a click outside it closes it.

`click`, `type` and `frame` **fail with exit 1 and a reason** when they cannot land: no
such session, nothing on screen yet (still starting, exited — the message names
the state; the application's own output is in its `session.log`), or nothing
drawn at that point (the message gives the frame size). Treat a non-zero exit
as "the human saw nothing happen", never as done.

Click first to focus a field, then `type` into it. **Re-read `tree` after
acting** — that is the verification loop. A session's window title reflects what
the client itself calls the window, so `status` is a cheap check that an action
landed.

Reading the boundary: the accessibility tree is empty while no application is
publishing (still starting, or already exited — retry). An application that
paints its own controls and sets no `Accessible.name` publishes structural
containers only; `tree` still has every item it draws.

## Reading pixels

    lumen-cli frame <your-session-name> /abs/out.png

writes the session's composited frame — exactly what the viewer shows the human
— as a PNG and prints `path`, `width` and `height`. This is the visual verdict
for anything you render: a Quickshell panel, a QML layout, a redraw after a
click. **Never stand up a private compositor (headless Sway, `grim`, a scratch
`XDG_RUNTIME_DIR`) to screenshot a Qt or Quickshell UI.** The human watches the
Lumen viewer; work done in a private compositor is invisible to them, and the
viewer shows an empty session list while you work.

The application must be a Qt program — Qt Widgets, QML loaded through
`QQmlApplicationEngine` or `QQuickView`, or a Quickshell configuration. A
launcher script or an application that forks or daemonizes is fine: its windows
are attributed to the session through the environment.

## Quickshell

    lumen-cli ensure <your-session-name> "/usr/bin/quickshell -p /absolute/shell.qml" --owner <you>

`FloatingWindow`, `PanelWindow` (a layer surface) and `PopupWindow` all show and
take input. The session's `status` title is the window title, or the layer
namespace (`quickshell`) for a panel-only config. A panel whose `visible` is
bound to state that starts false — opened by IPC or a keybind — maps nothing:
`click` and `frame` then say there is nothing on screen, which is correct.
Quickshell's IPC socket lives in the session's own runtime directory, not yours.

Pass the panel's own environment through `/usr/bin/env`, still as one argument:

    lumen-cli ensure <app>-panel "/usr/bin/env APP_CONFIG=/abs/config.json APP_STATE_DIR=/abs/state /usr/bin/quickshell -p /abs/shell.qml" --owner <you>
    lumen-cli frame <app>-panel /abs/panel.png

A load failure is in the session's `session.log` under
`~/.local/share/lumen/lumen-daemon/run/<session>/` (`Configuration Loaded` /
`Failed to load configuration`); QuickShell keeps showing the last config that
loaded, so read it after every edit.

Isolate the panel's state before you click anything: its actions write wherever
its config says. A copied config whose `stateDir` (or similar) still names the
live directory sends every click to the user's real panel state, even when the
environment variable points at scratch. Point the config itself at scratch, and
pass the real CLI on that isolated state, never a stub — the human watches the
session, and an action that never completes leaves it stuck on screen.

## Human feedback

The human watches your session live in the viewer and can take control or
annotate a region with a comment. Lumen crops those pixels out of the frame the
moment they send the note, so it keeps showing what they meant even after the
session redraws.

Feedback is non-blocking: check your inbox between steps and adjust.

    lumen-cli feedback <your-session-name>            # print pending notes
    lumen-cli feedback <your-session-name> --consume  # print and acknowledge them

Run `lumen-cli feedback` without a name to check all sessions, including ended
ones. Only a named session accepts `--consume`. Use the returned `session`
and `id` with `lumen-cli ack <name> --id <id>` after acting on a note.

A note carries `session`, `id`, `comment`, `author`, `created_at` and a `screenshot`
boolean. The annotated PNG is fetched separately as base64:

    lumen-cli feedback <name>             # then note the id
    # the image for note <id>:
    #   {"cmd":"note-image","name":"<name>","id":<id>}  → {"image":"<base64 png>"}

`--consume` acknowledges exactly the notes it returned, so a second call with
`--consume` returns nothing. Do not consume a note you have not acted on: use
`feedback` without `--consume` to read, and `ack --id` to acknowledge one note
after you have dealt with it.

Never block waiting for a human unless you are explicitly asked to.

Session names are addressed by name, and notes are keyed by session name: a
session that ends with unacknowledged notes leaves them queued, and the next
`ensure` of the same name hands them to whoever attaches.

## Driving Lumen with Lumen

The viewer is itself a Qt application, so you can host it as a session — a good
end-to-end check that hosting, streaming and input all work:

    lumen-cli ensure lumen-self "$(command -v lumen)" --owner <you>

## Finish

    lumen-cli stop <your-session-name>

This stops the process, reclaims its private profile directory and discards
anything the session held. Read what you still need first.

## Notes

- Sessions are isolated per agent; do not drive another agent's session name.
- The viewer is for the human, not for you. Do not narrate at them or paste
  screenshots at them; read the frame with `lumen-cli frame` when *you* need
  to verify something.
- If `lumen-cli` is not on your PATH it is at `~/.local/bin/lumen-cli`.
- If the viewer shows no sessions while agents report verifying UIs, the work is in
  a private compositor: look for `~/.hermes/cache/scratch/*/run{,time}/quickshell`,
  `sway.conf` and `grim` scripts, and move that work into `lumen-cli ensure`/`frame`.
  The in-repo copy of this skill is `skills/lumen/SKILL.md` in the lumen checkout;
  keep the two identical.
- If the daemon is down there is no socket: `systemctl --user status
  lumen.service`, or the human can start it from the viewer's Settings.
- The viewer is for watching: it opens fitted to the window, and the human can
  zoom (`+`/`-`, wheel, `Ctrl+0` actual size, `Ctrl+9` fit) and pan by dragging.
  Zoom is view-only — it never changes what the session believes its size is, so
  a click lands where the human aimed whatever the zoom. None of this affects
  the coordinates `click` takes, which are always in the session's own pixels.
- A human's note may carry a cropped image of what they were looking at. Fetch
  it with the `note-image` request after reading the note; it is not inlined.
