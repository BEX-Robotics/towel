#pragma once
#include <QColor>
#include <QFont>
#include <QObject>
#include <QPalette>
#include <functional>
#ifdef TOWEL_PORTAL
#include <QDBusVariant>
#endif

class QIcon;
class QWidget;
class QPainter;
class QRectF;

namespace theme {
// UI zoom (Ctrl+scroll, Ctrl+= / Ctrl+-, Ctrl+0). Every font and fixed size
// goes through z(); views relayout on Zoom::changed.
double zoom();
inline int z(int px) { return int(px * zoom() + 0.5); }
// Padding and gaps grow slower than text: at 200% the text doubles but the air
// around it only grows by sqrt(2), so a bigger zoom shows more, not just emptier, rows.
int zp(int px);
// Height of one line of uiFont(px) text at the current zoom.
int lineHeight(int px);
inline qreal zf(qreal v) { return v * zoom(); }

void setZoom(double factor); // rescales live widgets too
class Zoom : public QObject {
    Q_OBJECT
public:
    static Zoom *instance();
signals:
    void changed();
};

// Towel's own look, dark or light (setLight): every color here changes with it,
// and views read them as they paint. Values are in theme.cpp, one table for both.
inline QColor bg = {};
inline QColor graphBg = {};
inline QColor panel = {};
inline QColor sidebar = {};
inline QColor topbar = {};
inline QColor border = {};
inline QColor text = {};
inline QColor bright = {}; // text that stands out: the selected tab, the current branch
inline QColor dim = {};
inline QColor faint = {};
inline QColor accent = {};
inline QColor selection = {};
inline QColor hover = {};
inline QColor field = {};
inline QColor ink = {}; // text on a strong color (a hot button, a mark)
inline QColor tooltip = {};
inline QColor pressed = {};
inline QColor buttonHover = {};
inline QColor primary = {}; // the main button of a dialog
inline QColor primaryHover = {};
inline QColor primaryOff = {};
inline QColor scroll = {};
inline QColor scrollHover = {};
inline QColor opFailed = {}; // the git command strip, after a failure / a success
inline QColor opDone = {};
inline QColor warnBg = {};
inline QColor imageBg = {};
inline QColor hunkText = {};

// Diff lines, calm to loud: an edited line is a faint tint and only what changed in
// it is strong; a line added or removed whole is a soft tint; whitespace-only
// changes and moved lines stay quiet (grey, violet).
inline QColor addBg = {};
inline QColor delBg = {};
inline QColor addEditBg = {};
inline QColor delEditBg = {};
inline QColor addGutter = {};
inline QColor delGutter = {};
inline QColor addMark = {};
inline QColor delMark = {};
inline QColor markText = {};
inline QColor addCaret = {};
inline QColor delCaret = {};
inline QColor wsBg = {};
inline QColor wsGutter = {};
inline QColor movedBg = {};
inline QColor movedGutter = {};
inline QColor moved = {};
inline QColor hunkBg = {};
inline QColor filler = {};
inline QColor gutter = {};

inline QColor green = {};
inline QColor red = {};
inline QColor yellow = {};
inline QColor blue = {};

// The look: light or dark. setLight sets every color above, the app's palette
// and style sheet, and repaints; Look::changed tells what painted its colors
// once (followColor, followStyle do that for widgets).
bool light();
void setLight(bool on);
class Look : public QObject {
    Q_OBJECT
public:
    static Look *instance();
signals:
    void changed();
};

bool desktopIsLight(); // the desktop's choice; dark when it has none

#ifdef TOWEL_PORTAL
// Hears the XDG desktop portal tell of a new color scheme (followLook).
class Portal : public QObject {
    Q_OBJECT
public:
    Portal();
private slots:
    void changed(const QString &ns, const QString &key, const QDBusVariant &value);
};
#endif

// The look the "look" setting asks for (light, dark, or by default the
// desktop's), now and whenever the setting or the desktop's choice changes.
void followLook();

// A widget's color in `role`, now and after every change of look. `color` is
// one of the colors above (another one is set once and left).
void followColor(QWidget *w, const QColor &color, QPalette::ColorRole role);

// A widget's style sheet, made by `css` now and again after every change of look.
void followStyle(QWidget *w, const std::function<QString()> &css);

QColor lane(int i);
QColor statusColor(const QString &s);
QFont uiFont(int px, bool bold = false);
QFont monoFont(int px);
QString styleSheet();

// Small vector icons, drawn in the given color inside r.
enum class Icon { Laptop,
    Cloud,
    Tag,
    Branch,
    Stash,
    Back,
    Up,
    Down,
    Close };

void paintIcon(QPainter *p, Icon icon, const QRectF &r, const QColor &c);

// A toolbar icon: `icon` drawn bold in the text color, sharp at any size and scale factor.
QIcon toolIcon(Icon icon);
} // namespace theme
