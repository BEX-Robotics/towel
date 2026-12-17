#include "diffview.h"
#include "theme.h"

#include <QButtonGroup>
#include <QDateTime>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLocale>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollBar>
#include <QToolButton>
#include <QVBoxLayout>

#include <cmath>
namespace {
// A toolbar that never forces its pane wider: when the pane is narrower than
// its buttons, DiffView::fitToolbar() folds them into a menu instead.
class ElasticBar : public QWidget {
public:
    using QWidget::QWidget;
    QSize minimumSizeHint() const override { return {0, QWidget::minimumSizeHint().height()}; }
};

inline int numberWidth() { return theme::z(46); } // one line-number column
inline int hunkHeight() { return theme::z(26); }

constexpr int linePad = 2; // vertical padding per line row

inline int blameWidth() { return theme::z(250); } // the blame strip left of the line numbers

// "3 d", "2 mo": how old a blamed line is, short enough for the strip.
QString age(qint64 t) {
    const qint64 d = QDateTime::currentSecsSinceEpoch() - t;
    if (d < 3600) return QStringLiteral("%1 min").arg(std::max<qint64>(1, d / 60));
    if (d < 86400) return QStringLiteral("%1 h").arg(d / 3600);
    if (d < 86400 * 60) return QStringLiteral("%1 d").arg(d / 86400);
    if (d < 86400 * 730) return QStringLiteral("%1 mo").arg(d / (86400 * 30));
    return QStringLiteral("%1 y").arg(d / (86400 * 365));
}
} // namespace

DiffArea::DiffArea(QWidget *parent) : QAbstractScrollArea(parent) {
    setFrameShape(QFrame::NoFrame);
    viewport()->setAttribute(Qt::WA_OpaquePaintEvent);
    auto fonts = [this] {
        m_font = theme::monoFont(13);
        m_bold = m_font;
        m_bold.setBold(true);
        m_italic = m_font;
        m_italic.setItalic(true);
        const QFontMetricsF fm(m_font);
        m_cw = fm.horizontalAdvance(QLatin1Char('M'));
        m_lh = int(std::ceil(fm.height()));
        verticalScrollBar()->setSingleStep(m_lh * 3);
    };
    fonts();
    connect(theme::Zoom::instance(), &theme::Zoom::changed, this, [this, fonts] {
        fonts();
        relayout();
    });
    setFocusPolicy(Qt::StrongFocus);
    viewport()->setMouseTracking(true);
}

void DiffArea::setDoc(const DiffDoc *doc, bool loading) {
    m_doc = doc;
    m_blame = doc && doc->meta.blame;
    m_split = m_userSplit && !m_blame; // a blame is one column
    m_hoverUnit = -1;
    m_sel.clear();
    m_selAnchor = -1;
    m_dragging = false;
    if (m_keepPlace) {
        // reload after staging: keep showing the old content until the new one
        // arrives, then stay at the same scroll offset and hunk index
        const int sv = verticalScrollBar()->value(), cur = m_current;
        m_loading = false;
        rebuildRows();
        verticalScrollBar()->setValue(sv);
        if (!loading) {
            m_keepPlace = false;
            setCurrent(m_units.empty() ? -1 : std::min(cur, int(m_units.size()) - 1), true);
        }
        return;
    }
    m_loading = loading;
    rebuildRows();
    verticalScrollBar()->setValue(0);
    horizontalScrollBar()->setValue(0);
    m_current = m_units.empty() ? -1 : 0;
}

void DiffArea::setStaging(int mode) {
    m_staging = mode;
    viewport()->update();
}

void DiffArea::buildUnits() {
    m_units.clear();
    int lastChange = -1, ctx = 0;
    for (int i = 0; i < int(m_rows.size()); ++i) {
        const Row &r = m_rows[i];
        if (r.kind == 0) { // hunk header always starts a new unit
            lastChange = -1;
            continue;
        }
        if (r.kind == 1) {
            ++ctx;
            continue;
        }
        if (lastChange < 0 || ctx > 6) m_units.push_back({i, i, {}, {}});
        Unit &u = m_units.back();
        u.last = i;
        for (const DocLine *l : {r.a, r.b}) {
            if (!l) continue;
            if (l->t == '-')
                u.del.insert(l->o);
            else if (l->t == '+')
                u.add.insert(l->n);
        }
        lastChange = i;
        ctx = 0;
    }
}

int DiffArea::rowAtY(int y) const {
    if (m_rows.empty()) return -1;
    auto it = std::upper_bound(m_y.begin(), m_y.end() - 1, y + verticalScrollBar()->value());
    const int r = int(it - m_y.begin()) - 1;
    return r >= 0 && r < int(m_rows.size()) ? r : -1;
}

int DiffArea::unitAtRow(int row) const {
    if (row < 0) return -1;
    for (int u = 0; u < int(m_units.size()); ++u) {
        // a unit also owns the context right above it, so its button is reachable
        const int top = u > 0 ? std::max(m_units[u - 1].last + 1, m_units[u].first - 3) : 0;
        if (row >= top && row <= m_units[u].last) return u;
    }
    return -1;
}

QRect DiffArea::buttonRect(int u) const {
    if (u < 0 || u >= int(m_units.size()) || !m_staging) return {};
    const QFontMetrics fm(theme::uiFont(11, true));
    const QString t = m_staging == 1 ? QStringLiteral("Stage hunk") : QStringLiteral("Unstage hunk");
    const int w = fm.horizontalAdvance(t) + 20, h = 20;

    // sit on the hunk header when this is the first unit after it, else on the first change
    int row = m_units[u].first;
    const int floor = u > 0 ? m_units[u - 1].last : -1;
    for (int r = row - 1; r > floor; --r)
        if (m_rows[r].kind == 0) {
            row = r;
            break;
        }
    const int top = m_y[row] - verticalScrollBar()->value();
    const int off = m_rows[row].kind == 0 ? (hunkHeight() - h) / 2 : 1;
    return QRect(viewport()->width() - w - 12, top + off, w, h);
}

void DiffArea::setCurrent(int u, bool scroll) {
    m_current = u;
    if (scroll && u >= 0 && u < int(m_units.size())) {
        const int y0 = m_y[m_units[u].first], y1 = m_y[m_units[u].last + 1];
        const int sv = verticalScrollBar()->value(), vh = viewport()->height();
        const int margin = 3 * m_lh;
        if (y0 - margin < sv || y1 > sv + vh) // not fully in view: put it near the top
            verticalScrollBar()->setValue(y1 - y0 + 2 * margin > vh ? y0 - margin : std::max(0, y0 - vh / 3));
    }
    viewport()->update();
}

