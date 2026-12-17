#pragma once
#include <QColor>
#include <QFont>
#include <QObject>

class QIcon;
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

inline const QColor bg{0x1b, 0x1d, 0x23};
inline const QColor graphBg{0x17, 0x19, 0x1e};
inline const QColor panel{0x21, 0x24, 0x2b};
inline const QColor sidebar{0x1e, 0x21, 0x27};
inline const QColor topbar{0x15, 0x17, 0x1b};
inline const QColor border{0x2b, 0x2f, 0x37};
inline const QColor text{0xd8, 0xdc, 0xe3};
inline const QColor dim{0x8d, 0x94, 0xa1};
inline const QColor faint{0x5c, 0x63, 0x70};
inline const QColor accent{0x3f, 0xa2, 0xf7};
inline const QColor selection{0x28, 0x37, 0x4b};
inline const QColor hover{0x23, 0x27, 0x30};
inline const QColor field{0x27, 0x2b, 0x33};

// Diff lines, calm to loud: an edited line is a faint tint and only what changed in
// it is strong; a line added or removed whole is a soft tint; whitespace-only
// changes and moved lines stay quiet (grey, violet).
inline const QColor addBg{0x1a, 0x2e, 0x22};
inline const QColor delBg{0x31, 0x1f, 0x26};
inline const QColor addEditBg{0x18, 0x24, 0x1e};
inline const QColor delEditBg{0x27, 0x1c, 0x21};
inline const QColor addGutter{0x1f, 0x3a, 0x2a};
inline const QColor delGutter{0x40, 0x24, 0x2c};
inline const QColor addMark{0x2c, 0x6e, 0x42};
inline const QColor delMark{0x82, 0x36, 0x42};
inline const QColor markText{0xf4, 0xf6, 0xf8};
inline const QColor addCaret{0x5c, 0xd6, 0x7f};
inline const QColor delCaret{0xf0, 0x6a, 0x74};
inline const QColor wsBg{0x1f, 0x22, 0x28};
inline const QColor wsGutter{0x26, 0x29, 0x30};
inline const QColor movedBg{0x22, 0x1f, 0x33};
inline const QColor movedGutter{0x2b, 0x27, 0x42};
inline const QColor moved{0xa5, 0x8c, 0xf0};
inline const QColor hunkBg{0x1d, 0x26, 0x35};
inline const QColor filler{0x1e, 0x20, 0x26};
inline const QColor gutter{0x1a, 0x1c, 0x21};

inline const QColor green{0x4c, 0xc2, 0x6b};
inline const QColor red{0xe5, 0x53, 0x4b};
inline const QColor yellow{0xe0, 0xa4, 0x3a};
inline const QColor blue{0x4c, 0x9f, 0xe0};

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
