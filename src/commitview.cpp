#include "commitview.h"
#include <QContextMenuEvent>
#include "avatars.h"
#include "commitmodel.h"
#include "theme.h"

#include <QApplication>
#include <cmath>
#include <QCursor>
#include <QDateTime>
#include <QKeyEvent>
#include <QLinearGradient>
#include <QLocale>
#include <QPainter>
#include <QPainterPath>
#include <QScrollBar>
#include <QTimer>
#include <QToolTip>

namespace {
// How strongly commits and lines off the current branch are drawn (0..1).
constexpr qreal offHeadAlpha = 0.45;

// Minutes while that is exact enough; past an hour, "2 h ago" hides up to an
// hour, so the clock time instead, with the day once it is not today.
QString relativeTime(qint64 t) {
    const qint64 d = QDateTime::currentSecsSinceEpoch() - t;
    if (d < 60) return QStringLiteral("just now");
    if (d < 3600) return QStringLiteral("%1 min ago").arg(d / 60);
    const QDateTime at = QDateTime::fromSecsSinceEpoch(t);
    const QLocale locale;
    const QString time = at.time().toString(QStringLiteral("HH:mm"));
    const qint64 days = at.date().daysTo(QDate::currentDate());
    if (days == 0) return time;
    if (days == 1) return QStringLiteral("yday ") + time;
    if (days < 7) return locale.toString(at.date(), QStringLiteral("ddd ")) + time;
    return locale.toString(at.date(), at.date().year() == QDate::currentDate().year() ? QStringLiteral("d MMM") : QStringLiteral("d MMM yyyy"));
}

// How much a commit moved, from a pencil to the big bang, by lines added
// plus removed (CommitModel::blast). The steps are meant to make a typical commit
// a sword or a firecracker and leave the nuke and the sky above it for the rare
// sweeping one.
struct Blast {
    QString icon, name;
};

Blast blastRadius(int lines) {
    static const struct {
        int max;
        Blast blast = {};
    } steps[] = {
        {20, {QString::fromUtf8("\xe2\x9c\x8f\xef\xb8\x8f"), QStringLiteral("pencil")}},          // UTF-8 for "✏️" (pencil)
        {80, {QString::fromUtf8("\xf0\x9f\x97\xa1\xef\xb8\x8f"), QStringLiteral("sword")}},      // UTF-8 for "🗡️" (dagger)
        {250, {QString::fromUtf8("\xf0\x9f\xa7\xa8"), QStringLiteral("firecracker")}},             // UTF-8 for "🧨" (firecracker)
        {800, {QString::fromUtf8("\xf0\x9f\x92\xa3"), QStringLiteral("bomb")}},                    // UTF-8 for "💣" (bomb)
        {2000, {QString::fromUtf8("\xe2\x98\xa2\xef\xb8\x8f"), QStringLiteral("nuke")}},           // UTF-8 for "☢️" (radioactive)
        {5000, {QString::fromUtf8("\xf0\x9f\x8c\x9f"), QStringLiteral("supernova")}},              // UTF-8 for "🌟" (glowing star)
    };
    for (const auto &s : steps)
        if (lines <= s.max) return s.blast;

    return {QString::fromUtf8("\xf0\x9f\x8c\x8c"), QStringLiteral("big bang")}; // UTF-8 for "🌌" (milky way)
}

QColor withAlpha(QColor c, qreal a) {
    c.setAlphaF(a);
    return c;
}

} // namespace

CommitView::CommitView(CommitModel *model, QWidget *parent) : QAbstractScrollArea(parent), m_model(model) {
    setFrameShape(QFrame::NoFrame);
    viewport()->setMouseTracking(true);
    connect(theme::Zoom::instance(), &theme::Zoom::changed, this, [this] {
        const int top = verticalScrollBar()->value() / std::max(1, m_rowHAtZoom); // keep the same top row
        relayout();
        verticalScrollBar()->setValue(top * rowHeight());
        m_rowHAtZoom = rowHeight();
    });
    viewport()->setAttribute(Qt::WA_OpaquePaintEvent);
    setFocusPolicy(Qt::StrongFocus);
    verticalScrollBar()->setSingleStep(rowHeight());
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    connect(m_model, &CommitModel::reset, this, [this] {
        m_compare = -1; // rows moved; MainWindow sets it again
        m_anchor = -1;
        m_picked.clear();
        if (const int added = m_dragging || m_pressSlot >= 0 ? chainAddedOnTop() : -1; added >= 0) {
            carryDrag(added);
            return;
        }

        if (m_dragging) { // the unpushed commits changed under it: what the drag did is lost
            m_dragging = false;
            m_edgeScroll->stop();
            viewport()->setCursor(Qt::ArrowCursor);
        }
        m_pressSlot = -1; // a press before the reload points at a row that may hold another commit now
        m_order.clear();  // rows renumbered; while a reorder applies, the history as it stands
        relayout();
        viewport()->update();
    });

    m_edgeScroll = new QTimer(this);
    m_edgeScroll->setInterval(40);
    connect(m_edgeScroll, &QTimer::timeout, this, [this] { dragTo(m_mouseY); });
    connect(m_model, &CommitModel::searchFinished, viewport(), qOverload<>(&QWidget::update));
    connect(m_model, &CommitModel::blastReady, viewport(), qOverload<>(&QWidget::update));
    connect(AvatarCache::instance(), &AvatarCache::ready, viewport(), qOverload<>(&QWidget::update));
}

// As wide as the lanes on screen (plus a page either side, so it doesn't
// twitch on every scroll step), not the widest point anywhere in history.
int CommitView::graphWidth(int minLanes) const {
    const int sv = verticalScrollBar()->value(), h = viewport()->height();
    const int first = std::max(0, sv / rowHeight() - h / rowHeight()), last = std::min(m_model->count() - 1, (sv + 2 * h) / rowHeight());
    int lanes = 1;
    for (int r = first; r <= last; ++r) {
        const CommitRow *row = m_model->row(r);
        lanes = std::max(lanes, int(row->col) + 1);
        const Edge *e = m_model->edgesOf(row);
        for (int k = 0; k < row->edgeCount; ++k) lanes = std::max({lanes, int(e[k].a) + 1, int(e[k].b) + 1});
    }
    return std::min(std::max(lanes, minLanes) * laneWidth() + 16, 400);
}

// Wide enough for a typical branch chip; only when the message still gets most of the row.
int CommitView::refsWidthFull() const {
    const int w = std::max(140, theme::z(160));
    return viewport()->width() > 4 * w ? w : 0;
}

// The ref, graph and author columns get their roomy widths while every title
// on screen fits. Once one is cut, they shrink to what the rows around need
// (the widest label, the lanes drawn, the longest name) and the titles get
// the rest.
void CommitView::fitColumns() {
    const int full = refsWidthFull();
    m_refsWidthCache = full;
    m_graphWidthCache = graphWidth(2);
    m_authorWidthCache = authorWidthFull();
    if ((!full && !m_authorWidthCache) || !titlesCut())
        return;

    if (full) {
        m_graphWidthCache = graphWidth(1);
        m_refsWidthCache = std::min(full, refsNeeded());
    }
    if (m_authorWidthCache)
        m_authorWidthCache = std::min(m_authorWidthCache, authorsNeeded());
}