QRect DiffArea::chipRect() const {
    if (m_sel.isEmpty() || !m_staging || m_split) return {};
    int last = -1;
    for (int r : m_sel) last = std::max(last, r);
    const QString t = (m_staging == 1 ? QStringLiteral("Stage %1 %2") : QStringLiteral("Unstage %1 %2"))
                          .arg(m_sel.size())
                          .arg(m_sel.size() == 1 ? QStringLiteral("line") : QStringLiteral("lines"));
    const int w = QFontMetrics(theme::uiFont(11, true)).horizontalAdvance(t) + 24, h = 22;
    const int vh = viewport()->height();
    const int y = std::clamp(m_y[last + 1] - verticalScrollBar()->value() + 4, 4, vh - h - 4);

    return QRect(viewport()->width() - w - 12, y, w, h);
}

void DiffArea::emitSelection() {
    QSet<int> del, add;
    for (int r : m_sel) {
        const DocLine *l = m_rows[r].a;
        if (l->t == '-')
            del.insert(l->o);
        else if (l->t == '+')
            add.insert(l->n);
    }
    emit applyHunk(del, add);
}

// drag / shift-click: anchor..row, added to (or removed from) the selection before the drag
void DiffArea::selectTo(int row) {
    if (m_selAnchor < 0 || row < 0) return;
    m_sel = m_selBase;
    for (int r = std::min(row, m_selAnchor); r <= std::max(row, m_selAnchor); ++r) {
        if (m_rows[r].kind != 2) continue;
        if (m_dragAdd)
            m_sel.insert(r);
        else
            m_sel.remove(r);
    }
    viewport()->update();
}

void DiffArea::selectRows(int from, int to) {
    if (from < 0 || to >= int(m_rows.size())) return;
    m_selBase.clear();
    m_dragAdd = true;
    m_selAnchor = from;
    selectTo(to);
}

bool DiffArea::event(QEvent *e) {
    // Esc clears the line selection before the window's "close diff" shortcut sees it
    if (e->type() == QEvent::ShortcutOverride && !m_sel.isEmpty() && static_cast<QKeyEvent *>(e)->key() == Qt::Key_Escape) {
        e->accept();
        return true;
    }
    return QAbstractScrollArea::event(e);
}

void DiffArea::applyCurrent() {
    if (!m_sel.isEmpty() && !m_split) return emitSelection();
    if (!m_staging || m_current < 0 || m_current >= int(m_units.size())) return;
    const Unit &u = m_units[m_current];
    emit applyHunk(u.del, u.add);
}

void DiffArea::keyPressEvent(QKeyEvent *e) {
    if (e->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) return QAbstractScrollArea::keyPressEvent(e);
    switch (e->key()) {
    case Qt::Key_J:
    case Qt::Key_K: {
        if (m_units.empty()) return;
        const int d = e->key() == Qt::Key_J ? 1 : -1;
        setCurrent(std::clamp(m_current + d, 0, int(m_units.size()) - 1), true);
        return;
    }

    case Qt::Key_S:
        if (m_staging == 1) applyCurrent();
        return;

    case Qt::Key_U:
        if (m_staging == 2) applyCurrent();
        return;

    case Qt::Key_Escape:
        if (!m_sel.isEmpty()) {
            m_sel.clear();
            viewport()->update();
            return;
        }
        e->ignore();
        return;

    default:
        QAbstractScrollArea::keyPressEvent(e);
    }
}

// The blamed commit of a row, as an index into blameCommits; -1 for none.
int DiffArea::blameAt(int row) const {
    if (!m_blame || row < 0 || row >= int(m_rows.size()) || !m_rows[row].a) return -1;
    const int line = m_rows[row].a->n - 1;
    const auto &of = m_doc->meta.blameOf;
    return line >= 0 && line < int(of.size()) ? of[line] : -1;
}

// The menu's words for undoing `thing` here (keep: moved to the uncommitted changes).
QString DiffArea::revertLabel(const QString &thing, bool keep) const {
    switch (m_revert) {
    case Revert::TakeOut: return (keep ? QStringLiteral("Move %1 to uncommitted changes") : QStringLiteral("Delete %1 from the commit")).arg(thing);
    case Revert::InFiles: return QStringLiteral("Revert %1, in your files").arg(thing);
    case Revert::Discard: return QStringLiteral("Discard %1…").arg(thing);
    case Revert::None: break;
    }
    return {};
}

// The one change inside an edited line under `pos` (row `row`), if any: which
// run of DocLine::runs, and the two lines' numbers.
bool DiffArea::editAt(int row, QPoint pos, RevertWhat *out) const {
    const Row &r = m_rows[row];
    const bool right = m_split && pos.x() >= viewport()->width() / 2;
    const DocLine *l = m_split ? (right ? r.b : r.a) : r.a;
    if (!l || l->t == ' ' || l->tone != 'm' || l->pair < 0 || !r.hunk)
        return false;

    const int x0 = m_split && right ? viewport()->width() / 2 : 0;
    const int textX = m_split ? x0 + numberWidth() + 8 : x0 + 2 * numberWidth() + 22;
    int col = int((pos.x() - textX + horizontalScrollBar()->value()) / m_cw);
    if (m_wrap || m_split) { // wrapped: the visual line's first column, no horizontal scroll
        const std::vector<int> b = breaks(l->text, m_cols);
        const int v = std::clamp((pos.y() - (m_y[row] - verticalScrollBar()->value()) - 1) / m_lh, 0, int(b.size()) - 1);
        col = b[size_t(v)] + int((pos.x() - textX) / m_cw);
    }
    const DocLine &now = l->t == '+' ? *l : r.hunk->lines[size_t(l->pair)];
    const DocLine &was = l->t == '-' ? *l : r.hunk->lines[size_t(l->pair)];
    const int side = l->t == '+' ? 2 : 0; // the run's start on this line's side
    for (const auto &run : now.runs) {
        const int s = run[side], e = run[side + 1];
        if (!(col >= s && col < e) && !(s == e && (col == s || col == s - 1)))
            continue;

        auto quote = [](QString t) { return QStringLiteral("\u201c%1\u201d").arg(t.size() > 30 ? t.left(29) + QStringLiteral("\u2026") : t); }; // “” …
        const QString old = was.text.mid(run[0], run[1] - run[0]), now_ = now.text.mid(run[2], run[3] - run[2]);
        out->what = now_.isEmpty() ? QStringLiteral("the removal of ") + quote(old)
            : old.isEmpty()       ? QStringLiteral("the insertion of ") + quote(now_)
                                  : quote(old) + QStringLiteral(" \u2192 ") + quote(now_); // →
        out->oldNo = was.o;
        out->newNo = now.n;
        out->run = run;

        return true;
    }
    return false;
}

