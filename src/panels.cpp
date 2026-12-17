#include "panels.h"
#include <QContextMenuEvent>
#include "avatars.h"
#include "theme.h"

#include <QApplication>
#include <QClipboard>
#include <QDateTime>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMouseEvent>
#include <QMenu>
#include <QPainter>
#include <QPushButton>
#include <QScrollBar>
#include <QTimer>
#include <QToolTip>
#include <QVBoxLayout>

namespace {
inline int sideRowHeight() { return theme::lineHeight(13) + theme::zp(6); }
inline int sideHeaderHeight() { return theme::z(30); }
inline int fileRowHeight() { return theme::lineHeight(13) + theme::zp(6); }

void setBg(QWidget *w, const QColor &c) {
    w->setAutoFillBackground(true);
    QPalette p = w->palette();
    p.setColor(QPalette::Window, c);
    w->setPalette(p);
}

QLabel *label(QWidget *parent, int px, bool bold, const QColor &c) {
    auto *l = new QLabel(parent);
    l->setFont(theme::uiFont(px, bold));
    QPalette p = l->palette();
    p.setColor(QPalette::WindowText, c);
    l->setPalette(p);

    return l;
}
} // namespace

// ---------- AvatarWidget ----------

AvatarWidget::AvatarWidget(int size, QWidget *parent) : QWidget(parent) {
    setFixedSize(theme::z(size), theme::z(size));
    connect(AvatarCache::instance(), &AvatarCache::ready, this, qOverload<>(&QWidget::update));
}

void AvatarWidget::set(const QString &email, const QString &name, const QColor &ring) {
    m_email = email;
    m_name = name;
    m_ring = ring;
    update();
}

void AvatarWidget::paintEvent(QPaintEvent *) {
    if (m_email.isEmpty() && m_name.isEmpty()) return;
    QPainter p(this);
    AvatarCache::paint(&p, QRectF(rect()), m_email, m_name, m_ring, 2.0);
}

// ---------- SideList ----------

SideList::SideList(QWidget *parent) : QAbstractScrollArea(parent) {
    setFrameShape(QFrame::NoFrame);
    connect(theme::Zoom::instance(), &theme::Zoom::changed, this, &SideList::rebuild);
    viewport()->setMouseTracking(true);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
}

void SideList::setData(const Lists &lists, const GraphFilter &graph) {
    m_graphFilter = graph;
    m_lists = lists;
    rebuild();
}

void SideList::setFilter(const QString &f) {
    m_filter = f;
    rebuild();
}

void SideList::rebuild() {
    m_entries.clear();
    const QString f = m_filter.toLower();
    auto add = [&](const QString &key, const QString &label, const QVariantList &items, const QString &kindFilter) {
        std::vector<Entry> shown;
        int total = 0;
        for (const QVariant &v : items) {
            const QVariantMap m = v.toMap();
            if (!kindFilter.isEmpty() && m.value("kind").toString() != kindFilter) continue;
            ++total;
            const QString name = m.value("name").toString();
            if (!f.isEmpty() && !name.toLower().contains(f)) continue;
            Entry e = {};
            e.name = name;
            e.id = m.value("id").toString();
            e.kind = m.value("kind").toString();
            e.current = m.value("current").toBool();
            e.ref = m.value("ref").toString();
            e.hidden = !e.current && !e.ref.isEmpty() && !m_graphFilter.shows(e.ref); // HEAD's branch is always drawn
            e.solo = m_graphFilter.solo.contains(e.ref);
            e.ahead = m.value("ahead").toInt();
            e.behind = m.value("behind").toInt();
            e.index = m.value("index").toInt();
            e.missing = m.value("missing").toBool();
            e.url = m.value("url").toString();
            e.branch = m.value("branch").toString();
            shown.push_back(e);
        }
        if (total == 0) return;
        Entry h = {};
        h.header = true;
        h.key = key;
        h.label = label;
        h.count = int(shown.size());
        m_entries.push_back(h);
        if (m_collapsed.contains(key) && f.isEmpty()) return;
        m_entries.insert(m_entries.end(), shown.begin(), shown.end());
    };
    add(QStringLiteral("local"), QStringLiteral("LOCAL"), m_lists.branches, QStringLiteral("local"));
    add(QStringLiteral("remote"), QStringLiteral("REMOTE"), m_lists.branches, QStringLiteral("remote"));
    add(QStringLiteral("worktree"), QStringLiteral("WORKTREES"), m_lists.worktrees, QString());
    add(QStringLiteral("pull"), QStringLiteral("PULL REQUESTS"), m_lists.pulls, QString());
    add(QStringLiteral("tag"), QStringLiteral("TAGS"), m_lists.tags, QString());
    add(QStringLiteral("stash"), QStringLiteral("STASHES"), m_lists.stashes, QString());
    int h = 0;
    for (const auto &e : m_entries) h += e.header ? sideHeaderHeight() : sideRowHeight();
    verticalScrollBar()->setPageStep(viewport()->height());
    verticalScrollBar()->setRange(0, std::max(0, h - viewport()->height()));
    viewport()->update();
}