// The author column's width for the names on screen and a page either side.
int CommitView::authorsNeeded() const {
    const int sv = verticalScrollBar()->value(), h = viewport()->height();
    const int first = std::max(0, sv / rowHeight() - h / rowHeight()), last = std::min(m_model->count() - 1, (sv + 2 * h) / rowHeight());
    const QFontMetrics fm(theme::uiFont(12));
    int widest = 0;
    for (int r = first; r <= last; ++r)
        widest = std::max(widest, fm.horizontalAdvance(m_model->authorOf(m_model->row(r))));

    return widest + 12; // the 4 + 8 the name is drawn inside
}

// Over the same rows as graphWidth: the view and a page either side.
bool CommitView::titlesCut() const {
    const int sv = verticalScrollBar()->value(), h = viewport()->height();
    const int first = std::max(0, sv / rowHeight() - h / rowHeight()), last = std::min(m_model->count() - 1, (sv + 2 * h) / rowHeight());
    const int avail = viewport()->width() - dateWidth() - blastWidth() - authorWidth() - 12 - m_refsWidthCache - m_graphWidthCache - titleGap();
    const QFontMetrics fm(theme::uiFont(13));
    const int gap = m_dragging ? m_model->movable()[m_dragAt] : -1; // the slot the dragged commit leaves empty
    for (int slot = first; slot <= last; ++slot) {
        const int row = contentAt(slot);
        if (slot != gap && !m_model->row(row)->wip && fm.horizontalAdvance(m_model->summary(row)) > avail)
            return true;
    }

    return false;
}

// The ref column's width for the labels on screen and a page either side, as
// graphWidth looks: chip, "+N", and a stub of the line to the commit.
int CommitView::refsNeeded() const {
    const int sv = verticalScrollBar()->value(), h = viewport()->height();
    const int first = std::max(0, sv / rowHeight() - h / rowHeight()), last = std::min(m_model->count() - 1, (sv + 2 * h) / rowHeight());
    const int left = theme::z(10), full = refsWidthFull();
    int need = theme::z(40);
    for (int slot = first; slot <= last; ++slot) {
        const QList<RefGroup> refs = refsShown(slot);
        if (refs.isEmpty())
            continue;

        const int more = moreWidth(int(refs.size()));
        need = std::max(need, int(std::ceil(left + chipWidth(shownRef(refs), full - 2 * left - more) + more + theme::z(14))));
    }

    return need;
}

int CommitView::authorWidthFull() const { return viewport()->width() > theme::z(880) ? theme::z(130) : 0; }

// As wide as the longest date relativeTime can give, in this locale and zoom.
int CommitView::dateWidth() const {
    if (viewport()->width() <= 700)
        return 0;

    static int zoomCached = -1, widthCached = 0;
    if (zoomCached != theme::z(100)) {
        const QFontMetrics fm(theme::uiFont(12));
        const QLocale locale;
        int w = std::max(fm.horizontalAdvance(QStringLiteral("88 min ago")), fm.horizontalAdvance(QStringLiteral("yday 88:88")));
        for (int i = 1; i <= 7; ++i)
            w = std::max(w, fm.horizontalAdvance(locale.dayName(i, QLocale::ShortFormat) + QStringLiteral(" 88:88")));
        for (int i = 1; i <= 12; ++i)
            w = std::max(w, fm.horizontalAdvance(QStringLiteral("28 ") + locale.monthName(i, QLocale::ShortFormat) + QStringLiteral(" 8888")));
        zoomCached = theme::z(100);
        widthCached = w + theme::z(14); // the 4 + 10 the date is drawn inside
    }

    return widthCached;
}

int CommitView::blastWidth() const { return dateWidth() ? theme::z(24) : 0; }

void CommitView::relayout() {
    const int visible = viewport()->height();
    verticalScrollBar()->setPageStep(visible);
    verticalScrollBar()->setRange(0, std::max(0, m_model->count() * rowHeight() - visible));
}

void CommitView::resizeEvent(QResizeEvent *e) {
    QAbstractScrollArea::resizeEvent(e);
    relayout();
}

// The rows move under a resting mouse without a mouse move: hover what it is on now.
void CommitView::scrollContentsBy(int, int) {
    if (m_hover >= 0) {
        const QPoint at = viewport()->mapFromGlobal(QCursor::pos());
        m_hover = viewport()->rect().contains(at) ? rowAt(at.y()) : -1;
        m_hoverPush = false;
        m_hoverPush = pushButtonRect(m_hover).contains(at);
    }
    viewport()->update();
}

int CommitView::rowAt(int y) const {
    const int r = (y + verticalScrollBar()->value()) / rowHeight();
    return (r >= 0 && r < m_model->count()) ? r : -1;
}

void CommitView::setCompare(int row) {
    m_compare = row;
    viewport()->update();
}

void CommitView::setCurrent(int row, bool ensureVisible) {
    if (m_model->count() == 0) return;
    row = std::clamp(row, 0, m_model->count() - 1);
    if (ensureVisible) {
        const int top = slotOf(row) * rowHeight(), sv = verticalScrollBar()->value(), h = viewport()->height();
        if (top < sv)
            verticalScrollBar()->setValue(top);
        else if (top + rowHeight() > sv + h)
            verticalScrollBar()->setValue(top + rowHeight() - h);
    }
    if (!m_extending && (m_anchor >= 0 || !m_picked.isEmpty())) {
        m_anchor = -1;
        m_picked.clear();
        viewport()->update();
    }
    if (row == m_current) return;
    m_current = row;
    viewport()->update();
    emit currentChanged(row);
}

// Shift+click, Shift+Up/Down: the selection runs from where it started to `row`.
void CommitView::extendTo(int row) {
    m_picked.clear();
    if (m_anchor < 0) m_anchor = m_current;
    m_extending = true;
    setCurrent(row);
    m_extending = false;
    viewport()->update();
}

// Ctrl+click: `row` in or out of the selection, which starts from what was
// selected (the current commit, or a Shift range). The commit clicked in
// becomes the current one; one clicked out hands that to the last picked.
void CommitView::togglePicked(int row) {
    if (m_picked.isEmpty()) m_picked = selection();
    m_anchor = -1;
    const bool in = m_picked.removeAll(row) > 0;
    if (!in)
        m_picked << row;

    const int to = !in ? row : row == m_current && !m_picked.isEmpty() ? m_picked.last() : m_current;
    if (m_picked.size() < 2)
        m_picked.clear();

    m_extending = true;
    setCurrent(to, false);
    m_extending = false;
    viewport()->update();
    emit pickedChanged();
}