// Right-click: undo the change under the mouse, from the smallest: one change
// inside a line, the selected lines, the block, the whole file.
void DiffArea::contextMenuEvent(QContextMenuEvent *e) {
    const int row = rowAtY(e->pos().y());
    if (m_revert == Revert::None || !m_doc || row < 0 || !m_rows[size_t(row)].hunk)
        return;

    const DocHunk &h = *m_rows[size_t(row)].hunk;
    RevertWhat base = {};
    base.path = h.path;
    base.oldPath = h.oldPath;
    QMenu menu(this);

    // out of an unpushed commit: kept as uncommitted work, or gone; elsewhere one way
    auto add = [&](RevertWhat w) {
        for (const bool keep : m_revert == Revert::TakeOut ? std::vector<bool>{true, false} : std::vector<bool>{false}) {
            w.keep = keep;
            menu.addAction(revertLabel(w.what, keep), this, [this, w] { emit revertRequested(w); });
        }
        if (m_revert == Revert::TakeOut) menu.addSeparator();
    };
    if (RevertWhat w = base; m_rows[size_t(row)].kind == 2 && editAt(row, e->pos(), &w)) add(w);
    if (m_sel.contains(row)) {
        RevertWhat w = base;
        for (const int r : m_sel) {
            const DocLine *l = m_rows[size_t(r)].a;
            if (m_rows[size_t(r)].hunk->path == h.path) (l->t == '-' ? w.del : w.add).insert(l->t == '-' ? l->o : l->n); // this file's lines only
        }
        w.what = QStringLiteral("the selected lines");
        add(w);
    }
    if (const int u = unitAtRow(row); u >= 0 && m_rows[size_t(m_units[size_t(u)].first)].hunk->path == h.path) { // not the next file's block
        RevertWhat w = base;
        w.del = m_units[size_t(u)].del;
        w.add = m_units[size_t(u)].add;
        w.what = QStringLiteral("this block");
        add(w);
    }
    RevertWhat w = base;
    w.whole = true;
    w.what = QStringLiteral("this file's changes");
    add(w);
    menu.exec(e->globalPos());
}

void DiffArea::mousePressEvent(QMouseEvent *e) {
    const QPoint pos = e->position().toPoint();
    if (m_blame && pos.x() < blameWidth()) {
        const int c = blameAt(rowAtY(pos.y()));
        if (e->button() == Qt::LeftButton && c >= 0 && m_doc->meta.blameCommits[c].time) emit blameClicked(m_doc->meta.blameCommits[c].id);
        return;
    }
    if (e->button() == Qt::LeftButton && chipRect().contains(pos)) return emitSelection();
    const int row = rowAtY(pos.y());
    const int u = unitAtRow(row);
    if (u >= 0 && buttonRect(u).contains(pos)) {
        setCurrent(u, false);
        m_sel.clear();
        return applyCurrent();
    }
    if (u >= 0) setCurrent(u, false);

    // line selection: press in the gutter of the unified view
    const bool inGutter = (m_staging || m_revert != Revert::None) && !m_split && pos.x() < 2 * numberWidth() + 20;
    if (e->button() == Qt::LeftButton && inGutter && row >= 0 && m_rows[row].kind == 2) {
        const bool shift = e->modifiers() & Qt::ShiftModifier, ctrl = e->modifiers() & Qt::ControlModifier;
        if (shift && m_selAnchor >= 0) {
            m_selBase = m_sel;
            m_dragAdd = true;
        } else {
            m_selBase = ctrl ? m_sel : QSet<int>{};
            m_dragAdd = !(ctrl && m_sel.contains(row));
            m_selAnchor = row;
        }
        m_dragging = true;
        selectTo(row);
        return;
    }
    if (e->button() == Qt::LeftButton && !m_sel.isEmpty()) {
        m_sel.clear();
        viewport()->update();
    }
    QAbstractScrollArea::mousePressEvent(e);
}

void DiffArea::mouseReleaseEvent(QMouseEvent *e) {
    m_dragging = false;
    QAbstractScrollArea::mouseReleaseEvent(e);
}

void DiffArea::mouseMoveEvent(QMouseEvent *e) {
    const QPoint pos = e->position().toPoint();
    if (m_dragging) {
        // autoscroll near the edges
        const int vh = viewport()->height();
        if (pos.y() < 0)
            verticalScrollBar()->setValue(verticalScrollBar()->value() - m_lh);
        else if (pos.y() > vh)
            verticalScrollBar()->setValue(verticalScrollBar()->value() + m_lh);
        const int row = rowAtY(std::clamp(pos.y(), 0, vh - 1));
        if (row >= 0) selectTo(row);
        return;
    }
    const int u = m_staging ? unitAtRow(rowAtY(pos.y())) : -1;
    const bool chip = chipRect().contains(pos);
    if (u != m_hoverUnit || chip != m_hoverChip) {
        m_hoverUnit = u;
        m_hoverChip = chip;
        viewport()->update();
    }
    if (m_blame && pos.x() < blameWidth()) {
        const int c = blameAt(rowAtY(pos.y()));
        const BlameCommit *b = c >= 0 ? &m_doc->meta.blameCommits[c] : nullptr;
        viewport()->setCursor(b && b->time ? Qt::PointingHandCursor : Qt::ArrowCursor);
        viewport()->setToolTip(!b ? QString() : !b->time ? QStringLiteral("Not committed yet")
            : QStringLiteral("%1\n%2 · %3\n%4 · click to go to the commit").arg(b->summary, b->author,
                  QLocale().toString(QDateTime::fromSecsSinceEpoch(b->time), QLocale::LongFormat), shortId(b->id)));

        return QAbstractScrollArea::mouseMoveEvent(e);
    }
    const bool gutter = m_staging && !m_split && pos.x() < 2 * numberWidth() + 20;
    viewport()->setCursor(chip || (u >= 0 && buttonRect(u).contains(pos)) ? Qt::PointingHandCursor : Qt::ArrowCursor);
    viewport()->setToolTip(gutter ? QStringLiteral("Click or drag to select lines · Ctrl toggles · Shift extends") : QString());
    QAbstractScrollArea::mouseMoveEvent(e);
}

void DiffArea::leaveEvent(QEvent *e) {
    m_hoverUnit = -1;
    viewport()->update();
    QAbstractScrollArea::leaveEvent(e);
}