void SideList::resizeEvent(QResizeEvent *e) {
    QAbstractScrollArea::resizeEvent(e);
    rebuild();
}

int SideList::rowAt(int y) const {
    y += verticalScrollBar()->value();
    int top = 0;
    for (int i = 0; i < int(m_entries.size()); ++i) {
        const int h = m_entries[i].header ? sideHeaderHeight() : sideRowHeight();
        if (y >= top && y < top + h) return i;
        top += h;
    }
    return -1;
}

void SideList::paintEvent(QPaintEvent *) {
    QPainter p(viewport());
    const int w = viewport()->width();
    p.fillRect(viewport()->rect(), theme::sidebar);
    int y = -verticalScrollBar()->value();
    for (int i = 0; i < int(m_entries.size()); ++i) {
        const Entry &e = m_entries[i];
        const int h = e.header ? sideHeaderHeight() : sideRowHeight();
        if (y + h < 0) {
            y += h;
            continue;
        }
        if (y > viewport()->height()) break;
        if (e.header) {
            QFont f = theme::uiFont(11, true);
            f.setLetterSpacing(QFont::AbsoluteSpacing, 0.6);
            p.setFont(f);
            p.setPen(theme::faint);
            const bool collapsed = m_collapsed.contains(e.key) && m_filter.isEmpty();
            p.drawText(QRect(12, y, w - 24, h), Qt::AlignVCenter, (collapsed ? QStringLiteral("▸  ") : QStringLiteral("▾  ")) + e.label);
            p.drawText(QRect(12, y, w - 26, h), Qt::AlignVCenter | Qt::AlignRight, QString::number(e.count));
        } else {
            if (e.current)
                p.fillRect(0, y, w, h, theme::selection);
            else if (i == m_hover)
                p.fillRect(0, y, w, h, theme::hover);
            const theme::Icon icon = e.kind == QLatin1String("local")    ? theme::Icon::Laptop
                                     : e.kind == QLatin1String("remote") ? theme::Icon::Cloud
                                     : e.kind == QLatin1String("tag")    ? theme::Icon::Tag
                                     : e.kind == QLatin1String("worktree") ? theme::Icon::Branch
                                     : e.kind == QLatin1String("pull")     ? theme::Icon::Branch
                                                                         : theme::Icon::Stash;
            const qreal rowAlpha = e.hidden || e.missing ? 0.4 : 1.0; // left out of the graph, or a worktree that is gone
            p.setOpacity(0.7 * rowAlpha);
            theme::paintIcon(&p, icon, QRectF(16, y + (h - 14) / 2.0, 14, 14), theme::text);
            p.setOpacity(rowAlpha);
            const int bw = paintBadges(p, e, y, h);
            const QFont f = theme::uiFont(13, e.current);
            p.setFont(f);
            p.setPen(e.current ? QColor(Qt::white) : theme::text);
            const int avail = w - 38 - 12 - bw;
            p.drawText(QRect(38, y, avail, h), Qt::AlignVCenter, QFontMetrics(f).elidedText(e.name, e.kind == QLatin1String("pull") ? Qt::ElideRight : Qt::ElideMiddle, avail));
            p.setOpacity(1);
        }
        y += h;
    }
}

