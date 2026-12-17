#pragma once
#include <QFileSystemWatcher>
#include <QTimer>
#include <QProcess>
#include <QProcessEnvironment>
#include <QSet>
#include <atomic>
#include <functional>
#include <memory>
#include <optional>
#include "commitmodel.h"
#include "diffdoc.h"
#include <QObject>
#include <QVariantMap>

// The open repository: history model, details, diffs and git operations.
class Repo : public QObject {
    Q_OBJECT

public:
    static Repo *instance();
    static QString currentPath();

    QString path() const { return m_path; }
    QString name() const { return m_name; }
    QString head() const { return m_head; }
    bool detached() const { return m_detached; }
    QString upstream() const { return m_upstream; }
    int ahead() const { return m_ahead; }
    int behind() const { return m_behind; }
    QVariantList branches() const { return m_branches; }
    QVariantList tags() const { return m_tags; }
    QVariantList stashes() const { return m_stashes; }
    QVariantList worktrees() const { return m_worktrees; }
    QVariantList pulls() const { return m_pulls; } // open pull requests, through gh
    void loadPulls();
    int lanes() const { return m_lanes; }
    bool isOpen() const { return !m_path.isEmpty(); }
    bool loading() const { return m_loading; }
    bool openingOther() const { return m_loading && m_loadPath != m_path; } // a switch to another repository is loading
    QString error() const { return m_error; }
    CommitModel *commits() { return &m_commits; }
    const DiffDoc &diff() const { return m_diff; }
    QVariantMap details() const { return m_details; }
    bool diffLoading() const { return m_diffLoading; }
    bool opRunning() const { return m_opRunning; }
    QString opLabel() const { return m_opLabel; }
    QString opOutput() const { return m_opOutput; }
    bool opFailed() const { return m_opFailed; }
    bool opCanForce() const { return m_opCanForce; }

    void open(const QString &pathOrURL);
    void refresh();
    void checkChanged();
    void watchGitDir(); // inotify on .git so commits/pushes from elsewhere show up while in the background
    void loadDetails(const QString &id);

    // Branches left out of the graph, or the only ones drawn (solo); kept per repository.
    // Refs are full names ("refs/heads/x"). Each change saves and reloads.
    const GraphFilter &graphFilter() const { return m_filter; }
    void setRefHidden(const QString &ref, bool hidden);
    void setRefSolo(const QString &ref, bool solo);
    void clearGraphFilter();

    void loadDiff(const QString &id, const QString &path, const QString &oldPath, bool full);
    void loadAllDiffs(const QString &id, bool full); // every file of the change, one after another
    void loadBlame(const QString &id, const QString &path); // shown as the diff
    void clearDiff();
    void copy(const QString &text);
    QString dateString(qint64 ms) const;

    void pull();
    void push(bool force = false);

    // push the branch's commits up to unpushed commit `rev`; with `only`, first move it to sit
    // right on the remote tip and push just it. Fetches first and, when the remote moved on,
    // rebases onto it. Checks run on a worker; nothing is rewritten or pushed when they fail.
    void pushPart(const QString &rev, bool only, const QString &fingerprint = {});
    void fetch();
    void fetchQuietly();
    void pullFastForward(); // only a fast-forward to the fetched upstream, never a stash or rebase

    // asked before a partial push rebases onto a remote branch that moved on; false cancels
    enum class PullAnswer { Cancel, Pull, Force };

    // canForce: the whole branch is being pushed, so overwriting the remote is an option
    void setAskPull(std::function<PullAnswer(const QString &remoteBranch, int commits, bool canForce)> ask) { m_askPull = std::move(ask); }
    void dismissOp();

    // any other git command, shown in the status strip; refreshes afterwards
    // undoLabel: record in the undo journal (undo resets back with --keep)
    // undoMode: how undo moves back: "--keep" (drops the commits' changes), "--soft", "--mixed"
    void run(const QString &label, const QStringList &args, const QString &undoLabel = {}, const QString &undoMode = QStringLiteral("--keep")) {
        if (!undoLabel.isEmpty()) journalBegin(undoLabel, undoMode);
        runGit(label, args);
    }
    QString sequencerState() const;

    // gh (GitHub's command-line tool) in the repository, shown and refreshed like a git command
    void runGh(const QString &label, const QStringList &args) { runGit(label, args, {}, nullptr, {}, false, QStringLiteral("gh")); }

    // interactive rebase: commits from `from` (inclusive) up to HEAD, newest first:
    // {id, summary, message, author, email}. Empty + *err when not possible.
    QVariantList rebasePlanFrom(const QString &from, QString *err, QString *base);
    bool headIs(const QString &id) const { return headRef().second == id; } // HEAD is that commit, as of now on disk

    // items newest first: {id, action: pick|squash|fixup|drop, message (final, for pick rows)}
    void rebase(const QString &base, const QVariantList &items, const QStringList &extra = {}, const std::function<void(bool)> &done = {}); // "cherry-pick", "revert", "merge", "rebase" or ""

