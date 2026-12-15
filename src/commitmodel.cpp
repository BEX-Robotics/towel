#include "commitmodel.h"
#include "gitload.h"
#include <QCoreApplication>
#include <QProcess>
#include <QtConcurrent/QtConcurrentRun>
#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace {

// A remote branch joins the local one of its short name only on `home`, the
// current branch's upstream remote: "prod/main" stays apart from "main".
QList<RefGroup> groupRefs(const QList<RefLabel> &refs, const QString &home) {
    QList<RefGroup> groups;
    auto find = [&](const QString &name) -> int {
        for (int i = 0; i < groups.size(); ++i)
            if (!groups[i].tag && groups[i].name == name) return i;
        return -1;
    };
    for (const RefLabel &r : refs) {
        if (r.kind == QLatin1String("tag")) {
            RefGroup g = {};
            g.name = r.name;
            g.tag = true;
            groups.append(g);
            continue;
        }
        QString base = r.name;
        if (r.kind == QLatin1String("remote") && base.startsWith(home + QLatin1Char('/'))) {
            const QString shortName = base.mid(home.size() + 1);
            for (const RefLabel &o : refs)
                if (o.kind == QLatin1String("local") && o.name == shortName) base = shortName;
        }
        int gi = find(base);
        if (gi < 0) {
            RefGroup g = {};
            g.name = base;
            groups.append(g);
            gi = int(groups.size()) - 1;
        }
        RefGroup &g = groups[gi];
        if (r.kind == QLatin1String("local")) g.local = true;
        if (r.kind == QLatin1String("remote")) g.remote = true;
        if (r.kind == QLatin1String("head")) g.head = true;
        if (r.current) g.current = true;
    }
    return groups;
}

// Linguist's attributes, from the commit as well as the checkout: "path
// linguist-generated" and "path linguist-generated=true" both count.
bool generatedOrVendored(git_repository *repo, const git_oid &commit, const char *path) {
    const char *names[] = {"linguist-generated", "linguist-vendored"};
    const char *values[2] = {};
    git_attr_options opts = GIT_ATTR_OPTIONS_INIT;
    opts.flags = GIT_ATTR_CHECK_INCLUDE_COMMIT | GIT_ATTR_CHECK_NO_SYSTEM;
    opts.attr_commit_id = commit;
    if (git_attr_get_many_ext(values, repo, &opts, path, 2, names)) return false;
    auto set = [](const char *v) { return GIT_ATTR_IS_TRUE(v) || (GIT_ATTR_HAS_VALUE(v) && !std::strcmp(v, "true")); };
    return set(values[0]) || set(values[1]);
}

// See CommitModel::blast.
int linesChanged(git_repository *repo, const RawOid &id) {
    git_oid oid = {};
    std::memcpy(oid.id, id.data(), 20);
    GCommit c, parent;
    GTree tree, parentTree;
    if (git_commit_lookup(c.out(), repo, &oid) || git_commit_tree(tree.out(), c)) return -1;
    if (git_commit_parentcount(c) && (git_commit_parent(parent.out(), c, 0) || git_commit_tree(parentTree.out(), parent))) return -1;
    GDiff diff;
    if (git_diff_tree_to_tree(diff.out(), repo, parentTree, tree, nullptr)) return -1;
    git_diff_find_options find = GIT_DIFF_FIND_OPTIONS_INIT;
    find.flags = GIT_DIFF_FIND_RENAMES;
    git_diff_find_similar(diff, &find);

    int lines = 0;
    for (size_t i = 0, n = git_diff_num_deltas(diff); i < n; ++i) {
        if (generatedOrVendored(repo, oid, git_diff_get_delta(diff, i)->new_file.path)) continue;
        GPatch patch;
        size_t added = 0, removed = 0;
        if (!git_patch_from_diff(patch.out(), diff, i) && patch && !git_patch_line_stats(nullptr, &added, &removed, patch))
            lines += int(added + removed);
    }

    return lines;
}

} // namespace