QList<int> CommitView::selection() const {
    if (!m_picked.isEmpty()) {
        QList<int> rows = m_picked;
        std::sort(rows.begin(), rows.end(), [this](int a, int b) { return slotOf(a) < slotOf(b); });
        return rows;
    }
    if (m_anchor < 0 || m_anchor == m_current || m_current < 0) return {m_current};
    const int a = slotOf(m_anchor), b = slotOf(m_current);
    QList<int> rows;
    for (int slot = std::min(a, b); slot <= std::max(a, b); ++slot) rows << contentAt(slot);
    return rows;
}

bool CommitView::selected(int slot) const {
    if (!m_picked.isEmpty())
        return m_picked.contains(contentAt(slot));

    if (m_anchor < 0 || m_current < 0) return false;
    const int a = slotOf(m_anchor), b = slotOf(m_current);
    return slot >= std::min(a, b) && slot <= std::max(a, b);
}

// ---------- painting ----------

void CommitView::paintEvent(QPaintEvent *) {
    QPainter p(viewport());
    const int h = viewport()->height();
    p.fillRect(viewport()->rect(), theme::bg);
    const int sv = verticalScrollBar()->value();
    const int first = sv / rowHeight();
    const int last = std::min(m_model->count() - 1, (sv + h) / rowHeight());
    fitColumns();
    for (int r = first; r <= last; ++r) paintRow(p, r, r * rowHeight() - sv);
    if (m_dragging) paintLifted(p);
    if (m_hoverPush) paintPushPreview(p);
    if (m_pendingPush >= 0) paintPushPending(p);
}

// The room a chip gives its name within `maxW`; 0 when not even "ab…" fits.
qreal CommitView::chipTextWidth(const RefGroup &g, qreal maxW) const {
    const QFontMetricsF fm(theme::uiFont(12, g.current || g.head));
    const int nIcons = (g.tag ? 1 : 0) + (g.local ? 1 : 0) + (g.remote ? 1 : 0) + (g.head ? 1 : 0);
    const qreal chrome = 2 * theme::zf(10) + nIcons * theme::zf(14) + (nIcons ? theme::zf(5) : 0); // padding, icons, gap
    const qreal textW = std::min<qreal>(std::ceil(fm.horizontalAdvance(g.name)) + 2, maxW - chrome);

    return textW < fm.horizontalAdvance(QStringLiteral("ab…")) ? 0 : textW;
}

qreal CommitView::chipWidth(const RefGroup &g, qreal maxW) const {
    const qreal textW = chipTextWidth(g, maxW);
    const int nIcons = (g.tag ? 1 : 0) + (g.local ? 1 : 0) + (g.remote ? 1 : 0) + (g.head ? 1 : 0);
    return textW ? textW + 2 * theme::zf(10) + nIcons * theme::zf(14) + (nIcons ? theme::zf(5) : 0) : 0;
}

// Ref chip: fully rounded, icon first. Current branch is filled with its lane
// color; others are outlined. Returns the chip width.
qreal CommitView::paintChip(QPainter &p, const RefGroup &g, const QColor &lane, qreal x, qreal cy, qreal maxW) {
    const QFont f = theme::uiFont(12, g.current || g.head);
    const QFontMetricsF fm(f);
    const qreal h = std::min<qreal>(theme::z(20), rowHeight() - 4), pad = theme::zf(10), iconW = theme::zf(14);
    const int nIcons = (g.tag ? 1 : 0) + (g.local ? 1 : 0) + (g.remote ? 1 : 0) + (g.head ? 1 : 0);
    const qreal iconsW = nIcons * iconW;
    const qreal full = std::ceil(fm.horizontalAdvance(g.name)) + 2;
    const qreal gap = nIcons ? theme::zf(5) : 0;
    const qreal textW = chipTextWidth(g, maxW);
    if (!textW) return 0;
    const qreal w = pad + iconsW + gap + textW + pad;
    const QRectF r(x, cy - h / 2, w, h);

    const QColor accent = g.tag ? theme::dim : g.head ? theme::yellow
                                                      : lane;
    const bool filled = g.current;
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(filled ? accent : withAlpha(accent, 0.75), 1));
    p.setBrush(filled ? accent : withAlpha(accent, 0.12));
    p.drawRoundedRect(r.adjusted(0.5, 0.5, -0.5, -0.5), h / 2, h / 2);

    const QColor fg = filled ? theme::bg : accent.lighter(125);
    qreal cx = x + pad;
    const qreal is = theme::zf(13);
    auto icon = [&](theme::Icon i) {
        theme::paintIcon(&p, i, QRectF(cx - 1, cy - is / 2, is, is), fg);
        cx += iconW;
    };
    if (g.tag) icon(theme::Icon::Tag);
    if (g.head) icon(theme::Icon::Branch);
    if (g.local) icon(theme::Icon::Laptop);
    if (g.remote) icon(theme::Icon::Cloud);
    cx += gap;
    p.setFont(f);
    p.setPen(fg);
    p.drawText(QRectF(cx, r.top(), textW + 1, r.height()), Qt::AlignVCenter,
        textW >= full ? g.name : fm.elidedText(g.name, Qt::ElideMiddle, textW - 2));

    return w;
}

void CommitView::paintGraph(QPainter &p, int slot, int content, const QRectF &cell) {
    const CommitRow *r = m_model->row(slot);
    const qreal H = cell.height(), top = cell.top(), bottom = top + H, mid = top + H / 2;
    auto X = [&](int lane) { return cell.left() + 10 + laneWidth() * lane + laneWidth() / 2.0; };
    p.save();
    p.setClipRect(cell);
    p.setRenderHint(QPainter::Antialiasing);
    const Edge *edges = m_model->edgesOf(r);
    for (int i = 0; i < r->edgeCount; ++i) {
        const Edge &e = edges[i];
        QColor lc = theme::lane(e.c & 0x7f);
        if (e.c & 0x80) lc.setAlphaF(offHeadAlpha); // a line off the current branch
        QPen pen(lc, 2.0);
        pen.setCapStyle(Qt::FlatCap);
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        const qreal xa = X(e.a), xb = X(e.b);
        if (e.k == 0)
            p.drawLine(QPointF(xa, top), QPointF(xa, bottom));
        else if (e.k == 1) {
            // into the node: smooth S-curve over the upper half
            QPainterPath path(QPointF(xa, top));
            path.cubicTo(QPointF(xa, top + H * 0.35), QPointF(xb, mid - H * 0.25), QPointF(xb, mid));
            p.drawPath(path);
        } else {
            // out of the node: smooth S-curve over the lower half
            QPainterPath path(QPointF(xa, mid));
            path.cubicTo(QPointF(xa, mid + H * 0.25), QPointF(xb, bottom - H * 0.35), QPointF(xb, bottom));
            p.drawPath(path);
        }
    }

    if (content >= 0) paintNode(p, m_model->row(content), X(r->col), mid);
    p.restore();
}

