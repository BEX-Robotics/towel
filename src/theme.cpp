#include "theme.h"

#include <QApplication>
#ifdef TOWEL_PORTAL
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusVariant>
#endif
#include <QSettings>
#include <QStyleHints>
#include <QFontDatabase>
#include <QFontMetrics>
#include <QHash>
#include <QIcon>
#include <QIconEngine>
#include <QPainter>
#include <QPainterPath>
#include <QWidget>

#include <algorithm>
#include <atomic>
#include <cmath>

namespace theme {
namespace {
std::atomic<bool> g_light = false; // the look: see setLight; read by diff builds on worker threads
int g_portal = -1;                  // the portal's color scheme as last read or told, -1 before
}

// Towel's lane palette: ten hues at matched brightness, so no branch shouts.
QColor lane(int i) {
    static const QColor pal[] = {
        QColor(0x5a, 0xa9, 0xe6), // sky
        QColor(0xe0, 0x71, 0x9c), // rose
        QColor(0x7b, 0xc9, 0x6f), // leaf
        QColor(0xf0, 0xa3, 0x5e), // amber
        QColor(0xa5, 0x8c, 0xf0), // violet
        QColor(0x4f, 0xc1, 0xb5), // teal
        QColor(0xe8, 0xd1, 0x6a), // sand
        QColor(0xef, 0x7a, 0x6d), // coral
        QColor(0x6f, 0x8f, 0xf2), // indigo
        QColor(0xc5, 0x8f, 0xd1), // orchid
    };
    const QColor c = pal[((i % 10) + 10) % 10];
    return g_light ? c.darker(140) : c; // pastels wash out on a light page
}

QColor statusColor(const QString &s) {
    if (s == QLatin1String("A")) return green;
    if (s == QLatin1String("D")) return red;
    if (s == QLatin1String("R")) return blue;
    return yellow;
}

namespace {
double g_zoom = 1.0;
}

double zoom() { return g_zoom; }

Zoom *Zoom::instance() {
    static Zoom z;
    return &z;
}

int zp(int px) { return int(px * std::sqrt(zoom()) + 0.5); }

// Cached per pixel size and zoom: views call this for every row they paint.
int lineHeight(int px) {
    static QHash<int, int> cache;
    static double cachedZoom = 0;
    if (cachedZoom != g_zoom) {
        cache.clear();
        cachedZoom = g_zoom;
    }

    auto it = cache.constFind(px);
    if (it != cache.constEnd()) return *it;
    return *cache.insert(px, QFontMetrics(uiFont(px)).height());
}

namespace {
// Scales one size of a widget, keeping its unzoomed value in a property so repeated steps
// never drift. If the widget changed the size itself since we last set it, that new value
// becomes the base.
int rescaled(QWidget *w, const char *name, int current, double oldZoom) {
    const QVariant stored = w->property(name);
    double base = current / oldZoom;
    if (stored.isValid()) {
        const QPointF p = stored.toPointF(); // x: base, y: the value we last applied
        if (int(p.y()) == current) base = p.x();
    }

    const int now = std::max(1, int(base * g_zoom + 0.5));
    w->setProperty(name, QPointF(base, now));
    return now;
}
} // namespace

void setZoom(double factor) {
    factor = std::clamp(factor, 0.6, 3.0);
    if (qFuzzyCompare(factor, g_zoom)) return;
    const double old = g_zoom;
    g_zoom = factor;
    QApplication::setFont(uiFont(13));

    for (QWidget *w : QApplication::allWidgets()) {
        // A styled widget does not pick up a new application font by itself (and re-applying
        // the style sheet would restore each font to its first-styled size), so widgets that
        // follow the application font get it set directly, every time.
        if (!w->testAttribute(Qt::WA_SetFont) || w->property("towelAppFont").toBool()) {
            w->setFont(QApplication::font(w));
            w->setProperty("towelAppFont", true);
        } else if (w->font().pixelSize() > 0) {
            QFont f = w->font();
            f.setPixelSize(std::max(6, rescaled(w, "towelPx", f.pixelSize(), old)));
            w->setFont(f);
        }

        if (w->minimumHeight() == w->maximumHeight() && w->minimumHeight() > 0) w->setFixedHeight(rescaled(w, "towelH", w->minimumHeight(), old));
        if (w->minimumWidth() == w->maximumWidth() && w->minimumWidth() > 0) w->setFixedWidth(rescaled(w, "towelW", w->minimumWidth(), old));
    }

    emit Zoom::instance() -> changed();
}

QFont uiFont(int px, bool bold) {
    QFont f = QFontDatabase::systemFont(QFontDatabase::GeneralFont);
    f.setPixelSize(z(px));
    f.setBold(bold);

    return f;
}

QFont monoFont(int px) {
    QFont f = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    f.setPixelSize(z(px));
    f.setStyleHint(QFont::Monospace);

    return f;
}

// The look's colors: dark (Towel's first) and light, quiet like GitHub's.
namespace {
struct Shade {
    QColor *color;
    QRgb dark, light;
};

const Shade shades[] = {
    {&bg, 0x1b1d23, 0xfbfbfc},
    {&graphBg, 0x17191e, 0xf6f7f9},
    {&panel, 0x21242b, 0xf0f2f5},
    {&sidebar, 0x1e2127, 0xf3f4f6},
    {&topbar, 0x15171b, 0xe9ecf0},
    {&border, 0x2b2f37, 0xd6dae0},
    {&text, 0xd8dce3, 0x1f2328},
    {&bright, 0xffffff, 0x000000},
    {&dim, 0x8d94a1, 0x59636e},
    {&faint, 0x5c6370, 0x8c959f},
    {&accent, 0x3fa2f7, 0x0969da},
    {&selection, 0x28374b, 0xdbe8fa},
    {&hover, 0x232730, 0xeaedf1},
    {&field, 0x272b33, 0xffffff},
    {&ink, 0x121418, 0xffffff},
    {&tooltip, 0x0f1114, 0xffffff},
    {&pressed, 0x30353f, 0xdde1e7},
    {&buttonHover, 0x2a2e37, 0xe3e7ec},
    {&primary, 0x2f7cc4, 0x0969da},
    {&primaryHover, 0x3a8fdc, 0x0860c8},
    {&primaryOff, 0x263241, 0xc9d6e8},
    {&scroll, 0x3a3f49, 0xc5cad2},
    {&scrollHover, 0x4a505b, 0xa9b0ba},
    {&opFailed, 0x3a2226, 0xfbe4e6},
    {&opDone, 0x1e3326, 0xe2f4e7},
    {&warnBg, 0x3a3220, 0xfff4d6},
    {&imageBg, 0x14161a, 0xeef0f3},
    {&hunkText, 0x7f9cc4, 0x4f6f9a},
    {&addBg, 0x1a2e22, 0xe8f5ec},
    {&delBg, 0x311f26, 0xfcebed},
    {&addEditBg, 0x18241e, 0xf1f9f3},
    {&delEditBg, 0x271c21, 0xfdf3f4},
    {&addGutter, 0x1f3a2a, 0xd3ecda},
    {&delGutter, 0x40242c, 0xf6d5d9},
    {&addMark, 0x2c6e42, 0x9fdcae},
    {&delMark, 0x823642, 0xf4a8b1},
    {&markText, 0xf4f6f8, 0x0d1117},
    {&addCaret, 0x5cd67f, 0x1a7f37},
    {&delCaret, 0xf06a74, 0xcf222e},
    {&wsBg, 0x1f2228, 0xf2f3f5},
    {&wsGutter, 0x262930, 0xe6e8ec},
    {&movedBg, 0x221f33, 0xf1ecfc},
    {&movedGutter, 0x2b2742, 0xe2d9f7},
    {&moved, 0xa58cf0, 0x6f42c1},
    {&hunkBg, 0x1d2635, 0xebf1fa},
    {&filler, 0x1e2026, 0xf3f4f6},
    {&gutter, 0x1a1c21, 0xf6f7f9},
    {&green, 0x4cc26b, 0x1a7f37},
    {&red, 0xe5534b, 0xcf222e},
    {&yellow, 0xe0a43a, 0x9a6700},
    {&blue, 0x4c9fe0, 0x0969da},
};

bool themeColor(const QColor *c) {
    return std::any_of(std::begin(shades), std::end(shades), [c](const Shade &s) { return s.color == c; });
}
} // namespace

bool light() { return g_light; }

#ifdef TOWEL_PORTAL
// The XDG desktop portal's color scheme: 0 no preference, 1 dark, 2 light;
// -1 when there is no portal (asked briefly, so a missing one costs no wait).
int portalScheme() {
    if (g_portal >= 0)
        return g_portal;

    for (const char *method : {"ReadOne", "Read"}) { // ReadOne is Settings v2 (portal 1.17); older ones only have Read
        QDBusMessage call = QDBusMessage::createMethodCall(QStringLiteral("org.freedesktop.portal.Desktop"), QStringLiteral("/org/freedesktop/portal/desktop"),
            QStringLiteral("org.freedesktop.portal.Settings"), QString::fromLatin1(method));
        call << QStringLiteral("org.freedesktop.appearance") << QStringLiteral("color-scheme");
        const QDBusMessage reply = QDBusConnection::sessionBus().call(call, QDBus::Block, 500);
        if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty())
            continue;

        QVariant v = reply.arguments().first();
        while (v.canConvert<QDBusVariant>()) v = v.value<QDBusVariant>().variant(); // ReadOne gives v, Read gives v in v
        g_portal = v.toInt();
        return g_portal;
    }
    g_portal = -2; // none: asked once
    return g_portal;
}