// Right-aligned on a branch row: "solo", commits ahead, commits behind. Returns their width.
int SideList::paintBadges(QPainter &p, const Entry &e, int y, int h) const {
    int bw = 0;
    const int w = viewport()->width();
    p.setFont(theme::uiFont(11));
    if (e.solo) {
        p.setPen(theme::accent);
        bw += QFontMetrics(p.font()).horizontalAdvance(QStringLiteral("solo")) + 6;
        p.drawText(QRect(w - 12 - bw, y, bw, h), Qt::AlignVCenter | Qt::AlignLeft, QStringLiteral("solo"));
    }
    if (e.ahead) {
        const QString t = QStringLiteral("↑%1").arg(e.ahead);
        p.setPen(theme::green);
        bw += QFontMetrics(p.font()).horizontalAdvance(t) + 4;
        p.drawText(QRect(w - 12 - bw, y, bw, h), Qt::AlignVCenter | Qt::AlignLeft, t);
    }
    if (e.behind) {
        const QString t = QStringLiteral("↓%1").arg(e.behind);
        p.setPen(theme::yellow);
        const int tw = QFontMetrics(p.font()).horizontalAdvance(t) + 4;
        bw += tw;
        p.drawText(QRect(w - 12 - bw, y, tw, h), Qt::AlignVCenter | Qt::AlignLeft, t);
    }

    return bw;
}

QVariantMap SideList::Entry::map() const {
    return {{"kind", kind}, {"name", name}, {"id", id}, {"index", index}, {"current", current}, {"hidden", hidden}, {"solo", solo}, {"ref", ref}, {"missing", missing}, {"url", url}, {"branch", branch}};
}

void SideList::contextMenuEvent(QContextMenuEvent *ev) {
    const int i = rowAt(ev->pos().y());
    if (i < 0 || m_entries[i].header) return;
    emit jumpTo(m_entries[i].id);
    emit menuRequested(m_entries[i].map(), ev->globalPos());
}

void SideList::mouseDoubleClickEvent(QMouseEvent *ev) {
    const int i = rowAt(int(ev->position().y()));
    if (i < 0 || m_entries[i].header || ev->button() != Qt::LeftButton) return;
    emit activated(m_entries[i].map());
}

void SideList::mousePressEvent(QMouseEvent *ev) {
    if (ev->button() != Qt::LeftButton) return;
    const int i = rowAt(int(ev->position().y()));
    if (i < 0) return;
    const Entry &e = m_entries[i];
    if (e.header) {
        if (m_collapsed.contains(e.key))
            m_collapsed.remove(e.key);
        else
            m_collapsed.insert(e.key);
        rebuild();
    } else
        emit jumpTo(e.id);
}

