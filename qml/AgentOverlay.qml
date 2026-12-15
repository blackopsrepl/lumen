import QtQuick

// The agent activity overlay: what the agent is doing to the session, drawn
// over the frame while the human watches.
//
// The daemon streams one event per action the agent socket accepts — a click,
// typed text, a read of the frame or of the item tree — and this layer renders
// each one where it happened: a click as a square with a ripple, typing as a
// highlight on the focused surface with a ghost of the text, a read as a sweep
// across the frame. Entries animate and remove themselves; the client's list is
// only the feed.
//
// Delegates are created imperatively rather than through a Repeater: the
// activity list is replaced wholesale as entries arrive and age out, and a
// Repeater would then rebuild every delegate and restart every animation each
// time. Keyed by the event's serial, a delegate here is created once and owns
// its whole life.
//
// Nothing here takes input: the layer is a view of the agent, and the pointer
// belongs to the canvas underneath.
Item {
    id: overlay

    required property var sessionCanvas
    /// The client's activity feed for the active session. Only the arrivals
    /// matter; expiry is handled by the delegates' own lifetimes.
    required property var activity
    required property string activeName

    onActiveNameChanged: overlay.clear()

    /// Every delegate this overlay has created, keyed by the event's serial.
    property var live: ({})

    function clear() {
        for (const serial in live) {
            live[serial].destroy()
        }
        live = {}
    }

    onActivityChanged: {
        for (let i = 0; i < activity.length; i++) {
            const entry = activity[i]
            const serial = entry.serial
            if (live[serial] !== undefined) continue
            const kind = entry.kind
            const component = kind === "click" ? clickDelegate
                            : kind === "type"  ? typeDelegate
                                               : inspectDelegate
            // One property set for every delegate: createObject fails the
            // whole initial-property pass on a name the root does not have,
            // so each delegate root declares the full set and ignores what it
            // does not use.
            const item = component.createObject(frameLayer, {
                frameX: entry.x !== undefined ? entry.x : 0,
                frameY: entry.y !== undefined ? entry.y : 0,
                frameRectX: entry.rect ? entry.rect[0] : 0,
                frameRectY: entry.rect ? entry.rect[1] : 0,
                frameRectW: entry.rect ? entry.rect[2] : 0,
                frameRectH: entry.rect ? entry.rect[3] : 0,
                // The label rides with the marker: what was typed, or the
                // component a click landed on.
                ghostText: entry.text !== undefined ? entry.text
                         : entry.target !== undefined ? entry.target : ""
            })
            live[serial] = item
        }
    }

    // Everything is clipped to the frame's drawn rectangle, in stage
    // coordinates: an action near the frame's edge must not spill into the
    // viewer's chrome, and a zoomed-in view must not show indicators for parts
    // of the session that are off screen.
    //
    // No anchors.fill here — it would override the x/y below and the layer
    // would sit at the viewport's origin while the frame sits at the pan
    // offset, shifting every indicator by exactly that difference.
    Item {
        id: frameLayer
        clip: true

        x: sessionCanvas.frameRect().x
        y: sessionCanvas.frameRect().y
        width: sessionCanvas.frameRect().width
        height: sessionCanvas.frameRect().height
    }

    // --- click ----------------------------------------------------------------

    // A square snaps to the point, a ripple expands out of it, and a faint
    // crosshair lingers afterwards: the agent's pointer, parked where it last
    // acted until the next event replaces it.
    Component {
        id: clickDelegate

        Item {
            id: clickRoot
            property real frameX
            property real frameY
            property real frameRectX
            property real frameRectY
            property real frameRectW
            property real frameRectH
            property string ghostText

            // Layer coordinates, not stage ones: layer's origin *is* the
            // frame's origin, so a frame pixel lands at framePixel * scale.
            // mapFrameToStage would add the pan a second time.
            x: frameX * sessionCanvas.scale
            y: frameY * sessionCanvas.scale
            width: 1
            height: 1

            // The component the click landed on, outlined — this is the same
            // rectangle the tree reports for that widget, moved into frame
            // coordinates by the daemon. Without it a click names a point;
            // with it, the interface element itself.
            Rectangle {
                visible: clickRoot.frameRectW > 0 && clickRoot.frameRectH > 0
                x: clickRoot.frameRectX * sessionCanvas.scale - clickRoot.x
                y: clickRoot.frameRectY * sessionCanvas.scale - clickRoot.y
                width: clickRoot.frameRectW * sessionCanvas.scale
                height: clickRoot.frameRectH * sessionCanvas.scale
                radius: 5
                color: Qt.alpha(Theme.accent, 0.07)
                border.color: Qt.alpha(Theme.accent, 0.8)
                border.width: 2

                SequentialAnimation on opacity {
                    loops: 1
                    NumberAnimation { from: 1; to: 1; duration: 1300 }
                    NumberAnimation { from: 1; to: 0; duration: 400 }
                }
            }

            // Ripple: expands past the square and dies.
            Rectangle {
                anchors.centerIn: parent
                width: 28
                height: 28
                radius: 14
                color: "transparent"
                border.color: Theme.accent
                border.width: 2
                opacity: 0.8

                SequentialAnimation on scale {
                    loops: 1
                    NumberAnimation { from: 0.4; to: 2.2; duration: 700 }
                    NumberAnimation { from: 2.2; to: 2.2; duration: 1 }
                }
                SequentialAnimation on opacity {
                    loops: 1
                    NumberAnimation { from: 0.8; to: 0.25; duration: 450 }
                    NumberAnimation { from: 0.25; to: 0; duration: 250 }
                }
            }

            // The square: the marker itself.
            Rectangle {
                x: -14; y: -14
                width: 28; height: 28
                radius: 6
                color: Qt.alpha(Theme.accent, 0.10)
                border.color: Theme.accent
                border.width: 2

                SequentialAnimation on opacity {
                    loops: 1
                    NumberAnimation { from: 1; to: 1; duration: 900 }
                    NumberAnimation { from: 1; to: 0; duration: 350 }
                }
                Rectangle {
                    anchors.centerIn: parent
                    width: 6; height: 6; radius: 3
                    color: Theme.accent
                }
            }

            // What the click landed on, named. Small, beside the marker, gone
            // with it — the outline shows the extent, this names it.
            Rectangle {
                id: targetLabel
                x: Math.min(18, frameLayer.width - clickRoot.x - width - 4)
                y: 20
                width: targetText.width + 12
                height: targetText.height + 6
                radius: 4
                color: Qt.alpha(Theme.panel, 0.92)
                border.color: Theme.line
                border.width: 1
                visible: clickRoot.ghostText !== ""

                Text {
                    id: targetText
                    anchors.centerIn: parent
                    text: clickRoot.ghostText
                    color: Theme.accent
                    elide: Text.ElideRight
                    font.family: Theme.fontMono
                    font.pixelSize: Theme.fontSizeSmall
                }

                SequentialAnimation on opacity {
                    loops: 1
                    NumberAnimation { from: 1; to: 1; duration: 1300 }
                    NumberAnimation { from: 1; to: 0; duration: 400 }
                }
            }

            // The parked pointer: the square is gone, a faint cross stays.
            Item {
                x: -7; y: -7
                width: 14; height: 14

                Rectangle { anchors.verticalCenter: parent.verticalCenter; width: 14; height: 1; color: Qt.alpha(Theme.accent, 0.55) }
                Rectangle { anchors.horizontalCenter: parent.horizontalCenter; height: 14; width: 1; color: Qt.alpha(Theme.accent, 0.55) }

                // One animation owns this opacity: two of them writing the same
                // property would fight, each reset undoing the other's step.
                // Starts visible: the cross sits inside the square while the
                // square is still up, then outlives it as the parked pointer.
                SequentialAnimation on opacity {
                    loops: 1
                    PauseAnimation { duration: 850 }
                    NumberAnimation { from: 1; to: 1; duration: 1250 }
                    NumberAnimation { from: 1; to: 0; duration: 400 }
                }
            }

            Timer {
                interval: 2500
                running: true
                onTriggered: clickRoot.destroy()
            }
        }
    }

    // --- type -----------------------------------------------------------------

    // A highlight around the surface that holds keyboard focus, and a ghost of
    // the text rising off it. The rectangle is the truth the compositor reports
    // about where keys land, not a guess.
    Component {
        id: typeDelegate

        Item {
            id: typeRoot
            property real frameX
            property real frameY
            property real frameRectX
            property real frameRectY
            property real frameRectW
            property real frameRectH
            property string ghostText
            // Typing without a click first still lands on the topmost surface;
            // the anchor for the ghost is the highlight when there is one, and
            // the frame's origin otherwise.
            property bool hasRect: frameRectW > 0 && frameRectH > 0
            // Layer coordinates: layer's origin is the frame's origin.
            property real anchorX: (hasRect ? frameRectX : frameX) * sessionCanvas.scale
            property real anchorY: (hasRect ? frameRectY : frameY) * sessionCanvas.scale

            x: anchorX
            y: anchorY
            width: 1
            height: 1

            Rectangle {
                visible: typeRoot.hasRect
                x: 0
                y: 0
                width: typeRoot.frameRectW * sessionCanvas.scale
                height: typeRoot.frameRectH * sessionCanvas.scale
                radius: 6
                color: Qt.alpha(Theme.accent, 0.08)
                border.color: Theme.accent
                border.width: 2

                SequentialAnimation on opacity {
                    loops: 1
                    NumberAnimation { from: 0.35; to: 1; duration: 120 }
                    NumberAnimation { from: 1; to: 1; duration: 900 }
                    NumberAnimation { from: 1; to: 0; duration: 500 }
                }
            }

            // The ghost of what was typed. One line, however much was sent —
            // the human is watching a driver, not a chat. It sits just above
            // the highlight, except when that would fall outside the frame —
            // a window at the frame's origin is the common case, and the chip
            // would be clipped away entirely — in which case it drops inside.
            // X keeps the whole chip within the frame.
            Rectangle {
                id: ghost
                y: typeRoot.anchorY >= 36 ? -32 : 14
                x: {
                    // Keep the whole chip within the frame: clamp its absolute
                    // left into [4, layer width - width - 4].
                    const absMax = frameLayer.width - width - 4
                    return Math.max(4, Math.min(typeRoot.anchorX, absMax)) - typeRoot.anchorX
                }
                width: ghostLabel.width + 16
                height: ghostLabel.height + 8
                radius: 5
                color: Qt.alpha(Theme.panel, 0.92)
                border.color: Theme.line
                border.width: 1

                Text {
                    id: ghostLabel
                    anchors.centerIn: parent
                    text: typeRoot.ghostText.replace(/\n/g, "⏎").slice(0, 48)
                    color: Theme.accent
                    elide: Text.ElideRight
                    font.family: Theme.fontMono
                    font.pixelSize: Theme.fontSizeSmall
                }

                // A fade-out only. An opening stage from 0 engages the from
                // value before its first tick and reads as a flicker when the
                // next event replaces the delegate wholesale.
                SequentialAnimation on opacity {
                    loops: 1
                    NumberAnimation { from: 1; to: 1; duration: 1500 }
                    NumberAnimation { from: 1; to: 0; duration: 600 }
                }
            }

            Timer {
                interval: 2200
                running: true
                onTriggered: typeRoot.destroy()
            }
        }
    }

    // --- inspect --------------------------------------------------------------

    // A read of the frame or of the item tree: a band sweeps the frame once,
    // the way a scan moves over the thing being read. Distinct from a click and
    // from typing at a glance, and gone almost immediately.
    Component {
        id: inspectDelegate

        Item {
            id: inspectRoot
            property real frameX
            property real frameY
            property real frameRectX
            property real frameRectY
            property real frameRectW
            property real frameRectH
            property string ghostText
            x: 0
            y: 0
            width: frameLayer.width
            height: frameLayer.height

            Rectangle {
                id: band
                width: Math.max(90, frameLayer.width / 8)
                height: parent.height
                x: -band.width

                // Soft along the direction of travel, hard top to bottom: the
                // band fades in at its leading edge and out at its trailing
                // one, the way a scan moves over the surface.
                gradient: Gradient {
                    orientation: Gradient.Horizontal
                    GradientStop { position: 0; color: Qt.alpha(Theme.accent, 0) }
                    GradientStop { position: 0.5; color: Qt.alpha(Theme.accent, 0.13) }
                    GradientStop { position: 1; color: Qt.alpha(Theme.accent, 0) }
                }

                NumberAnimation on x {
                    loops: 1
                    from: -band.width
                    to: inspectRoot.width + band.width
                    duration: 900
                }
            }

            // A hairline around the frame while the sweep runs, so a read of a
            // surface far off screen is still visible at fitted zoom.
            Rectangle {
                anchors.fill: parent
                color: "transparent"
                border.color: Qt.alpha(Theme.accent, 0.5)
                border.width: 1
                radius: 2

                SequentialAnimation on opacity {
                    loops: 1
                    NumberAnimation { from: 1; to: 1; duration: 600 }
                    NumberAnimation { from: 1; to: 0; duration: 350 }
                }
            }

            Timer {
                interval: 1000
                running: true
                onTriggered: inspectRoot.destroy()
            }
        }
    }
}