void DiffArea::setSplit(bool s) {
    m_userSplit = s;
    s = s && !m_blame;
    if (m_split == s) return;
    m_split = s;
    m_sel.clear();
    rebuildRows();
}

void DiffArea::setWrap(bool w) {
    if (m_wrap == w) return;
    m_wrap = w;
    relayout();
}

void DiffArea::rebuildRows() {
    m_rows.clear();
    if (m_doc && !m_loading) {
        for (const DocHunk &h : m_doc->hunks) {
            m_rows.push_back({0, nullptr, nullptr, &h.header, h.file ? &h : nullptr, &h});
            const size_t n = h.lines.size();
            if (!m_split) {
                addUnifiedRows(h);
                continue;
            }
            size_t i = 0;
            while (i < n) {
                if (h.lines[i].t == ' ') {
                    m_rows.push_back({1, &h.lines[i], &h.lines[i], nullptr, nullptr, &h});
                    ++i;
                    continue;
                }
                size_t j = i;
                while (j < n && h.lines[j].t == '-') ++j;
                size_t k = j;
                while (k < n && h.lines[k].t == '+') ++k;
                addSplitRows(h, i, j, k);
                i = std::max(k, i + 1);
            }
        }
    }
    buildUnits();
    relayout();
}

// Split rows of removed lines [i, j) and added [j, k): a pair (DocLine::pair)
// side by side; the lines between pairs beside each other as they come.
void DiffArea::addSplitRows(const DocHunk &h, size_t i, size_t j, size_t k) {
    std::vector<const DocLine *> dels; // removed whole, waiting for the next pair
    size_t a = j;                      // the first added line not shown yet
    auto flush = [&](size_t upTo) {
        const size_t rows = std::max(dels.size(), upTo - a);
        for (size_t r = 0; r < rows; ++r) m_rows.push_back({2, r < dels.size() ? dels[r] : nullptr, a + r < upTo ? &h.lines[a + r] : nullptr, nullptr, nullptr, &h});
        a = upTo;
        dels.clear();
    };
    for (size_t d = i; d < j; ++d) {
        const DocLine &was = h.lines[d];
        if (was.pair < 0) {
            dels.push_back(&was);
            continue;
        }
        flush(size_t(was.pair));
        m_rows.push_back({2, &was, &h.lines[a++], nullptr, nullptr, &h});
    }
    flush(k);
}

// Unified rows of a hunk. A removed line paired with its edit (DocLine::pair)
// shows right above it, so the eye compares neighbours; lines removed or
// added whole keep their blocks, removed first, before the next pair.
void DiffArea::addUnifiedRows(const DocHunk &h) {
    const size_t n = h.lines.size();
    auto push = [&](const DocLine &l) { m_rows.push_back({l.t == ' ' ? 1 : 2, &l, nullptr, nullptr, nullptr, &h}); };
    size_t i = 0;
    while (i < n) {
        if (h.lines[i].t != '-') {
            push(h.lines[i++]);
            continue;
        }
        size_t j = i;
        while (j < n && h.lines[j].t == '-') ++j;
        size_t k = j;
        while (k < n && h.lines[k].t == '+') ++k;
        std::vector<const DocLine *> dels; // removed whole, waiting for the next pair
        size_t a = j;                      // the first added line not shown yet
        auto flush = [&](size_t upTo) {
            for (const DocLine *l : dels) push(*l);
            dels.clear();
            for (; a < upTo; ++a) push(h.lines[a]);
        };
        for (size_t d = i; d < j; ++d) {
            const DocLine &was = h.lines[d];
            if (was.pair < 0) {
                dels.push_back(&was);
                continue;
            }
            flush(size_t(was.pair));
            push(was);
            push(h.lines[a++]);
        }
        flush(k);
        i = std::max(k, i + 1);
    }
}

std::vector<int> DiffArea::breaks(const QString &text, int cols) {
    // wrap at the last space within the line width, or hard-break long words
    std::vector<int> out{0};
    int start = 0;
    const int n = int(text.size());
    while (n - start > cols) {
        int cut = start + cols;
        for (int k = cut; k > start + cols / 2; --k)
            if (text.at(k - 1) == QLatin1Char(' ')) {
                cut = k;
                break;
            }
        out.push_back(cut);
        start = cut;
    }
    return out;
}

int DiffArea::visualLines(const DocLine *l, int cols) const {
    if (!l || !(m_wrap || m_split) || l->text.size() <= cols) return 1;
    return int(breaks(l->text, cols).size());
}

void DiffArea::relayout() {
    const int vw = viewport()->width();
    const bool wrapping = m_wrap || m_split;
    if (m_split)
        m_cols = std::max(10, int((vw / 2 - numberWidth() - 16) / m_cw));
    else
        m_cols = std::max(10, int((vw - (m_blame ? blameWidth() : 0) - 2 * numberWidth() - 34) / m_cw));

    m_y.assign(m_rows.size() + 1, 0);
    int y = 0;
    for (size_t i = 0; i < m_rows.size(); ++i) {
        m_y[i] = y;
        const Row &r = m_rows[i];
        if (r.file)
            y += 2 * hunkHeight(); // a file's heading: room above it to part it from the file before
        else if (r.kind == 0)
            y += hunkHeight();
        else if (m_split)
            y += std::max(visualLines(r.a, m_cols), visualLines(r.b, m_cols)) * m_lh + linePad;
        else
            y += visualLines(r.a, m_cols) * m_lh + linePad;
    }
    m_y.back() = y;

    const int vh = viewport()->height();
    verticalScrollBar()->setPageStep(vh);
    verticalScrollBar()->setRange(0, std::max(0, y - vh));
    const int contentW = (wrapping || !m_doc) ? vw : int((m_blame ? blameWidth() : 0) + 2 * numberWidth() + 34 + m_doc->maxCols * m_cw + 40);
    horizontalScrollBar()->setPageStep(vw);
    horizontalScrollBar()->setRange(0, std::max(0, contentW - vw));
    viewport()->update();
}

void DiffArea::resizeEvent(QResizeEvent *e) {
    QAbstractScrollArea::resizeEvent(e);
    relayout();
}