Portal::Portal() {
    QDBusConnection::sessionBus().connect(QStringLiteral("org.freedesktop.portal.Desktop"), QStringLiteral("/org/freedesktop/portal/desktop"),
        QStringLiteral("org.freedesktop.portal.Settings"), QStringLiteral("SettingChanged"), this, SLOT(changed(QString, QString, QDBusVariant)));
}

void Portal::changed(const QString &ns, const QString &key, const QDBusVariant &value) {
    if (ns != QLatin1String("org.freedesktop.appearance") || key != QLatin1String("color-scheme"))
        return;

    g_portal = value.variant().toInt(); // told: no need to ask again
    followLook();
}
#endif

// What the desktop asks for: Qt knows it on macOS and Windows; on Linux the
// portal does. Its "no preference" (0) is GNOME's default style, a light one.
bool desktopIsLight() {
#ifdef TOWEL_PORTAL
    if (const int scheme = portalScheme(); scheme >= 0)
        return scheme != 1;

#endif
    return QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Light;
}

Look *Look::instance() {
    static Look l = {};
    return &l;
}

void setLight(bool on) {
    g_light = on;
    for (const Shade &s : shades) *s.color = QColor::fromRgb(on ? s.light : s.dark);
    QPalette pal = {};
    pal.setColor(QPalette::Window, bg);
    pal.setColor(QPalette::WindowText, text);
    pal.setColor(QPalette::Base, field);
    pal.setColor(QPalette::AlternateBase, panel);
    pal.setColor(QPalette::Text, text);
    pal.setColor(QPalette::Button, panel);
    pal.setColor(QPalette::ButtonText, text);
    pal.setColor(QPalette::Highlight, selection);
    pal.setColor(QPalette::HighlightedText, bright);
    pal.setColor(QPalette::ToolTipBase, tooltip);
    pal.setColor(QPalette::ToolTipText, text);
    pal.setColor(QPalette::PlaceholderText, faint);
    QApplication::setPalette(pal);
    qApp->setStyleSheet(styleSheet());
    emit Look::instance()->changed();
    for (QWidget *w : QApplication::allWidgets()) w->update();
}