void SideList::mouseMoveEvent(QMouseEvent *ev) {
    const int i = rowAt(int(ev->position().y()));
    if (i != m_hover) {
        m_hover = i;
        viewport()->setCursor(i >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
        viewport()->update();
    }
}

void SideList::leaveEvent(QEvent *) {
    m_hover = -1;
    viewport()->update();
}

Sidebar::Sidebar(QWidget *parent) : QWidget(parent) {
    setBg(this, theme::sidebar);
    auto *l = new QVBoxLayout(this);
    l->setContentsMargins(0, 10, 0, 0);
    l->setSpacing(8);
    m_filter = new QLineEdit(this);
    m_filter->setPlaceholderText(QStringLiteral("Filter branches"));
    m_filter->setClearButtonEnabled(true);
    auto *wrap = new QHBoxLayout;
    wrap->setContentsMargins(10, 0, 10, 0);
    wrap->addWidget(m_filter);
    l->addLayout(wrap);
    m_note = new QLabel(this);
    m_note->setFont(theme::uiFont(11));
    m_note->setContentsMargins(theme::z(14), 0, theme::z(10), 0);
    m_note->setStyleSheet(QStringLiteral("color:%1").arg(theme::dim.name()));
    m_note->hide();
    connect(m_note, &QLabel::linkActivated, this, &Sidebar::showAllBranches);
    l->addWidget(m_note);
    m_list = new SideList(this);
    l->addWidget(m_list, 1);
    connect(m_filter, &QLineEdit::textChanged, m_list, &SideList::setFilter);
}

void Sidebar::setGraphNote(const QString &note) {
    m_note->setText(note + QStringLiteral(" · <a href='all' style='color:%1;text-decoration:none'>show all</a>").arg(theme::accent.name()));
    m_note->setVisible(!note.isEmpty());
}

// ---------- FileList ----------

FileList::FileList(QWidget *parent) : QWidget(parent) {
    connect(theme::Zoom::instance(), &theme::Zoom::changed, this, [this] { setFiles(m_files); });
    setMouseTracking(true);
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
}

void FileList::setFiles(const QVariantList &files) {
    m_files = files;
    m_hover = -1;
    setFixedHeight(int(m_files.size()) * fileRowHeight() + theme::zp(20));
    update();
}

void FileList::setOpenPath(const QString &p) {
    m_open = p;
    update();
}

void FileList::setAction(const QString &glyph, const QString &tip) {
    m_action = glyph;
    m_actionTip = tip;
    update();
}

QRect FileList::actionRect(int row) const {
    return QRect(width() - theme::z(38), row * fileRowHeight() + 3, theme::z(24), fileRowHeight() - 6);
}

QSize FileList::sizeHint() const { return QSize(theme::z(200), int(m_files.size()) * fileRowHeight() + theme::zp(20)); }

void FileList::paintEvent(QPaintEvent *ev) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const int w = width();
    const int first = std::max(0, ev->rect().top() / fileRowHeight());
    const int last = std::min(int(m_files.size()) - 1, ev->rect().bottom() / fileRowHeight());
    const QFont nameF = theme::uiFont(13), mono = theme::monoFont(12), badgeF = theme::uiFont(11, true);
    for (int i = first; i <= last; ++i) {
        const QVariantMap f = m_files[i].toMap();
        const int y = i * fileRowHeight();
        if (f.value("path").toString() == m_open)
            p.fillRect(0, y, w, fileRowHeight(), theme::selection);
        else if (i == m_hover)
            p.fillRect(0, y, w, fileRowHeight(), theme::hover);
        const QString st = f.value("status").toString();
        QColor sc = theme::statusColor(st);
        QColor sbg = sc;
        sbg.setAlphaF(0.18);
        const int bs = std::min(theme::z(18), fileRowHeight() - 4);
        const QRectF badge(theme::z(14), y + (fileRowHeight() - bs) / 2.0, bs, bs);
        p.setPen(Qt::NoPen);
        p.setBrush(sbg);
        p.drawRoundedRect(badge, 4, 4);
        p.setPen(sc);
        p.setFont(badgeF);
        p.drawText(badge, Qt::AlignCenter, st);

        // stats on the right (leaving room for the action button)
        int sx = m_action.isEmpty() ? w - theme::z(16) : actionRect(i).left() - theme::z(8);
        if (!m_action.isEmpty() && i == m_hover) {
            const QRect ar = actionRect(i);
            p.setPen(Qt::NoPen);
            p.setBrush(theme::field);
            p.drawRoundedRect(ar, 5, 5);
            p.setPen(m_action == QLatin1String("+") ? theme::green : theme::red);
            p.setFont(theme::uiFont(15, true));
            p.drawText(ar, Qt::AlignCenter, m_action);
        }
        p.setFont(mono);
        auto stat = [&](const QString &t, const QColor &c) {
            const int tw = QFontMetrics(mono).horizontalAdvance(t);
            sx -= tw;
            p.setPen(c);
            p.drawText(QRect(sx, y, tw, fileRowHeight()), Qt::AlignVCenter, t);
            sx -= 6;
        };
        if (f.value("del").toInt() > 0) stat(QStringLiteral("−%1").arg(f.value("del").toInt()), theme::red);
        if (f.value("add").toInt() > 0) stat(QStringLiteral("+%1").arg(f.value("add").toInt()), theme::green);
        if (f.value("binary").toBool()) stat(QStringLiteral("bin"), theme::faint);

        // dir (dim) + file, eliding the directory first
        const QFontMetrics fm(nameF);
        const int avail = sx - 40 - 4;
        const QString file = f.value("file").toString();
        QString dir = f.value("dir").toString();
        const int fileW = fm.horizontalAdvance(file);
        p.setFont(nameF);
        int x = 40;
        if (fileW < avail) {
            dir = fm.elidedText(dir, Qt::ElideLeft, avail - fileW);
            p.setPen(QColor(0x7c, 0x83, 0x90));
            p.drawText(QRect(x, y, avail, fileRowHeight()), Qt::AlignVCenter, dir);
            x += fm.horizontalAdvance(dir);
        }
        p.setPen(theme::text);
        p.drawText(QRect(x, y, avail - (x - 40), fileRowHeight()), Qt::AlignVCenter, fm.elidedText(file, Qt::ElideLeft, avail - (x - 40)));
    }
}

