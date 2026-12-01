#pragma once
#include <QTabBar>

// One tab per repository the user has open, in the top bar. Only the current
// one is loaded: switching reloads, so ten tabs cost what one does. The tabs
// and their order are remembered between runs.
class RepoTabs : public QTabBar {
    Q_OBJECT
public:
    explicit RepoTabs(QWidget *parent);

    // A repository finished loading: select its tab, adding one if it has none.
    void showRepo(const QString &path, const QString &name);
    QString pathAt(int i) const { return tabData(i).toString(); }
    void step(int delta); // Ctrl+Tab / Ctrl+Shift+Tab
    void closeCurrent();  // Ctrl+W
    void loadFailed();    // the switch didn't happen: back to the loaded repository's tab

signals:
    void switchTo(const QString &path); // the user picked another tab, or closed the current one

protected:
    void mousePressEvent(QMouseEvent *e) override;

private:
    void requestSwitch(const QString &path);
    void highlight(); // the tab being loaded, else the loaded one
    void save() const;
    void closeAt(int i);
    void fitCloseButtons();
    QString m_current, m_pending; // loaded; asked for and still loading
};
