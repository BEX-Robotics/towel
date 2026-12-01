#include "repotabs.h"
#include "theme.h"

#include <QDir>
#include <QMouseEvent>
#include <QSettings>
#include <QShortcut>
#include <QTimer>
#include <QToolButton>

RepoTabs::RepoTabs(QWidget *parent) : QTabBar(parent) {
    setDrawBase(false);
    setExpanding(false);
    setMovable(true);
    setUsesScrollButtons(true);
    setElideMode(Qt::ElideRight);
    setFocusPolicy(Qt::NoFocus);
    setFont(theme::uiFont(13));
    for (const QString &path : QSettings().value("openTabs").toStringList()) {
        const int i = addTab(QDir(path).dirName());
        setTabData(i, path);
        setTabToolTip(i, QDir::toNativeSeparators(path));
    }
    fitCloseButtons();
    connect(this, &QTabBar::tabBarClicked, this, [this](int i) {
        if (i >= 0) requestSwitch(pathAt(i));
    });
    connect(this, &QTabBar::tabMoved, this, &RepoTabs::save);
    QWidget *win = parent->window();
    connect(new QShortcut(QKeySequence(QStringLiteral("Ctrl+Tab")), win), &QShortcut::activated, this, [this] { step(1); });
    connect(new QShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+Tab")), win), &QShortcut::activated, this, [this] { step(-1); });
    connect(new QShortcut(QKeySequence(QStringLiteral("Ctrl+W")), win), &QShortcut::activated, this, &RepoTabs::closeCurrent);
}

void RepoTabs::requestSwitch(const QString &path) {
    if (path == (m_pending.isEmpty() ? m_current : m_pending)) return highlight();
    m_pending = path;
    highlight();
    emit switchTo(path);
}

void RepoTabs::highlight() {
    const QString want = m_pending.isEmpty() ? m_current : m_pending;
    for (int i = 0; i < count(); ++i)
        if (pathAt(i) == want) setCurrentIndex(i);
}

void RepoTabs::loadFailed() {
    m_pending.clear();
    highlight();
    QTimer::singleShot(0, this, &RepoTabs::highlight); // a refusal inside the click: QTabBar selects the tab after it
}

// Left button switches, middle closes, as in a browser; right does nothing.
void RepoTabs::mousePressEvent(QMouseEvent *e) {
    if (e->button() == Qt::MiddleButton) return closeAt(tabAt(e->position().toPoint()));
    if (e->button() == Qt::LeftButton) QTabBar::mousePressEvent(e);
}

void RepoTabs::showRepo(const QString &path, const QString &name) {
    m_current = path;
    m_pending.clear();
    int i = 0;
    while (i < count() && pathAt(i) != path) ++i;
    if (i == count()) {
        i = insertTab(currentIndex() + 1, name); // beside the one it was opened from, as a browser does
        setTabData(i, path);
        setTabToolTip(i, QDir::toNativeSeparators(path));
    }
    setTabText(i, name);
    setCurrentIndex(i);
    fitCloseButtons();
    save();
}

void RepoTabs::step(int delta) {
    if (count() < 2) return;
    requestSwitch(pathAt((currentIndex() + delta + count()) % count()));
}

void RepoTabs::closeCurrent() { closeAt(currentIndex()); }

// Closing the loaded tab moves to its neighbour, closing the one still loading
// stays where the loaded one is, closing another just drops it.
void RepoTabs::closeAt(int i) {
    if (count() < 2 || i < 0) return;
    const QString path = pathAt(i);
    removeTab(i);
    fitCloseButtons();
    save();
    if (path == m_pending) {
        m_pending.clear();
        emit switchTo(m_current); // reopening it drops the load in flight
    } else if (path == m_current)
        requestSwitch(pathAt(std::min(i, count() - 1)));
    else
        highlight();
}

// A small drawn × on each tab, none when only one is left: there is always a repository.
void RepoTabs::fitCloseButtons() {
    for (int i = 0; i < count(); ++i) {
        QWidget *old = tabButton(i, QTabBar::RightSide);
        if (count() < 2) {
            if (old) setTabButton(i, QTabBar::RightSide, 0);
            delete old;
            continue;
        }
        if (old) continue;
        auto *b = new QToolButton(this);
        b->setIcon(theme::toolIcon(theme::Icon::Close));
        b->setIconSize(QSize(theme::z(10), theme::z(10)));
        b->setFixedSize(theme::z(18), theme::z(18));
        b->setStyleSheet(QStringLiteral("QToolButton { padding: 0; border: none; border-radius: 4px; }"));
        b->setToolTip(QStringLiteral("Close tab · Ctrl+W"));
        b->setFocusPolicy(Qt::NoFocus);
        connect(b, &QToolButton::clicked, this, [this, b] {
            for (int k = 0; k < count(); ++k)
                if (tabButton(k, QTabBar::RightSide) == b) return closeAt(k);
        });
        setTabButton(i, QTabBar::RightSide, b);
    }
}

void RepoTabs::save() const {
    QStringList paths;
    for (int i = 0; i < count(); ++i) paths << pathAt(i);
    QSettings().setValue("openTabs", paths);
}