// The color's address names it: after a change of look the widget takes the
// new value of the same color. Set again, a widget keeps one hook per role.
void followColor(QWidget *w, const QColor &color, QPalette::ColorRole role) {
    const auto apply = [](QWidget *w, const QColor &c, QPalette::ColorRole role) {
        QPalette pal = w->palette();
        pal.setColor(role, c);
        w->setPalette(pal);
        if (role == QPalette::Window) w->setAutoFillBackground(true);
    };
    apply(w, color, role);
    const QByteArray key = "towelColor" + QByteArray::number(int(role));
    w->setProperty(key, themeColor(&color) ? QVariant::fromValue(quintptr(&color)) : QVariant());
    if (w->property(key + "Hooked").toBool())
        return;

    w->setProperty(key + "Hooked", true);
    QObject::connect(Look::instance(), &Look::changed, w, [w, key, role, apply] {
        if (const quintptr c = w->property(key).value<quintptr>()) apply(w, *reinterpret_cast<const QColor *>(c), role);
    });
}

void followLook() {
    static bool hooked = false;
    if (!hooked) {
        hooked = true;
        QObject::connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, qApp, followLook);
#ifdef TOWEL_PORTAL
        static Portal portal = {}; // tells of the desktop's changes from now on
#endif
    }
    const QString want = QSettings().value("look").toString();
    const bool on = want == QLatin1String("light") || (want != QLatin1String("dark") && desktopIsLight());
    if (on != g_light || bg == QColor()) setLight(on);
}