// The commit's node at (x, mid): a dashed ring for WIP, a small ring for a merge, else the
// author's avatar in a ring of the lane color.
void CommitView::paintNode(QPainter &p, const CommitRow *r, qreal x, qreal mid) {
    const QColor c = theme::lane(r->color);
    const qreal R = nodeSize() / 2.0;

    // the background disc that hides lines meeting at the node is painted before any fading,
    // or the lines would show through a faded node
    const qreal disc = r->wip ? R - 1 : r->merge ? 6.5
                                                 : R + 1.5;
    p.setPen(Qt::NoPen);
    p.setBrush(theme::bg);
    p.drawEllipse(QPointF(x, mid), disc, disc);
    if (!r->onHead) p.setOpacity(p.opacity() * offHeadAlpha);
    if (r->wip) {
        QPen pen(c, 1.6, Qt::CustomDashLine);
        pen.setDashPattern({2.5, 2.0});
        p.setPen(pen);
        p.setBrush(theme::bg);
        p.drawEllipse(QPointF(x, mid), R - 2, R - 2);
    } else if (r->merge) {
        p.setPen(QPen(c, 2.2));
        p.setBrush(theme::bg);
        p.drawEllipse(QPointF(x, mid), 5, 5);
    } else {
        // avatar with a thin lane ring and a gap of background between them
        p.setPen(QPen(c, 1.6));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(QPointF(x, mid), R + 0.5, R + 0.5);
        AvatarCache::paint(&p, QRectF(x - R + 2, mid - R + 2, nodeSize() - 4, nodeSize() - 4), m_model->emailOf(r), m_model->authorOf(r), theme::bg, 0);
    }
}

// The ref the left column shows for a commit: the current branch, else HEAD,
// a local branch, a remote one, a tag. A remote one drops its remote's name
// when that is the upstream's (the cloud icon says "remote"), and keeps any
// other, so "prod/main" does not pass for the upstream's "main".
RefGroup CommitView::shownRef(const QList<RefGroup> &refs) const {
    const auto score = [](const RefGroup &g) { return g.current * 8 + g.head * 4 + g.local * 2 + !g.tag; };
    RefGroup g = *std::max_element(refs.begin(), refs.end(), [&](const RefGroup &a, const RefGroup &b) { return score(a) < score(b); });
    const QString home = homeRemote(m_pushRemote);
    if (g.remote && !g.local && g.name.startsWith(home + QLatin1Char('/'))) g.name = g.name.mid(home.size() + 1);
    return g;
}

// The "+N" badge after the chip, for `count` refs; 0 for one.
int CommitView::moreWidth(int count) {
    if (count < 2)
        return 0;

    return QFontMetrics(theme::uiFont(11, true)).horizontalAdvance(QStringLiteral("+%1").arg(count - 1)) + theme::z(12);
}

// The left column: the most relevant ref as a chip, "+N" for the rest, and a
// thin line in the lane color from the chip to its commit at lane `col`.
void CommitView::paintRefColumn(QPainter &p, const QList<RefGroup> &refs, const QColor &lane, int col, qreal cy) {
    const int rw = refsWidth();
    const QFont mf = theme::uiFont(11, true);
    const QString more = refs.size() > 1 ? QStringLiteral("+%1").arg(refs.size() - 1) : QString();
    const int moreW = moreWidth(int(refs.size()));
    const RefGroup g = shownRef(refs);
    const int left = theme::z(10);
    const qreal cw = paintChip(p, g, lane, left, cy, rw - 2 * left - moreW);
    qreal lx = left + cw;
    if (!more.isEmpty()) {
        p.setRenderHint(QPainter::Antialiasing);
        const qreal mh = std::min<qreal>(theme::z(18), rowHeight() - 6);
        const QRectF mr(lx + theme::z(4), cy - mh / 2, moreW - theme::z(4), mh);
        p.setPen(Qt::NoPen);
        p.setBrush(theme::field);
        p.drawRoundedRect(mr, mh / 2, mh / 2);
        p.setFont(mf);
        p.setPen(theme::dim);
        p.drawText(mr, Qt::AlignCenter, more);
        lx = mr.right();
    }
    const qreal nodeX = rw + 10 + laneWidth() * col + laneWidth() / 2.0 - nodeSize() / 2.0;
    QColor lc = lane;
    lc.setAlpha(170);
    p.setRenderHint(QPainter::Antialiasing, false);
    p.fillRect(QRectF(lx + 3, cy - 0.75, std::max<qreal>(0, nodeX - lx - 3), 1.5), lc);
}

// Where the dragged commit would land: a dashed outline in the message area.
void CommitView::paintDropGap(QPainter &p, const QRectF &area) {
    const qreal m = theme::zf(3);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(withAlpha(theme::accent, 0.8), 1.2, Qt::DashLine));
    p.setBrush(withAlpha(theme::accent, 0.08));
    p.drawRoundedRect(area.adjusted(0, m, 0, -m), theme::zf(6), theme::zf(6));
}

void CommitView::paintRow(QPainter &p, int slot, int y) {
    const int row = contentAt(slot);
    const CommitRow *r = m_model->row(row);
    const int w = viewport()->width();
    const int gw = m_graphWidthCache;
    const QColor lane = theme::lane(r->color);
    const bool gap = m_dragging && slot == m_model->movable()[m_dragAt]; // where the dragged commit would land
    const bool cur = row == m_current && !gap;

    if (cur || (row == m_compare && !gap) || (selected(slot) && !gap)) {
        p.fillRect(0, y, w, rowHeight(), theme::selection);
        p.fillRect(0, y, 3, rowHeight(), lane);
    } else if (slot == m_hover && !m_dragging)
        p.fillRect(0, y, w, rowHeight(), theme::hover);

    p.save();
    if (!m_model->isHit(row)) p.setOpacity(0.3);
    const qreal cy = y + rowHeight() / 2.0;

    const int rw = refsWidth();
    const QList<RefGroup> refs = refsShown(slot); // labels stay: the branch still ends at the top slot
    const int dw = dateWidth(), aw = authorWidth(), bw = blastWidth();
    const qreal right = w - dw - bw - aw - 12;
    qreal x = rw + gw + titleGap();
    if (rw && !refs.isEmpty()) paintRefColumn(p, refs, lane, m_model->row(slot)->col, cy);
    paintGraph(p, slot, gap ? -1 : row, QRectF(rw, y, gw, rowHeight()));
    if (gap) {
        paintDropGap(p, QRectF(rw + gw + 2, y, w - rw - gw - 8, rowHeight()));
        p.restore();
        return;
    }

    // narrow window: refs inline before the message
    for (int i = 0; !rw && i < refs.size(); ++i) {
        const qreal room = right - x - 140; // always leave room for the message
        if (room < 60) break;
        const bool last = i == refs.size() - 1;
        const qreal cw = paintChip(p, refs[i], lane, x, cy, last ? room : std::min<qreal>(room, 220));
        if (cw == 0) break;
        x += cw + 6;
        if (!last && x > gw + titleGap() + 2 * 220) {
            p.setFont(theme::uiFont(11));
            p.setPen(theme::dim);
            const QString more = QStringLiteral("+%1").arg(refs.size() - i - 1);
            p.drawText(QRectF(x, y, 30, rowHeight()), Qt::AlignVCenter, more);
            x += QFontMetrics(p.font()).horizontalAdvance(more) + 8;
            break;
        }
    }
    if (!rw && !refs.isEmpty()) x += 4;

    if (!r->onHead) p.setOpacity(p.opacity() * offHeadAlpha); // message, author, date
    paintMessage(p, row, int(x), y, int(right - x));

    paintColumns(p, row, y);
    p.restore();
    if (slot == m_hover && pushCount(slot))
        paintPushButton(p, slot, y, cur || row == m_compare || selected(slot) ? theme::selection : theme::hover);
}

