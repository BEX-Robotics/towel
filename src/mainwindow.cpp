#include "mainwindow.h"
#include "commitmodel.h"
#include "commitpanel.h"
#include "commitview.h"
#include "conflictview.h"
#include "diffview.h"
#include "gitload.h"
#include "msgstyle.h"
#include "palette.h"
#include "panels.h"
#include "rebaseview.h"
#include "repotabs.h"
#include "repo.h"
#include "startrepo.h"
#include "theme.h"

#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QCursor>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QInputDialog>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSettings>
#include <QShortcut>
#include <QStandardPaths>
#include <QSplitter>
#include <QStackedWidget>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <cmath>
#include <QToolTip>
#include <QWheelEvent>
#include <QtConcurrentRun>

namespace {

void setBg(QWidget *w, const QColor &c) { theme::followColor(w, c, QPalette::Window); } // and again after a change of look

// The "look" setting: "light", "dark", or empty for the desktop's.
void setLook(const QString &look) {
    QSettings().setValue("look", look);
    theme::followLook();
}

// The app logo, painted (no SVG plugin needed).
class Logo : public QWidget {
public:
    explicit Logo(int size, QWidget *parent = 0) : QWidget(parent) { setFixedSize(theme::z(size), theme::z(size)); }
    static void draw(QPainter &p, const QRectF &r) {
        p.save();
        p.setRenderHint(QPainter::Antialiasing);
        p.translate(r.topLeft());
        p.scale(r.width() / 64.0, r.height() / 64.0);
        const QColor a(0x5a, 0xa9, 0xe6), b(0xe0, 0x71, 0x9c);
        QPen pen(a, 5, Qt::SolidLine, Qt::RoundCap);
        p.setPen(pen);
        p.drawLine(QPointF(22, 12), QPointF(22, 52));
        pen.setColor(b);
        p.setPen(pen);
        QPainterPath path(QPointF(22, 42));
        path.cubicTo(22, 32, 42, 34, 42, 24);
        path.lineTo(42, 18);
        p.drawPath(path);
        p.setPen(Qt::NoPen);
        p.setBrush(a);
        p.drawEllipse(QPointF(22, 52), 7, 7);
        p.drawEllipse(QPointF(22, 12), 7, 7);
        p.setBrush(b);
        p.drawEllipse(QPointF(42, 18), 7, 7);
        p.restore();
    }

    // The whole app icon, as icons/towel.svg draws it: a towel on a rail with the graph
    // woven in. The window manager shows this one (Alt+Tab); the taskbar shows the file.
    static void drawAppIcon(QPainter &p, const QRectF &r) {
        p.save();
        p.setRenderHint(QPainter::Antialiasing);
        p.translate(r.topLeft());
        p.scale(r.width() / 64.0, r.height() / 64.0);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0x1b, 0x1d, 0x23)); // dark in either look, as the file is
        p.drawRoundedRect(QRectF(0, 0, 64, 64), 14, 14);
        p.setBrush(QColor(0x8a, 0x8f, 0x9c));
        p.drawRoundedRect(QRectF(8, 9, 48, 5), 2.5, 2.5);
        QPainterPath towel(QPointF(14, 11.5));
        towel.lineTo(50, 11.5);
        towel.lineTo(50, 53);
        for (int x = 46; x >= 14; x -= 4)
            towel.lineTo(x, (x / 4) % 2 ? 51 : 53); // the zigzag hem: up at x = 46, 38, 30, 22, 14

        towel.closeSubpath();
        p.setBrush(QColor(0xec, 0xe6, 0xda));
        p.drawPath(towel);
        p.setBrush(QColor(0xd8, 0xcf, 0xbf));
        p.drawRect(QRectF(14, 44, 36, 2.5));
        drawGraph(p);
        p.restore();
    }

private:
    static void drawGraph(QPainter &p) {
        const QColor a(0x5a, 0xa9, 0xe6), b(0xe0, 0x71, 0x9c);
        QPen pen(a, 4, Qt::SolidLine, Qt::RoundCap);
        p.setBrush(Qt::NoBrush);
        p.setPen(pen);
        p.drawLine(QPointF(24, 18), QPointF(24, 46));
        pen.setColor(b);
        p.setPen(pen);
        QPainterPath path(QPointF(24, 39));
        path.cubicTo(24, 31, 40, 33, 40, 25);
        path.lineTo(40, 21);
        p.drawPath(path);
        p.setPen(Qt::NoPen);
        p.setBrush(a);
        p.drawEllipse(QPointF(24, 44), 5, 5);
        p.drawEllipse(QPointF(24, 18), 5, 5);
        p.setBrush(b);
        p.drawEllipse(QPointF(40, 20), 5, 5);
    }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        draw(p, rect());
    }
};

QPushButton *button(const QString &text, const QString &tip, QWidget *parent) {
    auto *b = new QPushButton(text, parent);
    b->setToolTip(tip);
    b->setCursor(Qt::PointingHandCursor);
    b->setFocusPolicy(Qt::NoFocus);

    return b;
}

QLabel *label(QWidget *parent, int px, bool bold, const QColor &c) {
    auto *l = new QLabel(parent);
    l->setFont(theme::uiFont(px, bold));
    theme::followColor(l, c, QPalette::WindowText);

    return l;
}

} // namespace

MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent), m_repo(Repo::instance()) {
    setWindowTitle(QStringLiteral("Towel"));
    QPixmap icon(128, 128);
    icon.fill(Qt::transparent);
    {
        QPainter p(&icon);
        Logo::drawAppIcon(p, QRectF(0, 0, 128, 128));
    }
    setWindowIcon(icon);

    auto *central = new QWidget(this);
    setBg(central, theme::bg);
    auto *v = new QVBoxLayout(central);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    v->addWidget(buildTopBar());

    m_split = new QSplitter(Qt::Horizontal, central);
    m_split->setHandleWidth(1);
    m_split->setChildrenCollapsible(false);
    m_sidebar = new Sidebar(m_split);
    m_sidebar->setMinimumWidth(theme::z(150));
    m_center = new QStackedWidget(m_split);
    m_center->setMinimumWidth(theme::z(400));
    m_commits = new CommitView(m_repo->commits(), m_center);
    m_diff = new DiffView(m_center);
    m_cloner = new Cloner(this);
    m_empty = new QWidget(m_center);
    setBg(m_empty, theme::bg);
    {
        auto *el = new QVBoxLayout(m_empty);
        el->addStretch();
        auto *logo = new Logo(80, m_empty);
        el->addWidget(logo, 0, Qt::AlignHCenter);
        auto *t = label(m_empty, 20, true, theme::text);
        t->setText(QStringLiteral("Don't panic."));
        el->addWidget(t, 0, Qt::AlignHCenter);
        m_emptyMsg = label(m_empty, 13, false, theme::dim);
        m_emptyMsg->setText(QStringLiteral("Reading history…"));
        el->addWidget(m_emptyMsg, 0, Qt::AlignHCenter);
        el->addLayout(buildStartButtons());
        el->addStretch();
    }
    connect(m_cloner, &Cloner::finished, this, &MainWindow::onCloned);
    m_center->addWidget(m_commits);
    m_center->addWidget(m_diff);
    m_center->addWidget(m_empty);
    m_rebase = new RebaseView(m_center);
    m_center->addWidget(m_rebase);
    m_palette = new CommandPalette(this, [this] { return paletteCommands(); });
    m_conflict = new ConflictView(m_center);
    m_center->addWidget(m_conflict);
    connect(m_conflict, &ConflictView::closeRequested, this, [this] { m_center->setCurrentWidget(m_commits); });
    connect(m_conflict, &ConflictView::resolved, this, [this](const QString &root, const QString &path) {
        if (root == m_repo->path()) m_repo->stage({path}); // git add marks it resolved; never in another repository
        if (m_center->currentWidget() == m_conflict && m_conflict->path() == path) m_center->setCurrentWidget(m_commits);
    });
    connect(m_rebase, &RebaseView::cancel, this, [this] {
        m_center->setCurrentWidget(m_commits);
        m_commits->setFocus();
    });
    connect(m_rebase, &RebaseView::run, this, [this](const QString &base, const QVariantList &items) {
        m_center->setCurrentWidget(m_commits);
        m_commits->setFocus();
        m_repo->rebase(base, items);
    });
    m_center->setCurrentWidget(m_empty);
    m_right = new QStackedWidget(m_split);
    m_right->setMinimumWidth(theme::z(260));
    m_details = new DetailsPanel(m_right);
    m_commitPanel = new CommitPanel(m_right);
    m_right->addWidget(m_details);
    m_right->addWidget(m_commitPanel);
    m_split->addWidget(m_sidebar);
    m_split->addWidget(m_center);
    m_split->addWidget(m_right);
    m_split->setStretchFactor(1, 1);
    m_split->setSizes({230, 900, 420});
    v->addWidget(m_split, 1);
    v->addWidget(buildStatusStrip());
    setCentralWidget(central);

    // settings
    QSettings s;
    if (s.contains("splitter")) m_split->restoreState(s.value("splitter").toByteArray());
    if (s.contains("geometry"))
        restoreGeometry(s.value("geometry").toByteArray());
    else
        resize(1560, 960);
    m_full = s.value("diffFull", false).toBool();
    m_splitDiff = s.value("diffSplit", false).toBool();
    m_wrap = s.value("diffWrap", false).toBool();
    m_diff->setOptions(m_full, m_splitDiff, m_wrap);

    // wiring
    connect(m_repo, &Repo::loadedChanged, this, &MainWindow::onLoaded);
    connect(m_repo, &Repo::loadingChanged, this, [this] {
        if (m_repo->loading() && !m_repo->isOpen()) m_emptyMsg->setText(QStringLiteral("Reading history…"));
    });
    connect(m_repo, &Repo::errorChanged, this, &MainWindow::onRepoError);
    connect(m_repo, &Repo::detailsChanged, this, [this] {
        const QVariantMap d = m_repo->details();
        const int row = m_repo->commits()->indexOf(d.value("id").toString());
        const CommitRow *r = m_repo->commits()->row(row);
        const int state = d.value("wip").toBool() || d.value("compare").toBool() ? 0 : m_repo->rewordState(d.value("id").toString());
        m_details->setDetails(d, r ? r->color : 0, state);
    });
    connect(m_repo, &Repo::heightReady, m_details, &DetailsPanel::setHeight);
    connect(m_repo, &Repo::diffChanged, this, [this] { m_diff->setDoc(&m_repo->diff(), m_repo->diffLoading()); });
    connect(m_repo, &Repo::diffLoadingChanged, this, [this] { m_diff->setDoc(&m_repo->diff(), m_repo->diffLoading()); });
    connect(m_repo, &Repo::opChanged, this, &MainWindow::updateOp);
    connect(theme::Look::instance(), &theme::Look::changed, this, &MainWindow::onLook);
    connect(m_diff->area(), &DiffArea::revertRequested, this, &MainWindow::revertChange);
    connect(m_repo, &Repo::errorChanged, this, [this] { // a reload that fails leaves no history to settle a push on
        if (m_pushSettling) m_commits->setPendingPush(-1);
        m_pushSettling = false;
    });
    connect(m_commits, &CommitView::menuRequested, this, &MainWindow::commitMenu);
    connect(m_commits, &CommitView::pushRequested, this, [this](int row) { pushUpTo(m_repo->commits()->idAt(row)); });
    connect(m_commitPanel, &CommitPanel::stashRequested, this, &MainWindow::stashChanges);
    connect(m_commitPanel, &CommitPanel::resolveConflict, this, [this](const QString &path) {
        closeDiff();
        m_conflict->open(m_repo->path(), path);
        m_center->setCurrentWidget(m_conflict);
    });
    connect(m_sidebar->list(), &SideList::menuRequested, this, &MainWindow::refMenu);
    connect(m_sidebar, &Sidebar::showAllBranches, m_repo, &Repo::clearGraphFilter);
    connect(m_repo, &Repo::pullsChanged, this, &MainWindow::updateSidebar);
    connect(m_sidebar->list(), &SideList::activated, this, [this](const QVariantMap &e) {
        const QString k = e.value("kind").toString();
        if (k == QLatin1String("local") || k == QLatin1String("remote")) checkout(e);
        if (k == QLatin1String("worktree") && !e.value("current").toBool() && !e.value("missing").toBool()) openRepo(e.value("id").toString());
        if (k == QLatin1String("pull")) QDesktopServices::openUrl(QUrl(e.value("url").toString()));
    });
    connect(m_repo, &Repo::undoChanged, this, &MainWindow::updateUndo);
    updateUndo();
    connect(m_repo, &Repo::restoreMessage, this, [this](const QString &msg) { m_commitPanel->setAmendInfo(msg, false); });
    connect(m_repo, &Repo::opFinished, this, [this](bool ok) {
        m_opLog->setVisible(!ok && !m_repo->opOutput().isEmpty());

        // only this op's own strip, long enough to read; a later op's stays
        if (ok) QTimer::singleShot(6000, this, [this, done = ++m_opSeq] {
            if (done == m_opSeq && !m_repo->opRunning() && !m_repo->opFailed() && !m_opLog->isVisible()) m_repo->dismissOp(); // output opened: stays
        });
    });

    m_detailsTimer = new QTimer(this);
    m_detailsTimer->setSingleShot(true);
    m_detailsTimer->setInterval(35);
    connect(m_detailsTimer, &QTimer::timeout, this, [this] { m_repo->loadDetails(m_selectedID); });
    connect(m_commits, &CommitView::compareRequested, this, [this](int row) { setCompare(m_repo->commits()->idAt(row)); });
    connect(m_commits, &CommitView::reorderRequested, this, [this](const QString &base, const QStringList &ids, const QString &tip) {
        // checked again after the conflict check and the question
        const auto refused = [this, tip] { return historyRewriteRefused(tip, QStringLiteral("Reorder"), true); };
        if (refused()) return;

        // a drop that replays cleanly is rebased at once; one that would stop
        // on a conflict asks first
        QtConcurrent::run([root = m_repo->path(), base, ids] { return gitload::firstConflict(root, base, ids); })
            .then(this, [this, base, ids, refused, root = m_repo->path()](const gitload::PickConflict &conflict) {
                if (m_repo->path() != root) return m_commits->endReorder();
                if (!conflict.paths.isEmpty() && !confirmConflictingReorder(conflict)) return m_commits->endReorder();
                if (refused()) return;
                QVariantList items;
                for (const QString &id : ids) items << QVariantMap{{"id", id}, {"action", "pick"}};
                m_repo->rebase(base, items, {}, [this](bool) { m_commits->endReorder(); });
            });
    });
    connect(m_commits, &CommitView::currentChanged, this, &MainWindow::onCurrentChanged);
    connect(m_commits, &CommitView::pickedChanged, this, [this] { // a commit Ctrl+clicked out, the current one staying
        if (m_together.isEmpty())
            return;

        m_together.clear();
        if (!m_openFile.isEmpty())
            closeDiff(); // it showed them together

        m_detailsTimer->start();
    });

    // commit panel
    connect(m_repo, &Repo::statusChanged, this, &MainWindow::onStatus);
    connect(m_commitPanel, &CommitPanel::openFile, this, [this](const QVariantMap &f, const QString &mode) { showFile(f, mode); });
    connect(m_commitPanel, &CommitPanel::stage, m_repo, &Repo::stage);
    connect(m_diff->area(), &DiffArea::applyHunk, this, [this](const QSet<int> &del, const QSet<int> &add) {
        if (m_openMode.isEmpty() || m_openFile.isEmpty()) return;
        QStringList paths{m_openFile.value("path").toString()};
        if (!m_openFile.value("oldPath").toString().isEmpty()) paths << m_openFile.value("oldPath").toString();
        m_repo->applyLines(paths, m_openMode == QLatin1String("staged"), del, add);
    });
    connect(m_commitPanel, &CommitPanel::unstage, m_repo, &Repo::unstage);
    connect(m_commitPanel, &CommitPanel::stageAll, m_repo, &Repo::stageAll);
    connect(m_commitPanel, &CommitPanel::unstageAll, m_repo, &Repo::unstageAll);
    connect(m_commitPanel, &CommitPanel::commit, this, [this](const QString &msg, bool amend) {
        closeDiff();
        m_repo->commit(msg, amend);
    });
    connect(m_repo, &Repo::committed, m_commitPanel, &CommitPanel::clearMessage);
    connect(m_commitPanel, &CommitPanel::amendToggled, this, [this](bool on) {
        if (on) m_commitPanel->setAmendInfo(m_repo->headMessage(), m_repo->rewordState(m_repo->headID()) == 2);
    });
    connect(m_sidebar->list(), &SideList::jumpTo, this, [this](const QString &id) {
        const int i = m_repo->commits()->indexOf(id);
        if (i >= 0) {
            closeDiff();
            m_commits->setCurrent(i);
            m_commits->setFocus();
        }
    });
    connect(m_details, &DetailsPanel::openFile, this, [this](const QVariantMap &f) { showFile(f); });
    connect(m_details, &DetailsPanel::fileMenu, this, [this](const QVariantMap &f, const QPoint &at) { fileMenu(f, at, shownTip()); });
    connect(m_commitPanel, &CommitPanel::fileMenu, this, [this](const QVariantMap &f, const QPoint &at) { fileMenu(f, at, QStringLiteral("WIP")); });
    connect(m_diff, &DiffView::jumpTo, this, &MainWindow::jumpTo);
    connect(m_details, &DetailsPanel::jumpTo, this, &MainWindow::jumpTo);
    connect(m_details, &DetailsPanel::editMessage, this, &MainWindow::editMessage);
    connect(m_diff, &DiffView::closeRequested, this, &MainWindow::closeDiff);
    connect(m_diff, &DiffView::stepFile, this, &MainWindow::stepFile);
    connect(m_diff, &DiffView::optionsChanged, this, [this](bool full, bool split, bool wrap) {
        const bool reload = full != m_full;
        m_full = full;
        m_splitDiff = split;
        m_wrap = wrap;
        QSettings s;
        s.setValue("diffFull", full);
        s.setValue("diffSplit", split);
        s.setValue("diffWrap", wrap);
        if (reload && !m_openFile.isEmpty()) showFile(m_openFile, m_openMode);
    });
    connect(m_repo->commits(), &CommitModel::searchFinished, this, [this] {
        const auto &hits = m_repo->commits()->hits();
        m_hitPos = -1;
        if (m_jumpOnHits && !hits.isEmpty()) {
            m_hitPos = 0;
            m_commits->setCurrent(hits.first());
        }
        m_jumpOnHits = false;
        const bool active = !m_search->text().trimmed().isEmpty();
        m_hitLabel->setVisible(active);
        m_hitLabel->setText(hits.isEmpty() ? QStringLiteral("no matches")
                                           : (m_hitPos >= 0 ? QStringLiteral("%1 / ").arg(m_hitPos + 1) : QString()) + QString::number(hits.size()));
        theme::followColor(m_hitLabel, hits.isEmpty() ? theme::red : theme::dim, QPalette::WindowText);
    });

    // shortcuts
    auto sc = [this](const QKeySequence &k, auto fn) { connect(new QShortcut(k, this), &QShortcut::activated, this, fn); };
    sc(QKeySequence::Undo, [this] { m_repo->undo(); });

    // zoom, for anyone who wants it bigger: Ctrl+scroll, Ctrl+= / Ctrl+-, Ctrl+0
    sc(QKeySequence::ZoomIn, [this] { zoomBy(1); });
    sc(QKeySequence(QStringLiteral("Ctrl+=")), [this] { zoomBy(1); });
    sc(QKeySequence::ZoomOut, [this] { zoomBy(-1); });
    sc(QKeySequence(QStringLiteral("Ctrl+0")), [this] { zoomBy(0); });
    qApp->installEventFilter(this);
    sc(QKeySequence::Redo, [this] { m_repo->redo(); });
    sc(QKeySequence(QStringLiteral("Ctrl+F")), [this] { m_search->setFocus(); m_search->selectAll(); });
    sc(QKeySequence(QStringLiteral("Ctrl+O")), [this] { openDialog(); });
    sc(QKeySequence(QStringLiteral("F5")), [this] { m_repo->refresh(); });
    sc(QKeySequence(QStringLiteral("Ctrl+R")), [this] { m_repo->refresh(); });
    sc(QKeySequence(QStringLiteral("Ctrl+Q")), [] { qApp->quit(); });
    sc(QKeySequence(QStringLiteral("Esc")), [this] {
        if (!m_openFile.isEmpty())
            closeDiff();
        else if (m_search->hasFocus())
            m_search->clear();
    });
    sc(QKeySequence(QStringLiteral("Alt+Down")), [this] { stepFile(1); });
    sc(QKeySequence(QStringLiteral("Ctrl+Return")), [this] {
        if (m_right->currentWidget() == m_commitPanel) m_commitPanel->triggerCommit();
    });
    sc(QKeySequence(QStringLiteral("Alt+Up")), [this] { stepFile(-1); });

    // re-check the repo while the window is active (commits from a terminal etc.)
    auto *poll = new QTimer(this);
    poll->setInterval(4000);
    connect(poll, &QTimer::timeout, this, [this] {
        // active: every 4 s; in the background the .git watcher catches commits, pushes
        // and checkouts, and this slower poll catches plain file edits
        if (isActiveWindow() || ++m_idleTicks % 8 == 0)
            m_repo->checkChanged();
    });
    poll->start();
    updateOp();
}

bool MainWindow::event(QEvent *e) {
    if (e->type() == QEvent::WindowActivate) m_repo->checkChanged();
    return QMainWindow::event(e);
}

void MainWindow::closeEvent(QCloseEvent *e) {
    QSettings s;
    s.setValue("splitter", m_split->saveState());
    s.setValue("geometry", saveGeometry());
    QMainWindow::closeEvent(e);
}

// A drawn arrow before the button's text, sized with the zoom.
void MainWindow::arrowIcon(QPushButton *b, theme::Icon icon) {
    b->setIcon(theme::toolIcon(icon));
    auto fit = [b] { b->setIconSize(QSize(theme::z(14), theme::z(14))); };
    fit();
    connect(theme::Zoom::instance(), &theme::Zoom::changed, b, fit);
}

// Recent repositories, then "Open other…".
void MainWindow::recentMenu() {
    QMenu menu(this);
    const QStringList recent = QSettings().value("recentRepos").toStringList();
    for (const QString &path : recent) {
        if (path == m_repo->path()) continue;
        QAction *a = menu.addAction(QDir(path).dirName() + QStringLiteral("    ") + QDir::toNativeSeparators(path), this, [this, path] { openRepo(path); });
        a->setEnabled(QDir(path).exists());
    }
    if (!menu.isEmpty()) menu.addSeparator();
    menu.addAction(QStringLiteral("Open other…\tCtrl+O"), this, &MainWindow::openDialog);
    menu.addAction(QStringLiteral("Clone…"), this, &MainWindow::cloneDialog);
    menu.addAction(QStringLiteral("New repository…"), this, &MainWindow::initDialog);
    menu.exec(m_repoBtn->mapToGlobal(QPoint(0, m_repoBtn->height())));
}

// The open repositories' tabs, and + for another one.
void MainWindow::addRepoTabs(QWidget *bar, QHBoxLayout *h) {
    m_tabs = new RepoTabs(bar);
    connect(m_tabs, &RepoTabs::switchTo, this, &MainWindow::switchRepo);
    h->addWidget(m_tabs, 0, Qt::AlignBottom);
    m_repoBtn = button(QStringLiteral("+"), QStringLiteral("Open another repository: recent ones, open, clone, new · Ctrl+O"), bar);
    connect(m_repoBtn, &QPushButton::clicked, this, &MainWindow::recentMenu);
    h->addWidget(m_repoBtn);
}

QWidget *MainWindow::buildTopBar() {
    auto *bar = new QWidget(this);
    bar->setFixedHeight(theme::z(46));
    setBg(bar, theme::topbar);
    auto *h = new QHBoxLayout(bar);
    h->setContentsMargins(12, 0, 12, 0);
    h->setSpacing(8);
    h->addWidget(new Logo(24, bar));
    addRepoTabs(bar, h);
    m_branch = new QLabel(bar);
    m_branch->setTextFormat(Qt::RichText);
    theme::followStyle(m_branch, [] { return QStringLiteral("background:%1; border-radius:13px; padding:4px 12px;").arg(theme::field.name()); });
    m_branch->hide();
    h->addWidget(m_branch);
    h->addStretch(1);

    m_search = new QLineEdit(bar);
    m_search->setPlaceholderText(QStringLiteral("⌕  Search message, author, SHA, branch   ·   Ctrl+F"));
    m_search->setFixedWidth(theme::z(440));
    m_search->setClearButtonEnabled(true);
    m_search->setToolTip(QStringLiteral("Messages, authors, SHAs and branches.\nfile:path  the file's history (or right-click a file)\ncode:text  the commits that added or removed the text"));
    h->addWidget(m_search);
    m_hitLabel = new QLabel(bar);
    m_hitLabel->setFont(theme::uiFont(12));
    m_hitLabel->setMinimumWidth(theme::z(70));
    m_hitLabel->hide();
    h->addWidget(m_hitLabel);
    auto *debounce = new QTimer(this);
    debounce->setSingleShot(true);
    debounce->setInterval(140);
    connect(m_search, &QLineEdit::textChanged, debounce, qOverload<>(&QTimer::start));
    connect(debounce, &QTimer::timeout, this, [this] {
        m_jumpOnHits = true;
        m_repo->commits()->search(m_search->text());
    });
    connect(m_search, &QLineEdit::returnPressed, this, [this] { searchNext(QGuiApplication::keyboardModifiers() & Qt::ShiftModifier); });
    h->addStretch(1);

    m_undoBtn = button(QStringLiteral("↶ Undo"), QString(), bar);
    connect(m_undoBtn, &QPushButton::clicked, m_repo, &Repo::undo);
    h->addWidget(m_undoBtn);
    h->addSpacing(6);
    m_fetch = button(QStringLiteral("Fetch"), QStringLiteral("git fetch --all --prune"), bar);
    m_pull = button(QStringLiteral("Pull"), QStringLiteral("git pull --rebase --autostash"), bar);
    m_push = button(QStringLiteral("Push"), QStringLiteral("git push"), bar);
    arrowIcon(m_pull, theme::Icon::Down);
    arrowIcon(m_push, theme::Icon::Up);
    auto *refresh = button(QStringLiteral("⟳"), QStringLiteral("Refresh (F5)"), bar);
    connect(m_fetch, &QPushButton::clicked, m_repo, &Repo::fetch);
    connect(m_fetch, &QPushButton::clicked, m_repo, &Repo::loadPulls);
    autoFetch(m_fetch);
    askBeforePull();
    settingMenu(m_pull, "autoPull", QStringLiteral("Pull automatically when it only fast-forwards"), false);
    settingMenu(m_push, "pullBeforePush", QStringLiteral("Pull first without asking when the remote moved on"), false);
    connect(m_pull, &QPushButton::clicked, m_repo, &Repo::pull);
    connect(m_push, &QPushButton::clicked, this, [this] { pushUpTo(QString()); });
    connect(refresh, &QPushButton::clicked, m_repo, &Repo::refresh);
    for (auto *b : {m_fetch, m_pull, m_push, refresh}) h->addWidget(b);
    return bar;
}

