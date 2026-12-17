#pragma once
#include "diffview.h"

#include <QHash>
#include <QMainWindow>
#include <QSet>
#include <QVariantMap>
#include <vector>

namespace gitload {
struct PickConflict;
}
namespace theme {
enum class Icon;
}

class QHBoxLayout;
class QLabel;
class QMenu;
class QLineEdit;
class QPushButton;
class QDialog;
class QPlainTextEdit;
class QVBoxLayout;
class QSplitter;
class QStackedWidget;
class Cloner;
struct PaletteCommand;
class CommandPalette;
class CommitView;
class ConflictView;
class DiffView;
class DetailsPanel;
class Sidebar;
class Repo;
class CommitPanel;
class RebaseView;
class RepoTabs;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);
    bool confirmConflictingReorder(const gitload::PickConflict &conflict);
    bool historyRewriteRefused(const QString &tip, const QString &what, bool reorder = false); // reorder: a refused drop snaps back
    void squash(const QList<int> &rows);
    void cancelCommit(const QString &id);
    void rememberSelected(int row);
    void showTogether(const QList<int> &rows);
    void rangeMenu(const QList<int> &rows, const QPoint &pos);
    void runDemo(); // dev aid: TOWEL_DEMO_* env vars
    void sendDemoKeys(const QString &keys);

protected:
    void closeEvent(QCloseEvent *) override;
    bool event(QEvent *) override;
    bool eventFilter(QObject *, QEvent *) override;

private:
    QWidget *buildTopBar();
    QWidget *buildStatusStrip();
    void onLoaded();
    void onLook();
    void onSelected(int row);
    void loadOpenFile(const QString &id);
    DiffArea::Revert revertMode(const QString &id) const;
    void revertChange(const RevertWhat &w);
    void showFile(const QVariantMap &f, const QString &mode = QString());
    void onStatus();
    void closeDiff();
    void stepFile(int delta);
    void openDialog();
    void searchNext(bool back);
    void updateOp();
    void editMessage();
    void updateBranchChip();
    void updateUndo();
    void zoomBy(int steps);
    void addResetMenu(QMenu *menu, const QString &id);
    void addPushActions(QMenu *menu, const QString &id);
    void addRefActions(QMenu *menu, const QString &id);
    void addMoveActions(QMenu *menu);
    void updatePushTarget();
    void pushUpTo(const QString &id); // empty: the Push button, the whole branch
    int nextToPush(const QString &id) const;
    void addRewordHeader(QDialog *dlg, QVBoxLayout *v, const QString &id, bool pushed);
    void autoFetch(QPushButton *fetch);
    void settingMenu(QPushButton *button, const char *key, const QString &label, bool byDefault);
    void pullIfOnlyBehind();
    QSet<QString> m_autoPulled; // repository, upstream and commits behind of each automatic pull tried
    void askBeforePull();
    void recentMenu();
    void arrowIcon(QPushButton *b, theme::Icon icon);
    void commitMenu(int row, const QPoint &pos);
    void refMenu(const QVariantMap &entry, const QPoint &pos);
    void checkout(const QVariantMap &entry);
    void createBranch(const QString &at);
    void deleteBranch(const QString &name);
    void stashChanges();
    void startRebase(const QString &from);

    // run a git command; on failure whose output matches `retryIf`, ask and run `retry`
    void gitThen(const QString &label, const QStringList &args, const QString &retryIf = {}, const QString &question = {},
        const QStringList &retry = {}, const QString &undoLabel = {}, const QString &undoMode = QStringLiteral("--keep"));

    Repo *m_repo;
    CommitView *m_commits;
    DiffView *m_diff;
    DetailsPanel *m_details;
    CommitPanel *m_commitPanel;
    RebaseView *m_rebase;
    QStackedWidget *m_right;
    Sidebar *m_sidebar;
    QSplitter *m_split;
    QStackedWidget *m_center;
    QWidget *m_empty;
    QLabel *m_emptyMsg;

    QPushButton *m_repoBtn, *m_fetch, *m_pull, *m_push, *m_undoBtn;
    QLabel *m_branch, *m_hitLabel;
    QLineEdit *m_search;

    QWidget *m_strip;
    QLabel *m_opIcon, *m_opText, *m_opLast;
    QPushButton *m_opForce, *m_opToggle, *m_opClose;
    QPlainTextEdit *m_opLog;

    QString m_selectedID;
    qint64 m_selectedWhen = 0; // its author time and author, to find it again after a rewrite
    QString m_selectedAuthor;
    int m_selectedRow = 0;
    QString m_compareWith; // Ctrl+clicked second commit (or WIP); empty when not comparing
    QString shownTip() const;
    QString shownID() const; // the selected commit, or "older..newer" while comparing
    void setCompare(const QString &id);
    void onCurrentChanged(int row);
    void fileMenu(const QVariantMap &file, const QPoint &globalPos, const QString &id);
    void showBlame(const QVariantMap &file, const QString &id);
    void jumpTo(const QString &id);
    void demoStep(const QString &step);
    void addGraphFilterActions(QMenu &menu, const QVariantMap &e);
    void worktreeActions(QMenu &menu, const QVariantMap &e);
    void pullActions(QMenu &menu, const QVariantMap &e);
    void updateSidebar();
    void addWorktree(const QVariantMap &branch);
    QString graphNote() const;
    void openRepo(const QString &dir);
    void switchRepo(const QString &path);
    std::vector<PaletteCommand> paletteCommands();
    void onRepoError();
    void addRepoTabs(QWidget *bar, QHBoxLayout *h);
    RepoTabs *m_tabs = 0;
    ConflictView *m_conflict = 0;
    CommandPalette *m_palette = 0;
    QHash<QString, QString> m_tabSelection; // repository path -> the commit selected there
    void cloneDialog();
    void onCloned(bool ok, const QString &dirOrError);
    void initDialog();
    QHBoxLayout *buildStartButtons();
    Cloner *m_cloner = 0;
    QString m_blameID; // the open file shows its blame at this commit (or WIP) instead of a diff
    QTimer *m_detailsTimer = nullptr;
    QVariantMap m_openFile;
    QString m_openMode; // "" (commit file), "unstaged" or "staged"
    bool m_jumpOnHits = false;
    quint64 m_opSeq = 0; // counts ops started and finished: a "done" strip's timer closes only its own
    QString m_pushRoot = {}; // the repository of the pending push
    QString m_revertID = {}; // the diff the open file shows, for its right-click revert
    QString m_together = {}; // while commits are shown together, the details' id: "oldest^..newest", or picked "C+B+A"; else empty
    bool m_pushSettling = false; // a push ended well: the pending label goes with the next load
    int m_hitPos = -1;
    int m_idleTicks = 0;
    int m_zoomWheel = 0;
    bool m_full = false, m_splitDiff = false, m_wrap = false;
};
