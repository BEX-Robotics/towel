#include "gitload.h"
#include "gitutil.h"
#include <git2/sys/errors.h>
#include <git2/sys/mempack.h>
#include <git2/sys/odb_backend.h>

#include <QCollator>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QProcess>
#include <QRegularExpression>
#include <QUrl>
#include <algorithm>
#include <cstring>

namespace {

constexpr int paletteSize = 10;
constexpr int maxDiffLines = 40000;
constexpr int maxStatFiles = 3000;

// ---------- lane layout ----------
struct Lanes {
    struct Slot {
        bool used = false;
        git_oid oid{};
        int color = 0;
        bool reserved = false; // held for a commit further down; no line until it is reached
        bool head = true;      // the line leads down from a commit the current branch contains
    };

    // edge colour byte: palette index, high bit set when the line is off the current branch
    static quint8 edgeColor(int color, bool head) { return quint8(color | (head ? 0 : 0x80)); }
    std::vector<Slot> s;
    int next = 0;
    int width = 1;

    int newColor() {
        int c = next;
        next = (next + 1) % paletteSize;
        return c;
    }
    int freeSlot() {
        for (size_t i = 0; i < s.size(); ++i)
            if (!s[i].used) return int(i);
        s.push_back({});
        return int(s.size() - 1);
    }
    int find(const git_oid *o) const {
        for (size_t i = 0; i < s.size(); ++i)
            if (s[i].used && git_oid_equal(&s[i].oid, o)) return int(i);
        return -1;
    }

    void place(const git_oid *id, const std::vector<git_oid> &parents, CommitRow &row, std::vector<Edge> &pool, bool onHead) {
        row.edgeStart = uint32_t(pool.size());
        std::vector<int> matches;
        for (size_t i = 0; i < s.size(); ++i)
            if (s[i].used && git_oid_equal(&s[i].oid, id)) matches.push_back(int(i));

        int col, color;
        if (!matches.empty()) {
            col = matches.front();
            color = s[col].color;
        } else {
            col = freeSlot();
            color = newColor();
        }

        for (size_t i = 0; i < s.size(); ++i) {
            if (!s[i].used || s[i].reserved) continue;
            const bool m = git_oid_equal(&s[i].oid, id);
            pool.push_back({quint16(i), quint16(m ? col : int(i)), quint8(m ? 1 : 0), edgeColor(s[i].color, s[i].head)});
        }
        for (int m : matches) s[m].used = s[m].reserved = false;

        if (!parents.empty()) {
            if (col >= int(s.size())) s.resize(col + 1);
            s[col] = {true, parents[0], color, false, onHead};
            pool.push_back({quint16(col), quint16(col), 2, edgeColor(color, onHead)});
            for (size_t pi = 1; pi < parents.size(); ++pi) {
                int j = find(&parents[pi]);
                if (j >= 0) s[j].reserved = false; // a merge into the kept lane draws its line from here
                int c;
                if (j < 0) {
                    j = freeSlot();
                    c = newColor();
                    s[j] = {true, parents[pi], c, false, onHead};
                } else {
                    c = s[j].color;
                    s[j].head = s[j].head || onHead;
                }

                pool.push_back({quint16(col), quint16(j), 2, edgeColor(c, onHead)});
            }
        }
        while (!s.empty() && !s.back().used) s.pop_back();

        row.edgeCount = uint16_t(pool.size() - row.edgeStart);
        row.col = uint16_t(col);
        row.color = uint8_t(color);
        row.onHead = onHead;
        width = std::max(width, col + 1);
        for (size_t k = row.edgeStart; k < pool.size(); ++k) width = std::max(width, int(std::max(pool[k].a, pool[k].b)) + 1);
    }
};

// Which commits the current branch contains. The history walk is topological, so a commit
// comes after all its children and one pass suffices: a commit is on the branch when one of
// its children was. On an unborn branch (git checkout --orphan) no commit is on it.
class HeadSet {
public:
    explicit HeadSet(const git_oid *head) {
        if (head) m_wanted.insert(key(head));
    }