QWidget *MainWindow::buildStatusStrip() {
    m_strip = new QWidget(this);
    auto *v = new QVBoxLayout(m_strip);
    v->setContentsMargins(14, 4, 10, 6);
    v->setSpacing(4);
    auto *h = new QHBoxLayout;
    h->setSpacing(10);
    m_opIcon = label(m_strip, 14, true, theme::accent);
    m_opText = label(m_strip, 12, true, theme::text);
    m_opLast = label(m_strip, 12, false, theme::dim);
    m_opLast->setFont(theme::monoFont(12));
    m_opLast->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_opForce = button(QStringLiteral("Force push (with lease)"), QString(), m_strip);
    m_opForce->setProperty("primary", true);
    m_opToggle = button(QStringLiteral("Show output"), QString(), m_strip);
    m_opClose = button(QStringLiteral("✕"), QStringLiteral("Dismiss"), m_strip);
    connect(m_opForce, &QPushButton::clicked, this, [this] { m_repo->push(true); });
    connect(m_opToggle, &QPushButton::clicked, this, [this] { m_opLog->setVisible(!m_opLog->isVisible()); updateOp(); });
    connect(m_opClose, &QPushButton::clicked, m_repo, &Repo::dismissOp);
    h->addWidget(m_opIcon);
    h->addWidget(m_opText);
    h->addWidget(m_opLast, 1);
    h->addWidget(m_opForce);
    h->addWidget(m_opToggle);
    h->addWidget(m_opClose);
    v->addLayout(h);
    m_opLog = new QPlainTextEdit(m_strip);
    m_opLog->setReadOnly(true);
    m_opLog->setFont(theme::monoFont(12));
    m_opLog->setFixedHeight(theme::z(140));
    m_opLog->hide();
    v->addWidget(m_opLog);

    return m_strip;
}

// Git's last line, readier: ids in 8 digits, and a push's "06cc3cd0..dc372a61  dc372a61 -> main"
// as "main: 06cc3cd0 → dc372a61".
static QString readable(QString line) {
    static const QRegularExpression fullID(QStringLiteral("\\b([0-9a-f]{8})[0-9a-f]{32}\\b"));
    static const QRegularExpression moved(QStringLiteral("^\\s*\\+?\\s*([0-9a-f]{7,})(\\.\\.\\.?)([0-9a-f]{7,})\\s+\\S+\\s+->\\s+(\\S+)"));
    line.replace(fullID, QStringLiteral("\\1"));
    const QRegularExpressionMatch m = moved.match(line);
    if (!m.hasMatch())
        return line;

    return QStringLiteral("%1: %2 \u2192 %3%4").arg(m.captured(4), m.captured(1), m.captured(3), m.captured(2) == QLatin1String("...") ? QStringLiteral(" (forced)") : QString()); // →
}

void MainWindow::updateOp() {
    if (m_repo->opRunning()) ++m_opSeq; // a "done" strip's timer from before leaves this op's strip be
    if (!m_repo->opRunning() && !m_pushSettling && m_commits->pendingPush() >= 0) {
        // after this op another may follow at once (a rebase, then the push): look once it has had the chance
        QTimer::singleShot(0, this, [this] {
            if (m_repo->opRunning() || m_pushSettling || m_commits->pendingPush() < 0)
                return;

            const QString label = m_repo->opLabel();
            const bool pushed = label.startsWith(QLatin1String("Push")) || label.startsWith(QLatin1String("Force push"));
            if (m_repo->opFailed() || !pushed || m_repo->opOutput().startsWith(QLatin1String("Cancelled")))
                return m_commits->setPendingPush(-1);

            m_pushSettling = true; // the label stays where it went until the history shows the push
            m_repo->refresh();
        });
    }
    const bool active = m_repo->opRunning() || !m_repo->opLabel().isEmpty();
    m_strip->setVisible(active);
    if (!active) {
        m_opLog->hide();
        return;
    }
    const bool running = m_repo->opRunning(), failed = m_repo->opFailed();
    setBg(m_strip, failed ? theme::opFailed : running ? theme::panel : theme::opDone);
    m_opIcon->setText(running ? QStringLiteral("⟳") : failed ? QStringLiteral("✕")
                                                             : QStringLiteral("✓"));
    theme::followColor(m_opIcon, running ? theme::accent : failed ? theme::red : theme::green, QPalette::WindowText);
    m_opText->setText(m_repo->opLabel() + (running ? QStringLiteral("…") : failed ? QStringLiteral(" failed")
                                                                                  : QStringLiteral(" done")));
    const QStringList lines = m_repo->opOutput().trimmed().split(QLatin1Char('\n'));
    m_opLast->setText(lines.isEmpty() ? QString() : readable(lines.last()));
    m_opLog->setPlainText(m_repo->opOutput());
    m_opForce->setVisible(m_repo->opCanForce() && !running);
    m_opToggle->setVisible(!running && !m_repo->opOutput().isEmpty());
    m_opToggle->setText(m_opLog->isVisible() ? QStringLiteral("Hide output") : QStringLiteral("Show output"));
    m_opClose->setVisible(!running);
    for (auto *b : {m_fetch, m_pull, m_push}) b->setEnabled(!running);
}

void MainWindow::updateBranchChip() {
    QString html = QStringLiteral("<b>%1</b>").arg(m_repo->head().toHtmlEscaped());
    if (m_repo->ahead()) html += QStringLiteral("&nbsp;&nbsp;<span style='color:%2'>↑%1</span>").arg(m_repo->ahead()).arg(theme::green.name());
    if (m_repo->behind()) html += QStringLiteral("&nbsp;<span style='color:%2'>↓%1</span>").arg(m_repo->behind()).arg(theme::yellow.name());
    m_branch->setText(QStringLiteral("⑂&nbsp;") + html);
    m_branch->setVisible(m_repo->isOpen());
    m_pull->setText(m_repo->behind() ? QStringLiteral("Pull  %1").arg(m_repo->behind()) : QStringLiteral("Pull"));
    m_push->setText(m_repo->ahead() ? QStringLiteral("Push  %1").arg(m_repo->ahead()) : QStringLiteral("Push"));
    m_push->setToolTip((m_repo->upstream().isEmpty() ? QStringLiteral("git push (sets upstream)") : QStringLiteral("git push → ") + m_repo->upstream())
        + m_push->property("settingHint").toString());
}

// The graph's hover push button pushes to the branch's upstream; it needs to
// know where that is now.
void MainWindow::updatePushTarget() {
    QString id;
    for (const QVariant &v : m_repo->branches())
        if (const QVariantMap b = v.toMap(); b.value("kind") == QLatin1String("remote") && b.value("name") == m_repo->upstream())
            id = b.value("id").toString();

    m_commits->setPushTarget(m_repo->upstream(), id, m_repo->ahead());
}

// The Push button (empty `id`), or a push up to `id`. The upstream's label
// moves there at once and the commits sent pulse; a failed push puts it
// back, a done one leaves it to the reload.
void MainWindow::pushUpTo(const QString &id) {
    if (m_repo->opRunning())
        return;

    CommitModel *model = m_repo->commits();
    const std::vector<int> &chain = model->movable();
    const auto it = id.isEmpty() ? chain.begin() : std::find(chain.begin(), chain.end(), model->indexOf(id));
    const int depth = it == chain.end() ? -1 : int(it - chain.begin());
    if (id.isEmpty())
        m_repo->push(false);
    else
        m_repo->pushPart(id, false);
    if (!m_repo->opRunning() || m_repo->upstream().isEmpty())
        return;

    m_pushSettling = false; // a reload still due from an earlier push must not take this one's label
    m_pushRoot = m_repo->path();
    m_commits->setPendingPush(depth);
}

// A new look: what holds colors as text (the branch chip, the counts, the strip)
// is made again, and the shown details and diff reload in the new colors.
void MainWindow::onLook() {
    updateBranchChip();
    updateOp();
    m_sidebar->setGraphNote(graphNote());
    m_repo->loadStatus(); // the commit panel's conflict links
    if (m_right->currentWidget() == m_details && !m_selectedID.isEmpty())
        m_repo->loadDetails(shownID());

    if (m_openFile.isEmpty())
        return;

    if (!m_blameID.isEmpty())
        showBlame(m_openFile, m_blameID);
    else
        showFile(m_openFile, m_openMode);
}

void MainWindow::onLoaded() {
    setWindowTitle(m_repo->name() + QStringLiteral(" — Towel"));
    updatePushTarget();
    if (m_pushSettling || m_repo->path() != m_pushRoot) { // done, or another repository is shown
        m_pushSettling = false;
        m_commits->setPendingPush(-1);
    }
    pullIfOnlyBehind();
    m_tabs->showRepo(m_repo->path(), m_repo->name());
    {
        QSettings st;
        QStringList recent = st.value("recentRepos").toStringList();
        if (recent.value(0) != m_repo->path()) {
            recent.removeAll(m_repo->path());
            recent.prepend(m_repo->path());
            st.setValue("recentRepos", recent.mid(0, 12));
        }
    }
    updateBranchChip();
    updateSidebar();
    m_sidebar->setGraphNote(graphNote());
    if (m_openFile.isEmpty()) m_center->setCurrentWidget(m_commits);
    int i = m_selectedID.isEmpty() ? -1 : m_repo->commits()->indexOf(m_selectedID);
    if (i < 0) i = m_repo->commits()->rewrittenAs(m_selectedWhen, m_selectedAuthor, m_selectedRow); // a reword, reorder or rebase gave it a new id
    if (i < 0) i = 0;
    m_selectedID = m_repo->commits()->idAt(i);
    rememberSelected(i);
    m_commits->setCurrent(i);
    m_commitPanel->setRepoKey(m_repo->path());
    m_commitPanel->setBranch(m_repo->detached() ? QString() : m_repo->head());
    const int with = m_compareWith.isEmpty() ? -1 : m_repo->commits()->indexOf(m_compareWith);
    if (with < 0 || with == i) m_compareWith.clear();
    static const QRegularExpression parts(QStringLiteral("\\^\\.\\.|\\+"));
    for (const QString &id : m_together.split(parts, Qt::SkipEmptyParts))
        if (m_repo->commits()->indexOf(id) < 0) m_together.clear(); // rewritten away

    m_commits->setCompare(m_compareWith.isEmpty() ? -1 : with);
    const bool wip = m_selectedID == QLatin1String("WIP") && m_compareWith.isEmpty() && m_together.isEmpty();
    m_right->setCurrentWidget(wip ? static_cast<QWidget *>(m_commitPanel) : m_details);
    if (wip)
        m_repo->loadStatus();
    else
        m_repo->loadDetails(shownID());
    if (!m_search->text().trimmed().isEmpty()) m_repo->commits()->search(m_search->text());
    if (!m_openFile.isEmpty() && !m_blameID.isEmpty()) {
        m_diff->area()->keepPlace();
        if (m_blameID != QLatin1String("WIP")) m_repo->loadBlame(m_blameID, m_openFile.value("path").toString()); // WIP: onStatus does
    } else if (!m_openFile.isEmpty() && m_openMode.isEmpty())
        loadOpenFile(shownID());
    if (m_center->currentWidget() == m_commits) m_commits->setFocus();
}

// What survives a rewrite of the selected commit: its author and the time
// they wrote it. A new message, order or parent changes the id, not these.
void MainWindow::rememberSelected(int row) {
    const CommitRow *r = m_repo->commits()->row(row);
    m_selectedRow = row;
    m_selectedWhen = r && !r->wip ? r->time : 0;
    m_selectedAuthor = r && !r->wip ? m_repo->commits()->authorOf(r) : QString();
}

void MainWindow::onCurrentChanged(int row) {
    const QString id = m_repo->commits()->idAt(row);
    if (id.isEmpty() || id == m_selectedID) return;
    m_selectedID = id;
    rememberSelected(row);
    m_compareWith.clear();
    m_together.clear();
    m_commits->setCompare(-1);
    if (!m_openFile.isEmpty()) closeDiff();
    if (id == QLatin1String("WIP")) {
        m_right->setCurrentWidget(m_commitPanel);
        m_repo->loadStatus();
    } else {
        m_right->setCurrentWidget(m_details);
        m_detailsTimer->start();
    }
}