void FileList::mousePressEvent(QMouseEvent *e) {
    const int i = int(e->position().y()) / fileRowHeight();
    if (i < 0 || i >= m_files.size()) return;
    if (!m_action.isEmpty() && actionRect(i).contains(e->position().toPoint()))
        emit actionClicked(m_files[i].toMap());
    else
        emit fileClicked(m_files[i].toMap());
}

void FileList::contextMenuEvent(QContextMenuEvent *e) {
    const int i = e->pos().y() / fileRowHeight();
    if (i >= 0 && i < m_files.size()) emit menuRequested(m_files[i].toMap(), e->globalPos());
}

void FileList::mouseDoubleClickEvent(QMouseEvent *e) {
    const int i = int(e->position().y()) / fileRowHeight();
    if (!m_action.isEmpty() && i >= 0 && i < m_files.size() && !actionRect(i).contains(e->position().toPoint()))
        emit actionClicked(m_files[i].toMap());
}

bool FileList::event(QEvent *e) {
    if (e->type() == QEvent::ToolTip && !m_action.isEmpty()) {
        auto *he = static_cast<QHelpEvent *>(e);
        const int i = he->pos().y() / fileRowHeight();
        if (i >= 0 && i < m_files.size() && actionRect(i).contains(he->pos()))
            QToolTip::showText(he->globalPos(), m_actionTip, this);
        else
            QToolTip::hideText();
        return true;
    }
    return QWidget::event(e);
}

void FileList::mouseMoveEvent(QMouseEvent *e) {
    int i = int(e->position().y()) / fileRowHeight();
    if (i >= m_files.size()) i = -1;
    if (i != m_hover) {
        m_hover = i;
        setCursor(i >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
        update();
    }
}

void FileList::leaveEvent(QEvent *) {
    m_hover = -1;
    update();
}

// ---------- DetailsPanel ----------

// The commit's short SHA: a click copies it as shown, the right-click menu the full one.
QPushButton *DetailsPanel::shaChip(QWidget *parent) {
    m_sha = new QPushButton(parent);
    m_sha->setProperty("chip", true);
    m_sha->setToolTip(QStringLiteral("Copy this short SHA · right-click for the full one"));
    m_sha->setFont(theme::monoFont(12));
    m_sha->setCursor(Qt::PointingHandCursor);
    auto copy = [this](const QString &text) {
        QApplication::clipboard()->setText(text);
        m_sha->setText(QStringLiteral("copied ✓"));
        QTimer::singleShot(1200, this, [this] { m_sha->setText(shortId(m_id)); });
    };
    connect(m_sha, &QPushButton::clicked, this, [this, copy] { copy(shortId(m_id)); }); // what it shows
    m_sha->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_sha, &QWidget::customContextMenuRequested, this, [this, copy](const QPoint &pos) {
        QMenu menu;
        menu.addAction(QStringLiteral("Copy full SHA"), this, [this, copy] { copy(m_id); });
        menu.exec(m_sha->mapToGlobal(pos));
    });

    return m_sha;
}