void followStyle(QWidget *w, const std::function<QString()> &css) {
    w->setStyleSheet(css());
    QObject::connect(Look::instance(), &Look::changed, w, [w, css] { w->setStyleSheet(css()); });
}

// The app's style sheet, in the colors of the look.
QString styleSheet() {
    QString css = QStringLiteral(R"(
QWidget { color: @text; }
QToolTip { background: @tooltip; color: @text; border: 1px solid @border; padding: 4px; }
QPushButton, QToolButton {
  background: transparent; border: 1px solid transparent; border-radius: 5px;
  padding: 4px 10px; color: @text;
}
QPushButton:hover, QToolButton:hover { background: @buttonHover; }
QPushButton:pressed, QToolButton:pressed { background: @pressed; }
QPushButton:checked, QToolButton:checked { background: @selection; border-color: @accent; }
QPushButton:disabled, QToolButton:disabled { color: @faint; }
QPushButton[chip="true"] { background: @field; }
QPushButton[chip="true"]:hover { background: @pressed; }
QPushButton[primary="true"] { background: @primary; color: white; }
QPushButton[primary="true"]:hover { background: @primaryHover; }
QPushButton[primary="true"]:disabled { background: @primaryOff; color: @faint; }
QCheckBox { spacing: 8px; }
QLineEdit, QPlainTextEdit {
  background: @field; border: 1px solid @border; border-radius: 6px; padding: 4px 8px;
  selection-background-color: @selection; color: @text;
}
QLineEdit:focus, QPlainTextEdit:focus { border-color: @accent; }
QScrollBar:vertical { background: transparent; width: 10px; margin: 0; }
QScrollBar:horizontal { background: transparent; height: 10px; margin: 0; }
QScrollBar::handle { background: @scroll; border-radius: 4px; min-height: 30px; min-width: 30px; }
QScrollBar::handle:hover { background: @scrollHover; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }
QSplitter::handle { background: @border; }
QSplitter::handle:hover { background: @accent; }
QScrollArea { border: none; }
QDialog { background: @panel; }
QTabBar::tab {
  background: transparent; color: @dim; padding: 6px 14px; margin-right: 2px;
  border: none; border-top-left-radius: 6px; border-top-right-radius: 6px;
}
QTabBar::tab:hover { background: @buttonHover; color: @text; }
QTabBar::tab:selected { background: @bg; color: @bright; font-weight: bold; }
)");
    // longest names first, so @primaryHover is not read as @primary
    const std::pair<const char *, const QColor *> names[] = {{"@primaryHover", &primaryHover}, {"@primaryOff", &primaryOff}, {"@scrollHover", &scrollHover}, {"@buttonHover", &buttonHover},
        {"@selection", &selection}, {"@tooltip", &tooltip}, {"@pressed", &pressed}, {"@primary", &primary}, {"@border", &border}, {"@accent", &accent},
        {"@bright", &bright}, {"@scroll", &scroll}, {"@field", &field}, {"@hover", &hover}, {"@faint", &faint}, {"@panel", &panel}, {"@text", &text},
        {"@dim", &dim}, {"@bg", &bg}};
    for (const auto &[name, c] : names) css.replace(QLatin1String(name), c->name());

    return css;
}

namespace {
// The toolbar glyphs (Back and after), on paintIcon's 16x16 grid with its pen.
void paintToolGlyph(QPainter *p, Icon icon) {
    switch (icon) {
    case Icon::Back:
        p->drawLine(QPointF(2.5, 8), QPointF(13.5, 8));
        p->drawPolyline(QPolygonF({QPointF(7.5, 3), QPointF(2.5, 8), QPointF(7.5, 13)}));
        break;

    case Icon::Up:
        p->drawPolyline(QPolygonF({QPointF(3, 10.5), QPointF(8, 5.5), QPointF(13, 10.5)}));
        break;

    case Icon::Down:
        p->drawPolyline(QPolygonF({QPointF(3, 5.5), QPointF(8, 10.5), QPointF(13, 5.5)}));
        break;

    case Icon::Close:
        p->drawLine(QPointF(4, 4), QPointF(12, 12));
        p->drawLine(QPointF(12, 4), QPointF(4, 12));
        break;

    default:
        break;
    }
}
} // namespace