// The commit's title, its body dim after it while there is room, or for the
// WIP row the count of changed files; from `x`, at most `avail` wide.
void CommitView::paintMessage(QPainter &p, int row, int x, int y, int avail) {
    const CommitRow *r = m_model->row(row);
    const QFont f = theme::uiFont(13);
    const QFontMetrics fm(f);
    if (r->wip) {
        QFont it = f;
        it.setItalic(true);
        p.setFont(it);
        p.setPen(theme::yellow);
        const int n = m_model->wipCount();
        p.drawText(QRect(x, y, avail, rowHeight()), Qt::AlignVCenter,
            QStringLiteral("Uncommitted changes · %1 %2").arg(n).arg(n == 1 ? QStringLiteral("file") : QStringLiteral("files")));
    } else if (avail > 20) {
        const QString summary = m_model->summary(row);
        const QString s = fm.elidedText(summary, Qt::ElideRight, avail);
        p.setFont(f);
        p.setPen(r->merge ? theme::dim : theme::text);
        p.drawText(QRect(x, y, avail, rowHeight()), Qt::AlignVCenter, s);
        const int used = fm.horizontalAdvance(s);
        const QString body = m_model->body(row);
        if (!body.isEmpty() && s == summary && used + 40 < avail) {
            p.setPen(theme::faint);
            const int bx = x + used + 12;
            p.drawText(QRect(bx, y, avail - used - 12, rowHeight()), Qt::AlignVCenter, fm.elidedText(body, Qt::ElideRight, avail - used - 12));
        }
    }
}

QRect CommitView::blastRect(int y) const {
    const int bw = blastWidth();
    return QRect(viewport()->width() - dateWidth() - bw, y, bw, rowHeight());
}

// The right-hand columns: author, blast radius, date.
void CommitView::paintColumns(QPainter &p, int row, int y) {
    const CommitRow *r = m_model->row(row);
    if (r->wip) return;
    const int w = viewport()->width(), dw = dateWidth(), aw = authorWidth();
    const QRect blast = blastRect(y);
    p.setPen(theme::dim);
    if (const int lines = blast.width() ? m_model->blast(row) : -1; lines >= 0) {
        p.setFont(theme::uiFont(14)); // emoji read small at the text's size
        p.drawText(blast, Qt::AlignCenter, blastRadius(lines).icon);
    }
    p.setFont(theme::uiFont(12));
    if (aw)
        p.drawText(QRect(blast.left() - aw - 4, y, aw - 8, rowHeight()), Qt::AlignVCenter,
            QFontMetrics(p.font()).elidedText(m_model->authorOf(r), Qt::ElideRight, aw - 8));
    if (dw) p.drawText(QRect(w - dw - 4, y, dw - 10, rowHeight()), Qt::AlignVCenter | Qt::AlignRight, relativeTime(r->time));
}

// The commit being dragged, lifted off the graph and hanging from the mouse.
void CommitView::paintLifted(QPainter &p) {
    const int row = m_order[m_dragAt];
    const CommitRow *r = m_model->row(row);
    const int y = m_mouseY - m_grab, w = viewport()->width(), rh = rowHeight();
    const QRectF box(refsWidth() + theme::z(4), y, w - refsWidth() - theme::z(8), rh); // the branch labels stay visible
    const qreal radius = theme::zf(6);
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    for (int i = 1; i <= 4; ++i) { // a soft shadow under it
        p.setBrush(QColor(0, 0, 0, 30));
        p.drawRoundedRect(box.adjusted(-i, -i + 3, i, i + 3), radius + i, radius + i);
    }
    p.setBrush(theme::selection);
    p.setPen(QPen(theme::accent, 1.2));
    p.drawRoundedRect(box, radius, radius);
    const CommitRow *slot = m_model->row(m_model->movable()[m_dragAt]);
    paintNode(p, r, refsWidth() + 10 + laneWidth() * slot->col + laneWidth() / 2.0, y + rh / 2.0);
    const int x = refsWidth() + m_graphWidthCache + titleGap();
    const int right = w - dateWidth() - blastWidth() - authorWidth() - 12;
    const QFont f = theme::uiFont(13);
    p.setFont(f);
    p.setPen(theme::text);
    p.drawText(QRect(x, y, right - x, rh), Qt::AlignVCenter, QFontMetrics(f).elidedText(m_model->summary(row), Qt::ElideRight, right - x));
    paintColumns(p, row, y);
    p.restore();
}

// ---------- reordering ----------

int CommitView::chainIndex(int slot) const {
    const auto &chain = m_model->movable();
    const auto it = std::find(chain.begin(), chain.end(), slot);
    return it == chain.end() ? -1 : int(it - chain.begin());
}

int CommitView::contentAt(int slot) const {
    if (m_order.empty()) return slot;
    const int i = chainIndex(slot);
    return i < 0 ? slot : m_order[i];
}

int CommitView::slotOf(int content) const {
    if (m_order.empty()) return content;
    const auto it = std::find(m_order.begin(), m_order.end(), content);
    return it == m_order.end() ? content : m_model->movable()[it - m_order.begin()];
}

bool CommitView::reordered() const { return !m_order.empty() && m_order != m_model->movable(); }

int CommitView::deepestChanged() const {
    const auto &chain = m_model->movable();
    for (int i = int(m_order.size()) - 1; i >= 0; --i)
        if (m_order[i] != chain[i]) return i;
    return -1;
}

QStringList CommitView::chainIDs() const {
    QStringList ids;
    for (int row : m_model->movable())
        ids << m_model->idAt(row);

    return ids;
}

// How many commits the movable chain gained on top since the press, with the
// ones below it untouched (another program committed); -1 when it changed
// otherwise (an amend, a rebase: the commits being moved are gone).
int CommitView::chainAddedOnTop() const {
    const QStringList now = chainIDs();
    const qsizetype added = now.size() - m_pressChainIDs.size();
    return added >= 0 && now.mid(added) == m_pressChainIDs ? int(added) : -1;
}