void CommitModel::setData(const QString &root, LoadResult &res) {
    if (root != m_root) {
        stopBlast();
        m_blastCache.clear();
    }
    m_root = root;
    m_rows = std::move(res.rows);
    m_edges = std::move(res.edges);
    m_names = std::move(res.authorNames);
    m_emails = std::move(res.authorEmails);
    m_refs.clear();
    const QString home = homeRemote(res.upstream);
    for (auto it = res.refs.cbegin(); it != res.refs.cend(); ++it) m_refs.insert(it.key(), groupRefs(it.value(), home));
    res.refs.clear();
    m_wipCount = res.wipCount;
    m_lanes = res.lanes;
    m_sorted.clear();
    m_sorted.reserve(m_rows.size());
    for (int i = 0; i < int(m_rows.size()); ++i)
        if (!m_rows[i].wip) m_sorted.emplace_back(m_rows[i].oid, i);
    std::sort(m_sorted.begin(), m_sorted.end());
    m_movable.clear();
    for (const QString &id : std::as_const(res.movable)) m_movable.push_back(indexOf(id));
    if (std::find(m_movable.begin(), m_movable.end(), -1) != m_movable.end()) m_movable.clear(); // not all drawn: none movable
    m_movableBase = res.movableBase;
    m_text.clear();
    openRepo(m_repo, root);
    m_hits.clear();
    m_hitList.clear();
    m_searching = false;
    *m_searchLive = ++m_searchGen;
    emit reset();
}

const CommitModel::Text &CommitModel::text(int row) const {
    if (row < 0 || row >= int(m_rows.size())) return m_empty;
    if (const Text *t = m_text.object(row)) return *t;
    const CommitRow &r = m_rows[row];
    auto *t = new Text;
    if (r.wip)
        t->summary = QStringLiteral("// WIP");
    else if (m_repo) {
        git_oid oid;
        std::memcpy(oid.id, r.oid.data(), 20);
        GCommit c;
        if (git_commit_lookup(c.out(), m_repo, &oid) == 0) {
            t->summary = u8(git_commit_summary(c));
            t->body = gitload::firstBodyLine(git_commit_body(c));
        }
    }
    m_text.insert(row, t);
    return *m_text.object(row);
}

const QList<RefGroup> &CommitModel::refs(int i) const {
    static const QList<RefGroup> none;
    auto it = m_refs.constFind(i);
    return it == m_refs.constEnd() ? none : *it;
}

CommitModel::CommitModel(QObject *parent) : QObject(parent) {
    // the model outlives the event loop, so stop its workers when the app quits rather than
    // let the thread pool wait for a long git log
    connect(qApp, &QCoreApplication::aboutToQuit, this, [this] {
        stopBlast();
        *m_searchLive = 0;
    });
}

CommitModel::~CommitModel() {
    stopBlast();
    *m_searchLive = 0; // a file: or code: search kills its git
}

int CommitModel::blast(int row) {
    const CommitRow *r = this->row(row);
    if (!r || r->wip || r->merge) return -1; // a merge's diff is work done on the other side
    if (auto it = m_blastCache.find(r->oid); it != m_blastCache.end()) return it->second;
    if (std::find(m_blastWant.begin(), m_blastWant.end(), r->oid) == m_blastWant.end()) {
        // the rows painted last are the ones on screen; older wants were scrolled past
        if (m_blastWant.size() >= blastBatch) m_blastWant.erase(m_blastWant.begin());
        m_blastWant.push_back(r->oid);
    }
    if (!m_blastBusy) {
        m_blastBusy = true;
        QMetaObject::invokeMethod(this, &CommitModel::countBlast, Qt::QueuedConnection);
    }

    return -1;
}

// Drops the running count: on a repository switch and at exit.
void CommitModel::stopBlast() {
    *m_blastStop = true;
    m_blastStop = std::make_shared<std::atomic<bool>>(false);
    m_blastWant.clear();
    m_blastBusy = false;
}