// The changed characters get the strong color; where text was only inserted on
// the other side, a thin caret marks the place.
void DiffArea::paintText(QPainter &p, const DocLine &l, int from, int to, qreal x, qreal top) const {
    to = std::min(to, int(l.text.size()));
    const QColor mark = l.t == '+' ? theme::addMark : theme::delMark, caret = l.t == '+' ? theme::addCaret : theme::delCaret;
    for (const auto &m : l.marks) {
        const int a = std::max(m.first, from), b = std::min(m.second, to);
        if (a < b)
            p.fillRect(QRectF(x + (a - from) * m_cw, top, (b - a) * m_cw, m_lh), mark);
        else if (m.first == m.second && m.first >= from && (m.first < to || to == int(l.text.size()))) // a wrapped line's break: once, below
            p.fillRect(QRectF(x + (m.first - from) * m_cw - 1, top + 1, 2, m_lh - 2), caret);
    }
    if (from >= to) return;
    const qreal base = top + QFontMetricsF(m_font).ascent();
    int pos = from;

    // on a mark the syntax color may be the mark's own (a green operator on green): bright text there
    auto run = [&](int a, int b, const QColor &c) {
        if (a >= b)
            return;

        p.setPen(c);
        p.drawText(QPointF(x + (a - from) * m_cw, base), l.text.mid(a, b - a));
    };
    auto draw = [&](int a, int b, const ColorSpan *s) {
        if (a >= b) return;
        p.setFont(s && s->bold ? m_bold : s && s->italic ? m_italic
                                                         : m_font);
        const QColor c = s && s->color ? QColor(s->color) : theme::text;
        int pos = a;
        for (const auto &m : l.marks) {
            const int ma = std::max(m.first, pos), mb = std::min(m.second, b);
            if (ma >= mb) continue;
            run(pos, ma, c);
            run(ma, mb, theme::markText);
            pos = mb;
        }
        run(pos, b, c);
    };
    for (const ColorSpan &s : l.spans) {
        const int a = std::max(s.off, from), b = std::min(s.off + s.len, to);
        if (b <= pos) continue;
        if (a >= to) break;
        draw(pos, std::max(pos, a), nullptr);
        draw(std::max(pos, a), b, &s);
        pos = std::max(pos, b);
    }
    draw(pos, to, nullptr);
}

// A hunk's "@@" line, or in all files at once a file's heading.
void DiffArea::paintHeading(QPainter &p, const Row &r, int top, int vw, int h, int sh) const {
    if (r.file)
        return paintFileHeading(p, *r.file, top, vw, h);

    p.fillRect(0, top, vw, h, theme::hunkBg);
    p.setFont(theme::monoFont(12));
    p.setPen(theme::hunkText);
    p.drawText(QRect((m_split ? numberWidth() : 2 * numberWidth()) + (m_blame ? blameWidth() : 0) + 12 - (m_split || m_wrap ? 0 : sh), top, vw * 4, h), Qt::AlignVCenter, *r.header);
}

// All files in one view: a file's heading, its status letter in a chip and the
// path, folder dim and name bold, on the lower part of the row.
void DiffArea::paintFileHeading(QPainter &p, const DocHunk &f, int top, int vw, int h) const {
    const int band = h / 2, y = top + h - band;
    p.fillRect(0, y, vw, band, theme::panel);
    p.fillRect(0, y, vw, 1, theme::border);
    const QColor sc = theme::statusColor(f.status);
    p.setFont(theme::uiFont(11, true));
    const QFontMetrics fm(p.font());
    const QRect chip(theme::z(10), y + (band - fm.height()) / 2, fm.horizontalAdvance(f.status) + theme::z(10), fm.height());
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(sc.red(), sc.green(), sc.blue(), 46));
    p.drawRoundedRect(chip, 4, 4);
    p.setPen(sc);
    p.drawText(chip, Qt::AlignCenter, f.status);
    const int slash = int(f.header.lastIndexOf(QLatin1Char('/')));
    const QString dir = f.header.left(slash + 1), name = f.header.mid(slash + 1);
    int x = chip.right() + theme::z(10);
    p.setFont(theme::uiFont(12));
    p.setPen(theme::dim);
    p.drawText(QRect(x, y, vw, band), Qt::AlignVCenter, dir);
    x += QFontMetrics(p.font()).horizontalAdvance(dir);
    p.setFont(theme::uiFont(12, true));
    p.setPen(theme::text);
    p.drawText(QRect(x, y, vw, band), Qt::AlignVCenter, name);
}

// Selected lines: a tinted gutter with an accent edge.
void DiffArea::paintSelection(QPainter &p, int sv, int vh) const {
    for (int r : m_sel) {
        const int top = m_y[r] - sv, h = m_y[r + 1] - m_y[r];
        if (top + h < 0 || top > vh) continue;
        p.fillRect(0, top, 2 * numberWidth() + 18, h, QColor(theme::accent.red(), theme::accent.green(), theme::accent.blue(), 70));
        p.fillRect(2 * numberWidth() + 16, top, 2, h, theme::accent);
    }
}

// The strip left of a blamed line: the commit's short SHA, author and age on
// the first line of each run of lines from one commit, and a bar that is
// brighter the newer the change.
void DiffArea::paintBlame(QPainter &p, int row, int top, int h) const {
    const int bw = blameWidth(), c = blameAt(row);
    p.fillRect(0, top, bw, h, theme::panel);
    if (c < 0) return;
    const BlameCommit &b = m_doc->meta.blameCommits[c];
    const qint64 days = b.time ? std::max<qint64>(0, (QDateTime::currentSecsSinceEpoch() - b.time) / 86400) : 0;
    const qreal fresh = b.time ? std::clamp(1.0 - std::log1p(qreal(days)) / std::log1p(3650.0), 0.08, 1.0) : 1.0;
    QColor bar = b.time ? theme::accent : theme::yellow;
    bar.setAlphaF(fresh);
    p.fillRect(bw - theme::z(4), top, theme::z(3), h, bar);
    if (row > 0 && blameAt(row - 1) == c) return; // only a run's first line is labelled
    if (row > 0 && m_rows[row - 1].kind) p.fillRect(0, top, bw, 1, theme::border);
    const QRect box(theme::z(8), top + 1, bw - theme::z(18), m_lh);
    p.setFont(theme::uiFont(11));
    if (!b.time) {
        p.setPen(theme::yellow);
        p.drawText(box, Qt::AlignVCenter, QStringLiteral("not committed yet"));
        return;
    }
    const QFontMetrics fm(p.font());
    const QString when = age(b.time);
    const int ww = fm.horizontalAdvance(when);
    p.setPen(theme::faint);
    p.setFont(theme::monoFont(11));
    p.drawText(box, Qt::AlignVCenter, shortId(b.id));
    const int sx = QFontMetrics(p.font()).horizontalAdvance(shortId(b.id)) + theme::z(8);
    p.setFont(theme::uiFont(11));
    p.setPen(theme::dim);
    p.drawText(box.adjusted(sx, 0, -ww - theme::z(8), 0), Qt::AlignVCenter, fm.elidedText(b.author, Qt::ElideRight, box.width() - sx - ww - theme::z(8)));
    p.setPen(theme::faint);
    p.drawText(box, Qt::AlignVCenter | Qt::AlignRight, when);
}