void paintIcon(QPainter *p, Icon icon, const QRectF &r, const QColor &c) {
    p->save();
    p->setRenderHint(QPainter::Antialiasing);
    p->translate(r.topLeft());
    p->scale(r.width() / 16.0, r.height() / 16.0);
    const bool bold = icon >= Icon::Back; // toolbar glyphs: read at a glance
    QPen pen(c, bold ? 2.0 : 1.4);
    pen.setJoinStyle(Qt::RoundJoin);
    pen.setCapStyle(Qt::RoundCap);
    p->setPen(pen);
    p->setBrush(Qt::NoBrush);
    switch (icon) {
    case Icon::Laptop:
        p->drawRoundedRect(QRectF(3, 3.5, 10, 7), 1, 1);
        p->drawLine(QPointF(1.5, 12.5), QPointF(14.5, 12.5));
        break;

    case Icon::Cloud: {
        QPainterPath path(QPointF(4.5, 12.5));
        path.lineTo(11.7, 12.5);
        path.cubicTo(15.2, 12.5, 15.4, 7.2, 12.0, 6.9);
        path.cubicTo(11.2, 3.0, 5.6, 2.8, 4.3, 6.0);
        path.cubicTo(0.6, 6.4, 1.0, 12.5, 4.5, 12.5);
        p->drawPath(path);
        break;
    }

    case Icon::Tag: {
        QPainterPath path(QPointF(2, 2.5));
        path.lineTo(7.5, 2.5);
        path.lineTo(14, 9);
        path.lineTo(9, 14);
        path.lineTo(2.5, 7.5);
        path.closeSubpath();
        p->drawPath(path);
        p->setPen(Qt::NoPen);
        p->setBrush(c);
        p->drawEllipse(QPointF(5, 5.5), 1, 1);
        break;
    }

    case Icon::Branch:
        p->drawEllipse(QPointF(4.5, 3.5), 1.6, 1.6);
        p->drawEllipse(QPointF(4.5, 12.5), 1.6, 1.6);
        p->drawEllipse(QPointF(11.5, 5), 1.6, 1.6);
        p->drawLine(QPointF(4.5, 5.1), QPointF(4.5, 10.9));
        {
            QPainterPath path(QPointF(11.5, 6.6));
            path.cubicTo(11.5, 9.6, 4.5, 8.8, 4.5, 10.9);
            p->drawPath(path);
        }
        break;

    case Icon::Stash: {
        QPainterPath path(QPointF(2, 9.5));
        path.lineTo(3.5, 3.5);
        path.lineTo(12.5, 3.5);
        path.lineTo(14, 9.5);
        path.lineTo(14, 13);
        path.lineTo(2, 13);
        path.closeSubpath();
        p->drawPath(path);
        p->drawPolyline(QPolygonF({QPointF(2, 9.5), QPointF(5.5, 9.5), QPointF(6.5, 11), QPointF(9.5, 11), QPointF(10.5, 9.5), QPointF(14, 9.5)}));
        break;
    }

    default:
        paintToolGlyph(p, icon);
        break;
    }
    p->restore();
}

QIcon toolIcon(Icon icon) {
    // drawn straight onto the painter, so it is sharp at any zoom, screen and scale factor
    class Engine : public QIconEngine {
    public:
        explicit Engine(Icon icon) : m_icon(icon) {}
        void paint(QPainter *p, const QRect &r, QIcon::Mode mode, QIcon::State) override {
            paintIcon(p, m_icon, r, mode == QIcon::Disabled ? faint : text);
        }
        QIconEngine *clone() const override { return new Engine(m_icon); }
        QPixmap pixmap(const QSize &size, QIcon::Mode mode, QIcon::State state) override {
            return scaledPixmap(size, mode, state, 1);
        }
        QPixmap scaledPixmap(const QSize &size, QIcon::Mode mode, QIcon::State state, qreal scale) override {
            QPixmap pm(size * scale);
            pm.setDevicePixelRatio(scale);
            pm.fill(Qt::transparent);
            QPainter p(&pm);
            paint(&p, QRect(QPoint(), size), mode, state);

            return pm;
        }

    private:
        Icon m_icon;
    };
    return QIcon(new Engine(icon));
}

} // namespace theme