// One worker at a time, over the rows painted since it last ran.
void CommitModel::countBlast() {
    std::vector<RawOid> oids = std::move(m_blastWant);
    m_blastWant.clear();
    if (oids.empty()) {
        m_blastBusy = false;
        return;
    }
    const auto stop = m_blastStop;
    QtConcurrent::run([root = m_root, oids = std::move(oids), stop]() {
        std::vector<std::pair<RawOid, int>> out;
        GRepo repo;
        const bool ok = openRepo(repo, root); // when not, -1 for all: asked once, not again on every paint
        for (size_t i = 0; i < oids.size() && !*stop; ++i) out.emplace_back(oids[i], ok ? linesChanged(repo, oids[i]) : -1);

        return out;
    }).then(this, [this, stop](const std::vector<std::pair<RawOid, int>> &counted) {
        if (*stop) return; // stopBlast already let the next count start
        for (const auto &[oid, lines] : counted) m_blastCache[oid] = lines;
        m_blastBusy = false;
        if (!m_blastWant.empty()) {
            m_blastBusy = true;
            countBlast();
        }
        emit blastReady();
    });
}

int CommitModel::rewrittenAs(qint64 when, const QString &author, int near) const {
    if (!when) return -1;
    int best = -1;
    auto score = [&](int i) { return (m_rows[size_t(i)].onHead ? 0 : 1 << 30) + std::abs(i - near); }; // ties (a scripted series in one second): the nearest
    for (int i = 0; i < int(m_rows.size()); ++i) {
        const CommitRow &r = m_rows[size_t(i)];
        if (r.wip || r.time != when || authorOf(&r) != author) continue;
        if (best < 0 || score(i) < score(best)) best = i;
    }
    return best;
}

int CommitModel::indexOf(const QString &id) const {
    if (id == QLatin1String("WIP")) return (!m_rows.empty() && m_rows[0].wip) ? 0 : -1;
    const QByteArray bytes = QByteArray::fromHex(id.toLatin1());
    if (bytes.size() != 20) return -1;
    RawOid o = {};
    std::memcpy(o.data(), bytes.constData(), 20);
    auto it = std::lower_bound(m_sorted.begin(), m_sorted.end(), o, [](const auto &e, const RawOid &k) { return e.first < k; });

    return (it != m_sorted.end() && it->first == o) ? it->second : -1;
}

void CommitModel::search(const QString &query) {
    const QString q = query.trimmed();
    const quint64 gen = ++m_searchGen;
    *m_searchLive = gen;
    if (q.startsWith(QLatin1String("file:")) || q.startsWith(QLatin1String("code:"))) return searchLog(q, gen);
    if (q.isEmpty()) {
        m_searching = false;
        m_hits.clear();
        m_hitList.clear();
        emit searchFinished();

        return;
    }
    std::vector<RawOid> oids;
    std::vector<uint32_t> authors;
    oids.reserve(m_rows.size());
    authors.reserve(m_rows.size());
    for (const auto &r : m_rows) {
        oids.push_back(r.oid);
        authors.push_back(r.wip ? UINT32_MAX : r.author);
    }
    std::vector<char> authorHit(m_names.size(), 0);
    for (int i = 0; i < m_names.size(); ++i)
        authorHit[i] = m_names[i].contains(q, Qt::CaseInsensitive) || m_emails[i].contains(q, Qt::CaseInsensitive);
    std::vector<char> refHit(m_rows.size(), 0);
    for (auto it = m_refs.cbegin(); it != m_refs.cend(); ++it)
        for (const auto &ref : it.value())
            if (ref.name.contains(q, Qt::CaseInsensitive)) refHit[it.key()] = 1;

    const QString root = m_root;
    QtConcurrent::run([q, root, oids = std::move(oids), authors = std::move(authors), authorHit = std::move(authorHit),
                          refHit = std::move(refHit)]() {
        std::vector<char> hits(oids.size(), 0);
        const QByteArray needle = q.toUtf8().toLower();
        const bool hexish = needle.size() >= 4 && QByteArray::fromHex(needle).toHex() == needle;
        GRepo r;
        const bool ok = openRepo(r, root);
        for (size_t i = 0; i < oids.size(); ++i) {
            if (authors[i] == UINT32_MAX) continue;
            if (refHit[i] || authorHit[authors[i]]) {
                hits[i] = 1;
                continue;
            }
            if (hexish && QByteArray(reinterpret_cast<const char *>(oids[i].data()), 20).toHex().startsWith(needle)) {
                hits[i] = 1;
                continue;
            }
            if (!ok) continue;
            git_oid oid;
            std::memcpy(oid.id, oids[i].data(), 20);
            GCommit c;
            if (git_commit_lookup(c.out(), r, &oid) != 0) continue;
            const char *msg = git_commit_message(c);
            if (msg && QByteArray(msg).toLower().contains(needle)) hits[i] = 1;
        }
        return hits;
    }).then(this, [this, gen](std::vector<char> hits) { applyHits(gen, std::move(hits)); });
}