// A reload that kept the unpushed commits (a file saved, which adds or drops
// the uncommitted-changes row; a fetch; a new commit on top) renumbers the
// rows but moves nothing: the press or the drag goes on, on the new row
// numbers, with any new commits on top left where they are.
void CommitView::carryDrag(int added) {
    const auto &now = m_model->movable();
    const auto renumber = [this, &now, added](int row) {
        const auto it = std::find(m_pressChain.begin(), m_pressChain.end(), row);
        return it == m_pressChain.end() ? -1 : now[it - m_pressChain.begin() + added];
    };
    for (std::vector<int> *order : {&m_order, &m_beforeDrag}) {
        if (order->empty())
            continue;

        for (int &row : *order)
            row = renumber(row);
        order->insert(order->begin(), now.begin(), now.begin() + added);
    }
    if (m_dragging)
        m_dragAt += added;
    m_pressSlot = renumber(m_pressSlot);
    relayout();

    // keep the commits under the mouse where they were: scroll by as much as
    // they moved, and what the scroll could not take up shifts the press
    const int shift = m_pressChain.empty() ? 0 : (now[added] - m_pressChain.front()) * rowHeight();
    const int before = verticalScrollBar()->value();
    verticalScrollBar()->setValue(before + shift);
    const int rest = shift - (verticalScrollBar()->value() - before);
    m_pressY += rest;
    m_grab -= rest; // the lifted commit follows its slot
    m_pressChain = now;
    m_pressChainIDs = chainIDs();
    viewport()->update();
}

void CommitView::startDrag() {
    if (m_order.empty()) m_order = m_model->movable();
    m_beforeDrag = m_order;
    m_anchor = -1;
    m_picked.clear();
    m_dragAt = chainIndex(m_pressSlot);
    m_grab = m_pressY - (m_pressSlot * rowHeight() - verticalScrollBar()->value());
    m_dragging = true;
    viewport()->setCursor(Qt::ClosedHandCursor);
    setCurrent(m_order[m_dragAt], false);
}

// The dragged commit takes the slot nearest to where it hangs; the ones it
// passes move up or down by one to make room. Near the top or bottom edge the
// history scrolls.
void CommitView::dragTo(int y) {
    m_mouseY = y;
    const int rh = rowHeight();
    const bool top = y < rh, bottom = y > viewport()->height() - rh;
    if (top || bottom) {
        verticalScrollBar()->setValue(verticalScrollBar()->value() + (top ? -rh / 3 : rh / 3));
        m_edgeScroll->start();
    } else
        m_edgeScroll->stop();
    const qreal centre = y - m_grab + rh / 2.0 + verticalScrollBar()->value();
    const auto &chain = m_model->movable();
    int best = m_dragAt;
    qreal bestDistance = 1e18;
    for (int i = 0; i < int(chain.size()); ++i)
        if (const qreal d = std::abs(chain[i] * rh + rh / 2.0 - centre); d < bestDistance) {
            bestDistance = d;
            best = i;
        }
    if (best != m_dragAt) {
        const int c = m_order[m_dragAt];
        m_order.erase(m_order.begin() + m_dragAt);
        m_order.insert(m_order.begin() + best, c);
        m_dragAt = best;
    }
    viewport()->update();
}

void CommitView::endDrag(bool keep) {
    if (!keep) m_order = m_beforeDrag;
    m_dragging = false;
    m_edgeScroll->stop();
    viewport()->setCursor(Qt::ArrowCursor);
    applyOrder();
    viewport()->update();
}

bool CommitView::canMove(int delta) const {
    const int i = chainIndex(slotOf(m_current)), j = i + delta;
    return i >= 0 && j >= 0 && j < int(m_model->movable().size()) && !m_applying && !m_dragging;
}

// Ctrl+Shift+Up/Down: the selected commit one place up or down.
void CommitView::moveCurrent(int delta) {
    if (!canMove(delta))
        return;

    const int i = chainIndex(slotOf(m_current)), j = i + delta;
    if (m_order.empty()) m_order = m_model->movable();
    std::swap(m_order[i], m_order[j]);
    applyOrder();
    setCurrent(m_current);
    viewport()->update();
}

void CommitView::endReorder() {
    if (!m_applying) return;
    m_applying = false;
    m_order.clear();
    viewport()->update();
}

// The new order is rebased in as soon as it is made: the commits moved are
// not pushed yet, nobody else has them, and Undo takes the rebase back.
void CommitView::applyOrder() {
    const int deepest = deepestChanged();
    if (!reordered() || deepest < 0 || m_applying) {
        m_order.clear();
        return;
    }
    const auto &chain = m_model->movable();
    const QString base = deepest + 1 < int(chain.size()) ? m_model->idAt(chain[deepest + 1]) : m_model->movableBase();
    QStringList ids;
    for (int i = 0; i <= deepest; ++i) ids << m_model->idAt(m_order[i]);
    m_applying = true;
    emit reorderRequested(base, ids, m_model->idAt(chain.front()));
}