    bool take(const git_oid *id, const std::vector<git_oid> &parents) {
        if (!m_wanted.remove(key(id))) return false;

        for (const git_oid &p : parents) m_wanted.insert(key(&p));
        return true;
    }

private:
    static QByteArray key(const git_oid *o) { return QByteArray(reinterpret_cast<const char *>(o->id), 20); }
    QSet<QByteArray> m_wanted;
};

int dirtyCount(git_repository *r) {
    if (git_repository_is_bare(r)) return 0;
    git_status_options o;
    git_status_options_init(&o, GIT_STATUS_OPTIONS_VERSION);
    o.show = GIT_STATUS_SHOW_INDEX_AND_WORKDIR;
    o.flags = GIT_STATUS_OPT_INCLUDE_UNTRACKED | GIT_STATUS_OPT_EXCLUDE_SUBMODULES;
    GStatus st;
    if (git_status_list_new(st.out(), r, &o) != 0) return 0;
    return int(git_status_list_entrycount(st));
}

QString fingerprintOf(git_repository *r) {
    QCryptographicHash h(QCryptographicHash::Md5);
    GRef head;
    if (git_repository_head(head.out(), r) == 0) {
        h.addData(QByteArray(git_reference_name(head)));
        if (auto t = git_reference_target(head)) h.addData(oidStr(t).toLatin1());
    }
    GRefIter it;
    if (git_reference_iterator_new(it.out(), r) == 0) {
        git_reference *ref = nullptr;
        while (git_reference_next(&ref, it) == 0) {
            GRef g;
            g.p = ref;
            h.addData(QByteArray(git_reference_name(ref)));
            if (auto t = git_reference_target(ref)) h.addData(oidStr(t).toLatin1());
        }
    }
    if (!git_repository_is_bare(r)) {
        git_status_options o;
        git_status_options_init(&o, GIT_STATUS_OPTIONS_VERSION);
        o.flags = GIT_STATUS_OPT_INCLUDE_UNTRACKED | GIT_STATUS_OPT_EXCLUDE_SUBMODULES;
        GStatus st;
        if (git_status_list_new(st.out(), r, &o) == 0) {
            const size_t n = git_status_list_entrycount(st);
            for (size_t i = 0; i < n; ++i) {
                const git_status_entry *e = git_status_byindex(st, i);
                const git_diff_delta *d = e->index_to_workdir ? e->index_to_workdir : e->head_to_index;
                if (d && d->new_file.path) h.addData(QByteArray(d->new_file.path));
                h.addData(QByteArray::number(int(e->status)));

                // modification time catches repeated edits of the same file
                if (e->index_to_workdir && e->index_to_workdir->new_file.path) {
                    QFileInfo fi(u8(git_repository_workdir(r)) + u8(e->index_to_workdir->new_file.path));
                    h.addData(QByteArray::number(fi.lastModified().toMSecsSinceEpoch()));
                }
            }
        }
    }
    return QString::fromLatin1(h.result().toHex());
}

int kindOrder(const QString &k) {
    if (k == QLatin1String("head")) return 0;
    if (k == QLatin1String("local")) return 1;
    if (k == QLatin1String("remote")) return 2;
    return 3;
}

const char *statusLetter(git_delta_t s) {
    switch (s) {
    case GIT_DELTA_ADDED:
    case GIT_DELTA_UNTRACKED: return "A";
    case GIT_DELTA_DELETED: return "D";
    case GIT_DELTA_RENAMED: return "R";
    case GIT_DELTA_COPIED: return "C";
    case GIT_DELTA_TYPECHANGE: return "T";
    default: return "M";
    }
}

// The tree of commit `id`; false when `id` is not a commit.
bool commitTree(GTree &tree, git_repository *r, const QString &id) {
    git_oid oid = {};
    GCommit c;
    return !git_oid_fromstr(&oid, id.toLatin1().constData()) && !git_commit_lookup(c.out(), r, &oid) && !git_commit_tree(tree.out(), c);
}

// The tree before commit `id`: its first parent's; none (empty) for a root commit.
bool parentTree(GTree &tree, git_repository *r, const QString &id) {
    git_oid oid = {};
    GCommit c, p;
    if (git_oid_fromstr(&oid, id.toLatin1().constData()) || git_commit_lookup(c.out(), r, &oid))
        return false;

    return git_commit_parentcount(c) == 0 || (!git_commit_parent(p.out(), c, 0) && !git_commit_tree(tree.out(), p));
}

// "C+B+A" (newest first): what commits A, B and C change put together alone,
// the ones between them left out. Each is replayed in memory onto the tree
// before the oldest, as a cherry-pick would; nothing is written to the repo.
int pickedDiff(git_diff **out, git_repository *r, const QString &id, git_diff_options *o) {
    QStringList ids = id.split(QLatin1Char('+'));
    std::reverse(ids.begin(), ids.end());
    GPtr<git_odb, git_odb_free> odb;
    git_odb_backend *mem = nullptr;
    if (git_repository_odb(odb.out(), r) || git_mempack_new(&mem))
        return -1;

    if (git_odb_add_backend(odb, mem, 1000)) {
        mem->free(mem);
        return -1;
    }
    GTree base = {}, ours = {};
    if (!parentTree(base, r, ids.first()))
        return -1;

    git_oid tree = {};
    GPtr<git_treebuilder, git_treebuilder_free> empty; // before a root commit: the empty tree
    if (base.p)
        tree = *git_tree_id(base);
    else if (git_treebuilder_new(empty.out(), r, nullptr) || git_treebuilder_write(&tree, empty))
        return -1;

    for (const QString &sha : ids) {
        GCommit c = {}, parent = {};
        GTree theirs = {}, ancestor = {};
        GPtr<git_index, git_index_free> index;
        git_oid oid = {};
        if (git_tree_lookup(ours.out(), r, &tree) || git_oid_fromstr(&oid, sha.toLatin1().constData()) || git_commit_lookup(c.out(), r, &oid) || git_commit_tree(theirs.out(), c))
            return -1;

        if (git_commit_parentcount(c) && (git_commit_parent(parent.out(), c, 0) || git_commit_tree(ancestor.out(), parent)))
            return -1;

        if (git_merge_trees(index.out(), r, ancestor, ours, theirs, nullptr))
            return -1;

        if (git_index_has_conflicts(index)) {
            git_error_set_str(GIT_ERROR_MERGE, "These commits conflict when put together without the ones between them.");
            return -1;
        }
        if (git_index_write_tree_to(&tree, index, r))
            return -1;
    }
    if (git_tree_lookup(ours.out(), r, &tree))
        return -1;

    return git_diff_tree_to_tree(out, r, base, ours, o);
}

// "A..B": from commit A to commit B, or to the working tree when B is WIP.
// "A^..B": from before A, so a range of commits A to B together.
int compareDiff(git_diff **out, git_repository *r, const QString &id, git_diff_options *o) {
    const QString from = id.section(QStringLiteral(".."), 0, 0), to = id.section(QStringLiteral(".."), 1);
    GTree a, b;
    const bool before = from.endsWith(QLatin1Char('^'));
    if (!(before ? parentTree(a, r, from.chopped(1)) : commitTree(a, r, from)))
        return -1;

    if (to == QLatin1String("WIP")) {
        o->flags |= GIT_DIFF_INCLUDE_UNTRACKED | GIT_DIFF_RECURSE_UNTRACKED_DIRS | GIT_DIFF_SHOW_UNTRACKED_CONTENT;
        return git_diff_tree_to_workdir_with_index(out, r, a, o);
    }
    if (!commitTree(b, r, to)) return -1;
    return git_diff_tree_to_tree(out, r, a, b, o);
}

int makeDiff(git_diff **out, git_repository *r, const QString &id, git_diff_options *o) {
    if (id.contains(QLatin1Char('+')))
        return pickedDiff(out, r, id, o);

    int rc;
    if (id == QLatin1String("WIP:staged") || id == QLatin1String("WIP:unstaged")) {
        git_index *idx = nullptr;
        if (git_repository_index(&idx, r) != 0) return -1;
        if (id == QLatin1String("WIP:staged")) {
            GTree headTree;
            GRef head;
            if (git_repository_head(head.out(), r) == 0) {
                GObj t;
                if (git_reference_peel(t.out(), head, GIT_OBJECT_TREE) == 0) headTree.p = reinterpret_cast<git_tree *>(t.release());
            }
            rc = git_diff_tree_to_index(out, r, headTree, idx, o);
        } else {
            o->flags |= GIT_DIFF_INCLUDE_UNTRACKED | GIT_DIFF_RECURSE_UNTRACKED_DIRS | GIT_DIFF_SHOW_UNTRACKED_CONTENT;
            rc = git_diff_index_to_workdir(out, r, idx, o);
        }
        git_index_free(idx);
    } else if (id.contains(QStringLiteral(".."))) {
        rc = compareDiff(out, r, id, o);
    } else if (id == QLatin1String("WIP")) {
        GTree headTree;
        GRef head;
        if (git_repository_head(head.out(), r) == 0) {
            GObj t;
            if (git_reference_peel(t.out(), head, GIT_OBJECT_TREE) == 0) headTree.p = reinterpret_cast<git_tree *>(t.release());
        }
        o->flags |= GIT_DIFF_INCLUDE_UNTRACKED | GIT_DIFF_RECURSE_UNTRACKED_DIRS | GIT_DIFF_SHOW_UNTRACKED_CONTENT;
        rc = git_diff_tree_to_workdir_with_index(out, r, headTree, o);
    } else {
        git_oid oid;
        if (git_oid_fromstr(&oid, id.toLatin1().constData()) != 0) return -1;
        GCommit c;
        if (git_commit_lookup(c.out(), r, &oid) != 0) return -1;
        GTree t, pt;
        if (git_commit_tree(t.out(), c) != 0) return -1;
        if (git_commit_parentcount(c) > 0) {
            GCommit p;
            if (git_commit_parent(p.out(), c, 0) == 0) git_commit_tree(pt.out(), p);
        }
        rc = git_diff_tree_to_tree(out, r, pt, t, o);
    }
    if (rc != 0) return rc;
    git_diff_find_options fo;
    git_diff_find_options_init(&fo, GIT_DIFF_FIND_OPTIONS_VERSION);
    fo.flags = GIT_DIFF_FIND_RENAMES | GIT_DIFF_FIND_FOR_UNTRACKED;
    git_diff_find_similar(*out, &fo);

    return 0;
}

bool isImagePath(const QString &p) {
    static const QStringList exts = {"png", "jpg", "jpeg", "gif", "webp", "bmp", "ico", "svg", "avif", "tif", "tiff"};
    return exts.contains(QFileInfo(p).suffix().toLower());
}

// Join hard-wrapped lines into paragraphs; keep blank lines, lists, indented
// blocks and trailers (Co-Authored-By: ...) on their own lines.
QString reflow(const QString &text) {
    static const QRegularExpression keep(QStringLiteral("^(\\s|[-*•>]|\\d+[.)]\\s|[A-Z][A-Za-z]*(-[A-Za-z]+)+:\\s)"));
    QStringList out;
    QString para;
    for (const QString &line : text.split(QLatin1Char('\n'))) {
        if (line.trimmed().isEmpty()) {
            if (!para.isEmpty()) out << para, para.clear();
            out << QString();
            continue;
        }
        if (keep.match(line).hasMatch() || para.isEmpty()) {
            if (!para.isEmpty()) out << para;
            para = line;
        } else
            para += QLatin1Char(' ') + line.trimmed();
    }
    if (!para.isEmpty()) out << para;
    return out.join(QLatin1Char('\n')).trimmed();
}

// A range "A^..B" of commits shown together: both ends' summaries and how many
// commits it holds (those B has that A's parent has not).
QVariantMap rangeInfo(QVariantMap out, git_repository *r, const QString &oldest, const QString &newest) {
    out["range"] = true;
    out["from"] = oldest;
    for (const auto &[key, sha] : {std::pair{"fromSummary", oldest}, std::pair{"toSummary", newest}}) {
        git_oid oid = {};
        GCommit c = {};
        if (sha == QLatin1String("WIP"))
            out[key] = QStringLiteral("Uncommitted changes");
        else if (!git_oid_fromstr(&oid, sha.toLatin1().constData()) && !git_commit_lookup(c.out(), r, &oid))
            out[key] = u8(git_commit_summary(c));
    }
    GWalk walk = {};
    git_oid o = {}, n = {};
    GCommit c = {};
    if (newest == QLatin1String("WIP") || git_oid_fromstr(&n, newest.toLatin1().constData()) || git_oid_fromstr(&o, oldest.toLatin1().constData())
        || git_revwalk_new(walk.out(), r) || git_revwalk_push(walk, &n) || git_commit_lookup(c.out(), r, &o))
        return out;

    // not one line of history (Ctrl+clicked on two branches): the diff runs between them, no count
    if (!git_oid_equal(&n, &o) && git_graph_descendant_of(r, &n, &o) != 1)
        return out;

    for (unsigned i = 0; i < git_commit_parentcount(c); ++i) git_revwalk_hide(walk, git_commit_parent_id(c, i));
    int count = 0;
    git_oid next;
    while (!git_revwalk_next(&next, walk) && count < 100000) ++count;
    out["count"] = count;
    return out;
}

// Picked commits "C+B+A" shown together: both ends' summaries and how many.
QVariantMap pickedInfo(QVariantMap out, git_repository *r, const QString &id) {
    const QStringList ids = id.split(QLatin1Char('+'));
    out["compare"] = true;
    out["range"] = true;
    out["picked"] = true;
    out["count"] = int(ids.size());
    out["from"] = ids.last();
    out["to"] = ids.first();
    for (const auto &[key, sha] : {std::pair{"fromSummary", ids.last()}, std::pair{"toSummary", ids.first()}}) {
        git_oid oid = {};
        GCommit c = {};
        if (!git_oid_fromstr(&oid, sha.toLatin1().constData()) && !git_commit_lookup(c.out(), r, &oid)) out[key] = u8(git_commit_summary(c));
    }
    return out;
}

// What the details panel says about a comparison "A..B" besides its files:
// both ends' summaries and how many commits each has that the other lacks.
QVariantMap compareInfo(QVariantMap out, git_repository *r, const QString &id) {
    const QString from = id.section(QStringLiteral(".."), 0, 0), to = id.section(QStringLiteral(".."), 1);
    auto summary = [r](const QString &sha, git_oid *oid) {
        GCommit c;
        if (git_oid_fromstr(oid, sha.toLatin1().constData()) || git_commit_lookup(c.out(), r, oid)) return QString();
        return u8(git_commit_summary(c));
    };
    git_oid a = {}, b = {};
    out["compare"] = true;
    out["from"] = from;
    out["to"] = to;
    if (from.endsWith(QLatin1Char('^')))
        return rangeInfo(out, r, from.chopped(1), to);

    out["fromSummary"] = summary(from, &a);
    if (to == QLatin1String("WIP")) {
        out["toSummary"] = QStringLiteral("Uncommitted changes");
        return out;
    }
    out["toSummary"] = summary(to, &b);
    size_t ahead = 0, behind = 0;
    if (!git_graph_ahead_behind(&ahead, &behind, r, &b, &a)) {
        out["toOnly"] = int(ahead);
        out["fromOnly"] = int(behind);
    }

    return out;
}

// The commit's height: how many commits it and all its ancestors make, as
// `git rev-list --count` gives it. 0 on a broken history or when `stale`.
int countAncestry(git_repository *repo, const git_oid &id, const std::function<bool()> &stale) {
    GWalk walk;
    if (git_revwalk_new(walk.out(), repo) != 0 || git_revwalk_push(walk, &id) != 0) return 0;
    int n = 0;
    int rc = 0;
    for (git_oid oid; (rc = git_revwalk_next(&oid, walk)) == 0;)
        if (++n % 4096 == 0 && stale())
            return 0;

    return rc == GIT_ITEROVER ? n : 0;
}

// How many commits HEAD has that no remote-tracking branch has, up to `cap`:
// for a branch without an upstream, what is not pushed anywhere.
int unpushedCount(git_repository *repo, const git_oid &head, int cap) {
    GWalk walk;
    if (git_revwalk_new(walk.out(), repo) != 0 || git_revwalk_push(walk, &head) != 0) return 0;
    git_revwalk_hide_glob(walk, "refs/remotes/*");
    int n = 0;
    for (git_oid id; n < cap && git_revwalk_next(&id, walk) == 0;) ++n;

    return n;
}

// The commits a drag in the graph may reorder: the current branch's own, from
// HEAD down along first parents, stopping at a merge, at what is already
// pushed (to its upstream, or with none to any remote), at a commit another
// branch or a tag points to (moving it would leave that one behind on the
// old commits), and after 1000. Nothing while a rebase, merge or cherry-pick
// is under way. Needs res.branches and res.tags.
void findMovable(LoadResult &res, git_repository *repo, const git_oid &head) {
    if (git_repository_state(repo) != GIT_REPOSITORY_STATE_NONE) return;
    QSet<QString> pinned; // commits other refs point to
    for (const QVariant &v : std::as_const(res.branches))
        if (const QVariantMap b = v.toMap(); !b.value("current").toBool()) pinned.insert(b.value("id").toString());
    for (const QVariant &v : std::as_const(res.tags)) pinned.insert(v.toMap().value("id").toString());
    constexpr int cap = 1000;
    const int limit = res.upstream.isEmpty() ? unpushedCount(repo, head, cap) : std::min(res.ahead, cap);
    git_oid at = head;
    for (int n = 0; n < limit; ++n) {
        if (pinned.contains(oidStr(&at))) return;
        GCommit c;
        if (git_commit_lookup(c.out(), repo, &at) != 0) return;
        const unsigned parents = git_commit_parentcount(c);
        if (parents > 1) return;
        res.movable << oidStr(&at);
        if (parents == 0) {
            res.movableBase.clear();
            return;
        }
        at = *git_commit_parent_id(c, 0);
        res.movableBase = oidStr(&at);
    }
}

} // namespace