void DiffArea::paintEvent(QPaintEvent *) {
    QPainter p(viewport());
    const int vw = viewport()->width(), vh = viewport()->height();
    p.fillRect(0, 0, vw, vh, theme::bg);

    auto centerText = [&](const QString &t) {
        p.setPen(theme::dim);
        p.setFont(theme::uiFont(14));
        p.drawText(QRect(0, 0, vw, vh), Qt::AlignCenter, t);
    };
    if (!m_doc) return;
    if (m_loading) return centerText(QStringLiteral("Loading…"));
    const DiffData &meta = m_doc->meta;
    if (!meta.error.isEmpty()) return centerText(meta.error);
    if (meta.image) {
        const int pad = 16, w = (vw - 3 * pad) / 2, h = vh - 2 * pad;
        const QImage *imgs[2] = {&meta.oldImage, &meta.newImage};
        const char *labels[2] = {"Before", "After"};
        const QColor cols[2] = {theme::red, theme::green};
        for (int i = 0; i < 2; ++i) {
            const QRect box(pad + i * (w + pad), pad, w, h);
            p.setPen(QColor(cols[i].red(), cols[i].green(), cols[i].blue(), 120));
            p.setBrush(theme::imageBg);
            p.drawRoundedRect(box, 6, 6);
            p.setFont(theme::uiFont(12));
            p.setPen(theme::dim);
            const QImage &img = *imgs[i];
            p.drawText(box.adjusted(12, 8, 0, 0), Qt::AlignTop | Qt::AlignLeft,
                QString::fromLatin1(labels[i]) + (img.isNull() ? QString() : QStringLiteral("  ·  %1 × %2").arg(img.width()).arg(img.height())));
            if (img.isNull()) {
                p.setPen(theme::faint);
                p.drawText(box, Qt::AlignCenter, QStringLiteral("(none)"));
                continue;
            }
            const QRect inner = box.adjusted(30, 34, -30, -30);
            QSize s = img.size();
            if (s.width() > inner.width() || s.height() > inner.height()) s.scale(inner.size(), Qt::KeepAspectRatio);
            p.setRenderHint(QPainter::SmoothPixmapTransform);
            p.drawImage(QRect(inner.center() - QPoint(s.width() / 2, s.height() / 2), s), img);
        }
        return;
    }
    if (meta.binary) return centerText(QStringLiteral("Binary file, no text diff"));
    if (m_rows.empty()) return centerText(m_doc->all ? QStringLiteral("No changes: together they add up to nothing") : QStringLiteral("No content changes (mode or rename only)"));

    const int sv = verticalScrollBar()->value(), sh = horizontalScrollBar()->value();
    auto it = std::upper_bound(m_y.begin(), m_y.end() - 1, sv);
    size_t first = size_t(std::max<ptrdiff_t>(0, (it - m_y.begin()) - 1));
    const QFont numFont = theme::monoFont(12);

    // colors by how the line changed (DocLine::tone)
    auto bgFor = [](const DocLine *l) {
        if (l->t == ' ') return theme::bg;
        if (l->tone == 'w') return theme::wsBg;
        if (l->tone == 'v') return theme::movedBg;
        if (l->tone == 'm') return l->t == '+' ? theme::addEditBg : theme::delEditBg;
        return l->t == '+' ? theme::addBg : theme::delBg;
    };
    auto gutterFor = [](const DocLine *l) {
        if (l->t == ' ') return theme::gutter;
        if (l->tone == 'w') return theme::wsGutter;
        if (l->tone == 'v') return theme::movedGutter;
        return l->t == '+' ? theme::addGutter : theme::delGutter;
    };

    for (size_t i = first; i < m_rows.size(); ++i) {
        const int top = m_y[i] - sv;
        if (top > vh) break;
        const int h = m_y[i + 1] - m_y[i];
        const Row &r = m_rows[i];
        if (r.kind == 0) {
            paintHeading(p, r, top, vw, h, sh);
            continue;
        }
        auto paintSide = [&](const DocLine *l, int x0, int width, bool newSide, bool numbersBoth) {
            const char t = l ? l->t : 0;
            p.fillRect(x0, top, width, h, l ? bgFor(l) : theme::filler);
            const int gw = numbersBoth ? 2 * numberWidth() : numberWidth();
            p.fillRect(x0, top, gw, h, l ? gutterFor(l) : theme::filler);
            if (!l) return;
            p.setFont(numFont);
            p.setPen(theme::faint);
            if (numbersBoth) {
                if (l->o >= 0) p.drawText(QRect(x0, top + 1, numberWidth() - 8, m_lh), Qt::AlignRight | Qt::AlignVCenter, QString::number(l->o));
                if (l->n >= 0) p.drawText(QRect(x0 + numberWidth(), top + 1, numberWidth() - 8, m_lh), Qt::AlignRight | Qt::AlignVCenter, QString::number(l->n));
            } else {
                const int no = newSide ? l->n : l->o;
                if (no >= 0) p.drawText(QRect(x0, top + 1, numberWidth() - 8, m_lh), Qt::AlignRight | Qt::AlignVCenter, QString::number(no));
            }
            int textX = x0 + gw + 8;
            if (numbersBoth) {
                p.setFont(m_font);
                if (t != ' ') {
                    p.setPen(l->tone == 'v' ? theme::moved : l->tone == 'w' ? theme::faint : t == '+' ? theme::green : theme::red);
                    p.drawText(QPointF(x0 + gw + 6, top + 1 + QFontMetricsF(m_font).ascent()), t == '+' ? QStringLiteral("+") : QStringLiteral("−"));
                }
                textX = x0 + gw + 22;
            }
            p.save();
            p.setClipRect(QRect(x0 + gw, top, width - gw, h));
            if (m_wrap || m_split) {
                const std::vector<int> b = breaks(l->text, m_cols);
                for (size_t v = 0; v < b.size(); ++v)
                    paintText(p, *l, b[v], v + 1 < b.size() ? b[v + 1] : int(l->text.size()), textX, top + 1 + int(v) * m_lh);
            } else {
                // horizontal scroll: start at the first visible column
                const int c0 = int(sh / m_cw);
                paintText(p, *l, c0, c0 + int(width / m_cw) + 2, textX - (sh - c0 * m_cw), top + 1);
            }
            p.restore();
        };
        if (m_split) {
            const int half = vw / 2;
            paintSide(r.a, 0, half, false, false);
            paintSide(r.b, half, vw - half, true, false);
            p.fillRect(half - 1, top, 1, h, theme::border);
        } else {
            paintSide(r.a, m_blame ? blameWidth() : 0, vw - (m_blame ? blameWidth() : 0), r.a->t != '-', !m_blame); // blame: one number column
            if (m_blame) paintBlame(p, int(i), top, h);
        }
    } // rows

    if (!m_split) paintSelection(p, sv, vh);

    // current hunk marker and the stage/unstage button
    if (m_current >= 0 && m_current < int(m_units.size()) && (m_staging || m_units.size() > 1)) {
        const Unit &u = m_units[m_current];
        p.fillRect(0, m_y[u.first] - sv, 3, m_y[u.last + 1] - m_y[u.first], theme::accent);
    }
    for (int u : {m_current, m_hoverUnit}) {
        const QRect br = buttonRect(u);
        if (br.isNull() || br.bottom() < 0 || br.top() > vh) continue;
        p.setRenderHint(QPainter::Antialiasing);
        const bool hot = u == m_hoverUnit;
        const QColor c = m_staging == 1 ? theme::green : theme::red;
        p.setPen(Qt::NoPen);
        QColor idle = theme::field;
        idle.setAlphaF(0.92);
        p.setBrush(hot ? c : idle);
        p.drawRoundedRect(QRectF(br).adjusted(0.5, 0.5, -0.5, -0.5), br.height() / 2.0, br.height() / 2.0);
        p.setFont(theme::uiFont(11, true));
        p.setPen(hot ? theme::ink : c);
        p.drawText(br, Qt::AlignCenter, m_staging == 1 ? QStringLiteral("Stage hunk") : QStringLiteral("Unstage hunk"));
        p.setRenderHint(QPainter::Antialiasing, false);
    }
    if (const QRect cr = chipRect(); !cr.isNull()) {
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        p.setBrush(m_hoverChip ? theme::accent.lighter(115) : theme::accent);
        p.drawRoundedRect(QRectF(cr), cr.height() / 2.0, cr.height() / 2.0);
        p.setFont(theme::uiFont(11, true));
        p.setPen(theme::ink);
        p.drawText(cr, Qt::AlignCenter,
            (m_staging == 1 ? QStringLiteral("Stage %1 %2") : QStringLiteral("Unstage %1 %2"))
                .arg(m_sel.size())
                .arg(m_sel.size() == 1 ? QStringLiteral("line") : QStringLiteral("lines")));
    }
}

