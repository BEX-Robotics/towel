#pragma once
#include <array>
// Pure functions that read a repository. They open their own libgit2 handle,
// so they are safe to run on worker threads.
#include "data.h"
#include <QSet>
#include <QVariantMap>
#include <functional>

namespace gitload {

// A line as the diff view shows it: no line ending, tabs as 4-column stops.
QString displayText(const char *data, int size);

// filterFor: the branches to draw, asked once the repository's root is known
LoadResult loadRepo(const QString &start, const std::function<GraphFilter(const QString &root)> &filterFor = {});
QString fingerprint(const QString &root);
QVariantMap details(const QString &root, const QString &id);

// How many commits `id` and its ancestors make (git rev-list --count); 0 on
// error, or when `stale` says the answer is no longer wanted.
int height(const QString &root, const QString &id, const std::function<bool()> &stale);

DiffData fileDiff(const QString &root, const QString &id, const QString &path, const QString &oldPath, bool full);
std::vector<DiffData> allDiffs(const QString &root, const QString &id, bool full); // every file of a change
DiffData blame(const QString &root, const QString &id, const QString &path); // id WIP: the working tree's file
QString firstBodyLine(const char *body);

// Working tree state for the commit panel: lists of file maps
// {path, oldPath, dir, file, status, untracked}. Also returns the fingerprint.
struct WorkStatus {
    QVariantList unstaged, staged, conflicted;
    QString fingerprint, error;
    bool hasHead = false;
};

WorkStatus workStatus(const QString &root);

// Patch containing only the selected changed lines of one file, for
// `git apply --cached` (reverse=false, mode "unstaged") or `--cached --reverse`
// (reverse=true, mode "staged"). selDel / selAdd hold old / new line numbers.
// Empty result + *err set on failure; *wholeFile set when partial staging is not
// possible (untracked, renamed, binary) and the caller should stage the file.
QByteArray partialPatch(const QString &root, const QString &id, const QString &path, const QString &oldPath, const QSet<int> &selDel,
    const QSet<int> &selAdd, bool reverse, QString *err, bool *wholeFile); // reverse: the new side is the one git checks
QByteArray filePatch(const QString &root, const QString &id, const QString &path, const QString &oldPath, QString *err); // a file's whole change
QByteArray lineEditPatch(const QString &root, const QString &id, const QString &path, const QString &oldPath, int oldNo, int newNo, const std::array<int, 4> &run,
    QString *err); // one change inside an edited line put back
QByteArray imageBytes(const QString &root, const QString &spec); // "blob/<oid>" or "file/<relpath>"

// A rebase that picks `ids` (newest first) onto `base` (empty: the root),
// played out in memory: the first commit that would stop on a conflict, and
// the files it conflicts in. Empty when every pick applies cleanly, or when
// the check itself could not run (the rebase then finds out).
struct PickConflict {
    QString commit; // its subject
    QStringList paths;
};

PickConflict firstConflict(const QString &root, const QString &base, const QStringList &ids);

// The full messages of `ids`, in the same order; empty when one can't be read.
QStringList messages(const QString &root, const QStringList &ids);
} // namespace gitload