// What the sidebar says while the graph leaves branches out.
QString MainWindow::graphNote() const {
    const GraphFilter &f = m_repo->graphFilter();
    if (!f.solo.isEmpty()) return f.solo.size() == 1 ? QStringLiteral("1 branch soloed") : QStringLiteral("%1 branches soloed").arg(f.solo.size());
    if (!f.hidden.isEmpty()) return f.hidden.size() == 1 ? QStringLiteral("1 branch hidden") : QStringLiteral("%1 branches hidden").arg(f.hidden.size());
    return {};
}

// A parent chip or a blamed line: select that commit.
void MainWindow::jumpTo(const QString &id) {
    const int i = m_repo->commits()->indexOf(id);
    if (i < 0) return;
    closeDiff();
    m_commits->setCurrent(i);
}

// Right-click on a file in a commit's (`id`) or the working tree's (WIP) list.
void MainWindow::fileMenu(const QVariantMap &file, const QPoint &globalPos, const QString &id) {
    const QString path = file.value("path").toString();
    QMenu menu(this);
    menu.addAction(QStringLiteral("File history"), this, [this, path] { m_search->setText(QStringLiteral("file:") + path); });
    QAction *blame = menu.addAction(QStringLiteral("Blame"), this, [this, file, id] { showBlame(file, id); });
    const bool noHistory = id == QLatin1String("WIP") && m_repo->head() == QLatin1String("(no commits)"); // from the last load, not git
    blame->setEnabled(!noHistory && file.value("status").toString() != QLatin1String("D") && !file.value("untracked").toBool() && !path.endsWith(QLatin1Char('/')));
    menu.addAction(QStringLiteral("Copy path"), this, [this, path] { m_repo->copy(path); });
    menu.exec(globalPos);
}

// The newest commit of what the details show: of a comparison, of commits together.
QString MainWindow::shownTip() const {
    const QString id = shownID();
    return id.contains(QLatin1Char('+')) ? id.section(QLatin1Char('+'), 0, 0) : id.section(QStringLiteral(".."), -1);
}

QString MainWindow::shownID() const {
    if (!m_together.isEmpty())
        return m_together;

    if (m_compareWith.isEmpty()) return m_selectedID;
    const CommitModel *m = m_repo->commits();
    const bool selectedOlder = m->indexOf(m_selectedID) > m->indexOf(m_compareWith); // rows run newest first
    return selectedOlder ? m_selectedID + QStringLiteral("..") + m_compareWith : m_compareWith + QStringLiteral("..") + m_selectedID;
}

// The changes of the selected commits (rows, newest first), as one: each
// replayed alone, "C+B+A", so rows next to each other on different branches
// bring nothing else in. With the uncommitted changes on top (a run of rows
// from WIP down), from before the oldest to the working tree.
// Any other selection or click leaves it.
void MainWindow::showTogether(const QList<int> &rows) {
    const CommitModel *m = m_repo->commits();
    if (m->idAt(rows.back()) == QLatin1String("WIP"))
        return;

    QStringList ids = {};
    for (const int r : rows) ids << m->idAt(r);
    m_detailsTimer->stop();
    if (!m_openFile.isEmpty())
        closeDiff(); // the view opens anew, at the top: not a reload of what was open

    const bool wip = ids.first() == QLatin1String("WIP");
    m_together = wip ? ids.last() + QStringLiteral("^..WIP") : ids.join(QLatin1Char('+'));
    m_right->setCurrentWidget(m_details);
    m_repo->loadDetails(shownID());
    showFile({{"all", true}}); // read together: every file in one view
}

// Ctrl+click: the files that differ between the selected commit and `id`
// (the working tree for WIP); an empty id goes back to the selected commit.
void MainWindow::setCompare(const QString &id) {
    if (id == m_compareWith || id == m_selectedID) return;
    m_together.clear();
    m_detailsTimer->stop(); // a click just before would load the single commit over this
    m_compareWith = id;
    m_commits->setCompare(id.isEmpty() ? -1 : m_repo->commits()->indexOf(id));
    if (!m_openFile.isEmpty()) closeDiff();
    const bool wip = m_selectedID == QLatin1String("WIP") && id.isEmpty();
    m_right->setCurrentWidget(wip ? static_cast<QWidget *>(m_commitPanel) : m_details);
    if (wip)
        m_repo->loadStatus();
    else
        m_repo->loadDetails(shownID());
}

// Who last changed each line of a file, at commit `id` or in the working tree (WIP).
void MainWindow::showBlame(const QVariantMap &f, const QString &id) {
    const QString path = f.value("path").toString();
    m_openFile = f;
    m_openMode.clear();
    m_blameID = id;
    m_diff->area()->setRevert(DiffArea::Revert::None);
    m_details->setOpenPath(id == QLatin1String("WIP") ? QString() : path);
    m_commitPanel->setOpenFile(QString(), QString());
    m_diff->area()->setStaging(0);
    m_diff->setModeLabel(QStringLiteral("Blame"));
    m_center->setCurrentWidget(m_diff);
    m_repo->loadBlame(id, path);
}

void MainWindow::showFile(const QVariantMap &f, const QString &mode) {
    m_blameID.clear();
    const bool reload = !m_openFile.isEmpty() && mode == m_openMode && f.value("path") == m_openFile.value("path");
    if (reload) m_diff->area()->keepPlace();
    m_diff->area()->setStaging(mode == QLatin1String("unstaged") ? 1 : mode == QLatin1String("staged") ? 2
                                                                                                       : 0);
    if (!mode.isEmpty() && !reload) {
        QWidget *fw = QApplication::focusWidget();
        if (!qobject_cast<QLineEdit *>(fw) && !qobject_cast<QPlainTextEdit *>(fw)) m_diff->area()->setFocus();
    }
    m_openFile = f;
    m_openMode = mode;
    if (mode.isEmpty())
        m_details->setOpenPath(f.value("path").toString());
    else
        m_commitPanel->setOpenFile(mode, f.value("path").toString());
    m_diff->setModeLabel(mode == QLatin1String("staged") ? QStringLiteral("Staged") : mode == QLatin1String("unstaged") ? QStringLiteral("Unstaged")
                                                                                                                        : QString());
    m_center->setCurrentWidget(m_diff);
    loadOpenFile(mode.isEmpty() ? shownID() : QStringLiteral("WIP:") + mode);
}

// What undoing part of the diff `id` means: an unpushed commit of the branch
// loses it (rewritten), a pushed one or commits together get it undone in the
// working files, uncommitted changes are discarded; staged ones, and anything
// with uncommitted changes mixed in, offer nothing (unstage, or pick one).
DiffArea::Revert MainWindow::revertMode(const QString &id) const {
    const CommitModel *m = m_repo->commits();
    if (id == QLatin1String("WIP:unstaged"))
        return DiffArea::Revert::Discard;

    if (id.startsWith(QLatin1String("WIP")) || id.contains(QLatin1String("WIP")))
        return DiffArea::Revert::None;

    const std::vector<int> &chain = m->movable();
    if (const int row = m->indexOf(id); row >= 0 && std::find(chain.begin(), chain.end(), row) != chain.end())
        return DiffArea::Revert::TakeOut;

    return DiffArea::Revert::InFiles;
}

// A right-click in the diff: the change asked for, undone as revertMode says.
void MainWindow::revertChange(const RevertWhat &w) {
    const DiffArea::Revert mode = revertMode(m_revertID);
    if (mode == DiffArea::Revert::None || m_repo->opRunning())
        return;

    QString err = {};
    QByteArray patch = {};
    const bool edit = w.newNo >= 0; // one change inside a line: put back as written, forward
    const QStringList flags{edit ? QStringLiteral("--unidiff-zero") : QStringLiteral("--reverse")};
    bool whole = w.whole;
    if (edit)
        patch = gitload::lineEditPatch(m_repo->path(), m_revertID, w.path, w.oldPath, w.oldNo, w.newNo, w.run, &err);
    else if (!whole)
        patch = gitload::partialPatch(m_repo->path(), m_revertID, w.path, w.oldPath, w.del, w.add, true, &err, &whole);
    if (whole && !w.whole) // some lines of a new, deleted, renamed or binary file: never the whole of it unasked (partialPatch gave none)
        err = QStringLiteral("Only this file's whole change can be undone (it is new, deleted, renamed or binary).");
    else if (whole)
        patch = gitload::filePatch(m_repo->path(), m_revertID, w.path, w.oldPath, &err);
    if (patch.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("Revert"), err.isEmpty() ? QStringLiteral("Nothing to undo there.") : err);
        return;
    }
    const QString file = QFileInfo(w.path).fileName();
    if (mode == DiffArea::Revert::TakeOut) {
        const QString tip = m_repo->commits()->idAt(m_repo->commits()->movable().front()); // the branch as shown
        if (!historyRewriteRefused(tip, QStringLiteral("Take out of the commit")))
            m_repo->rewriteCommit(m_revertID, patch, flags, (w.keep ? QStringLiteral("Move %1 out of %2") : QStringLiteral("Delete %1 from %2")).arg(w.what, shortId(m_revertID)), w.keep);
        return;
    }
    if (mode == DiffArea::Revert::Discard) {
        const auto sure = QMessageBox::question(this, QStringLiteral("Discard"),
            QStringLiteral("Discard %1 in %2? Uncommitted work cannot be recovered.").arg(w.what, file));
        if (sure != QMessageBox::Yes)
            return;
    }
    m_repo->applyToFiles(patch, flags, (mode == DiffArea::Revert::Discard ? QStringLiteral("Discard %1 in %2") : QStringLiteral("Revert %1 in %2")).arg(w.what, file));
}

// The open file's diff at `id`; "all" in m_openFile: every file of the change.
void MainWindow::loadOpenFile(const QString &id) {
    m_revertID = id;
    m_diff->area()->setRevert(revertMode(id));
    if (m_openFile.value("all").toBool())
        m_repo->loadAllDiffs(id, m_full);
    else
        m_repo->loadDiff(id, m_openFile.value("path").toString(), m_openFile.value("oldPath").toString(), m_full);
}

// Status reloaded (after staging, committing, or selecting WIP): update the
// panel and keep the open diff sensible.
void MainWindow::onStatus() {
    m_commitPanel->setStatus(m_repo->status());
    if (m_blameID == QLatin1String("WIP")) { // staged or committed lines
        m_diff->area()->keepPlace();
        m_repo->loadBlame(m_blameID, m_openFile.value("path").toString());
    }
    if (m_openMode.isEmpty() || m_openFile.isEmpty()) return;
    const QVariantList files = m_commitPanel->files(m_openMode);
    const QString path = m_openFile.value("path").toString();
    for (const QVariant &v : files)
        if (v.toMap().value("path").toString() == path) return showFile(v.toMap(), m_openMode); // still there: reload its diff
    // the file left this list: move on to the next one in the same list
    if (files.isEmpty()) return closeDiff();
    int next = 0;
    while (next < files.size() && files[next].toMap().value("path").toString() < path) ++next;
    showFile(files[std::min(next, int(files.size()) - 1)].toMap(), m_openMode);
}

// ---------- branches, tags, stashes ----------

void MainWindow::gitThen(const QString &label, const QStringList &args, const QString &retryIf, const QString &question,
    const QStringList &retry, const QString &undoLabel, const QString &undoMode) {
    if (m_repo->opRunning()) return;
    if (!retryIf.isEmpty()) {
        auto *once = new QObject(this);
        connect(m_repo, &Repo::opFinished, once, [=, this](bool ok) {
            once->deleteLater();
            if (ok || !m_repo->opOutput().contains(retryIf)) return;
            if (QMessageBox::question(this, label, question) == QMessageBox::Yes) m_repo->run(label, retry);
        });
    }
    m_repo->run(label, args, undoLabel, undoMode);
}

void MainWindow::checkout(const QVariantMap &e) {
    const QString kind = e.value("kind").toString(), name = e.value("name").toString();
    if (kind == QLatin1String("local")) {
        if (!e.value("current").toBool()) gitThen(QStringLiteral("Checkout ") + name, {QStringLiteral("switch"), name});
        return;
    }
    if (kind == QLatin1String("remote")) {
        // origin/feature: switch to the local "feature", creating it to track the remote if needed
        const QString local = name.section(QLatin1Char('/'), 1);
        for (const QVariant &v : m_repo->branches()) {
            const QVariantMap b = v.toMap();
            if (b.value("kind") == QLatin1String("local") && b.value("name") == local)
                return gitThen(QStringLiteral("Checkout ") + local, {QStringLiteral("switch"), local});
        }
        return gitThen(QStringLiteral("Checkout ") + local, {QStringLiteral("switch"), QStringLiteral("-c"), local, QStringLiteral("--track"), name});
    }

    // a commit or tag: detached HEAD
    gitThen(QStringLiteral("Checkout ") + e.value("id").toString().left(8),
        {QStringLiteral("switch"), QStringLiteral("--detach"), e.value("id").toString()});
}