DetailsPanel::DetailsPanel(QWidget *parent) : QScrollArea(parent) {
    setWidgetResizable(true);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_content = new QWidget;
    setBg(m_content, theme::panel);
    setBg(viewport(), theme::panel);
    auto *v = new QVBoxLayout(m_content);
    v->setContentsMargins(16, 14, 16, 0);
    v->setSpacing(8);

    m_placeholder = label(m_content, 13, false, theme::faint);
    m_placeholder->setText(QStringLiteral("Select a commit"));
    m_placeholder->setAlignment(Qt::AlignCenter);
    v->addWidget(m_placeholder);

    // the message, with its edit button beside the title (a long body must not push it out of
    // sight); double-clicking the message edits it too
    m_summary = label(m_content, 16, true, theme::text);
    m_summary->setWordWrap(true);
    m_summary->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_edit = new QPushButton(QStringLiteral("✎ Edit"), m_content);
    m_edit->setProperty("chip", true);
    m_edit->setCursor(Qt::PointingHandCursor);
    m_edit->setToolTip(QStringLiteral("Edit the commit message (or double-click it)"));
    connect(m_edit, &QPushButton::clicked, this, &DetailsPanel::editMessage);
    auto *sr = new QHBoxLayout;
    sr->setSpacing(10);
    sr->addWidget(m_summary, 1);
    sr->addWidget(m_edit, 0, Qt::AlignTop);
    v->addLayout(sr);
    m_body = label(m_content, 13, false, theme::dim);
    m_body->setWordWrap(true);
    m_body->setTextInteractionFlags(Qt::TextSelectableByMouse);
    v->addWidget(m_body);
    m_more = label(m_content, 12, false, theme::accent);
    m_more->setCursor(Qt::PointingHandCursor);
    v->addWidget(m_more);
    for (QLabel *l : {m_summary, m_body, m_more}) l->installEventFilter(this);

    m_authorRow = new QWidget(m_content);
    auto *ar = new QHBoxLayout(m_authorRow);
    ar->setContentsMargins(0, 6, 0, 0);
    ar->setSpacing(10);
    m_avatar = new AvatarWidget(36, m_authorRow);
    ar->addWidget(m_avatar);
    auto *names = new QVBoxLayout;
    names->setSpacing(2);
    m_author = label(m_authorRow, 13, true, theme::text);
    m_when = label(m_authorRow, 12, false, theme::dim);
    names->addWidget(m_author);
    names->addWidget(m_when);
    ar->addLayout(names, 1);
    ar->addWidget(shaChip(m_authorRow));
    v->addWidget(m_authorRow);

    m_committer = label(m_content, 12, false, theme::faint);
    v->addWidget(m_committer);

    m_parentsRow = new QWidget(m_content);
    m_parentsLayout = new QHBoxLayout(m_parentsRow);
    m_parentsLayout->setContentsMargins(0, 0, 0, 0);
    m_parentsLayout->setSpacing(6);
    m_height = label(m_parentsRow, 11, false, theme::faint);
    v->addWidget(m_parentsRow);

    v->addSpacing(8);
    auto *sep = new QWidget(m_content);
    sep->setFixedHeight(theme::z(1));
    setBg(sep, theme::border);
    v->addWidget(sep);
    v->addLayout(filesHeading());

    m_files = new FileList(m_content);
    v->addWidget(m_files);
    v->addStretch(1);
    connect(m_files, &FileList::fileClicked, this, &DetailsPanel::openFile);
    connect(m_files, &FileList::menuRequested, this, &DetailsPanel::fileMenu);

    setWidget(m_content);
    setDetails({}, 0, 0);
}

void DetailsPanel::setHeight(const QString &id, int height) {
    m_heightCached = {id, height};
    if (id != m_id)
        return;

    m_height->setText(QStringLiteral("height %1").arg(height));
    m_height->setToolTip(QStringLiteral("%1 commits from the root, this one included (git rev-list --count)").arg(height));
    m_parentsRow->show(); // a root commit has no parents, only its height
}

// A long body is cut to its first lines with "Show all", so the author and the
// changed files stay in view.
void DetailsPanel::showBody() {
    constexpr int bodyLinesShown = 8;
    const QStringList lines = m_fullBody.split(QLatin1Char('\n'));
    const bool cut = !m_bodyOpen && (lines.size() > bodyLinesShown || m_fullBody.size() > 700);
    QString shown = cut ? lines.mid(0, bodyLinesShown).join(QLatin1Char('\n')).left(700).trimmed() + QStringLiteral(" …") : m_fullBody;
    m_body->setText(shown);
    m_body->setVisible(!m_fullBody.isEmpty());
    m_more->setText(cut ? QStringLiteral("Show all ▾") : QStringLiteral("Show less ▴"));
    m_more->setVisible(cut || m_bodyOpen);
}