void CommitView::demoHover(int row, bool onPush) {
    const int y = row * rowHeight() - verticalScrollBar()->value() + rowHeight() / 2;
    const auto move = [this](QPoint at) {
        QMouseEvent e(QEvent::MouseMove, at, viewport()->mapToGlobal(at), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(viewport(), &e);
    };
    move(QPoint(viewport()->width() / 3, y));
    if (onPush)
        move(pushButtonRect(row).center());
}

void CommitView::demoDrag(int fromRow, int toRow, bool release) {
    setCurrent(fromRow);
    auto at = [this](int slot) { return QPointF(viewport()->width() / 2.0, slot * rowHeight() - verticalScrollBar()->value() + rowHeight() / 2.0); };
    auto send = [this](QEvent::Type type, QPointF pos, Qt::MouseButton button, Qt::MouseButtons held) {
        QMouseEvent e(type, pos, viewport()->mapToGlobal(pos), button, held, Qt::NoModifier);
        QCoreApplication::sendEvent(viewport(), &e);
    };
    const QPointF a = at(slotOf(fromRow)), b = at(toRow) + QPointF(0, rowHeight() / 4.0);
    send(QEvent::MouseButtonPress, a, Qt::LeftButton, Qt::LeftButton);
    for (int i = 1; i <= 8; ++i) send(QEvent::MouseMove, a + (b - a) * (i / 8.0), Qt::NoButton, Qt::LeftButton);
    if (release) send(QEvent::MouseButtonRelease, b, Qt::LeftButton, Qt::NoButton);
}

// ---------- input ----------

void CommitView::mousePressEvent(QMouseEvent *e) {
    if (e->button() != Qt::LeftButton) return;
    const int slot = rowAt(int(e->position().y()));
    if (slot < 0) return;
    if (pushButtonRect(slot).contains(e->position().toPoint())) {
        m_hoverPush = false;
        viewport()->update();
        emit pushRequested(contentAt(slot));

        return;
    }

    const int r = contentAt(slot);
    if (e->modifiers() & Qt::ControlModifier) {
        if (m_compare >= 0) emit compareRequested(-1);
        return togglePicked(r);
    }
    if (e->modifiers() & Qt::ShiftModifier) return extendTo(r);
    m_pressSlot = slot;
    m_pressY = int(e->position().y());
    m_pressChain = m_model->movable();
    m_pressChainIDs = chainIDs();
    if (m_compare >= 0) emit compareRequested(-1);
    setCurrent(r, false);
}

void CommitView::mouseReleaseEvent(QMouseEvent *e) {
    m_pressSlot = -1;
    if (m_dragging && e->button() == Qt::LeftButton) endDrag(true);
}

void CommitView::setPushTarget(const QString &remote, const QString &remoteID, int ahead) {
    m_pushRemote = remote;
    m_pushRemoteID = remoteID;
    m_pushAhead = ahead;
    viewport()->update();
}

void CommitView::setPendingPush(int depth) {
    if (depth == m_pendingPush)
        return;

    m_pendingPush = depth;
    if (!m_pulse) {
        m_pulse = new QTimer(this);
        m_pulse->setInterval(40);
        connect(m_pulse, &QTimer::timeout, viewport(), qOverload<>(&QWidget::update));
    }
    m_pulseClock.start();
    if (depth < 0)
        m_pulse->stop();
    else
        m_pulse->start();
    viewport()->update();
}

// While a push runs, the upstream's label leaves its commit for the one the
// push sends it to, as it will be once the push is done.
QList<RefGroup> CommitView::refsShown(int slot) const {
    QList<RefGroup> refs = m_model->refs(slot);
    const auto &chain = m_model->movable();
    if (m_pendingPush < 0 || m_pendingPush >= int(chain.size()) || m_pushRemote.isEmpty() || !m_order.empty())
        return refs;

    const QString home = homeRemote(m_pushRemote), shortName = m_pushRemote.mid(home.size() + 1);
    const int to = chain[m_pendingPush], from = m_model->indexOf(m_pushRemoteID);
    if (to < 0 || to == from)
        return refs;

    if (slot == from) {
        for (qsizetype i = refs.size() - 1; i >= 0; --i) {
            if (refs[i].local && refs[i].remote && refs[i].name == shortName)
                refs[i].remote = false;
            else if (refs[i].remote && !refs[i].local && refs[i].name == m_pushRemote)
                refs.removeAt(i);
        }
    } else if (slot == to) {
        const auto it = std::find_if(refs.begin(), refs.end(), [&](const RefGroup &g) { return g.local && g.name == shortName; });
        if (it != refs.end())
            it->remote = true;
        else
            refs << RefGroup{m_pushRemote, false, true};
    }

    return refs;
}

// The commits a running push sends, tinted with a slow pulse.
void CommitView::paintPushPending(QPainter &p) {
    const auto &chain = m_model->movable();
    const int i = m_pendingPush;
    if (i >= int(chain.size()) || !m_order.empty())
        return;

    const int end = std::min(int(chain.size()), m_pushAhead), rh = rowHeight(), sv = verticalScrollBar()->value();
    const qreal a = 0.06 + 0.06 * std::sin(m_pulseClock.elapsed() / 300.0);
    for (int k = i; k < end; ++k) p.fillRect(QRect(0, chain[k] * rh - sv, viewport()->width(), rh), withAlpha(theme::accent, a));
}

int CommitView::pushCount(int slot) const {
    const int i = slot < 0 || m_pushRemote.isEmpty() || m_applying || m_dragging || !m_order.empty() ? -1 : chainIndex(slot);
    return i < 0 ? 0 : std::max(0, m_pushAhead - i);
}

// At the right end of the title, before the author: a cloud, and while the
// mouse is on it "Push N" too.
QRect CommitView::pushButtonRect(int slot) const {
    const int n = pushCount(slot);
    if (!n)
        return {};

    const int rh = rowHeight(), h = rh - theme::z(8);
    const int right = viewport()->width() - dateWidth() - blastWidth() - authorWidth() - 12;
    int w = h + theme::z(10);
    if (m_hoverPush && slot == m_hover)
        w += QFontMetrics(theme::uiFont(11, true)).horizontalAdvance(QStringLiteral("Push %1").arg(n)) + theme::z(6);
    return QRect(right - w, slot * rh - verticalScrollBar()->value() + (rh - h) / 2, w, h);
}

// The title fades out under the button. While the mouse is on it, a ghost of
// the upstream's label shows where the push will put it.
void CommitView::paintPushButton(QPainter &p, int slot, int y, const QColor &rowBg) {
    const QRect b = pushButtonRect(slot);
    const int rh = rowHeight();
    RefGroup ghost;
    ghost.name = m_pushRemote;
    ghost.remote = true;
    ghost = shownRef({ghost}); // drawn as the graph draws remote labels
    const qreal ghostW = m_hoverPush ? chipWidth(ghost, theme::z(220)) : 0;
    const int covered = b.left() - int(ghostW) - (ghostW ? theme::z(6) : 0) - theme::z(4);
    const int fadeW = theme::z(28);
    QColor clear = rowBg;
    clear.setAlpha(0);
    QLinearGradient fade(covered - fadeW, 0, covered, 0);
    fade.setColorAt(0, clear);
    fade.setColorAt(1, rowBg);
    p.fillRect(QRect(covered - fadeW, y, fadeW, rh), fade);
    p.fillRect(QRect(covered, y, b.right() - covered + 1, rh), rowBg);

    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    if (ghostW) {
        p.setOpacity(0.6);
        paintChip(p, ghost, theme::accent, covered + theme::z(4), y + rh / 2.0, theme::z(220));
        p.setOpacity(1);
    }
    p.setPen(Qt::NoPen);
    p.setBrush(m_hoverPush ? withAlpha(theme::accent, 0.25) : theme::field);
    p.drawRoundedRect(QRectF(b), b.height() / 2.0, b.height() / 2.0);
    const qreal is = theme::zf(14);
    const QColor fg = m_hoverPush ? theme::accent.lighter(130) : theme::dim;
    theme::paintIcon(&p, theme::Icon::Cloud, QRectF(b.left() + theme::zf(7), b.center().y() - is / 2 + 0.5, is, is), fg);
    if (m_hoverPush) {
        p.setFont(theme::uiFont(11, true));
        p.setPen(fg);
        p.drawText(QRectF(b.left() + theme::zf(7) + is + theme::zf(5), b.top(), b.width(), b.height()), Qt::AlignVCenter,
            QStringLiteral("Push %1").arg(pushCount(slot)));
    }
    p.restore();
}

// What the hovered push button sends: its commits tinted, and a bracket down
// the left edge from this commit to the last of them, or on to the upstream
// when that sits right below.
void CommitView::paintPushPreview(QPainter &p) {
    const int n = pushCount(m_hover);
    if (!n)
        return;

    const auto &chain = m_model->movable();
    const int from = chainIndex(m_hover), to = std::min(int(chain.size()), from + n); // chain[from, to) go out
    const int rh = rowHeight(), sv = verticalScrollBar()->value();
    for (int i = from; i < to; ++i)
        p.fillRect(QRect(0, chain[i] * rh - sv, viewport()->width(), rh), withAlpha(theme::accent, 0.07));

    const int upstream = m_model->indexOf(m_pushRemoteID);
    const bool upstreamBelow = to == int(chain.size()) && upstream >= 0 && m_model->movableBase() == m_pushRemoteID;
    const int end = upstreamBelow ? upstream : chain[to - 1];
    const qreal x = theme::zf(5), top = m_hover * rh - sv + rh / 2.0, bottom = end * rh - sv + rh / 2.0, tick = theme::zf(4);
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(theme::accent, theme::zf(2), Qt::SolidLine, Qt::RoundCap));
    p.drawLine(QPointF(x, top), QPointF(x, bottom));
    p.drawLine(QPointF(x, top), QPointF(x + tick, top));
    p.drawLine(QPointF(x, bottom), QPointF(x + tick, bottom));
    p.restore();
}