void MainWindow::createBranch(const QString &at) {
    bool ok = false;
    const QString name = QInputDialog::getText(this, QStringLiteral("New branch"), QStringLiteral("Branch name (created at %1, then checked out):").arg(at.left(8)),
        QLineEdit::Normal, QString(), &ok)
                             .trimmed();
    if (!ok || name.isEmpty()) return;
    gitThen(QStringLiteral("Create branch ") + name, {QStringLiteral("switch"), QStringLiteral("-c"), name, at});
}

void MainWindow::deleteBranch(const QString &name) {
    if (QMessageBox::question(this, QStringLiteral("Delete branch"), QStringLiteral("Delete the local branch \"%1\"?").arg(name)) != QMessageBox::Yes)
        return;
    gitThen(QStringLiteral("Delete branch ") + name, {QStringLiteral("branch"), QStringLiteral("-d"), name}, QStringLiteral("not fully merged"),
        QStringLiteral("\"%1\" has commits that are not merged anywhere. Delete it anyway? (git reflog keeps them for a while.)").arg(name),
        {QStringLiteral("branch"), QStringLiteral("-D"), name});
}

void MainWindow::stashChanges() {
    bool ok = false;
    const QString msg = QInputDialog::getText(this, QStringLiteral("Stash changes"), QStringLiteral("Stash all changes, including untracked files. Message (optional):"),
        QLineEdit::Normal, QString(), &ok)
                            .trimmed();
    if (!ok) return;
    QStringList args{QStringLiteral("stash"), QStringLiteral("push"), QStringLiteral("--include-untracked")};
    if (!msg.isEmpty()) args << QStringLiteral("-m") << msg;
    gitThen(QStringLiteral("Stash"), args);
}

void MainWindow::startRebase(const QString &from) {
    QString err, base;
    const QVariantList items = m_repo->rebasePlanFrom(from, &err, &base);
    if (!err.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("Interactive rebase"), err);
        return;
    }
    closeDiff();
    m_rebase->start(base, m_repo->branch(), items);
    m_center->setCurrentWidget(m_rebase);
}

// Before a push rebases onto a remote branch that moved on, ask.
void MainWindow::askBeforePull() {
    m_repo->setAskPull([this](const QString &branch, int commits, bool canForce) {
        if (qEnvironmentVariableIsSet("TOWEL_DEMO_SCRIPT")) // a scripted run pulls, or forces with TOWEL_DEMO_FORCE
            return qEnvironmentVariableIsSet("TOWEL_DEMO_FORCE") && canForce ? Repo::PullAnswer::Force : Repo::PullAnswer::Pull;
        if (QSettings().value("pullBeforePush").toBool()) return Repo::PullAnswer::Pull; // "Don't ask again"
        QMessageBox box(QMessageBox::Question, QStringLiteral("Remote moved on"),
            QStringLiteral("%1 has %2 new commit%3 this branch doesn't have.").arg(branch).arg(commits).arg(commits == 1 ? QString() : QStringLiteral("s")),
            QMessageBox::Cancel, this);
        box.setInformativeText(QStringLiteral("Pull them first, moving your unpushed commits on top, then push?"));
        auto *remember = new QCheckBox(QStringLiteral("Don't ask again: always pull first (Push's right-click menu turns this back off)"), &box);
        box.setCheckBox(remember);
        QPushButton *pull = box.addButton(QStringLiteral("Pull, then push"), QMessageBox::AcceptRole);
        QPushButton *force = canForce ? box.addButton(QStringLiteral("Overwrite remote (force)"), QMessageBox::DestructiveRole) : 0;
        if (force) force->setToolTip(QStringLiteral("For when you rewrote commits you had already pushed. Their %1 new commits are dropped from %2.").arg(commits).arg(branch));
        box.setDefaultButton(pull);
        box.exec();
        if (box.clickedButton() == pull && remember->isChecked()) QSettings().setValue("pullBeforePush", true);
        if (box.clickedButton() == pull) return Repo::PullAnswer::Pull;

        return force && box.clickedButton() == force ? Repo::PullAnswer::Force : Repo::PullAnswer::Cancel;
    });
}

// With "Pull automatically" on (Pull's right-click menu), a branch that is
// only behind its upstream, with nothing of its own to rebase, fast-forwards
// by itself after a fetch; with local changes in the way git leaves it be.
void MainWindow::pullIfOnlyBehind() {
    if (!QSettings().value("autoPull").toBool() || m_repo->opRunning() || m_repo->indexBusy() || m_repo->detached() || m_repo->upstream().isEmpty())
        return;
    if (m_center->currentWidget() == m_rebase) // its plan is of the history as it is
        return;

    const QString attempt = m_repo->path() + QLatin1Char(':') + m_repo->upstream() + QLatin1Char(':') + QString::number(m_repo->behind());
    if (m_repo->behind() > 0 && !m_repo->ahead() && m_repo->sequencerState().isEmpty() && !m_autoPulled.contains(attempt)) {
        m_autoPulled.insert(attempt); // a pull that fails is not retried until the remote moves again
        m_repo->pullFastForward();
    }
}

// Towel's settings live where they act: a toolbar button's right-click menu
// holds its on/off setting, stored under `key`.
void MainWindow::settingMenu(QPushButton *button, const char *key, const QString &label, bool byDefault) {
    button->setProperty("settingHint", QStringLiteral("\nRight-click: ") + label.toLower()); // kept when the tooltip is rewritten
    button->setToolTip(button->toolTip() + button->property("settingHint").toString());
    button->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(button, &QWidget::customContextMenuRequested, this, [button, key, label, byDefault](const QPoint &pos) {
        QMenu menu;
        QAction *a = menu.addAction(label);
        a->setCheckable(true);
        a->setChecked(QSettings().value(key, byDefault).toBool());
        if (menu.exec(button->mapToGlobal(pos)) == a) QSettings().setValue(key, a->isChecked());
    });
}

// Fetch quietly every 5 minutes, unless turned off in the Fetch button's right-click menu.
void MainWindow::autoFetch(QPushButton *fetch) {
    const auto on = [] { return QSettings().value("autoFetch", true).toBool(); };
    settingMenu(fetch, "autoFetch", QStringLiteral("Fetch automatically every 5 minutes"), true);
    auto *timer = new QTimer(this);
    timer->setInterval(5 * 60 * 1000);
    connect(timer, &QTimer::timeout, this, [this, on] {
        if (on()) m_repo->fetchQuietly();
    });
    timer->start();
}

// The menu for several commits selected together.
void MainWindow::rangeMenu(const QList<int> &rows, const QPoint &pos) {
    QMenu menu(this);

    // uncommitted changes go together only with a run of commits right below them, not picked apart
    const bool run = rows.size() == 1 + rows.back() - rows.front(), wip = m_repo->commits()->idAt(rows.front()) == QLatin1String("WIP");
    menu.addAction(QStringLiteral("Show their changes together"), this, [this, rows] { showTogether(rows); })->setEnabled(run || !wip);
    if (rows.size() == 2) {
        const int other = rows.front() == m_repo->commits()->indexOf(m_selectedID) ? rows.back() : rows.front();
        menu.addAction(QStringLiteral("Compare these two"), this, [this, other] { setCompare(m_repo->commits()->idAt(other)); });
    }
    menu.addSeparator();
    const std::vector<int> &chain = m_repo->commits()->movable();
    std::vector<int> at;
    for (const int r : rows)
        if (const auto it = std::find(chain.begin(), chain.end(), r); it != chain.end()) at.push_back(int(it - chain.begin()));
    std::sort(at.begin(), at.end());
    const bool ok = at.size() == size_t(rows.size()) && at.back() - at.front() + 1 == int(at.size());
    QAction *a = menu.addAction(QStringLiteral("Squash %1 commits into one").arg(rows.size()), this, [this, rows] { squash(rows); });
    if (!ok) {
        a->setEnabled(false);
        menu.addAction(QStringLiteral("(only unpushed commits of the current branch, one after another)"))->setEnabled(false);
    }
    menu.addSeparator();
    QStringList ids;
    for (const int r : rows)
        if (const QString id = m_repo->commits()->idAt(r); id != QLatin1String("WIP")) ids << shortId(id);
    menu.addAction(QStringLiteral("Copy %1 short SHAs").arg(ids.size()), this, [this, ids] { m_repo->copy(ids.join(QLatin1Char(' '))); });
    menu.exec(pos);
}

// An unpushed commit taken out of the branch: the commits above it are picked
// again without it. Undo puts it back.
void MainWindow::cancelCommit(const QString &id) {
    CommitModel *model = m_repo->commits();
    const std::vector<int> &chain = model->movable();
    const auto it = std::find(chain.begin(), chain.end(), model->indexOf(id)); // found again: a reload may have moved its row
    if (it == chain.end())
        return;

    const int at = int(it - chain.begin());
    const QString base = at + 1 < int(chain.size()) ? model->idAt(chain[at + 1]) : model->movableBase();
    const QString tip = model->idAt(chain.front());
    if (historyRewriteRefused(tip, QStringLiteral("Cancel commit")))
        return;

    QVariantList items = {};
    for (int i = 0; i <= at; ++i) items << QVariantMap{{"id", model->idAt(chain[i])}, {"action", i == at ? "drop" : "pick"}};
    m_repo->rebase(base, items, {}, {});
}

void MainWindow::commitMenu(int row, const QPoint &pos) {
    const QString id = m_repo->commits()->idAt(row);
    if (id.isEmpty()) return;
    QMenu menu(this);
    if (id == QLatin1String("WIP")) {
        if (const QString seq = m_repo->sequencerState(); !seq.isEmpty()) {
            if (seq != QLatin1String("merge"))
                menu.addAction(QStringLiteral("Continue %1 (after staging the resolved files)").arg(seq), this, [this, seq] {
                    gitThen(QStringLiteral("Continue ") + seq, {seq, QStringLiteral("--continue")});
                });
            menu.addAction(QStringLiteral("Abort %1").arg(seq), this, [this, seq] { gitThen(QStringLiteral("Abort ") + seq, {seq, QStringLiteral("--abort")}); });
            menu.addSeparator();
        }
        menu.addAction(QStringLiteral("Stash all changes…"), this, &MainWindow::stashChanges);
        menu.exec(pos);
        return;
    }

    const QList<int> rows = m_commits->selection();
    if (rows.size() > 1) return rangeMenu(rows, pos);

    // Most likely first: push an unpushed commit, then rewrite it, then apply it
    // elsewhere; moving HEAD or adding refs is rarer, and copying goes last.
    const int reword = m_repo->rewordState(id);
    if (reword == 1 && !m_repo->upstream().isEmpty()) addPushActions(&menu, id);
    if (reword) {
        menu.addSeparator();
        menu.addAction(QStringLiteral("Edit message…"), this, &MainWindow::editMessage);
        menu.addAction(QStringLiteral("Interactive rebase from here…"), this, [this, id] { startRebase(id); });
        addMoveActions(&menu);
    }

    menu.addSeparator();
    const QString shortID = shortId(id);
    const bool onHead = m_repo->commits()->indexOf(id) >= 0 && id == m_repo->headID();
    if (!onHead)
        menu.addAction(QStringLiteral("Cherry-pick onto current branch"), this, [this, id, shortID] {
            gitThen(QStringLiteral("Cherry-pick ") + shortID, {QStringLiteral("cherry-pick"), id}, {}, {}, {}, QStringLiteral("cherry-pick"));
        });
    // an unpushed commit can still be taken out; a pushed one is undone by a new commit
    const std::vector<int> &chain = m_repo->commits()->movable();
    if (std::find(chain.begin(), chain.end(), row) != chain.end())
        menu.addAction(QStringLiteral("Cancel commit (take it out of the branch)"), this, [this, id] { cancelCommit(id); });
    else
        menu.addAction(QStringLiteral("Revert (new commit that undoes it)"), this, [this, id, shortID] {
            gitThen(QStringLiteral("Revert ") + shortID, {QStringLiteral("revert"), QStringLiteral("--no-edit"), id}, {}, {}, {}, QStringLiteral("revert"));
        });
    if (!onHead && !m_repo->branch().isEmpty()) addResetMenu(&menu, id);
    addRefActions(&menu, id);
    menu.addSeparator();
    menu.addAction(QStringLiteral("Copy short SHA"), this, [this, id] { m_repo->copy(shortId(id)); });
    menu.addAction(QStringLiteral("Copy full SHA"), this, [this, id] { m_repo->copy(id); });
    menu.exec(pos);
}

// Soft/mixed/hard reset of the current branch to commit `id`.
void MainWindow::addResetMenu(QMenu *menu, const QString &id) {
    QMenu *reset = menu->addMenu(QStringLiteral("Reset %1 to here").arg(m_repo->branch()));
    reset->addAction(QStringLiteral("Soft: keep all changes staged"), this, [this, id] {
        gitThen(QStringLiteral("Reset (soft)"), {QStringLiteral("reset"), QStringLiteral("--soft"), id}, {}, {}, {}, QStringLiteral("reset"), QStringLiteral("--soft"));
    });
    reset->addAction(QStringLiteral("Mixed: keep changes, unstaged"), this, [this, id] {
        gitThen(QStringLiteral("Reset (mixed)"), {QStringLiteral("reset"), QStringLiteral("--mixed"), id}, {}, {}, {}, QStringLiteral("reset"), QStringLiteral("--mixed"));
    });
    reset->addAction(QStringLiteral("Hard: discard all changes…"), this, [this, id] {
        if (QMessageBox::warning(this, QStringLiteral("Hard reset"),
                QStringLiteral("Reset %1 to %2 and DISCARD all uncommitted changes? Uncommitted work cannot be recovered.")
                    .arg(m_repo->branch(), id.left(8)),
                QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) == QMessageBox::Yes)
            gitThen(QStringLiteral("Reset (hard)"), {QStringLiteral("reset"), QStringLiteral("--hard"), id}, {}, {}, {}, QStringLiteral("reset"));
    });
}