// "N files changed", "View all" (every file in one view), and the line counts.
QHBoxLayout *DetailsPanel::filesHeading() {
    auto *fh = new QHBoxLayout;
    m_filesHead = label(m_content, 12, true, theme::dim);
    m_stats = label(m_content, 12, false, theme::dim);
    m_stats->setTextFormat(Qt::RichText);
    m_viewAll = label(m_content, 12, false, theme::accent);
    m_viewAll->setText(QStringLiteral("View all"));
    m_viewAll->setCursor(Qt::PointingHandCursor);
    m_viewAll->setToolTip(QStringLiteral("Every file's changes in one view, one after another"));
    m_viewAll->installEventFilter(this);
    fh->addWidget(m_filesHead);
    fh->addSpacing(theme::z(10));
    fh->addWidget(m_viewAll);
    fh->addStretch();
    fh->addWidget(m_stats);

    return fh;
}

bool DetailsPanel::eventFilter(QObject *o, QEvent *e) {
    if (o == m_more && e->type() == QEvent::MouseButtonPress) {
        m_bodyOpen = !m_bodyOpen;
        showBody();
        return true;
    }
    if (o == m_viewAll && e->type() == QEvent::MouseButtonPress) {
        emit openFile({{"all", true}});
        return true;
    }
    if ((o == m_summary || o == m_body) && e->type() == QEvent::MouseButtonDblClick && m_edit->isVisible()) {
        emit editMessage();
        return true;
    }
    return QScrollArea::eventFilter(o, e);
}

void DetailsPanel::setDetails(const QVariantMap &d, int laneColor, int rewordState) {
    const bool has = d.contains("id") && !d.contains("error");
    m_id = d.value("id").toString();
    m_placeholder->setVisible(!has);
    for (QWidget *w : std::initializer_list<QWidget *>{m_summary, m_body, m_filesHead, m_stats, m_files}) w->setVisible(has);
    if (!has) m_viewAll->hide();
    m_more->setVisible(false);
    const bool wip = d.value("wip").toBool();
    m_authorRow->setVisible(has && !wip);
    m_edit->setVisible(has && rewordState > 0);
    if (!has) {
        m_committer->hide();
        m_parentsRow->hide();
        if (d.contains("error")) m_placeholder->setText(d.value("error").toString());
        return;
    }
    if (d.value("compare").toBool()) return showCompare(d);
    m_summary->setText(d.value("summary").toString());
    m_fullBody = d.value("body").toString();
    m_bodyOpen = false;
    showBody();
    m_avatar->set(d.value("email").toString(), d.value("author").toString(), theme::lane(laneColor));
    m_author->setText(d.value("author").toString());
    const QString fmt = QStringLiteral("ddd d MMM yyyy, HH:mm");
    m_when->setText(QStringLiteral("authored ") + QLocale().toString(QDateTime::fromMSecsSinceEpoch(d.value("time").toLongLong()), fmt));
    m_sha->setText(shortId(m_id));
    const QString committer = d.value("committer").toString();
    m_committer->setVisible(!wip && !committer.isEmpty() && committer != d.value("author").toString());
    m_committer->setText(QStringLiteral("committed by %1 · %2")
            .arg(committer, QLocale().toString(QDateTime::fromMSecsSinceEpoch(d.value("ctime").toLongLong()), fmt)));

    // parents
    while (QLayoutItem *it = m_parentsLayout->takeAt(0)) {
        if (it->widget() != m_height) delete it->widget();
        delete it;
    }
    const QStringList parents = d.value("parents").toStringList();
    m_parentsRow->setVisible(!parents.isEmpty());
    if (!parents.isEmpty()) {
        auto *pl = label(m_parentsRow, 12, false, theme::faint);
        pl->setText(parents.size() > 1 ? QStringLiteral("parents") : QStringLiteral("parent"));
        m_parentsLayout->addWidget(pl);
    }

    for (const QString &pid : parents) {
        auto *b = new QPushButton(shortId(pid), m_parentsRow);
        b->setProperty("chip", true);
        b->setFont(theme::monoFont(12));
        b->setCursor(Qt::PointingHandCursor);
        b->setToolTip(QStringLiteral("Go to parent"));
        connect(b, &QPushButton::clicked, this, [this, pid] { emit jumpTo(pid); });
        m_parentsLayout->addWidget(b);
    }
    m_parentsLayout->addStretch();
    m_parentsLayout->addWidget(m_height);
    m_height->clear();
    if (m_heightCached.first == m_id) setHeight(m_id, m_heightCached.second);

    showFiles(d, QStringLiteral("changed"), QStringLiteral("changed"));
}