namespace gitload {

QString displayText(const char *data, int size) {
    QString s = QString::fromUtf8(data, size);
    while (s.endsWith(QLatin1Char('\n')) || s.endsWith(QLatin1Char('\r'))) s.chop(1);
    if (!s.contains(QLatin1Char('\t'))) return s;
    QString e;
    e.reserve(s.size() + 16);
    for (QChar ch : s)
        if (ch == QLatin1Char('\t'))
            e += QString(4 - (e.size() % 4), QLatin1Char(' '));
        else
            e += ch;
    return e;
}

QString firstBodyLine(const char *body) {
    if (!body) return {};
    const QString b = QString::fromUtf8(body);
    for (const QString &l : b.split(QLatin1Char('\n'))) {
        const QString t = l.trimmed();
        if (!t.isEmpty()) return t.left(160);
    }
    return {};
}
} // namespace gitload

namespace {

} // namespace

namespace gitload {

QString fingerprint(const QString &root) {
    GRepo r;
    if (!openRepo(r, root)) return {};
    return fingerprintOf(r);
}

namespace {

// Starts the history walk at the branches the filter shows. Without a filter
// that is every branch, remote branch and tag; hiding is done by not pushing
// a ref rather than git_revwalk_hide, which would also drop the history it
// shares with the branches still shown.
void pushRefs(git_revwalk *walk, git_repository *repo, const GraphFilter &filter) {
    if (!filter.active()) {
        for (const char *g : {"refs/heads", "refs/remotes", "refs/tags"}) git_revwalk_push_glob(walk, g);
        return;
    }

    // tags are left out too: a release tag would otherwise keep a hidden branch's history drawn
    for (const char *g : {"refs/heads/*", "refs/remotes/*"}) {
        GRefIter it;
        if (git_reference_iterator_glob_new(it.out(), repo, g)) continue;
        const char *name = nullptr;
        while (!git_reference_next_name(&name, it))
            if (!(!std::strncmp(name, "refs/remotes/", 13) && QByteArray(name).endsWith("/HEAD")) && filter.shows(u8(name)))
                git_revwalk_push_ref(walk, name); // origin/HEAD is origin/main again
    }
}

// The saved filter for this repository, without the names of refs that are
// gone (deleted, renamed): a solo with nothing left in it is no solo.
GraphFilter currentFilter(git_repository *repo, const QString &root, const std::function<GraphFilter(const QString &root)> &filterFor) {
    if (!filterFor) return {};
    GraphFilter f = filterFor(root);
    for (QStringList *list : {&f.hidden, &f.solo})
        list->erase(std::remove_if(list->begin(), list->end(), [repo](const QString &ref) {
            GRef r;
            return git_reference_lookup(r.out(), repo, ref.toUtf8().constData()) != 0;
        }), list->end());

    return f;
}

// One worktree as the sidebar lists it: its folder, the branch it has out.
QVariantMap worktreeEntry(const QString &path, const QString &root, git_repository *wtRepo) {
    QString branch = QStringLiteral("detached");
    GRef head;
    if (!wtRepo)
        branch = QStringLiteral("missing");
    else if (!git_repository_head(head.out(), wtRepo) && git_reference_is_branch(head))
        branch = u8(git_reference_shorthand(head));
    return {{"kind", "worktree"}, {"name", QDir(path).dirName() + QStringLiteral("  ·  ") + branch}, {"id", path}, {"current", path == root},
        {"missing", !wtRepo}};
}

// The main working tree and every linked one (git worktree add); empty when
// there are no linked ones, so the sidebar shows no section for them.
QVariantList worktreeList(git_repository *repo, const QString &root) {
    git_strarray names = {};
    if (git_worktree_list(&names, repo) || !names.count) {
        git_strarray_dispose(&names);
        return {};
    }

    // the main working tree: its git folder is the common one, which need not sit at <tree>/.git
    // (a submodule's lives in the superproject, --separate-git-dir puts it anywhere)
    GRepo mainRepo;
    const QString common = QDir::cleanPath(u8(git_repository_commondir(repo)));
    git_repository_open(mainRepo.out(), common.toUtf8().constData());
    const char *mainTree = mainRepo ? git_repository_workdir(mainRepo) : 0;
    const QString main = mainTree ? QDir::cleanPath(u8(mainTree)) : common;
    QVariantList out{worktreeEntry(main, root, mainRepo)};
    for (size_t i = 0; i < names.count; ++i) {
        GPtr<git_worktree, git_worktree_free> wt;
        if (git_worktree_lookup(wt.out(), repo, names.strings[i])) continue;
        const QString path = QDir::cleanPath(u8(git_worktree_path(wt)));
        GRepo wtRepo;
        const bool ok = !git_worktree_validate(wt) && !git_repository_open_from_worktree(wtRepo.out(), wt);
        out << worktreeEntry(path, root, ok ? wtRepo.get() : 0);
    }
    git_strarray_dispose(&names);
    return out;
}

} // namespace

LoadResult loadRepo(const QString &start, const std::function<GraphFilter(const QString &root)> &filterFor) {
    LoadResult res = {};
    GRepo repo;
    if (git_repository_open_ext(repo.out(), start.toUtf8().constData(), 0, nullptr) != 0) {
        res.error = QStringLiteral("Not a git repository: %1").arg(start);
        return res;
    }
    const char *wd = git_repository_workdir(repo);
    res.root = u8(wd ? wd : git_repository_path(repo));
    if (res.root.size() > 1 && res.root.endsWith(QLatin1Char('/'))) res.root.chop(1);
    res.name = QFileInfo(res.root).fileName();
    res.filter = currentFilter(repo, res.root, filterFor);

    // HEAD
    GRef head;
    git_oid headOid{};
    bool headValid = false;
    QString headBranch;
    if (git_repository_head(head.out(), repo) == 0) {
        if (auto t = git_reference_target(head)) {
            headOid = *t;
            headValid = true;
        }
        if (git_reference_is_branch(head)) headBranch = u8(git_reference_shorthand(head));
        res.head = u8(git_reference_shorthand(head));
    } else
        res.head = QStringLiteral("(no commits)");
    res.detached = git_repository_head_detached(repo) == 1;
    if (res.detached && headValid) res.head = oidStr(&headOid).left(8);
    res.currentBranch = headBranch;

    // ref labels for the graph
    QHash<QString, QList<RefLabel>> labels;
    {
        GRefIter it;
        if (git_reference_iterator_new(it.out(), repo) == 0) {
            git_reference *r = nullptr;
            while (git_reference_next(&r, it) == 0) {
                GRef ref;
                ref.p = r;
                QString kind;
                if (git_reference_is_branch(r))
                    kind = QStringLiteral("local");
                else if (git_reference_is_remote(r))
                    kind = QStringLiteral("remote");
                else if (git_reference_is_tag(r))
                    kind = QStringLiteral("tag");
                else
                    continue;
                const QString name = u8(git_reference_shorthand(r));
                if (kind == QLatin1String("remote") && name.endsWith(QLatin1String("/HEAD"))) continue;
                GObj obj;
                if (git_reference_peel(obj.out(), r, GIT_OBJECT_COMMIT) != 0) continue;
                labels[oidStr(git_object_id(obj))].append({name, kind, kind == QLatin1String("local") && name == headBranch});
            }
        }
        if (res.detached && headValid) labels[oidStr(&headOid)].prepend({QStringLiteral("HEAD"), QStringLiteral("head"), true});
        for (auto &v : labels)
            std::stable_sort(v.begin(), v.end(), [](const RefLabel &a, const RefLabel &b) {
                if (a.current != b.current) return a.current;
                return kindOrder(a.kind) < kindOrder(b.kind);
            });
    }

    // history walk + lane layout
    Lanes lanes = {};
    if (const int n = dirtyCount(repo); headValid || n > 0) {
        git_oid zero = {};

        // the current branch (and the WIP row above it) always runs down the
        // leftmost lane, however many newer commits other branches have; on a
        // branch with no commits yet the WIP row is all there is, and the way
        // to the first commit
        lanes.s.push_back({true, n > 0 ? zero : headOid, lanes.newColor(), true, false});
        if (n > 0) {
            CommitRow row = {};
            lanes.place(&zero, headValid ? std::vector<git_oid>{headOid} : std::vector<git_oid>{}, row, res.edges, true);
            row.wip = true;
            res.wipCount = n;
            row.time = QDateTime::currentSecsSinceEpoch();
            res.rows.push_back(std::move(row));
        }
    }

    // author table: each distinct (name, email) stored once
    QHash<QByteArray, uint32_t> authorIdx;
    auto authorOf = [&](const git_signature *a) -> uint32_t {
        QByteArray key(a->email);
        key += '\n';
        key += a->name;
        auto it = authorIdx.constFind(key);
        if (it != authorIdx.constEnd()) return *it;
        const uint32_t i = uint32_t(res.authorNames.size());
        res.authorNames << u8(a->name);
        res.authorEmails << u8(a->email);
        authorIdx.insert(key, i);

        return i;
    };
    res.rows.reserve(4096);
    res.edges.reserve(4096 * 3);

    HeadSet headSet(headValid ? &headOid : 0);
    GWalk walk;
    if (git_revwalk_new(walk.out(), repo) == 0) {
        git_revwalk_sorting(walk, GIT_SORT_TOPOLOGICAL | GIT_SORT_TIME);
        pushRefs(walk, repo, res.filter);
        if (headValid) git_revwalk_push_head(walk);

        git_oid oid;
        std::vector<git_oid> parents;
        while (git_revwalk_next(&oid, walk) == 0) {
            GCommit c;
            if (git_commit_lookup(c.out(), repo, &oid) != 0) continue;
            parents.clear();
            const unsigned pc = git_commit_parentcount(c);
            for (unsigned i = 0; i < pc; ++i) parents.push_back(*git_commit_parent_id(c, i));

            CommitRow row = {};
            std::memcpy(row.oid.data(), oid.id, 20);
            const bool onHead = headSet.take(&oid, parents);
            lanes.place(&oid, parents, row, res.edges, onHead);
            const git_signature *a = git_commit_author(c);
            row.author = authorOf(a);
            row.time = a->when.time;
            row.merge = pc > 1;
            if (!labels.isEmpty()) {
                auto it = labels.find(oidStr(&oid));
                if (it != labels.end()) {
                    res.refs.insert(int(res.rows.size()), *it);
                    row.hasRefs = true;
                    labels.erase(it);
                }
            }
            res.rows.push_back(std::move(row));
        }
    }
    res.lanes = lanes.width;
    res.rows.shrink_to_fit();
    res.edges.shrink_to_fit();

    // branches
    QVariantList locals, remotes;
    {
        GBranchIter bi;
        if (git_branch_iterator_new(bi.out(), repo, GIT_BRANCH_ALL) == 0) {
            git_reference *r = nullptr;
            git_branch_t bt;
            while (git_branch_next(&r, &bt, bi) == 0) {
                GRef ref;
                ref.p = r;
                const char *nm = nullptr;
                git_branch_name(&nm, r);
                const QString name = u8(nm);
                if (bt == GIT_BRANCH_REMOTE && name.endsWith(QLatin1String("/HEAD"))) continue;
                QString id;
                GObj obj;
                if (git_reference_peel(obj.out(), r, GIT_OBJECT_COMMIT) == 0) id = oidStr(git_object_id(obj));
                QVariantMap m{{"name", name},
                    {"kind", bt == GIT_BRANCH_LOCAL ? "local" : "remote"},
                    {"id", id},
                    {"current", git_branch_is_head(r) == 1},
                    {"ref", u8(git_reference_name(r))},
                    {"ahead", 0},
                    {"behind", 0}};
                if (bt == GIT_BRANCH_LOCAL) {
                    GRef up;
                    if (git_branch_upstream(up.out(), r) == 0) {
                        const char *un = nullptr;
                        git_branch_name(&un, up);
                        m["upstream"] = u8(un);
                        const git_oid *l = git_reference_target(r);
                        const git_oid *u = git_reference_target(up);
                        size_t ah = 0, bh = 0;
                        if (l && u && git_graph_ahead_behind(&ah, &bh, repo, l, u) == 0) {
                            m["ahead"] = int(ah);
                            m["behind"] = int(bh);
                        }
                    }
                    if (m["current"].toBool()) {
                        res.upstream = m.value("upstream").toString();
                        res.ahead = m["ahead"].toInt();
                        res.behind = m["behind"].toInt();
                    }
                    locals.append(m);
                } else
                    remotes.append(m);
            }
        }
        auto byName = [](const QVariant &a, const QVariant &b) {
            const auto ma = a.toMap(), mb = b.toMap();
            if (ma["current"].toBool() != mb["current"].toBool()) return ma["current"].toBool();
            return ma["name"].toString().localeAwareCompare(mb["name"].toString()) < 0;
        };
        std::sort(locals.begin(), locals.end(), byName);
        std::sort(remotes.begin(), remotes.end(), byName);
        res.branches = locals + remotes;
    }

    // tags (newest version first)
    {
        git_strarray arr{};
        if (git_tag_list(&arr, repo) == 0) {
            QStringList names;
            for (size_t i = 0; i < arr.count; ++i) names << u8(arr.strings[i]);
            git_strarray_dispose(&arr);
            QCollator col;
            col.setNumericMode(true);
            std::sort(names.begin(), names.end(), [&](const QString &a, const QString &b) { return col.compare(a, b) > 0; });
            for (const QString &n : names) {
                GObj o, c;
                if (git_revparse_single(o.out(), repo, ("refs/tags/" + n).toUtf8().constData()) != 0) continue;
                if (git_object_peel(c.out(), o, GIT_OBJECT_COMMIT) != 0) continue;
                res.tags.append(QVariantMap{{"name", n}, {"kind", "tag"}, {"id", oidStr(git_object_id(c))}});
            }
        }
    }
    if (headValid && !headBranch.isEmpty()) findMovable(res, repo, headOid);

    // stashes
    git_stash_foreach(
        repo,
        [](size_t index, const char *msg, const git_oid *id, void *payload) -> int {
            auto *list = static_cast<QVariantList *>(payload);
            list->append(QVariantMap{{"name", u8(msg)}, {"kind", "stash"}, {"index", int(index)}, {"id", oidStr(id)}});
            return 0;
        },
        &res.stashes);
    res.worktrees = worktreeList(repo, res.root);
    res.fingerprint = fingerprintOf(repo);

    return res;
}

int height(const QString &root, const QString &id, const std::function<bool()> &stale) {
    GRepo r;
    git_oid oid;
    if (!openRepo(r, root) || git_oid_fromstr(&oid, id.toLatin1().constData()) != 0) return 0;

    return countAncestry(r, oid, stale);
}

QVariantMap details(const QString &root, const QString &id) {
    QVariantMap out;
    GRepo r;
    if (!openRepo(r, root)) return {{"error", gitErr()}};

    git_diff_options o;
    git_diff_options_init(&o, GIT_DIFF_OPTIONS_VERSION);
    o.flags |= GIT_DIFF_INDENT_HEURISTIC; // as git diff: an added function comes whole, with its doc comment and brace
    GDiff diff;
    if (makeDiff(diff.out(), r, id, &o) != 0) return {{"error", gitErr()}};

    QVariantList files;
    int totalAdd = 0, totalDel = 0;
    const size_t n = git_diff_num_deltas(diff);
    for (size_t i = 0; i < n; ++i) {
        const git_diff_delta *d = git_diff_get_delta(diff, i);
        size_t ctx = 0, add = 0, del = 0;
        bool binary = d->flags & GIT_DIFF_FLAG_BINARY;
        if (i < size_t(maxStatFiles)) {
            GPatch p;
            if (git_patch_from_diff(p.out(), diff, i) == 0 && p) {
                git_patch_line_stats(&ctx, &add, &del, p);
                binary = binary || (git_patch_get_delta(p)->flags & GIT_DIFF_FLAG_BINARY);
            }
        }
        totalAdd += int(add);
        totalDel += int(del);
        const QString path = u8(d->new_file.path ? d->new_file.path : d->old_file.path);
        const int slash = path.lastIndexOf(QLatin1Char('/'));
        files.append(QVariantMap{
            {"path", path},
            {"oldPath", d->status == GIT_DELTA_RENAMED ? u8(d->old_file.path) : QString()},
            {"dir", slash >= 0 ? path.left(slash + 1) : QString()},
            {"file", slash >= 0 ? path.mid(slash + 1) : path},
            {"status", QString::fromLatin1(statusLetter(d->status))},
            {"add", int(add)},
            {"del", int(del)},
            {"binary", binary},
        });
    }
    out["files"] = files;
    out["add"] = totalAdd;
    out["del"] = totalDel;
    out["id"] = id;
    if (id.contains(QStringLiteral(".."))) return compareInfo(out, r, id);
    if (id.contains(QLatin1Char('+'))) return pickedInfo(out, r, id);
    if (id == QLatin1String("WIP")) {
        out["wip"] = true;
        out["summary"] = QStringLiteral("Uncommitted changes");
        out["body"] = QString();
        GRef head;
        QStringList parents;
        if (git_repository_head(head.out(), r) == 0 && git_reference_target(head)) parents << oidStr(git_reference_target(head));
        out["parents"] = parents;
        return out;
    }

    git_oid oid;
    git_oid_fromstr(&oid, id.toLatin1().constData());
    GCommit c;
    if (git_commit_lookup(c.out(), r, &oid) != 0) return {{"error", gitErr()}};
    QStringList parents;
    for (unsigned i = 0; i < git_commit_parentcount(c); ++i) parents << oidStr(git_commit_parent_id(c, i));
    const git_signature *a = git_commit_author(c);
    const git_signature *cm = git_commit_committer(c);
    const QString message = u8(git_commit_message(c));
    const int nl = message.indexOf(QLatin1Char('\n'));
    out["wip"] = false;
    out["parents"] = parents;
    out["author"] = u8(a->name);
    out["email"] = u8(a->email);
    out["time"] = qint64(a->when.time) * 1000;
    out["committer"] = u8(cm->name);
    out["committerEmail"] = u8(cm->email);
    out["ctime"] = qint64(cm->when.time) * 1000;
    out["message"] = message;
    out["summary"] = u8(git_commit_summary(c));
    out["body"] = nl >= 0 ? reflow(message.mid(nl + 1).trimmed()) : QString();

    return out;
}

// `git blame --porcelain`: per group a "<sha> <old line> <new line> [count]"
// line, the commit's headers the first time it appears, then a tab and the
// line itself.
DiffData blame(const QString &root, const QString &id, const QString &path) {
    DiffData res = {};
    res.id = id;
    res.path = path;
    res.status = QStringLiteral("B");
    res.blame = true;
    if (isImagePath(path)) {
        res.error = QStringLiteral("An image has no lines to blame.");
        return res;
    }
    QStringList args{QStringLiteral("blame"), QStringLiteral("--porcelain")};
    if (id != QLatin1String("WIP")) args << id;
    args << QStringLiteral("--") << path;
    QProcess p;
    p.setWorkingDirectory(root);
    p.start(QStringLiteral("git"), args);
    if (!p.waitForStarted(5000) || !p.waitForFinished(-1) || p.exitCode()) {
        res.error = QString::fromUtf8(p.readAllStandardError()).trimmed();
        if (res.error.isEmpty()) res.error = QStringLiteral("git blame failed");
        return res;
    }
    Hunk h = {};
    h.header = id == QLatin1String("WIP") ? QStringLiteral("Blame of the working tree") : QStringLiteral("Blame at ") + shortId(id);
    QHash<QByteArray, int> index;
    int cur = -1;
    for (const QByteArray &raw : p.readAllStandardOutput().split('\n')) {
        if (raw.startsWith('\t')) {
            if (raw.contains(char(0))) {
                res.error = QStringLiteral("Binary file, no lines to blame");
                return res;
            }
            if (int(h.lines.size()) >= maxDiffLines) {
                res.truncated = true;
                continue;
            }
            h.lines.push_back({' ', -1, int(h.lines.size()) + 1, displayText(raw.constData() + 1, int(raw.size()) - 1)});
            res.blameOf.push_back(cur);
            continue;
        }
        const int sp = raw.indexOf(' ');
        const QByteArray key = raw.left(sp), value = raw.mid(sp + 1);
        if ((key.size() == 40 || key.size() == 64) && raw.count(' ') >= 2) { // SHA-1 or SHA-256
            auto it = index.constFind(key);
            if (it == index.constEnd()) {
                it = index.insert(key, int(res.blameCommits.size()));
                res.blameCommits.push_back({QString::fromLatin1(key), {}, {}, 0});
            }
            cur = *it;
        } else if (cur >= 0 && key == "author")
            res.blameCommits[cur].author = QString::fromUtf8(value);
        else if (cur >= 0 && key == "author-time")
            res.blameCommits[cur].time = value.toLongLong();
        else if (cur >= 0 && key == "summary")
            res.blameCommits[cur].summary = QString::fromUtf8(value);
    }
    for (BlameCommit &c : res.blameCommits)
        if (c.id.count(QLatin1Char('0')) == c.id.size()) c.time = 0; // "Not Committed Yet"
    res.hunks.push_back(std::move(h));
    return res;
}

// A patch's hunks into `res`, counting lines into `total`; past maxDiffLines
// the rest is cut and `res` marked truncated.
void readHunks(git_patch *p, DiffData &res, int &total) {
    const size_t nh = git_patch_num_hunks(p);
    for (size_t h = 0; h < nh && !res.truncated; ++h) {
        const git_diff_hunk *hunk = nullptr;
        size_t nl = 0;
        if (git_patch_get_hunk(&hunk, &nl, p, h) != 0) break;
        Hunk out = {};
        out.header = QString::fromUtf8(hunk->header, int(hunk->header_len)).trimmed();
        out.lines.reserve(nl);
        for (size_t l = 0; l < nl; ++l) {
            const git_diff_line *line = nullptr;
            if (git_patch_get_line_in_hunk(&line, p, h, l) != 0) break;
            const char t = line->origin;
            if (t != '+' && t != '-' && t != ' ') continue;
            QString s = displayText(line->content, int(line->content_len));
            out.lines.push_back({t, line->old_lineno, line->new_lineno, std::move(s)});
            if (++total >= maxDiffLines) {
                res.truncated = true;
                break;
            }
        }
        res.hunks.push_back(std::move(out));
    }
}

DiffData fileDiff(const QString &root, const QString &id, const QString &path, const QString &oldPath, bool full) {
    DiffData res = {};
    res.id = id;
    res.path = path;
    GRepo r;
    if (!openRepo(r, root)) {
        res.error = gitErr();
        return res;
    }
    git_diff_options o;
    git_diff_options_init(&o, GIT_DIFF_OPTIONS_VERSION);
    o.flags |= GIT_DIFF_INDENT_HEURISTIC; // as git diff: an added function comes whole, with its doc comment and brace
    o.context_lines = full ? 1000000 : 3;
    o.flags |= GIT_DIFF_DISABLE_PATHSPEC_MATCH;
    QByteArray p1 = path.toUtf8(), p2 = oldPath.toUtf8();
    char *specs[2] = {p1.data(), p2.data()};
    o.pathspec.strings = specs;
    o.pathspec.count = oldPath.isEmpty() ? 1 : 2;

    GDiff diff;
    if (makeDiff(diff.out(), r, id, &o) != 0) {
        res.error = gitErr();
        return res;
    }
    const size_t n = git_diff_num_deltas(diff);
    size_t idx = n;
    for (size_t i = 0; i < n; ++i) {
        const git_diff_delta *d = git_diff_get_delta(diff, i);
        if ((d->new_file.path && path == u8(d->new_file.path)) || (d->old_file.path && path == u8(d->old_file.path))) {
            idx = i;
            break;
        }
    }
    if (idx == n) {
        res.error = path.endsWith(QLatin1Char('/')) ? QStringLiteral("Untracked folder. Stage it to see its files.")
                                                    : QStringLiteral("File not found in this change.");
        return res;
    }
    const git_diff_delta *d = git_diff_get_delta(diff, idx);
    res.status = QString::fromLatin1(statusLetter(d->status));
    if (d->old_file.path && u8(d->old_file.path) != path) res.oldPath = u8(d->old_file.path);

    if (isImagePath(path)) {
        res.image = true;
        const bool added = d->status == GIT_DELTA_ADDED || d->status == GIT_DELTA_UNTRACKED;
        const bool deleted = d->status == GIT_DELTA_DELETED;
        if (!added && !git_oid_is_zero(&d->old_file.id)) res.oldImage.loadFromData(imageBytes(root, "blob/" + oidStr(&d->old_file.id)));
        if (!deleted) {
            if ((id.startsWith(QLatin1String("WIP")) && id != QLatin1String("WIP:staged")) || id.endsWith(QLatin1String("..WIP")))
                res.newImage.loadFromData(imageBytes(root, "file/" + QString::fromLatin1(QUrl::toPercentEncoding(path))));
            else if (!git_oid_is_zero(&d->new_file.id))
                res.newImage.loadFromData(imageBytes(root, "blob/" + oidStr(&d->new_file.id)));
        }
        return res;
    }

    GPatch p;
    if (git_patch_from_diff(p.out(), diff, idx) != 0 || !p) {
        res.binary = d->flags & GIT_DIFF_FLAG_BINARY;
        return res;
    }
    res.binary = git_patch_get_delta(p)->flags & GIT_DIFF_FLAG_BINARY;
    int total = 0;
    readHunks(p, res, total);

    return res;
}

// Every file of a change, as fileDiff gives one, in the diff's order; all
// files share one line budget, and a file past it comes truncated, or without
// lines (still listed, so the count holds).
std::vector<DiffData> allDiffs(const QString &root, const QString &id, bool full) {
    std::vector<DiffData> out;
    GRepo r = {};
    git_diff_options o;
    git_diff_options_init(&o, GIT_DIFF_OPTIONS_VERSION);
    o.flags |= GIT_DIFF_INDENT_HEURISTIC; // as fileDiff
    o.context_lines = full ? 1000000 : 3;
    GDiff diff = {};
    if (!openRepo(r, root) || makeDiff(diff.out(), r, id, &o) != 0) {
        out.push_back({});
        out.back().error = gitErr();
        return out;
    }
    int total = 0;
    const size_t n = git_diff_num_deltas(diff);
    for (size_t i = 0; i < n; ++i) {
        const git_diff_delta *d = git_diff_get_delta(diff, i);
        DiffData f = {};
        f.id = id;
        f.path = u8(d->new_file.path ? d->new_file.path : d->old_file.path);
        f.status = QString::fromLatin1(statusLetter(d->status));
        if (d->old_file.path && u8(d->old_file.path) != f.path) f.oldPath = u8(d->old_file.path);
        GPatch p = {};
        f.image = isImagePath(f.path);
        f.binary = d->flags & GIT_DIFF_FLAG_BINARY;
        f.truncated = total >= maxDiffLines;
        if (!f.image && !f.truncated && !git_patch_from_diff(p.out(), diff, i) && p) {
            f.binary = git_patch_get_delta(p)->flags & GIT_DIFF_FLAG_BINARY;
            readHunks(p, f, total);
        }
        out.push_back(std::move(f));
    }
    return out;
}

QByteArray partialPatch(const QString &root, const QString &id, const QString &path, const QString &oldPath, const QSet<int> &selDel,
    const QSet<int> &selAdd, bool reverse, QString *err, bool *wholeFile) {
    *wholeFile = false;
    GRepo r;
    if (!openRepo(r, root)) {
        *err = gitErr();
        return {};
    }

    // same engine and options as the displayed diff, so line numbers match
    git_diff_options o;
    git_diff_options_init(&o, GIT_DIFF_OPTIONS_VERSION);
    o.flags |= GIT_DIFF_INDENT_HEURISTIC; // as git diff: an added function comes whole, with its doc comment and brace
    o.context_lines = 3;
    o.flags |= GIT_DIFF_DISABLE_PATHSPEC_MATCH;
    QByteArray p1 = path.toUtf8(), p2 = oldPath.toUtf8(); // both names of a renamed file, so the diff sees the rename
    char *specs[2] = {p1.data(), p2.data()};
    o.pathspec.strings = specs;
    o.pathspec.count = oldPath.isEmpty() ? 1 : 2;
    GDiff diff;
    if (makeDiff(diff.out(), r, id, &o) != 0) {
        *err = gitErr();
        return {};
    }
    size_t idx = SIZE_MAX;
    for (size_t i = 0; i < git_diff_num_deltas(diff); ++i) {
        const git_diff_delta *d = git_diff_get_delta(diff, i);
        if (d->new_file.path && path == u8(d->new_file.path)) idx = i;
    }
    if (idx == SIZE_MAX) {
        *err = QStringLiteral("The file has no changes left here.");
        return {};
    }
    const git_diff_delta *d = git_diff_get_delta(diff, idx);
    if (d->status != GIT_DELTA_MODIFIED) { // new/deleted/renamed: whole file only
        *wholeFile = true;
        return {};
    }
    GPatch p;
    if (git_patch_from_diff(p.out(), diff, idx) != 0 || !p || (git_patch_get_delta(p)->flags & GIT_DIFF_FLAG_BINARY)) {
        *wholeFile = true;
        return {};
    }

    // file header: everything libgit2 prints before the first hunk
    git_buf buf = GIT_BUF_INIT;
    if (git_patch_to_buf(&buf, p) != 0) {
        *err = gitErr();
        return {};
    }
    QByteArray full(buf.ptr, qsizetype(buf.size));
    git_buf_dispose(&buf);
    const qsizetype at = full.startsWith("@@ ") ? 0 : full.indexOf("\n@@ ");
    if (at < 0) {
        *err = QStringLiteral("No text changes to stage.");
        return {};
    }
    QByteArray out = full.left(at ? at + 1 : 0);

    // Applied forward (staging): unselected '+' dropped, unselected '-' kept as context.
    // Applied in reverse (unstaging, reverting): unselected '-' dropped, unselected '+' kept as context.
    int cum = 0, picked = 0;
    const size_t nh = git_patch_num_hunks(p);
    for (size_t h = 0; h < nh; ++h) {
        const git_diff_hunk *hunk = nullptr;
        size_t nl = 0;
        if (git_patch_get_hunk(&hunk, &nl, p, h) != 0) break;
        QByteArray body;
        int oc = 0, nc = 0, changes = 0;
        bool kept = true; // whether the previous line was emitted (for "\ No newline")
        for (size_t l = 0; l < nl; ++l) {
            const git_diff_line *line = nullptr;
            if (git_patch_get_line_in_hunk(&line, p, h, l) != 0) break;
            const char t = line->origin;
            if (t == GIT_DIFF_LINE_CONTEXT_EOFNL || t == GIT_DIFF_LINE_ADD_EOFNL || t == GIT_DIFF_LINE_DEL_EOFNL) {
                if (kept) body += "\\ No newline at end of file\n";
                continue;
            }
            char ch = t;
            if (t == '+' && !selAdd.contains(line->new_lineno))
                ch = reverse ? ' ' : 0;
            else if (t == '-' && !selDel.contains(line->old_lineno))
                ch = reverse ? 0 : ' ';
            kept = ch != 0;
            if (!kept) continue;
            if (ch != ' ') ++changes;
            if (ch != '+') ++oc;
            if (ch != '-') ++nc;
            body += ch;
            body.append(line->content, qsizetype(line->content_len));
            if (!body.endsWith('\n')) body += '\n';
        }
        if (!changes) continue;
        picked += changes;

        // the side git checks against stays exact; the other side is derived
        int os, ns;
        if (!reverse) {
            os = hunk->old_start;
            const int pos = (hunk->old_lines ? os : os + 1) + cum;
            ns = nc ? pos : pos - 1;
        } else {
            ns = hunk->new_start;
            const int pos = (hunk->new_lines ? ns : ns + 1) - cum;
            os = oc ? pos : pos - 1;
        }
        cum += nc - oc;
        out += QStringLiteral("@@ -%1,%2 +%3,%4 @@\n").arg(os).arg(oc).arg(ns).arg(nc).toLatin1();
        out += body;
    } // hunks
    if (!picked) {
        *err = QStringLiteral("Those lines are no longer changed. Reloading.");
        return {};
    }
    return out;
}

// The whole of a file's change in `id`, as a patch git apply takes (binary too).
QByteArray filePatch(const QString &root, const QString &id, const QString &path, const QString &oldPath, QString *err) {
    GRepo r = {};
    git_diff_options o;
    git_diff_options_init(&o, GIT_DIFF_OPTIONS_VERSION);
    o.flags |= GIT_DIFF_INDENT_HEURISTIC | GIT_DIFF_DISABLE_PATHSPEC_MATCH | GIT_DIFF_SHOW_BINARY;
    QByteArray p1 = path.toUtf8(), p2 = oldPath.toUtf8(); // both names of a renamed file, so the diff sees the rename
    char *specs[2] = {p1.data(), p2.data()};
    o.pathspec.strings = specs;
    o.pathspec.count = oldPath.isEmpty() ? 1 : 2;
    GDiff diff = {};
    GPatch p = {};
    if (!openRepo(r, root) || makeDiff(diff.out(), r, id, &o) != 0) {
        *err = gitErr();
        return {};
    }
    for (size_t i = 0; i < git_diff_num_deltas(diff); ++i) {
        const git_diff_delta *d = git_diff_get_delta(diff, i);
        if ((d->new_file.path && path == u8(d->new_file.path)) || (d->old_file.path && path == u8(d->old_file.path))) {
            git_buf buf = GIT_BUF_INIT;
            if (git_patch_from_diff(p.out(), diff, i) != 0 || !p || git_patch_to_buf(&buf, p) != 0) {
                *err = gitErr();
                return {};
            }
            QByteArray out(buf.ptr, qsizetype(buf.size));
            git_buf_dispose(&buf);
            return out;
        }
    }
    *err = QStringLiteral("The file has no changes left here.");
    return {};
}

namespace {
// A raw line's index for display column `col` (tabs shown to the next stop of 4):
// false when the column falls inside a tab, between two raw characters.
bool rawIndex(const QString &raw, int col, int *index) {
    int c = 0, i = 0;
    for (; i < raw.size() && c < col; ++i) c += raw[i] == QLatin1Char('\t') ? 4 - (c % 4) : 1;
    *index = i;
    return c == col || i == raw.size();
}
} // namespace

// One change inside an edited line of `id`'s diff put back: the added line
// `newNo`, with its display columns [bs, be) replaced by [as, ae) of the
// removed line `oldNo`. A patch of that one line, applied forward with no context.
QByteArray lineEditPatch(const QString &root, const QString &id, const QString &path, const QString &oldPath, int oldNo, int newNo, const std::array<int, 4> &run,
    QString *err) {
    GRepo r = {};
    git_diff_options o;
    git_diff_options_init(&o, GIT_DIFF_OPTIONS_VERSION);
    o.flags |= GIT_DIFF_INDENT_HEURISTIC | GIT_DIFF_DISABLE_PATHSPEC_MATCH;
    o.context_lines = 0;
    QByteArray p1 = path.toUtf8(), p2 = oldPath.toUtf8(); // both names of a renamed file, so the diff sees the rename
    char *specs[2] = {p1.data(), p2.data()};
    o.pathspec.strings = specs;
    o.pathspec.count = oldPath.isEmpty() ? 1 : 2;
    GDiff diff = {};
    if (!openRepo(r, root) || makeDiff(diff.out(), r, id, &o) != 0) {
        *err = gitErr();
        return {};
    }
    QByteArray oldLine, newLine;
    std::tuple<int, int, QByteArray *, QByteArray *> want(oldNo, newNo, &oldLine, &newLine);
    git_diff_foreach(diff, nullptr, nullptr, nullptr, [](const git_diff_delta *, const git_diff_hunk *, const git_diff_line *l, void *payload) {
        auto *w = static_cast<std::tuple<int, int, QByteArray *, QByteArray *> *>(payload);
        if (l->origin == '-' && l->old_lineno == std::get<0>(*w)) *std::get<2>(*w) = QByteArray(l->content, qsizetype(l->content_len));
        if (l->origin == '+' && l->new_lineno == std::get<1>(*w)) *std::get<3>(*w) = QByteArray(l->content, qsizetype(l->content_len));
        return 0;
    }, &want);
    if (oldLine.isEmpty() || newLine.isEmpty()) {
        *err = QStringLiteral("That line is no longer changed here.");
        return {};
    }

    // the change is cut from the lines' own bytes: only UTF-8 text maps exactly to the columns shown
    const qsizetype cutNew = newLine.endsWith("\r\n") ? 2 : newLine.endsWith('\n') ? 1 : 0, cutOld = oldLine.endsWith("\r\n") ? 2 : oldLine.endsWith('\n') ? 1 : 0;
    const QByteArray nb = newLine.chopped(cutNew), ob = oldLine.chopped(cutOld);
    const QString was = QString::fromUtf8(ob), now = QString::fromUtf8(nb);
    if (was.toUtf8() != ob || now.toUtf8() != nb) {
        *err = QStringLiteral("That line is not UTF-8 text: undo the block instead.");
        return {};
    }
    int as = 0, ae = 0, bs = 0, be = 0;
    if (!rawIndex(was, run[0], &as) || !rawIndex(was, run[1], &ae) || !rawIndex(now, run[2], &bs) || !rawIndex(now, run[3], &be)) {
        *err = QStringLiteral("That change is inside a tab's width: undo the block instead.");
        return {};
    }
    const auto bytes = [](const QString &s, int i) { return qsizetype(s.left(i).toUtf8().size()); };
    const QByteArray fixed = nb.left(bytes(now, bs)) + ob.mid(bytes(was, as), bytes(was, ae) - bytes(was, as)) + nb.mid(bytes(now, be)) + newLine.right(cutNew);
    if (fixed == newLine) {
        *err = QStringLiteral("Nothing to undo there.");
        return {};
    }
    QByteArray out = "--- a/" + path.toUtf8() + "\n+++ b/" + path.toUtf8() + "\n";
    out += QStringLiteral("@@ -%1,1 +%1,1 @@\n").arg(newNo).toLatin1();
    out += '-' + newLine + (newLine.endsWith('\n') ? "" : "\n\\ No newline at end of file\n");
    out += '+' + fixed + (fixed.endsWith('\n') ? "" : "\n\\ No newline at end of file\n");

    return out;
}

WorkStatus workStatus(const QString &root) {
    WorkStatus ws = {};
    GRepo r;
    if (!openRepo(r, root)) {
        ws.error = gitErr();
        return ws;
    }
    GRef head;
    ws.hasHead = git_repository_head(head.out(), r) == 0;
    git_status_options o;
    git_status_options_init(&o, GIT_STATUS_OPTIONS_VERSION);
    o.show = GIT_STATUS_SHOW_INDEX_AND_WORKDIR;
    o.flags = GIT_STATUS_OPT_INCLUDE_UNTRACKED | GIT_STATUS_OPT_RENAMES_HEAD_TO_INDEX | GIT_STATUS_OPT_EXCLUDE_SUBMODULES | GIT_STATUS_OPT_SORT_CASE_SENSITIVELY;
    GStatus st;
    if (git_status_list_new(st.out(), r, &o) != 0) {
        ws.error = gitErr();
        return ws;
    }
    auto entry = [](const QString &path, const QString &oldPath, const char *status, bool untracked) {
        const int slash = path.lastIndexOf(QLatin1Char('/'), path.endsWith(QLatin1Char('/')) ? -2 : -1);
        return QVariantMap{{"path", path},
            {"oldPath", oldPath},
            {"dir", slash >= 0 ? path.left(slash + 1) : QString()},
            {"file", slash >= 0 ? path.mid(slash + 1) : path},
            {"status", QString::fromLatin1(status)},
            {"untracked", untracked}};
    };
    const size_t n = git_status_list_entrycount(st);
    for (size_t i = 0; i < n; ++i) {
        const git_status_entry *e = git_status_byindex(st, i);
        const unsigned s = e->status;
        if (s & GIT_STATUS_CONFLICTED) {
            const git_diff_delta *d = e->index_to_workdir ? e->index_to_workdir : e->head_to_index;
            if (d) ws.conflicted.append(entry(u8(d->new_file.path ? d->new_file.path : d->old_file.path), QString(), "C", false));
            continue;
        }
        if (s & (GIT_STATUS_INDEX_NEW | GIT_STATUS_INDEX_MODIFIED | GIT_STATUS_INDEX_DELETED | GIT_STATUS_INDEX_RENAMED | GIT_STATUS_INDEX_TYPECHANGE)) {
            const git_diff_delta *d = e->head_to_index;
            const char *letter = (s & GIT_STATUS_INDEX_NEW) ? "A" : (s & GIT_STATUS_INDEX_DELETED)  ? "D"
                                                                : (s & GIT_STATUS_INDEX_RENAMED)    ? "R"
                                                                : (s & GIT_STATUS_INDEX_TYPECHANGE) ? "T"
                                                                                                    : "M";
            const QString path = u8(d->new_file.path ? d->new_file.path : d->old_file.path);
            ws.staged.append(entry(path, (s & GIT_STATUS_INDEX_RENAMED) ? u8(d->old_file.path) : QString(), letter, false));
        }
        if (s & (GIT_STATUS_WT_NEW | GIT_STATUS_WT_MODIFIED | GIT_STATUS_WT_DELETED | GIT_STATUS_WT_TYPECHANGE | GIT_STATUS_WT_RENAMED)) {
            const git_diff_delta *d = e->index_to_workdir;
            const bool untracked = s & GIT_STATUS_WT_NEW;
            const char *letter = untracked ? "A" : (s & GIT_STATUS_WT_DELETED)  ? "D"
                                               : (s & GIT_STATUS_WT_TYPECHANGE) ? "T"
                                                                                : "M";
            ws.unstaged.append(entry(u8(d->new_file.path ? d->new_file.path : d->old_file.path), QString(), letter, untracked));
        }
    }
    ws.fingerprint = fingerprintOf(r);
    return ws;
}

QByteArray imageBytes(const QString &root, const QString &spec) {
    if (spec.startsWith(QLatin1String("blob/"))) {
        GRepo r;
        if (!openRepo(r, root)) return {};
        git_oid oid;
        if (git_oid_fromstr(&oid, spec.mid(5).toLatin1().constData()) != 0) return {};
        GBlob b;
        if (git_blob_lookup(b.out(), r, &oid) != 0) return {};
        return QByteArray(static_cast<const char *>(git_blob_rawcontent(b)), qsizetype(git_blob_rawsize(b)));
    }
    if (spec.startsWith(QLatin1String("file/"))) {
        const QString rel = QUrl::fromPercentEncoding(spec.mid(5).toUtf8());
        if (rel.contains(QLatin1String(".."))) return {};
        QFile f(root + QLatin1Char('/') + rel);
        if (f.open(QIODevice::ReadOnly)) return f.readAll();
    }
    return {};
}

// The trees the picks produce go to an in-memory object store: nothing is
// written to the repository.
PickConflict firstConflict(const QString &root, const QString &base, const QStringList &ids) {
    GRepo repo;
    if (!openRepo(repo, root)) return {};
    GPtr<git_odb, git_odb_free> odb;
    git_odb_backend *mem = nullptr;
    if (git_repository_odb(odb.out(), repo) || git_mempack_new(&mem)) return {};
    if (git_odb_add_backend(odb, mem, 1000)) {
        mem->free(mem);
        return {};
    }
    GTree ours;
    if (base.isEmpty()) {
        GPtr<git_treebuilder, git_treebuilder_free> empty;
        git_oid id;
        if (git_treebuilder_new(empty.out(), repo, nullptr) || git_treebuilder_write(&id, empty) || git_tree_lookup(ours.out(), repo, &id)) return {};
    } else {
        GCommit c;
        git_oid id;
        if (git_oid_fromstr(&id, base.toLatin1().constData()) || git_commit_lookup(c.out(), repo, &id) || git_commit_tree(ours.out(), c)) return {};
    }
    for (auto it = ids.crbegin(); it != ids.crend(); ++it) { // oldest first, as the rebase picks them
        GCommit c, parent;
        GTree theirs, ancestor;
        GPtr<git_index, git_index_free> index;
        git_oid id;
        if (git_oid_fromstr(&id, it->toLatin1().constData()) || git_commit_lookup(c.out(), repo, &id) || git_commit_tree(theirs.out(), c)) return {};
        if (git_commit_parentcount(c) && (git_commit_parent(parent.out(), c, 0) || git_commit_tree(ancestor.out(), parent))) return {};
        if (git_merge_trees(index.out(), repo, ancestor, ours, theirs, nullptr)) return {};
        if (git_index_has_conflicts(index)) {
            PickConflict out{u8(git_commit_summary(c)), {}};
            GPtr<git_index_conflict_iterator, git_index_conflict_iterator_free> conflicts;
            const git_index_entry *a, *o, *t;
            if (!git_index_conflict_iterator_new(conflicts.out(), index))
                while (!git_index_conflict_next(&a, &o, &t, conflicts)) out.paths << u8((o ? o : t ? t : a)->path);
            if (out.paths.isEmpty()) out.paths << QStringLiteral("(files not known)");
            return out;
        }
        git_oid tree;
        if (git_index_write_tree_to(&tree, index, repo) || git_tree_lookup(ours.out(), repo, &tree)) return {};
    }
    return {};
}

QStringList messages(const QString &root, const QStringList &ids) {
    GRepo repo;
    if (!openRepo(repo, root)) return {};
    QStringList out;
    for (const QString &id : ids) {
        GCommit c;
        git_oid oid;
        if (git_oid_fromstr(&oid, id.toLatin1().constData()) || git_commit_lookup(c.out(), repo, &oid)) return {};
        out << u8(git_commit_message(c)).trimmed();
    }
    return out;
}

} // namespace gitload
