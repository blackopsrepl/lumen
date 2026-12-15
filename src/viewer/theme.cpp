// The theme singleton is a C++ type, so the QML module generator needs to see
// its declaration in a translation unit of this target to emit the registration
// that makes `Theme` resolve in QML.

#include "theme.h"

#include <QCoreApplication>
#include <QEvent>
#include <QFont>
#include <QFontDatabase>
#include <QFontInfo>
#include <QGuiApplication>
#include <QPalette>

#include <algorithm>

Theme::Theme(QObject* parent) : QObject(parent) {
    load();
    // The platform theme posts these when the desktop's colour scheme or fonts
    // change; QGuiApplication's own change signals are deprecated in Qt 6.
    if (QCoreApplication* app = QCoreApplication::instance()) {
        app->installEventFilter(this);
    }
}

bool Theme::eventFilter(QObject* watched, QEvent* event) {
    if (watched == QCoreApplication::instance() &&
        (event->type() == QEvent::ApplicationPaletteChange ||
         event->type() == QEvent::ApplicationFontChange)) {
        load();
        emit changed();
    }
    return QObject::eventFilter(watched, event);
}

void Theme::load() {
    const QPalette palette = QGuiApplication::palette();
    m_window = palette.color(QPalette::Active, QPalette::Window);
    m_text = palette.color(QPalette::Active, QPalette::WindowText);
    // Accent is the desktop's chosen accent (KDE's AccentColor); a platform
    // theme that sets none leaves it equal to Highlight.
    m_accent = palette.color(QPalette::Active, QPalette::Accent);
    m_accentInk = palette.color(QPalette::Active, QPalette::HighlightedText);

    const QFont general = QFontDatabase::systemFont(QFontDatabase::GeneralFont);
    m_fontSans = general.family();
    m_fontMono = QFontDatabase::systemFont(QFontDatabase::FixedFont).family();
    // The QML sizes text in pixels; QFontInfo resolves the desktop's point
    // size at the logical DPI.
    m_fontSize = std::max(9, QFontInfo(general).pixelSize());
}

QColor Theme::tone(double t) const {
    if (t >= 0) {
        const auto toward = [t](int from, int to) {
            return std::clamp(qRound(from + t * (to - from)), 0, 255);
        };
        return QColor(toward(m_window.red(), m_text.red()),
                      toward(m_window.green(), m_text.green()),
                      toward(m_window.blue(), m_text.blue()));
    }
    const int far = m_text.lightness() > m_window.lightness() ? 0 : 255;
    const auto away = [s = -t, far](int from) {
        return std::clamp(qRound(from + s * (far - from)), 0, 255);
    };
    return QColor(away(m_window.red()), away(m_window.green()), away(m_window.blue()));
}