// Two commits Ctrl+clicked: what lies between them instead of one commit's
// author and parents.
void DetailsPanel::showCompare(const QVariantMap &d) {
    m_authorRow->hide();
    m_committer->hide();
    m_parentsRow->hide();
    m_edit->hide();
    const QString from = d.value("from").toString(), to = d.value("to").toString();
    const bool wip = to == QLatin1String("WIP");
    if (d.value("range").toBool())
        return showRange(d);

    m_summary->setText(wip ? QStringLiteral("Comparing with the working tree") : QStringLiteral("Comparing two commits"));
    QString body = QStringLiteral("from  %1  %2\nto      %3  %4").arg(shortId(from), d.value("fromSummary").toString(),
        wip ? QStringLiteral("········") : shortId(to), d.value("toSummary").toString());
    if (d.contains("toOnly")) {
        const int toOnly = d.value("toOnly").toInt(), fromOnly = d.value("fromOnly").toInt();
        auto commits = [](int n) { return n == 1 ? QStringLiteral("1 commit") : QStringLiteral("%1 commits").arg(n); };
        body += QStringLiteral("\n\n%1 has %2 that %3 doesn't").arg(shortId(to), commits(toOnly), shortId(from));
        if (fromOnly) body += QStringLiteral(", and %1 has %2 of its own").arg(shortId(from), commits(fromOnly));
        body += QLatin1Char('.');
    }
    body += QStringLiteral("\n\nCtrl+click another commit to compare with it instead, click one to leave.");
    m_fullBody = body;
    m_bodyOpen = true;
    showBody();
    m_more->hide();
    showFiles(d, QStringLiteral("differs"), QStringLiteral("differ"));
}

// Several selected commits shown together (the menu's "Show their changes together"),
// a run of them or some picked with Ctrl+click.
void DetailsPanel::showRange(const QVariantMap &d) {
    const QString from = d.value("from").toString(), to = d.value("to").toString();
    const int n = d.value("count").toInt();
    m_summary->setText(n > 0 ? QStringLiteral("%1 commit%2 together").arg(n).arg(n == 1 ? QString() : QStringLiteral("s")) : QStringLiteral("Changes together"));
    QString what = n > 0 || to == QLatin1String("WIP") ? QStringLiteral("All their changes as one diff.")
                                                      : QStringLiteral("Not one line of history: the diff runs from before the older to the newer.");
    if (d.value("picked").toBool())
        what = QStringLiteral("Their own changes put together as one diff; commits not selected are left out.");

    m_fullBody = QStringLiteral("oldest  %1  %2\nnewest  %3  %4\n\n%5 Click another commit to leave.")
                     .arg(shortId(from), d.value("fromSummary").toString(), to == QLatin1String("WIP") ? QStringLiteral("········") : shortId(to), d.value("toSummary").toString(), what);
    m_bodyOpen = true;
    showBody();
    m_more->hide();
    showFiles(d, QStringLiteral("changed"), QStringLiteral("changed"));
}

void DetailsPanel::showFiles(const QVariantMap &d, const QString &one, const QString &many) {
    const QVariantList files = d.value("files").toList();
    m_filesHead->setText(files.size() == 1 ? QStringLiteral("1 file ") + one : QStringLiteral("%1 files %2").arg(files.size()).arg(many));
    m_viewAll->setVisible(files.size() > 1);
    m_stats->setText(QStringLiteral("<span style='color:#4cc26b'>+%1</span>&nbsp;&nbsp;<span style='color:#e5534b'>−%2</span>")
            .arg(d.value("add").toInt())
            .arg(d.value("del").toInt()));
    m_files->setFiles(files);
    verticalScrollBar()->setValue(0);
}