// Esc is a window shortcut too (it closes the diff); during a drag it is the
// graph's, to put the commit back.
bool CommitView::event(QEvent *e) {
    if (e->type() == QEvent::ShortcutOverride && static_cast<QKeyEvent *>(e)->key() == Qt::Key_Escape && m_dragging) {
        e->accept();
        return true;
    }
    return QAbstractScrollArea::event(e);
}

void CommitView::contextMenuEvent(QContextMenuEvent *e) {
    const int slot = rowAt(e->pos().y());
    if (slot < 0 || m_dragging) return;
    const int r = contentAt(slot);
    if (!selected(slot) && r != m_compare) setCurrent(r, false); // a right-click inside the selection, or on a compared commit, keeps it
    emit menuRequested(r, e->globalPos());
}

void CommitView::mouseMoveEvent(QMouseEvent *e) {
    const int y = int(e->position().y());
    if (m_dragging) // a release that went elsewhere (a window switch, a popup): no drop was made, the commit goes back
        return e->buttons() & Qt::LeftButton ? dragTo(y) : endDrag(false);
    const bool canDrag = m_model->movable().size() > 1 && !m_applying;
    if ((e->buttons() & Qt::LeftButton) && canDrag && m_pressSlot >= 0 && chainIndex(m_pressSlot) >= 0
        && std::abs(y - m_pressY) >= QApplication::startDragDistance()) {
        startDrag();
        return dragTo(y);
    }
    const int r = rowAt(y);
    const bool onPush = pushButtonRect(r).contains(e->position().toPoint());
    viewport()->setCursor(onPush ? Qt::PointingHandCursor : canDrag && r >= 0 && chainIndex(r) >= 0 ? Qt::OpenHandCursor : Qt::ArrowCursor);
    if (r != m_hover || onPush != m_hoverPush) {
        m_hover = r;
        m_hoverPush = onPush;
        viewport()->update();
    }
}

void CommitView::leaveEvent(QEvent *) {
    m_hover = -1;
    m_hoverPush = false;
    viewport()->update();
}

void CommitView::keyPressEvent(QKeyEvent *e) {
    const int page = std::max(1, viewport()->height() / rowHeight());
    const int slot = slotOf(m_current), last = m_model->count() - 1;
    const auto mods = e->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier);
    const bool move = mods == (Qt::ControlModifier | Qt::ShiftModifier), extend = mods == Qt::ShiftModifier; // Ctrl+Shift+arrow, Shift+arrow
    switch (e->key()) {
    case Qt::Key_Escape:
        if (m_dragging)
            endDrag(false);
        else
            QAbstractScrollArea::keyPressEvent(e);
        break;

    case Qt::Key_Down:
    case Qt::Key_J: move ? moveCurrent(1) : extend ? extendTo(contentAt(std::min(last, slot + 1))) : setCurrent(contentAt(std::min(last, slot + 1))); break;
    case Qt::Key_Up:
    case Qt::Key_K: move ? moveCurrent(-1) : extend ? extendTo(contentAt(std::max(0, slot - 1))) : setCurrent(contentAt(std::max(0, slot - 1))); break;
    case Qt::Key_PageDown: setCurrent(contentAt(std::min(last, slot + page))); break;
    case Qt::Key_PageUp: setCurrent(contentAt(std::max(0, slot - page))); break;
    case Qt::Key_Home: setCurrent(contentAt(0)); break;
    case Qt::Key_End: setCurrent(contentAt(last)); break;
    default: QAbstractScrollArea::keyPressEvent(e); return;
    }
}

bool CommitView::viewportEvent(QEvent *e) {
    if (e->type() == QEvent::ToolTip) {
        auto *he = static_cast<QHelpEvent *>(e);
        const int slot = rowAt(he->pos().y()), r = contentAt(slot); // labels by slot, the rest by commit
        const CommitRow *row = m_model->row(r);
        QString tip;
        if (const int n = pushButtonRect(slot).contains(he->pos()) ? pushCount(slot) : 0)
            tip = QStringLiteral("Push %1 to %2, up to this one").arg(n == 1 ? QStringLiteral("this commit") : QStringLiteral("%1 commits").arg(n), m_pushRemote);
        else if (row && !row->wip) {
            const int x = he->pos().x();
            const QRect blast = blastRect(0);
            const int lines = blast.width() && x >= blast.left() && x <= blast.right() ? m_model->blast(r) : -1;
            if (lines >= 0)
                tip = QStringLiteral("%1: %2 lines changed").arg(blastRadius(lines).name).arg(lines);
            else if (dateWidth() && x > viewport()->width() - dateWidth() - 4)
                tip = QLocale().toString(QDateTime::fromSecsSinceEpoch(row->time), QLocale::LongFormat);
            else if (x < refsWidth()) {
                QStringList refs;
                for (const auto &g : m_model->refs(slot)) refs << g.name + (g.local && g.remote ? QStringLiteral("  (local + remote)") : g.remote ? QStringLiteral("  (remote)")
                                                                                                                                  : g.tag      ? QStringLiteral("  (tag)")
                                                                                                                                               : QString());
                tip = refs.join(QLatin1Char('\n'));
            } else if (x > refsWidth() + m_graphWidthCache) {
                QStringList refs;
                for (const auto &g : m_model->refs(slot)) refs << g.name;
                tip = m_model->summary(r);
                if (!refs.isEmpty()) tip = refs.join(QStringLiteral(", ")) + QStringLiteral("\n") + tip;
                if (chainIndex(slot) >= 0 && m_model->movable().size() > 1 && !m_applying)
                    tip += QStringLiteral("\n\nDrag to reorder (or Ctrl+Shift+Up / Down)");
            } else
                tip = m_model->authorOf(row);
        }
        if (!tip.isEmpty())
            QToolTip::showText(he->globalPos(), tip, viewport());
        else
            QToolTip::hideText();
        return true;
    }
    return QAbstractScrollArea::viewportEvent(e);
}