    // 0 = not rewordable, 1 = rewordable (local only), 2 = rewordable but already pushed
    int rewordState(const QString &id);
    void rewriteCommit(const QString &id, const QByteArray &patch, const QStringList &flags, const QString &label, bool keep); // an unpushed commit without part of its change
    void applyToFiles(const QByteArray &patch, const QStringList &flags, const QString &label); // to the working files, uncommitted
    void reword(const QString &id, const QString &message, const std::function<void(bool)> &done = {});

    // commit panel
    QVariantMap status() const { return m_status; }
    void loadStatus();
    void stage(const QStringList &paths);
    void unstage(const QStringList &paths);
    void stageAll();
    void unstageAll();

    // stage (staged=false) or unstage (staged=true) only these changed lines of a file
    void applyLines(const QStringList &paths, bool staged, const QSet<int> &selDel, const QSet<int> &selAdd);
    void commit(const QString &message, bool amend);
    QString headID() const;
    QString branch() const { return m_branch; } // "" when detached
    QString headMessage() const;
    bool indexBusy() const { return m_indexBusy; }

    // undo journal: ref moves done through Towel (commit, amend, reword, pull)
    QString undoLabel() const; // "" if nothing to undo
    QString redoLabel() const;
    void undo();
    void redo();

signals:
    void loadedChanged();
    void loadingChanged();
    void errorChanged();
    void detailsChanged();
    void heightReady(const QString &id, int height); // after detailsChanged: a whole-history walk
    void diffLoadingChanged();
    void diffChanged();
    void opChanged();
    void opFinished(bool ok);
    void statusChanged();
    void pullsChanged();
    void indexOpFailed(const QString &message);
    void committed();
    void undoChanged();
    void restoreMessage(const QString &message); // after undoing a commit

private:
    QString shortID(const QString &rev) const; // a revision as the 8 hex digits of its commit
    void loadDoc(std::function<DiffDoc()> load);
    void onSwitched();
    QProcess *m_pullsProc = 0; // gh pr list, while it runs
    void saveGraphFilter(const GraphFilter &f);
    GraphFilter m_filter = {};
    QString m_loadPath; // what the latest open() asked for
    explicit Repo(QObject *parent = nullptr);

    void rebaseThenPush(const QString &tracking, int depth, const QString &fingerprint, bool only);

    // done: called once with the result when this git command ends (not when it fails to start)
    // program: git, or another tool that works on the repository the same way (gh)
    void runGit(const QString &label, const QStringList &args, const QByteArray &input = {}, const QProcessEnvironment *env = nullptr,
        const std::function<void(bool)> &done = {}, bool partialPush = false, const QString &program = QStringLiteral("git"));
    struct IndexJob {
        QStringList args;
        QByteArray input;

        // computes args + input on a worker right before running; sets err to fail
        std::function<void(QStringList &args, QByteArray &input, QString &err)> gen;
    };
    void indexOp(const QStringList &args, const QByteArray &input);
    void runIndexJob(const QStringList &args, const QByteArray &input);
    void failIndexOp(const QString &out);
    void pumpIndexOps();
    void setOp(bool running, const QString &label, const QString &out, bool failed);
    struct UndoEntry {
        QString label, ref, before, after, message;
        QString mode = QStringLiteral("--soft"); // how to reset back / forward
    };
    void journalBegin(const QString &label, const QString &mode);
    void journalEnd(bool ok);
    void moveRef(const UndoEntry &e, bool back);
    QPair<QString, QString> headRef() const; // ref name ("HEAD" when detached), oid

    void watchRefFolders();
    QFileSystemWatcher *m_watcher = 0;
    QString m_watchedGitDir, m_watchedCommonDir;
    bool m_rescanRefs = false;
    QTimer *m_watchDebounce = 0;
    CommitModel m_commits;
    DiffDoc m_diff = {};
    std::function<PullAnswer(const QString &, int, bool)> m_askPull;
    std::function<void()> m_afterFetch; // a git command clicked during a background fetch
    bool m_bgFetching = false;
    QString m_path, m_name, m_head, m_upstream, m_fingerprint, m_branch;
    bool m_detached = false;
    int m_ahead = 0, m_behind = 0, m_lanes = 1;
    QVariantList m_branches, m_tags, m_stashes, m_worktrees, m_pulls;
    bool m_loading = false;
    QString m_error;
    QVariantMap m_details;
    bool m_diffLoading = false;
    quint64 m_loadGen = 0, m_detailsGen = 0, m_diffGen = 0;
    std::shared_ptr<std::atomic<quint64>> m_detailsLive = std::make_shared<std::atomic<quint64>>(0); // m_detailsGen, for workers
    bool m_checking = false;
    QVariantMap m_status;
    bool m_hasHead = true;
    quint64 m_statusGen = 0;
    bool m_indexBusy = false;
    bool m_settling = false; // index op done, waiting for the status reload
    QList<IndexJob> m_indexQueue;

    std::optional<UndoEntry> m_pending;
    QList<UndoEntry> m_undo, m_redo;

    bool m_opRunning = false, m_opFailed = false, m_opCanForce = false;
    QString m_opLabel, m_opOutput;
};
