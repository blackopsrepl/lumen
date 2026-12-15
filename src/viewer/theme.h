// Lumen's palette and type scale, inherited from the desktop's Qt theme.
//
// This is a C++ singleton rather than a QML one. A QML `pragma Singleton` is
// resolved through the module's generated metadata, and when that resolution
// fails the properties are simply undefined — the window renders in the default
// palette with no error of its own, which is a silent and very confusing
// failure. A registered instance either exists or the module fails to load, and
// the values are then available to QML exactly as `Theme.bg`.
//
// Every surface, line and text tone is derived from the application palette the
// platform theme supplies (KDE's kdeglobals, qt6ct, …), and the faces and sizes
// from its general and fixed fonts. Tones are steps along the line from the
// window colour to the window text colour, so the same steps read as raised on
// a dark scheme and as recessed on a light one. A palette or font change on the
// desktop reaches a running viewer through `changed`.
//
// `human` and `danger` stay fixed: they are signals (the human holding control,
// a failure), and a colour scheme has no role that carries either reliably.

#pragma once

#include <QColor>
#include <QObject>

class Theme : public QObject {
    Q_OBJECT

    Q_PROPERTY(QColor bg READ bg NOTIFY changed)
    Q_PROPERTY(QColor panel READ panel NOTIFY changed)
    Q_PROPERTY(QColor panel2 READ panel2 NOTIFY changed)
    Q_PROPERTY(QColor raised READ raised NOTIFY changed)
    Q_PROPERTY(QColor line READ line NOTIFY changed)
    Q_PROPERTY(QColor lineSoft READ lineSoft NOTIFY changed)

    Q_PROPERTY(QColor text READ text NOTIFY changed)
    Q_PROPERTY(QColor muted READ muted NOTIFY changed)
    Q_PROPERTY(QColor faint READ faint NOTIFY changed)

    Q_PROPERTY(QColor accent READ accent NOTIFY changed)
    Q_PROPERTY(QColor accentInk READ accentInk NOTIFY changed)
    Q_PROPERTY(QColor human READ human CONSTANT)
    Q_PROPERTY(QColor humanInk READ humanInk CONSTANT)
    Q_PROPERTY(QColor danger READ danger CONSTANT)

    // Interaction states. A control needs a resting, a hovered and a pressed
    // surface, plus a focus ring, or it reads as an unstyled default widget
    // sitting in the middle of a designed window.
    Q_PROPERTY(QColor hover READ hover NOTIFY changed)
    Q_PROPERTY(QColor press READ press NOTIFY changed)
    Q_PROPERTY(QColor lineStrong READ lineStrong NOTIFY changed)
    Q_PROPERTY(QColor focusRing READ focusRing NOTIFY changed)
    Q_PROPERTY(QColor scrim READ scrim NOTIFY changed)

    // A restrained chrome ramp. The reference is a soft machined surface, not a
    // heavy gradient: the stops differ by a few percent, enough to give a button
    // a lit top and a shaded bottom without the surface becoming the loudest
    // thing on screen.
    Q_PROPERTY(QColor metalTop READ metalTop NOTIFY changed)
    Q_PROPERTY(QColor metalMid READ metalMid NOTIFY changed)
    Q_PROPERTY(QColor metalBottom READ metalBottom NOTIFY changed)
    Q_PROPERTY(QColor metalEdge READ metalEdge NOTIFY changed)
    Q_PROPERTY(QColor metalSeam READ metalSeam NOTIFY changed)
    Q_PROPERTY(QColor metalTopActive READ metalTopActive NOTIFY changed)
    Q_PROPERTY(QColor metalBottomActive READ metalBottomActive NOTIFY changed)
    Q_PROPERTY(QColor wellTop READ wellTop NOTIFY changed)
    Q_PROPERTY(QColor wellBottom READ wellBottom NOTIFY changed)

    Q_PROPERTY(int radius READ radius CONSTANT)
    Q_PROPERTY(int radiusLarge READ radiusLarge CONSTANT)
    Q_PROPERTY(int controlHeight READ controlHeight CONSTANT)

    Q_PROPERTY(QString fontMono READ fontMono NOTIFY changed)
    Q_PROPERTY(QString fontSans READ fontSans NOTIFY changed)

    Q_PROPERTY(int fontSize READ fontSize NOTIFY changed)
    Q_PROPERTY(int fontSizeSmall READ fontSizeSmall NOTIFY changed)
    Q_PROPERTY(int fontSizeTitle READ fontSizeTitle NOTIFY changed)

  public:
    explicit Theme(QObject* parent = nullptr);

    static Theme* instance() {
        static Theme theme;
        return &theme;
    }

    QColor bg() const { return m_window; }
    QColor panel() const { return tone(0.035); }
    QColor panel2() const { return tone(-0.22); }
    QColor raised() const { return tone(0.07); }
    QColor line() const { return tone(0.11); }
    QColor lineSoft() const { return tone(0.075); }

    QColor text() const { return m_text; }
    QColor muted() const { return tone(0.66); }
    QColor faint() const { return tone(0.43); }

    QColor accent() const { return m_accent; }
    QColor accentInk() const { return m_accentInk; }
    QColor human() const { return QColor(QStringLiteral("#d8a04e")); }
    QColor humanInk() const { return QColor(QStringLiteral("#231804")); }
    QColor danger() const { return QColor(QStringLiteral("#d9776a")); }

    QColor hover() const { return tone(0.12); }
    QColor press() const { return tone(0.023); }
    QColor lineStrong() const { return tone(0.19); }
    QColor focusRing() const { return withAlpha(m_accent, 110); }
    QColor scrim() const { return withAlpha(tone(-0.5), 150); }

    // Soft machined chrome: the stops sit within a few percent of each other.
    QColor metalTop() const { return tone(0.093); }
    QColor metalMid() const { return tone(0.065); }
    QColor metalBottom() const { return tone(0.037); }
    QColor metalEdge() const { return tone(0.19); }
    QColor metalSeam() const { return tone(0.01); }
    QColor metalTopActive() const { return tone(0.023); }
    QColor metalBottomActive() const { return tone(0.005); }
    // A well is recessed: further from the text than the shell, and inverted
    // top-to-bottom.
    QColor wellTop() const { return tone(-0.28); }
    QColor wellBottom() const { return m_window; }

    int radius() const { return 6; }
    int radiusLarge() const { return 10; }
    int controlHeight() const { return 30; }

    QString fontMono() const { return m_fontMono; }
    QString fontSans() const { return m_fontSans; }

    int fontSize() const { return m_fontSize; }
    int fontSizeSmall() const { return qRound(m_fontSize * 11.0 / 13.0); }
    int fontSizeTitle() const { return qRound(m_fontSize * 15.0 / 13.0); }

  signals:
    void changed();

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

  private:
    void load();
    // A step of `t` from the window colour towards the text colour; a negative
    // step moves away from it, towards black on a dark scheme and white on a
    // light one.
    QColor tone(double t) const;
    static QColor withAlpha(QColor color, int alpha) {
        color.setAlpha(alpha);
        return color;
    }

    QColor m_window;
    QColor m_text;
    QColor m_accent;
    QColor m_accentInk;
    QString m_fontSans;
    QString m_fontMono;
    int m_fontSize = 13;
};