// Push actions for an unpushed commit of the current branch.
void MainWindow::addPushActions(QMenu *menu, const QString &id) {
    menu->addSeparator();
    menu->addAction(QStringLiteral("Push up to here"), this, [this, id] { pushUpTo(id); });
    menu->addAction(QStringLiteral("Push only this commit"), this, [this, id] { m_repo->pushPart(id, true); });
}

// Up and Down move the selected unpushed commit one place, as Ctrl+Shift+Up/Down do.
void MainWindow::addMoveActions(QMenu *menu) {
    for (const int delta : {-1, 1}) {
        if (!m_commits->canMove(delta))
            continue;

        QAction *a = menu->addAction(delta < 0 ? QStringLiteral("Move up") : QStringLiteral("Move down"), this, [this, delta] { m_commits->moveCurrent(delta); });
        a->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | (delta < 0 ? Qt::Key_Up : Qt::Key_Down)));
    }
}

// Checkout of the branches pointing at `id` or of `id` itself, and new refs on it.
void MainWindow::addRefActions(QMenu *menu, const QString &id) {
    menu->addSeparator();
    for (const QVariant &v : m_repo->branches()) {
        const QVariantMap b = v.toMap();
        if (b.value("id") != id || b.value("current").toBool())
            continue;

        menu->addAction(QStringLiteral("Checkout %1").arg(b.value("name").toString()), this, [this, b] { checkout(b); });
    }

    menu->addAction(QStringLiteral("Checkout this commit (detached)"), this, [this, id] { checkout({{"kind", "commit"}, {"id", id}}); });
    menu->addAction(QStringLiteral("New branch here…"), this, [this, id] { createBranch(id); });
    menu->addAction(QStringLiteral("New tag here…"), this, [this, id] {
        bool ok = false;
        const QString name = QInputDialog::getText(this, QStringLiteral("New tag"), QStringLiteral("Tag name:"), QLineEdit::Normal, QString(), &ok).trimmed();
        if (ok && !name.isEmpty())
            gitThen(QStringLiteral("Create tag ") + name, {QStringLiteral("tag"), name, id});
    });
}

void MainWindow::updateSidebar() {
    m_sidebar->list()->setData({m_repo->branches(), m_repo->tags(), m_repo->stashes(), m_repo->worktrees(), m_repo->pulls()}, m_repo->graphFilter());
}

// An open pull request (from gh): its page, its branch checked out, its link.
void MainWindow::pullActions(QMenu &menu, const QVariantMap &e) {
    const QString url = e.value("url").toString(), number = e.value("id").toString();
    menu.addAction(QStringLiteral("Open in browser"), this, [url] { QDesktopServices::openUrl(QUrl(url)); });
    menu.addAction(QStringLiteral("Check out"), this, [this, number] {
        m_repo->runGh(QStringLiteral("Check out #") + number, {QStringLiteral("pr"), QStringLiteral("checkout"), number});
    });
    menu.addAction(QStringLiteral("Copy link"), this, [this, url] { m_repo->copy(url); });
}

// A linked working tree (git worktree): open it in a tab, remove it, or prune
// the record of one whose folder is gone.
void MainWindow::worktreeActions(QMenu &menu, const QVariantMap &e) {
    const QString path = e.value("id").toString();
    if (e.value("missing").toBool()) {
        menu.addAction(QStringLiteral("Forget worktrees whose folder is gone"), this, [this] { gitThen(QStringLiteral("Prune worktrees"), {QStringLiteral("worktree"), QStringLiteral("prune")}); });
        return;
    }
    if (!e.value("current").toBool()) menu.addAction(QStringLiteral("Open in a tab"), this, [this, path] { openRepo(path); });
    menu.addAction(QStringLiteral("Copy path"), this, [this, path] { m_repo->copy(QDir::toNativeSeparators(path)); });
    if (e.value("current").toBool()) return;
    menu.addSeparator();
    menu.addAction(QStringLiteral("Remove…"), this, [this, path] {
        if (QMessageBox::question(this, QStringLiteral("Remove worktree"), QStringLiteral("Delete the folder %1? Its branch stays.").arg(QDir::toNativeSeparators(path))) != QMessageBox::Yes) return;
        gitThen(QStringLiteral("Remove worktree"), {QStringLiteral("worktree"), QStringLiteral("remove"), QStringLiteral("--"), path}, QStringLiteral("--force"),
            QStringLiteral("It has changes that are not committed, or files git doesn't track. Delete them too?"),
            {QStringLiteral("worktree"), QStringLiteral("remove"), QStringLiteral("--force"), QStringLiteral("--"), path});
    });
}

// A second working tree for a branch, in a folder beside this one, opened in
// a tab: work on two branches at once without stashing.
void MainWindow::addWorktree(const QVariantMap &branch) {
    const bool remote = branch.value("kind").toString() == QLatin1String("remote");
    const QString name = branch.value("name").toString(), local = remote ? name.section(QLatin1Char('/'), 1) : name;
    QString folder = QFileInfo(m_repo->path()).absolutePath() + QLatin1Char('/') + QFileInfo(m_repo->path()).fileName() + QLatin1Char('-') + QString(local).replace(QLatin1Char('/'), QLatin1Char('-'));
    bool ok = false;
    folder = QInputDialog::getText(this, QStringLiteral("New worktree"), QStringLiteral("Folder for %1:").arg(local), QLineEdit::Normal, QDir::toNativeSeparators(folder), &ok).trimmed();
    if (!ok || folder.isEmpty() || m_repo->opRunning()) return;
    folder = QDir::fromNativeSeparators(folder);
    if (folder == QLatin1String("~") || folder.startsWith(QLatin1String("~/"))) folder = QDir::homePath() + folder.mid(1);
    folder = QDir::cleanPath(QDir(m_repo->path()).absoluteFilePath(folder)); // what git creates is what opens
    bool localExists = !remote;
    for (const QVariant &v : m_repo->branches())
        localExists = localExists || (v.toMap().value("kind") == QLatin1String("local") && v.toMap().value("name") == local);
    QStringList args{QStringLiteral("worktree"), QStringLiteral("add")};
    if (!localExists) args << QStringLiteral("--track") << QStringLiteral("-b") << local; // a local branch following the remote one
    args << QStringLiteral("--") << folder << (localExists ? local : name);
    auto *once = new QObject(this);
    connect(m_repo, &Repo::opFinished, once, [this, once, folder](bool done) {
        once->deleteLater();
        if (done) openRepo(folder);
    });
    m_repo->run(QStringLiteral("New worktree ") + local, args);
}

// Hide a branch from the graph or draw it alone. The checked-out branch always
// stays, since the graph starts from HEAD.
void MainWindow::addGraphFilterActions(QMenu &menu, const QVariantMap &e) {
    const QString ref = e.value("ref").toString();
    const GraphFilter &f = m_repo->graphFilter();
    menu.addSeparator();
    if (!e.value("current").toBool() && f.solo.isEmpty()) {
        const bool hidden = f.hidden.contains(ref);
        menu.addAction(hidden ? QStringLiteral("Show in graph") : QStringLiteral("Hide from graph"), this, [this, ref, hidden] { m_repo->setRefHidden(ref, !hidden); });
    }
    const bool solo = f.solo.contains(ref);
    menu.addAction(solo ? QStringLiteral("Stop soloing") : f.solo.isEmpty() ? QStringLiteral("Solo") : QStringLiteral("Solo this one too"), this,
        [this, ref, solo] { m_repo->setRefSolo(ref, !solo); });
    if (f.active()) menu.addAction(QStringLiteral("Show all branches"), m_repo, &Repo::clearGraphFilter);
}

void MainWindow::refMenu(const QVariantMap &e, const QPoint &pos) {
    const QString kind = e.value("kind").toString(), name = e.value("name").toString(), id = e.value("id").toString();
    QMenu menu(this);
    if (kind == QLatin1String("local") || kind == QLatin1String("remote")) {
        if (!e.value("current").toBool()) menu.addAction(QStringLiteral("Checkout"), this, [this, e] { checkout(e); });
        menu.addAction(QStringLiteral("New branch from here…"), this, [this, id] { createBranch(id); });
        if (kind == QLatin1String("local")) {
            menu.addAction(QStringLiteral("Rename…"), this, [this, name] {
                bool ok = false;
                const QString to = QInputDialog::getText(this, QStringLiteral("Rename branch"), QStringLiteral("New name:"), QLineEdit::Normal, name, &ok).trimmed();
                if (ok && !to.isEmpty() && to != name) gitThen(QStringLiteral("Rename branch"), {QStringLiteral("branch"), QStringLiteral("-m"), name, to});
            });
            if (!e.value("current").toBool()) {
                menu.addSeparator();
                menu.addAction(QStringLiteral("Delete…"), this, [this, name] { deleteBranch(name); });
            }
        }
        if (!e.value("current").toBool()) menu.addAction(QStringLiteral("Check out in a new worktree…"), this, [this, e] { addWorktree(e); });

        // on the checked-out branch only, and only when it is all pushed: gh then finds where it was
        // pushed, a fork included, and has nothing to push on its own
        if (e.value("current").toBool() && !e.value("upstream").toString().isEmpty() && !e.value("ahead").toInt() && !QStandardPaths::findExecutable(QStringLiteral("gh")).isEmpty())
            menu.addAction(QStringLiteral("Create pull request…"), this, [this] { m_repo->runGh(QStringLiteral("Create pull request"), {QStringLiteral("pr"), QStringLiteral("create"), QStringLiteral("--web")}); });
        addGraphFilterActions(menu, e);
    } else if (kind == QLatin1String("tag")) {
        menu.addAction(QStringLiteral("Checkout (detached)"), this, [this, id] { checkout({{"kind", "commit"}, {"id", id}}); });
        menu.addAction(QStringLiteral("Delete tag…"), this, [this, name] {
            if (QMessageBox::question(this, QStringLiteral("Delete tag"), QStringLiteral("Delete the local tag \"%1\"?").arg(name)) == QMessageBox::Yes)
                gitThen(QStringLiteral("Delete tag ") + name, {QStringLiteral("tag"), QStringLiteral("-d"), name});
        });
    } else if (kind == QLatin1String("worktree")) {
        worktreeActions(menu, e);
    } else if (kind == QLatin1String("pull")) {
        pullActions(menu, e);
    } else if (kind == QLatin1String("stash")) {
        const QString ref = QStringLiteral("stash@{%1}").arg(e.value("index").toInt());
        menu.addAction(QStringLiteral("Pop (apply and drop)"), this, [this, ref] { gitThen(QStringLiteral("Pop stash"), {QStringLiteral("stash"), QStringLiteral("pop"), ref}); });
        menu.addAction(QStringLiteral("Apply (keep stash)"), this, [this, ref] { gitThen(QStringLiteral("Apply stash"), {QStringLiteral("stash"), QStringLiteral("apply"), ref}); });
        menu.addSeparator();
        menu.addAction(QStringLiteral("Drop…"), this, [this, ref, name] {
            if (QMessageBox::question(this, QStringLiteral("Drop stash"), QStringLiteral("Drop \"%1\"? Its changes are lost.").arg(name)) == QMessageBox::Yes)
                gitThen(QStringLiteral("Drop stash"), {QStringLiteral("stash"), QStringLiteral("drop"), ref});
        });
    }
    menu.addSeparator();
    menu.addAction(kind == QLatin1String("stash") ? QStringLiteral("Copy SHA") : QStringLiteral("Copy name"), this,
        [this, kind, name, id] { m_repo->copy(kind == QLatin1String("stash") ? id : name); });
    menu.exec(pos);
}

void MainWindow::zoomBy(int steps) {
    // 10% steps on a log scale, so in and out are symmetric; 0 resets
    const double z = steps == 0 ? 1.0 : theme::zoom() * std::pow(1.1, steps);
    theme::setZoom(std::abs(z - 1.0) < 0.03 ? 1.0 : z);
    QSettings().setValue("zoom", theme::zoom());
    QToolTip::showText(mapToGlobal(rect().center()), QStringLiteral("Zoom %1%").arg(qRound(theme::zoom() * 100)), this, {}, 1200);
}

bool MainWindow::eventFilter(QObject *o, QEvent *e) {
    if (e->type() == QEvent::Wheel) {
        auto *we = static_cast<QWheelEvent *>(e);
        if (we->modifiers() & Qt::ControlModifier) {
            m_zoomWheel += we->angleDelta().y();
            const int steps = m_zoomWheel / 120; // one notch = one step; touchpads accumulate
            if (steps) {
                m_zoomWheel -= steps * 120;
                zoomBy(steps);
            }
            return true;
        }
    }
    return QMainWindow::eventFilter(o, e);
}

