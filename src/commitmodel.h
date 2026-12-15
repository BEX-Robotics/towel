#pragma once
#include "data.h"
#include "gitutil.h"
#include <QCache>
#include <QHash>
#include <QObject>
#include <atomic>
#include <map>
#include <memory>

// Refs pointing at one commit, grouped the way GitKraken shows them:
// local "main" and "origin/main" become one pill with two icons.
struct RefGroup {
    QString name;
    bool local = false, remote = false, tag = false, current = false, head = false;
};

// The remote of an upstream such as "origin/main"; "origin" when there is none.
inline QString homeRemote(const QString &upstream) {
    return upstream.isEmpty() ? QStringLiteral("origin") : upstream.section(QLatin1Char('/'), 0, 0);
}

// History. Holds only the compact graph rows; commit titles are read from git
// on demand for rows being painted (with a small cache).
class CommitModel : public QObject {
    Q_OBJECT
public:
    explicit CommitModel(QObject *parent = nullptr);
    ~CommitModel() override;

    void setData(const QString &root, LoadResult &res);

    int count() const { return int(m_rows.size()); }
    const CommitRow *row(int i) const { return (i >= 0 && i < int(m_rows.size())) ? &m_rows[i] : nullptr; }
    const Edge *edgesOf(const CommitRow *r) const { return m_edges.data() + r->edgeStart; }
    QString authorOf(const CommitRow *r) const { return r->wip ? QString() : m_names.value(int(r->author)); }
    QString emailOf(const CommitRow *r) const { return r->wip ? QString() : m_emails.value(int(r->author)); }
    QString summary(int i) const { return text(i).summary; }
    QString body(int i) const { return text(i).body; }
    const QList<RefGroup> &refs(int i) const;
    int wipCount() const { return m_wipCount; }
    int lanes() const { return m_lanes; }

    // Lines added plus removed against the first parent, binary files and the
    // ones the commit's .gitattributes marks linguist-generated or -vendored
    // left out. -1 for merges, and until a worker has counted it: asking
    // queues the row, blastReady follows.
    int blast(int row);

    // The rows a drag may reorder (the current branch's unpushed commits, newest
    // first; see gitload's findMovable), and the commit under the oldest of them
    // (empty: it is the root).
    const std::vector<int> &movable() const { return m_movable; }
    QString movableBase() const { return m_movableBase; }

    int indexOf(const QString &id) const;
    int rewrittenAs(qint64 when, const QString &author, int near) const; // the row with that author time and author, current branch first, then nearest `near`; -1: none
    QString idAt(int i) const { return row(i) ? m_rows[i].id() : QString(); }

    // Background search over messages, authors, SHAs and refs; "file:path"
    // finds a file's history, "code:text" the commits adding or removing text.
    void search(const QString &q);
    bool searching() const { return m_searching; }
    bool isHit(int i) const { return !m_searching || (i < int(m_hits.size()) && m_hits[i]); }
    const QList<int> &hits() const { return m_hitList; }

signals:
    void reset();
    void searchFinished();
    void blastReady();

private:
    struct Text {
        QString summary, body;
    };
    const Text &text(int row) const;

    QString m_root;
    std::vector<CommitRow> m_rows;
    std::vector<Edge> m_edges;
    QStringList m_names, m_emails;
    QHash<int, QList<RefGroup>> m_refs;
    std::vector<std::pair<RawOid, int>> m_sorted;
    int m_wipCount = 0;
    int m_lanes = 1;
    std::vector<int> m_movable;
    QString m_movableBase;

    mutable GRepo m_repo;
    mutable QCache<int, Text> m_text{4000};
    Text m_empty = {};

    void countBlast();
    void stopBlast();
    static constexpr size_t blastBatch = 64; // at most a few screens of rows per count
    std::map<RawOid, int> m_blastCache;      // by commit, so it outlives a reload; ~70 bytes a commit seen
    std::vector<RawOid> m_blastWant;
    std::shared_ptr<std::atomic<bool>> m_blastStop = std::make_shared<std::atomic<bool>>(false);
    bool m_blastBusy = false;

    std::vector<char> m_hits;
    QList<int> m_hitList;
    bool m_searching = false;
    quint64 m_searchGen = 0;
    std::shared_ptr<std::atomic<quint64>> m_searchLive = std::make_shared<std::atomic<quint64>>(0); // m_searchGen, for workers
    void searchLog(const QString &q, quint64 gen);
    void applyHits(quint64 gen, std::vector<char> hits);
};
