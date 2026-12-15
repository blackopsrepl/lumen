#!/usr/bin/env bash
# Install the Lumen daemon as a systemd user service.
#
# The daemon owns the compositor and every session, and must outlive any viewer
# window, so it is a real user service rather than a child of the GUI. This
# installs the binaries and the unit, then enables it. Nothing here needs root:
# it all lives under the invoking user's home.
set -euo pipefail

PREFIX="${PREFIX:-$HOME/.local}"
BINDIR="$PREFIX/bin"
UNITDIR="${XDG_CONFIG_HOME:-$HOME/.config}/systemd/user"
SOURCE_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="${BUILD_DIR:-$SOURCE_DIR/build}"

say() { printf '%s\n' "$*"; }

if [[ ! -x "$BUILD_DIR/lumen-daemon" ]]; then
    say "lumen: no build at $BUILD_DIR — run 'cmake -B build && cmake --build build' first"
    exit 1
fi

install -d "$BINDIR" "$UNITDIR"

for binary in lumen-daemon lumen lumen-cli; do
    install -m 0755 "$BUILD_DIR/$binary" "$BINDIR/$binary"
    say "installed $BINDIR/$binary"
done

# The item probe the daemon loads into every session: lumen-daemon looks for
# it in ../lib/lumen/plugins beside its own binary.
PLUGINDIR="$PREFIX/lib/lumen/plugins/generic"
install -d "$PLUGINDIR"
install -m 0755 "$BUILD_DIR/plugins/generic/liblumenprobe.so" "$PLUGINDIR/liblumenprobe.so"
say "installed $PLUGINDIR/liblumenprobe.so"

# The launcher entry: it is what puts the viewer in the app launcher and the
# menu's Apps list. `Exec=lumen` assumes the binary is on the desktop's PATH;
# a prefix outside the default PATH would leave the row launching nothing, so
# the installed copy names the binary by its absolute path.
APPDIR="${XDG_DATA_HOME:-$HOME/.local/share}/applications"
install -d "$APPDIR"
sed "s|^Exec=.*|Exec=$BINDIR/lumen|" "$SOURCE_DIR/packaging/lumen.desktop" > "$APPDIR/lumen.desktop"
say "installed $APPDIR/lumen.desktop"

# The mascot as the launcher icon, under the icon theme's user tree so
# Icon=lumen resolves by name. Downscale to the standard 512 tile when a
# converter is present; the raw mascot is square, so it needs no crop.
ICONDIR="${XDG_DATA_HOME:-$HOME/.local/share}/icons/hicolor/512x512/apps"
install -d "$ICONDIR"
if command -v magick > /dev/null 2>&1; then
    magick "$SOURCE_DIR/docs/images/lumen-mascot.png" -resize 512x512 "$ICONDIR/lumen.png"
elif command -v convert > /dev/null 2>&1; then
    convert "$SOURCE_DIR/docs/images/lumen-mascot.png" -resize 512x512 "$ICONDIR/lumen.png"
else
    install -m 0644 "$SOURCE_DIR/docs/images/lumen-mascot.png" "$ICONDIR/lumen.png"
fi
say "installed $ICONDIR/lumen.png"

# A running instance holds the compositor socket and the profile tree; replacing
# the binary underneath it would leave the old process serving stale code.
if systemctl --user is-active --quiet lumen.service; then
    say "stopping the running daemon before replacing it"
    systemctl --user stop lumen.service
fi

# The daemon owns the compositor, and a session an agent is driving must not die
# because the human logged out. `enable-linger` is what makes the user manager
# outlive the last session; without it the service is stopped at logout no
# matter how it is enabled, so a fresh install would quietly not do what the
# README promises.
if [[ "$(loginctl show-user "$(id -un)" -p Linger --value 2>/dev/null)" != "yes" ]]; then
    if loginctl enable-linger "$(id -un)" 2>/dev/null; then
        say "enabled linger: the daemon now survives logout"
    else
        say "WARNING: could not enable linger — the daemon will stop at logout."
        say "         Run 'loginctl enable-linger $(id -un)' to fix it."
    fi
fi

install -m 0644 "$SOURCE_DIR/packaging/lumen.service" "$UNITDIR/lumen.service"
say "installed $UNITDIR/lumen.service"

systemctl --user daemon-reload
systemctl --user enable lumen.service
systemctl --user restart lumen.service

say "daemon status: $(systemctl --user is-active lumen.service)"
say "sockets: $(ls /run/user/"$(id -u)"/lumen-agent.sock 2>/dev/null || echo 'not yet listening')"