void CommitModel::applyHits(quint64 gen, std::vector<char> hits) {
    if (gen != m_searchGen) return;
    m_searching = true;
    m_hits = std::move(hits);
    m_hitList.clear();
    for (int i = 0; i < int(m_hits.size()); ++i)
        if (m_hits[i]) m_hitList.append(i);
    emit searchFinished();
}

// "file:path" and "code:text": the commits git log finds, the file's history
// across renames or the commits that added or removed the text (log -S). A
// newer search kills the git it started.
void CommitModel::searchLog(const QString &q, quint64 gen) {
    const QString what = q.mid(5).trimmed();
    // the refs the graph is built from, not --all: a stash renaming the file would bend --follow
    QStringList args{QStringLiteral("log"), QStringLiteral("--branches"), QStringLiteral("--remotes"), QStringLiteral("--tags"), QStringLiteral("--format=%H")};
    if (m_repo && git_repository_head_unborn(m_repo) == 0) args << QStringLiteral("HEAD"); // a detached HEAD has no branch; an unborn one would fail
    if (q.startsWith(QLatin1String("code:")))
        args << QStringLiteral("-S") + what << QStringLiteral("--");
    else if (what.endsWith(QLatin1Char('/'))) // a folder can't be followed
        args << QStringLiteral("--") << what;
    else
        args << QStringLiteral("--follow") << QStringLiteral("--") << what;
    std::vector<RawOid> oids;
    oids.reserve(m_rows.size());
    for (const auto &r : m_rows) oids.push_back(r.oid);
    QtConcurrent::run([root = m_root, args, oids = std::move(oids), live = m_searchLive, gen]() {
        std::vector<char> hits(oids.size(), 0);
        QProcess p;
        p.setWorkingDirectory(root);
        p.start(QStringLiteral("git"), args);
        if (!p.waitForStarted(5000)) return hits;
        QByteArray out;
        while (p.state() != QProcess::NotRunning && !p.waitForFinished(100)) {
            out += p.readAllStandardOutput();
            if (*live == gen) continue;
            p.kill();
            p.waitForFinished();
            return hits;
        }
        out += p.readAllStandardOutput();
        std::vector<RawOid> found;
        for (const QByteArray &line : out.split('\n')) {
            const QByteArray bytes = QByteArray::fromHex(line.trimmed());
            if (bytes.size() != 20) continue;
            RawOid o = {};
            std::memcpy(o.data(), bytes.constData(), 20);
            found.push_back(o);
        }
        std::sort(found.begin(), found.end());
        for (size_t i = 0; i < oids.size(); ++i) hits[i] = std::binary_search(found.begin(), found.end(), oids[i]);

        return hits;
    }).then(this, [this, gen](std::vector<char> hits) { applyHits(gen, std::move(hits)); });
}