void MainWindow::updateUndo() {
    const QString u = m_repo->undoLabel(), r = m_repo->redoLabel();
    m_undoBtn->setEnabled(!u.isEmpty());
    m_undoBtn->setToolTip(u.isEmpty() ? QStringLiteral("Nothing to undo")
                                      : QStringLiteral("Undo %1 (Ctrl+Z)%2").arg(u, r.isEmpty() ? QString() : QStringLiteral("\nRedo %1: Ctrl+Shift+Z").arg(r)));
}

void MainWindow::closeDiff() {
    if (m_openFile.isEmpty()) return;
    m_openFile.clear();
    m_openMode.clear();
    m_blameID.clear();
    m_details->setOpenPath(QString());
    m_commitPanel->setOpenFile(QString(), QString());
    m_repo->clearDiff();
    m_center->setCurrentWidget(m_commits);
    m_commits->setFocus();
}

void MainWindow::stepFile(int delta) {
    const QVariantList files = m_openMode.isEmpty() ? m_repo->details().value("files").toList() : m_commitPanel->files(m_openMode);
    if (m_openFile.isEmpty() || files.isEmpty()) return;
    int i = delta > 0 ? -1 : int(files.size()); // from all files at once: the first file, or the last
    for (int k = 0; k < files.size(); ++k)
        if (!m_openFile.value("all").toBool() && files[k].toMap().value("path") == m_openFile.value("path")) i = k;
    i = std::clamp(i + delta, 0, int(files.size()) - 1);
    if (m_blameID.isEmpty() || files[i].toMap().value("status").toString() == QLatin1String("D")) // a deleted file has no blame
        showFile(files[i].toMap(), m_openMode);
    else if (m_blameID != QLatin1String("WIP")) // the working tree's blame has no list to step through
        showBlame(files[i].toMap(), m_blameID);
}

// The empty screen's way in: open, clone, or start a new one.
QHBoxLayout *MainWindow::buildStartButtons() {
    auto *row = new QHBoxLayout;
    row->addStretch();
    auto *open = button(QStringLiteral("Open repository…"), QString(), m_empty);
    open->setProperty("primary", true);
    connect(open, &QPushButton::clicked, this, &MainWindow::openDialog);
    auto *clone = button(QStringLiteral("Clone…"), QString(), m_empty);
    connect(clone, &QPushButton::clicked, this, &MainWindow::cloneDialog);
    auto *init = button(QStringLiteral("New repository…"), QString(), m_empty);
    connect(init, &QPushButton::clicked, this, &MainWindow::initDialog);
    for (QPushButton *b : {open, clone, init}) row->addWidget(b);
    row->addStretch();
    return row;
}

void MainWindow::onRepoError() {
    if (m_repo->error().isEmpty()) return;
    if (!m_repo->isOpen()) {
        m_emptyMsg->setText(m_repo->error());
        m_center->setCurrentWidget(m_empty);
    } else { // another repository didn't open (or this one stopped reading): stay on this one
        m_tabs->loadFailed();
        m_selectedID = m_tabSelection.value(m_repo->path(), m_selectedID);
        QMessageBox::warning(this, QStringLiteral("Towel"), m_repo->error());
    }
}

// Everything the palette offers: the window's commands, then each local
// branch to check out and each recent repository to open.
std::vector<PaletteCommand> MainWindow::paletteCommands() {
    const QString look = QSettings().value("look").toString();
    std::vector<PaletteCommand> c{
        {QStringLiteral("Fetch"), {}, [this] { m_repo->fetch(); }},
        {QStringLiteral("Pull"), {}, [this] { m_repo->pull(); }},
        {QStringLiteral("Push"), {}, [this] { m_repo->push(false); }},
        {QStringLiteral("Undo"), QStringLiteral("Ctrl+Z"), [this] { m_repo->undo(); }},
        {QStringLiteral("Redo"), QStringLiteral("Ctrl+Shift+Z"), [this] { m_repo->redo(); }},
        {QStringLiteral("Refresh"), QStringLiteral("F5"), [this] { m_repo->refresh(); }},
        {QStringLiteral("Stash changes"), {}, [this] { stashChanges(); }},
        {QStringLiteral("Search history"), QStringLiteral("Ctrl+F"), [this] { m_search->setFocus(); }},
        {QStringLiteral("Open repository…"), QStringLiteral("Ctrl+O"), [this] { openDialog(); }},
        {QStringLiteral("Clone repository…"), {}, [this] { cloneDialog(); }},
        {QStringLiteral("New repository…"), {}, [this] { initDialog(); }},
        {QStringLiteral("Next tab"), QStringLiteral("Ctrl+Tab"), [this] { m_tabs->step(1); }},
        {QStringLiteral("Previous tab"), QStringLiteral("Ctrl+Shift+Tab"), [this] { m_tabs->step(-1); }},
        {QStringLiteral("Close tab"), QStringLiteral("Ctrl+W"), [this] { m_tabs->closeCurrent(); }},
        {QStringLiteral("Show all branches"), {}, [this] { m_repo->clearGraphFilter(); }},
        {QStringLiteral("Zoom in"), QStringLiteral("Ctrl++"), [this] { zoomBy(1); }},
        {QStringLiteral("Zoom out"), QStringLiteral("Ctrl+-"), [this] { zoomBy(-1); }},
        {QStringLiteral("Reset zoom"), QStringLiteral("Ctrl+0"), [this] { zoomBy(0); }},
        {QStringLiteral("Look: light"), look == QLatin1String("light") ? QStringLiteral("current") : QString(), [] { setLook(QStringLiteral("light")); }},
        {QStringLiteral("Look: dark"), look == QLatin1String("dark") ? QStringLiteral("current") : QString(), [] { setLook(QStringLiteral("dark")); }},
        {QStringLiteral("Look: as the desktop's"), look.isEmpty() ? QStringLiteral("current") : QString(), [] { setLook(QString()); }},
        {QStringLiteral("Quit"), QStringLiteral("Ctrl+Q"), [] { qApp->quit(); }},
    };
    const bool onWork = m_selectedID == QLatin1String("WIP") || m_selectedID.isEmpty(); // then from HEAD, by its name: no git read here
    const QString here = !onWork ? m_selectedID : m_repo->head() == QLatin1String("(no commits)") ? QString() : m_repo->head();
    if (!here.isEmpty()) c.push_back({QStringLiteral("New branch here…"), onWork ? here : shortId(here), [this, here] { createBranch(here); }});
    for (const QVariant &v : m_repo->branches()) {
        const QVariantMap b = v.toMap();
        if (b.value("current").toBool()) continue;
        c.push_back({QStringLiteral("Check out ") + b.value("name").toString(), b.value("kind").toString(), [this, b] { checkout(b); }});
    }
    for (const QString &path : QSettings().value("recentRepos").toStringList())
        if (path != m_repo->path()) c.push_back({QStringLiteral("Open ") + QDir(path).dirName(), QDir::toNativeSeparators(path), [this, path] { openRepo(path); }});
    return c;
}

// Another repository, from a tab or anywhere else: each keeps the commit that
// was selected in it. Not while a git command runs: its result and undo entry
// belong to the repository it started in.
void MainWindow::switchRepo(const QString &path) {
    if (m_repo->opRunning() || m_repo->indexBusy()) {
        m_tabs->loadFailed();
        const QString what = m_repo->opRunning() ? QStringLiteral("\"%1\"").arg(m_repo->opLabel()) : QStringLiteral("staging");
        QTimer::singleShot(0, this, [this, what] { QMessageBox::information(this, QStringLiteral("Busy"), QStringLiteral("Wait for %1 to finish first.").arg(what)); });

        return;
    }
    if (!m_repo->openingOther()) m_tabSelection.insert(m_repo->path(), m_selectedID); // what is shown, not a switch still loading
    if (m_center->currentWidget() == m_conflict) m_center->setCurrentWidget(m_commits); // a resolver belongs to its repository
    m_palette->hide();                                                                  // its commands were the old repository's
    m_selectedID = m_tabSelection.value(path);
    m_compareWith.clear();
    m_together.clear();
    closeDiff();
    m_repo->open(path);
}

void MainWindow::openRepo(const QString &dir) { switchRepo(QDir::cleanPath(QDir(dir).absolutePath())); }

// A clone runs behind a small modal window with its progress and Cancel, so
// nothing else (another repository, a second clone) starts meanwhile.
void MainWindow::cloneDialog() {
    if (m_cloner->running()) return; // a cancelled one may still be cleaning up
    const std::optional<CloneTarget> t = askClone(this);
    if (!t) return;
    auto *box = new QDialog(this);
    box->setWindowTitle(QStringLiteral("Cloning"));
    box->setModal(true);
    box->setMinimumWidth(theme::z(460));
    auto *v = new QVBoxLayout(box);
    auto *what = label(box, 13, true, theme::text);
    what->setText(t->url);
    auto *line = label(box, 12, false, theme::dim);
    line->setText(QStringLiteral("Starting…"));
    auto *cancel = button(QStringLiteral("Cancel"), QString(), box);
    v->addWidget(what);
    v->addWidget(line);
    v->addWidget(cancel, 0, Qt::AlignRight);
    connect(m_cloner, &Cloner::progress, line, &QLabel::setText);
    connect(cancel, &QPushButton::clicked, m_cloner, &Cloner::cancel);
    connect(box, &QDialog::rejected, m_cloner, &Cloner::cancel); // Esc or the window's close button
    connect(m_cloner, &Cloner::finished, box, &QObject::deleteLater);
    box->show();
    m_cloner->start(*t);
}

void MainWindow::onCloned(bool ok, const QString &dirOrError) {
    if (ok)
        openRepo(dirOrError);
    else if (dirOrError != QLatin1String("Clone cancelled"))
        QMessageBox::warning(this, QStringLiteral("Clone failed"), dirOrError);
}

void MainWindow::initDialog() {
    initRepo(this, [this](const QString &dir, const QString &error) {
        if (!dir.isEmpty())
            openRepo(dir);
        else
            QMessageBox::warning(this, QStringLiteral("New repository"), error);
    });
}

void MainWindow::openDialog() {
    const QString dir = QFileDialog::getExistingDirectory(this, QStringLiteral("Open a git repository"), m_repo->path());
    if (!dir.isEmpty()) openRepo(dir);
}

void MainWindow::searchNext(bool back) {
    const auto &hits = m_repo->commits()->hits();
    if (hits.isEmpty()) return;
    m_hitPos = (m_hitPos + (back ? -1 : 1) + int(hits.size())) % int(hits.size());
    m_commits->setCurrent(hits[m_hitPos]);
    m_hitLabel->setText(QStringLiteral("%1 / %2").arg(m_hitPos + 1).arg(hits.size()));
}

// The edit-message dialog's title, the commit's id, and for a pushed commit
// the warning that saving means a force push.
void MainWindow::addRewordHeader(QDialog *dlg, QVBoxLayout *v, const QString &id, bool pushed) {
    auto *t = label(dlg, 16, true, theme::text);
    t->setText(QStringLiteral("Edit commit message"));
    v->addWidget(t);
    auto *sha = label(dlg, 12, false, theme::faint);
    sha->setFont(theme::monoFont(12));
    sha->setText(shortId(id));
    v->addWidget(sha);
    if (!pushed)
        return;

    auto *warn = label(dlg, 12, false, theme::yellow);
    warn->setWordWrap(true);
    theme::followStyle(warn, [] { return QStringLiteral("background:%1; border-radius:5px; padding:8px;").arg(theme::warnBg.name()); });
    warn->setText(QStringLiteral("This commit is already on a remote. Saving rewrites history, so the next push must be a force push. "
                                 "Towel will offer --force-with-lease, which refuses to overwrite commits you haven't seen."));
    v->addWidget(warn);
}

void MainWindow::editMessage() {
    const QVariantMap d = m_repo->details();
    const QString id = d.value("id").toString();
    const int state = m_repo->rewordState(id);
    if (state == 0) return;

    QDialog dlg(this);
    dlg.setWindowTitle(QStringLiteral("Edit commit message"));
    dlg.resize(680, 380);
    auto *v = new QVBoxLayout(&dlg);
    v->setContentsMargins(18, 18, 18, 18);
    v->setSpacing(10);
    addRewordHeader(&dlg, v, id, state == 2);
    auto *edit = new QPlainTextEdit(&dlg);
    edit->setFont(theme::monoFont(13));
    edit->setPlainText(d.value("message").toString().trimmed());
    v->addWidget(edit, 1);
    auto *row = new QHBoxLayout;
    auto *title = label(&dlg, 11, false, theme::faint);
    msgstyle::attach(edit, title);
    auto *hint = label(&dlg, 11, false, theme::faint);
    hint->setText(QStringLiteral("Ctrl+Enter to save"));
    row->addWidget(title);
    row->addSpacing(theme::z(16));
    row->addWidget(hint);
    row->addStretch();
    auto *cancel = button(QStringLiteral("Cancel"), QString(), &dlg);
    cancel->setProperty("chip", true);
    auto *save = button(QStringLiteral("Save"), QString(), &dlg);
    save->setProperty("primary", true);
    row->addWidget(cancel);
    bool push = false;
    const int below = nextToPush(id); // the commit is HEAD~below, also after the reword
    if (below >= 0) {
        auto *savePush = button(QStringLiteral("Save and push"), QString(), &dlg);
        savePush->setToolTip(QStringLiteral("Save, then push this commit to %1").arg(m_repo->upstream()));
        row->addWidget(savePush);
        connect(savePush, &QPushButton::clicked, &dlg, [&] {
            push = true;
            save->click();
        });
    }
    row->addWidget(save);
    v->addLayout(row);
    connect(cancel, &QPushButton::clicked, &dlg, &QDialog::reject);
    connect(save, &QPushButton::clicked, &dlg, [&] {
        if (!edit->toPlainText().trimmed().isEmpty()) dlg.accept();
    });
    connect(new QShortcut(QKeySequence(QStringLiteral("Ctrl+Return")), &dlg), &QShortcut::activated, save, &QPushButton::click);
    edit->setFocus();
    if (dlg.exec() != QDialog::Accepted)
        return;

    const QString pushRev = push ? QStringLiteral("HEAD~%1").arg(below) : QString();
    m_repo->reword(id, edit->toPlainText(), [this, pushRev](bool ok) {
        if (ok && !pushRev.isEmpty()) m_repo->pushPart(pushRev, false);
    });
}