// ---------- DiffView ----------

namespace {
// An icon-only toolbar button, redrawn at every zoom.
QToolButton *iconButton(QWidget *bar, theme::Icon icon, const QString &tip) {
    auto *b = new QToolButton(bar);
    b->setToolTip(tip);
    b->setFocusPolicy(Qt::NoFocus);
    auto fit = [b, icon] {
        b->setIcon(theme::toolIcon(icon));
        b->setIconSize(QSize(theme::z(16), theme::z(16)));
        b->setFixedWidth(theme::z(16) + 24); // + the style sheet's 10px padding and border, each side
    };
    fit();
    QObject::connect(theme::Zoom::instance(), &theme::Zoom::changed, b, fit);
    return b;
}
} // namespace

DiffView::DiffView(QWidget *parent) : QWidget(parent) {
    auto *bar = new ElasticBar(this);
    bar->setFixedHeight(theme::z(40));
    theme::followColor(bar, theme::panel, QPalette::Window);
    auto *hl = new QHBoxLayout(bar);
    hl->setContentsMargins(8, 0, 10, 0);
    hl->setSpacing(6);

    auto mk = [&](const QString &text, const QString &tip, bool checkable) {
        auto *b = new QToolButton(bar);
        b->setText(text);
        b->setToolTip(tip);
        b->setCheckable(checkable);
        b->setFocusPolicy(Qt::NoFocus);

        // QToolButton's size hint leaves out the style sheet's padding, so the label was cut to
        // "…"; size it from its text instead, again on every zoom. The path label gives way.
        auto fit = [b] { b->setMinimumWidth(b->fontMetrics().horizontalAdvance(b->text()) + theme::z(24)); };
        fit();
        connect(theme::Zoom::instance(), &theme::Zoom::changed, b, fit);

        return b;
    };
    auto *back = iconButton(bar, theme::Icon::Back, QStringLiteral("Back to graph (Esc)"));
    connect(back, &QToolButton::clicked, this, &DiffView::closeRequested);
    hl->addWidget(back);
    m_mode = new QLabel(bar);
    theme::followStyle(m_mode, [] { return QStringLiteral("background:%1; color:%2; border-radius:4px; padding:2px 8px;").arg(theme::field.name(), theme::dim.name()); });
    m_mode->setFont(theme::uiFont(11, true));
    m_mode->hide();
    hl->addWidget(m_mode);
    m_status = new QLabel(bar);
    m_status->setFixedSize(theme::z(20), theme::z(20));
    m_status->setFont(theme::uiFont(11, true));
    m_status->setAlignment(Qt::AlignCenter);
    hl->addWidget(m_status);
    m_path = new QLabel(bar);
    m_path->setTextFormat(Qt::RichText);
    m_path->setMinimumWidth(theme::z(50));
    m_path->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    hl->addWidget(m_path, 1);
    m_stats = new QLabel(bar);
    m_stats->setTextFormat(Qt::RichText);
    hl->addWidget(m_stats);
    hl->addSpacing(12);

    m_hunks = mk(QStringLiteral("Hunks"), QString(), true);
    m_fullBtn = mk(QStringLiteral("Full file"), QString(), true);
    m_unified = mk(QStringLiteral("Unified"), QString(), true);
    m_splitBtn = mk(QStringLiteral("Split"), QString(), true);
    m_wrapBtn = mk(QStringLiteral("Wrap"), QStringLiteral("Wrap long lines"), true);
    auto *g1 = new QButtonGroup(this);
    g1->addButton(m_hunks);
    g1->addButton(m_fullBtn);
    auto *g2 = new QButtonGroup(this);
    g2->addButton(m_unified);
    g2->addButton(m_splitBtn);
    for (auto *b : {m_hunks, m_fullBtn}) hl->addWidget(b);
    hl->addSpacing(8);
    for (auto *b : {m_unified, m_splitBtn}) hl->addWidget(b);
    hl->addSpacing(8);
    hl->addWidget(m_wrapBtn);

    // narrow pane or big zoom: the five view options fold into one menu
    m_viewBtn = mk(QStringLiteral("View ▾"), QStringLiteral("Hunks or full file, unified or split, wrap"), false);
    m_viewBtn->setPopupMode(QToolButton::InstantPopup);
    m_viewBtn->setStyleSheet(QStringLiteral("QToolButton::menu-indicator { image: none; }"));
    auto *menu = new QMenu(m_viewBtn);
    for (QToolButton *b : {m_hunks, m_fullBtn, (QToolButton *)0, m_unified, m_splitBtn, (QToolButton *)0, m_wrapBtn}) {
        if (!b) {
            menu->addSeparator();
            continue;
        }

        QAction *a = menu->addAction(b->text(), b, &QToolButton::click);
        a->setCheckable(true);
        connect(menu, &QMenu::aboutToShow, a, [a, b] {
            a->setChecked(b->isChecked());
            a->setEnabled(b->isEnabled());
        });
    }

    m_viewBtn->setMenu(menu);
    m_viewBtn->hide();
    hl->addWidget(m_viewBtn);
    hl->addSpacing(8);
    auto *prev = iconButton(bar, theme::Icon::Up, QStringLiteral("Previous file (Alt+↑)"));
    auto *next = iconButton(bar, theme::Icon::Down, QStringLiteral("Next file (Alt+↓)"));
    auto *close = iconButton(bar, theme::Icon::Close, QStringLiteral("Back to graph (Esc)"));
    connect(prev, &QToolButton::clicked, this, [this] { emit stepFile(-1); });
    connect(next, &QToolButton::clicked, this, [this] { emit stepFile(1); });
    connect(close, &QToolButton::clicked, this, &DiffView::closeRequested);
    hl->addWidget(prev);
    hl->addWidget(next);
    hl->addSpacing(4);
    hl->addWidget(close);

    auto emitOpts = [this] {
        m_full = m_fullBtn->isChecked();
        m_area->setSplit(m_splitBtn->isChecked());
        m_area->setWrap(m_wrapBtn->isChecked());
        m_wrapBtn->setEnabled(!m_splitBtn->isChecked());
        emit optionsChanged(m_full, m_area->split(), m_area->wrap());
    };
    for (auto *b : {m_hunks, m_fullBtn, m_unified, m_splitBtn, m_wrapBtn}) connect(b, &QToolButton::clicked, this, emitOpts);

    connect(m_area = new DiffArea(this), &DiffArea::blameClicked, this, &DiffView::jumpTo);
    auto *vl = new QVBoxLayout(this);
    vl->setContentsMargins(0, 0, 0, 0);
    vl->setSpacing(0);
    vl->addWidget(bar);
    auto *line = new QWidget(this);
    line->setFixedHeight(theme::z(1));
    theme::followStyle(line, [] { return QStringLiteral("background:%1").arg(theme::border.name()); });
    vl->addWidget(line);
    vl->addWidget(m_area, 1);
    setOptions(false, false, false);
    connect(theme::Zoom::instance(), &theme::Zoom::changed, this, &DiffView::fitToolbar);
}