// How many commits sit above `id` when it is the next commit a push sends (the
// oldest one the upstream lacks); -1 when it is not.
int MainWindow::nextToPush(const QString &id) const {
    const CommitModel *model = m_repo->commits();
    const auto &chain = model->movable();
    const int ahead = m_repo->ahead();
    if (m_repo->upstream().isEmpty() || ahead < 1 || ahead > int(chain.size()) || model->idAt(chain[ahead - 1]) != id)
        return -1;

    return ahead - 1;
}

// Dev aid: letters as plain keys, '<' and '>' as Alt+Up / Alt+Down, into the
// diff or the rebase list, whichever is showing.
void MainWindow::sendDemoKeys(const QString &keys) {
    QWidget *target = m_center->currentWidget() == m_rebase ? static_cast<QWidget *>(m_rebase->findChild<RebaseList *>()) : m_diff->area();
    if (!target) return;
    for (QChar c : keys) {
        const bool move = c == QLatin1Char('<') || c == QLatin1Char('>');
        const int key = move ? (c == QLatin1Char('<') ? Qt::Key_Up : Qt::Key_Down) : Qt::Key_A + (c.toUpper().unicode() - 'A');
        QKeyEvent ev(QEvent::KeyPress, key, move ? Qt::AltModifier : Qt::NoModifier, move ? QString() : QString(c));
        QApplication::sendEvent(target, &ev);
    }
}

// A rebase todo lists every commit it keeps: one made since the history was
// loaded would be dropped. Also refused while another git command runs.
bool MainWindow::historyRewriteRefused(const QString &tip, const QString &what, bool reorder) {
    if (!m_repo->opRunning() && m_repo->headIs(tip)) return false;
    if (reorder) m_commits->endReorder(); // only its own: another reorder may be the command running
    QMessageBox::information(this, what,
        m_repo->opRunning() ? QStringLiteral("Another git command is running. Try again when it is done.")
                            : QStringLiteral("The branch changed since the history was shown. Try again on the new history."));
    return true;
}

// The selected commits become one: the oldest takes the others' changes and
// all their messages, oldest first; the commits above are picked as they were.
// Only unpushed commits of the current branch, one after another.
void MainWindow::squash(const QList<int> &rows) {
    CommitModel *model = m_repo->commits();
    const std::vector<int> &chain = model->movable();
    std::vector<int> at;
    for (const int r : rows) {
        const auto it = std::find(chain.begin(), chain.end(), r);
        if (it == chain.end()) return;
        at.push_back(int(it - chain.begin()));
    }
    std::sort(at.begin(), at.end());
    if (at.empty() || at.back() - at.front() + 1 != int(at.size())) return; // a gap would fold in the commits between
    const int oldest = at.back();
    const QString base = oldest + 1 < int(chain.size()) ? model->idAt(chain[oldest + 1]) : model->movableBase();
    QStringList ids, squashed;
    for (int i = 0; i <= oldest; ++i) ids << model->idAt(chain[i]);
    for (int i = at.front(); i <= oldest; ++i) squashed << model->idAt(chain[i]);
    const QString tip = ids.front();
    if (historyRewriteRefused(tip, QStringLiteral("Squash"))) return;
    QtConcurrent::run([root = m_repo->path(), squashed] { return gitload::messages(root, squashed); })
        .then(this, [this, base, ids, squashed, tip, root = m_repo->path()](const QStringList &msgs) {
            if (m_repo->path() != root || msgs.size() != squashed.size() || historyRewriteRefused(tip, QStringLiteral("Squash"))) return;
            QStringList oldestFirst(msgs.crbegin(), msgs.crend());
            QVariantList items;
            for (const QString &id : ids) {
                const int k = int(squashed.indexOf(id));
                if (k < 0)
                    items << QVariantMap{{"id", id}, {"action", "pick"}};
                else if (k == squashed.size() - 1)
                    items << QVariantMap{{"id", id}, {"action", "pick"}, {"message", oldestFirst.join(QStringLiteral("\n\n"))}, {"original", msgs[k]}};
                else
                    items << QVariantMap{{"id", id}, {"action", "fixup"}};
            }

            // the result keeps the oldest one's author and date: the reload finds it by them
            const int result = m_repo->commits()->indexOf(squashed.back());
            m_selectedID = squashed.back();
            rememberSelected(result);
            m_repo->rebase(base, items, {}, {});
        });
}

// Asked in a dialog: a popup menu opened after the conflict check, outside
// any click, is never shown on Wayland, and the next click put the drop back.
bool MainWindow::confirmConflictingReorder(const gitload::PickConflict &conflict) {
    if (qEnvironmentVariableIsSet("TOWEL_DEMO_SCRIPT")) return qEnvironmentVariableIsSet("TOWEL_DEMO_FORCE"); // a scripted run puts it back, or goes on with TOWEL_DEMO_FORCE
    const int shown = std::min<int>(int(conflict.paths.size()), 4);
    QStringList lines = conflict.paths.mid(0, shown);
    if (conflict.paths.size() > shown) lines << QStringLiteral("and %1 more").arg(conflict.paths.size() - shown);
    QMessageBox box(QMessageBox::Question, QStringLiteral("Reorder"),
        QStringLiteral("This order conflicts at \u201c%1\u201d").arg(conflict.commit.left(60)), QMessageBox::NoButton, this); // quotes
    box.setInformativeText(lines.join(QLatin1Char('\n')));
    QPushButton *go = box.addButton(QStringLiteral("Reorder and resolve the conflicts"), QMessageBox::AcceptRole);
    box.setDefaultButton(box.addButton(QStringLiteral("Put it back"), QMessageBox::RejectRole));
    box.exec();

    return box.clickedButton() == go;
}

void MainWindow::runDemo() {
    // TOWEL_DEMO_SCRIPT="stage:a.txt;open:staged:a.txt;key:jjs;commit:message" runs steps 900 ms apart
    const QStringList steps = qEnvironmentVariable("TOWEL_DEMO_SCRIPT").split(QLatin1Char(';'), Qt::SkipEmptyParts);
    for (int k = 0; k < steps.size(); ++k) {
        QTimer::singleShot(1500 + 900 * k, this, [this, step = steps[k]] { demoStep(step); });
    }
    const QString row = qEnvironmentVariable("TOWEL_DEMO_ROW");
    const QString file = qEnvironmentVariable("TOWEL_DEMO_FILE");
    const QString search = qEnvironmentVariable("TOWEL_DEMO_SEARCH");
    QTimer::singleShot(1200, this, [=, this] {
        if (!search.isEmpty()) m_search->setText(search);
        if (!row.isEmpty()) m_commits->setCurrent(row.toInt());
        if (!file.isEmpty())
            QTimer::singleShot(600, this, [=, this] {
                const QVariantList files = m_repo->details().value("files").toList();
                if (files.size() > file.toInt()) showFile(files[file.toInt()].toMap());
            });
    });
}

// One step of TOWEL_DEMO_SCRIPT (a dev aid: TOWEL_DEMO_SCRIPT="stage:a.txt;key:j" runs steps 900 ms apart).
void MainWindow::demoStep(const QString &step) {
    const QString arg = step.section(QLatin1Char(':'), 1);
    if (step.startsWith(QLatin1String("stage:")))
        m_repo->stage({arg});
    else if (step.startsWith(QLatin1String("unstage:")))
        m_repo->unstage({arg});
    else if (step == QLatin1String("stageall"))
        m_repo->stageAll();
    else if (step == QLatin1String("undo"))
        m_repo->undo();
    else if (step.startsWith(QLatin1String("rebase:")))
        startRebase(arg); // then key: steps go to the list
    else if (step.startsWith(QLatin1String("drag"))) // drag:from:to rows of the graph, draghold: without letting go
        m_commits->demoDrag(arg.section(QLatin1Char(':'), 0, 0).toInt(), arg.section(QLatin1Char(':'), 1, 1).toInt(), step.startsWith(QLatin1String("drag:")));
    else if (step.startsWith(QLatin1String("hover"))) // hover:n rests the mouse on graph row n, hoverpush:n on its push button
        m_commits->demoHover(arg.toInt(), step.startsWith(QLatin1String("hoverpush:")));
    else if (step.startsWith(QLatin1String("shift:"))) // shift:n extends the graph selection to row n, as Shift+click
        m_commits->extendTo(arg.toInt());
    else if (step == QLatin1String("squash")) // the selected commits, as the menu's Squash
        squash(m_commits->selection());
    else if (step == QLatin1String("rebasego"))
        m_rebase->findChildren<QPushButton *>().last()->click();
    else if (step.startsWith(QLatin1String("pushto:"))) pushUpTo(arg);
    else if (step.startsWith(QLatin1String("pushonly:"))) m_repo->pushPart(arg, true);
    else if (step.startsWith(QLatin1String("compare:"))) setCompare(arg); // full sha or WIP, as a Ctrl+click
    else if (step.startsWith(QLatin1String("hide:")) || step.startsWith(QLatin1String("solo:"))) // hide:refs/heads/x
        step.startsWith(QLatin1String("hide:")) ? m_repo->setRefHidden(arg, true) : m_repo->setRefSolo(arg, true);
    else if (step.startsWith(QLatin1String("repo:"))) // repo:/path opens it in a new tab, tab:n switches
        openRepo(arg);
    else if (step.startsWith(QLatin1String("tab:")))
        switchRepo(m_tabs->pathAt(arg.toInt()));
    else if (step.startsWith(QLatin1String("resolve:"))) // resolve:path opens the resolver, side:n:c picks (0 ours, 1 theirs, 2 both)
        emit m_commitPanel->resolveConflict(arg);
    else if (step.startsWith(QLatin1String("side:")))
        m_conflict->chooseConflict(arg.section(QLatin1Char(':'), 0, 0).toInt(), arg.section(QLatin1Char(':'), 1).toInt());
    else if (step == QLatin1String("savec"))
        m_conflict->saveNow();
    else if (step.startsWith(QLatin1String("palette:"))) // palette:text opens it with text typed
        m_palette->open(paletteCommands(), arg);
    else if (step.startsWith(QLatin1String("blame:"))) showBlame({{"path", arg}}, shownTip());
    else if (step.startsWith(QLatin1String("pick:")))
        gitThen(QStringLiteral("Cherry-pick"), {QStringLiteral("cherry-pick"), arg}, {}, {}, {}, QStringLiteral("cherry-pick"));
    else if (step.startsWith(QLatin1String("mixed:")))
        gitThen(QStringLiteral("Reset (mixed)"), {QStringLiteral("reset"), QStringLiteral("--mixed"), arg}, {}, {}, {}, QStringLiteral("reset"), QStringLiteral("--mixed"));
    else if (step.startsWith(QLatin1String("checkout:"))) // checkout:remote:origin/x
        checkout({{"kind", arg.section(QLatin1Char(':'), 0, 0)}, {"name", arg.section(QLatin1Char(':'), 1)}});
    else if (step == QLatin1String("redo")) m_repo->redo();
    else if (step.startsWith(QLatin1String("amend:")))
        m_repo->commit(arg, true);
    else if (step == QLatin1String("unstageall"))
        m_repo->unstageAll();
    else if (step.startsWith(QLatin1String("commit:")))
        m_repo->commit(arg, false);
    else if (step.startsWith(QLatin1String("rows:"))) // rows:4-9 selects diff rows (header rows count)
        m_diff->area()->selectRows(arg.section(QLatin1Char('-'), 0, 0).toInt(), arg.section(QLatin1Char('-'), 1).toInt());
    else if (step.startsWith(QLatin1String("zoom:")))
        zoomBy(arg.toInt());                         // zoom:3 = three Ctrl+scroll notches
    else if (step.startsWith(QLatin1String("key:"))) // e.g. key:jjs: keystrokes into the diff
        sendDemoKeys(arg);
    else if (step.startsWith(QLatin1String("open:"))) {
        const QString mode = arg.section(QLatin1Char(':'), 0, 0), path = arg.section(QLatin1Char(':'), 1);
        for (const QVariant &v : m_commitPanel->files(mode))
            if (v.toMap().value("path").toString() == path) showFile(v.toMap(), mode);
    }
}