void DiffView::resizeEvent(QResizeEvent *e) {
    QWidget::resizeEvent(e);
    fitToolbar();
}

void DiffView::fitToolbar() {
    // what the bar needs with every option button showing, the path at its minimum
    int need = theme::z(250) + theme::z(16) + 34; // back, status, stats, ↑ ↓ ×, margins
    for (QToolButton *b : {m_hunks, m_fullBtn, m_unified, m_splitBtn, m_wrapBtn}) need += b->minimumWidth() + theme::z(6);
    need += m_mode->isHidden() ? 0 : m_mode->sizeHint().width();
    const bool compact = width() < need;
    for (QToolButton *b : {m_hunks, m_fullBtn, m_unified, m_splitBtn}) b->setVisible(!compact && !m_blameMode); // a blame is the whole file, one column
    m_wrapBtn->setVisible(!compact);
    m_viewBtn->setVisible(compact);
}

void DiffView::setOptions(bool full, bool split, bool wrap) {
    m_full = full;
    m_fullBtn->setChecked(full);
    m_hunks->setChecked(!full);
    m_splitBtn->setChecked(split);
    m_unified->setChecked(!split);
    m_wrapBtn->setChecked(wrap);
    m_wrapBtn->setEnabled(!split);
    m_area->setSplit(split);
    m_area->setWrap(wrap);
}

void DiffView::setDoc(const DiffDoc *doc, bool loading) {
    m_area->setDoc(doc, loading);
    if (!doc) return;
    const DiffData &m = doc->meta;
    const QColor sc = theme::statusColor(m.status);
    m_status->setText(m.status);
    m_status->setStyleSheet(QStringLiteral("background: rgba(%1,%2,%3,46); color: %4; border-radius: 4px;")
            .arg(sc.red())
            .arg(sc.green())
            .arg(sc.blue())
            .arg(sc.name()));
    const int slash = m.path.lastIndexOf(QLatin1Char('/'));
    QString html = QStringLiteral("<span style='color:%3'>%1</span><b>%2</b>")
                       .arg(m.path.left(slash + 1).toHtmlEscaped(), m.path.mid(slash + 1).toHtmlEscaped(), theme::dim.name());
    if (!m.oldPath.isEmpty()) html += QStringLiteral("&nbsp;&nbsp;<span style='color:%2'>← %1</span>").arg(m.oldPath.toHtmlEscaped(), theme::faint.name());
    if (doc->all) {
        html = QStringLiteral("<b>All changes</b>&nbsp;&nbsp;<span style='color:%4'>%1 file%2%3</span>")
                   .arg(doc->files)
                   .arg(doc->files == 1 ? QString() : QStringLiteral("s"), m.truncated ? QStringLiteral(", some cut short") : QString(), theme::dim.name());
    }
    m_path->setText(html);
    const bool blame = m.blame;
    m_status->setVisible(!blame && !doc->all);
    for (QToolButton *b : {m_hunks, m_fullBtn, m_unified, m_splitBtn}) b->setEnabled(!blame); // also in the View menu
    m_wrapBtn->setEnabled(blame || !m_splitBtn->isChecked());
    if (blame != m_blameMode) {
        m_blameMode = blame;
        fitToolbar();
    }
    m_stats->setText(loading || blame ? QString()
                             : QStringLiteral("<span style='color:%3'>+%1</span>&nbsp;&nbsp;<span style='color:%4'>−%2</span>")
                                   .arg(doc->additions)
                                   .arg(doc->deletions)
                                   .arg(theme::green.name(), theme::red.name()));
}

void DiffView::setModeLabel(const QString &mode) {
    m_mode->setText(mode.toUpper());
    m_mode->setVisible(!mode.isEmpty());
    fitToolbar();
}
