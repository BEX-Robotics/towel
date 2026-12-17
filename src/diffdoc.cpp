#include "diffdoc.h"
#include "theme.h"

#include <KSyntaxHighlighting/AbstractHighlighter>
#include <KSyntaxHighlighting/Definition>
#include <KSyntaxHighlighting/Format>
#include <KSyntaxHighlighting/Repository>
#include <KSyntaxHighlighting/State>
#include <KSyntaxHighlighting/Theme>
#include <QHash>
#include <QMutex>
#include <QRegularExpression>
#include <algorithm>

namespace KS = KSyntaxHighlighting;
using Runs = std::vector<std::array<int, 4>>;

namespace {

constexpr int highlightBudget = 20000; // lines; bigger diffs are shown plain

class LineHighlighter : public KS::AbstractHighlighter {
public:
    std::vector<ColorSpan> spans;
    KS::State run(const QString &line, const KS::State &st) {
        spans.clear();
        return highlightLine(line, st);
    }

protected:
    void applyFormat(int offset, int length, const KS::Format &f) override {
        if (length <= 0 || f.isDefaultTextStyle(theme())) return;
        spans.push_back({offset, length, f.hasTextColor(theme()) ? f.textColor(theme()).rgb() : 0, f.isBold(theme()), f.isItalic(theme())});
    }
};

KS::Repository &syntaxRepo() {
    static KS::Repository repo; // loaded once, on first diff
    return repo;
}

// A replaced run, [as, ae) on a and [bs, be) on b, narrowed to the characters
// that differ: when text was only inserted or removed, or two letters or more
// are shared at its ends. "the" to "one" stays whole words, not "th" to "on".
void pushNarrowed(const QString &a, const QString &b, int as, int ae, int bs, int be, Ranges &ra, Ranges &rb, Runs &runs) {
    if (as == ae && bs == be)
        return;

    int as2 = as, ae2 = ae, bs2 = bs, be2 = be;
    while (as2 < ae2 && bs2 < be2 && a[as2] == b[bs2]) ++as2, ++bs2;
    while (as2 < ae2 && bs2 < be2 && a[ae2 - 1] == b[be2 - 1]) --ae2, --be2;
    if (as2 == ae2 || bs2 == be2 || (ae - as) - (ae2 - as2) >= 2) as = as2, ae = ae2, bs = bs2, be = be2;
    ra.push_back({as, ae});
    rb.push_back({bs, be});
    runs.push_back({as, ae, bs, be});
}

// Marks only blanks apart read as one; an insertion point stays apart.
void joinGaps(Ranges &r, const QString &s) {
    Ranges out = {};
    for (const auto &x : r) {
        const bool join = !out.empty() && out.back().first < out.back().second && x.first < x.second
            && s.mid(out.back().second, x.first - out.back().second).trimmed().isEmpty();
        if (join)
            out.back().second = x.second;
        else
            out.push_back(x);
    }
    r.swap(out);
}

// The characters that changed between two lines, on each side. Tokens (words,
// runs of spaces, single symbols) are matched first, then each replaced run is
// narrowed, so a one-letter fix in a name marks the letter. Returns false when
// the lines are too different for marks to help.
bool changedRanges(const QString &a, const QString &b, Ranges &ra, Ranges &rb, Runs &runs) {
    static const QRegularExpression tok(QStringLiteral("\\w+|\\s+|[^\\w\\s]"));
    auto split = [](const QString &s) {
        std::vector<QStringView> out;
        auto it = tok.globalMatchView(s);
        while (it.hasNext()) out.push_back(it.next().capturedView());
        return out;
    };
    const auto ta = split(a), tb = split(b);
    const size_t n = ta.size(), m = tb.size();
    if (n == 0 || m == 0 || n * m > 90000) return false;
    std::vector<uint16_t> dp((n + 1) * (m + 1), 0);
    auto at = [&](size_t i, size_t j) -> uint16_t & { return dp[i * (m + 1) + j]; };
    for (size_t i = n; i-- > 0;)
        for (size_t j = m; j-- > 0;)
            at(i, j) = ta[i] == tb[j] ? at(i + 1, j + 1) + 1 : std::max(at(i + 1, j), at(i, j + 1));

    size_t i = 0, j = 0;
    int pa = 0, pb = 0, common = 0, runA = 0, runB = 0; // run*: where the current replaced run began
    while (i < n && j < m) {
        if (ta[i] == tb[j]) {
            pushNarrowed(a, b, runA, pa, runB, pb, ra, rb, runs);
            if (!ta[i].trimmed().isEmpty()) common += int(ta[i].size());
            pa += int(ta[i++].size());
            pb += int(tb[j++].size());
            runA = pa;
            runB = pb;
        } else if (at(i + 1, j) >= at(i, j + 1))
            pa += int(ta[i++].size());
        else
            pb += int(tb[j++].size());
    }
    for (; i < n; ++i) pa += int(ta[i].size());
    for (; j < m; ++j) pb += int(tb[j].size());
    pushNarrowed(a, b, runA, pa, runB, pb, ra, rb, runs);
    joinGaps(ra, a);
    joinGaps(rb, b);
    const int longest = int(std::max(a.trimmed().size(), b.trimmed().size()));

    return longest > 0 && common * 10 >= longest * 3;
}

// Each removed line paired with the next added line that reads as its edit,
// within a few lines, in order: 'w' when only the whitespace differs, 'm'
// with marks. An added comment line in between does not take its place.
void markEdits(DocHunk &h) {
    const size_t n = h.lines.size();
    size_t i = 0;
    while (i < n) {
        if (h.lines[i].t != '-') {
            ++i;
            continue;
        }
        size_t j = i;
        while (j < n && h.lines[j].t == '-') ++j;
        size_t k = j;
        while (k < n && h.lines[k].t == '+') ++k;
        size_t next = j; // added lines before it are taken or passed over
        for (size_t d = i; d < j; ++d) {
            DocLine &was = h.lines[d];
            for (size_t a = next; a < std::min(k, next + 8); ++a) {
                DocLine &now = h.lines[a];
                Ranges ra, rb;
                Runs runs = {};
                const bool spaces = was.text.simplified() == now.text.simplified();
                if (!spaces && !changedRanges(was.text, now.text, ra, rb, runs))
                    continue;

                was.tone = now.tone = spaces ? 'w' : 'm';
                was.marks = std::move(ra);
                now.marks = std::move(rb);
                now.runs = std::move(runs);
                was.pair = int(a);
                now.pair = int(d);
                next = a + 1;
                break;
            }
        }
        i = std::max(k, i + 1);
    }
}

// A line's text for matching moved lines; empty without some substance (a
// brace or "return;" moves with everything).
QString moveKey(const DocLine &l) {
    const QString k = l.text.simplified();
    int letters = 0;
    for (const QChar c : k) letters += c.isLetterOrNumber();
    return letters >= 4 ? k : QString();
}

// Lines removed in one place and added in another: 'v' on both. A block of
// removed (or added) lines is moved when most of its lines with substance are
// on the other side, though some were edited on the way; a lone line when long.
void markMoved(std::vector<DocHunk> &hunks) {
    QHash<QString, int> removed, added;
    for (const DocHunk &h : hunks)
        for (const DocLine &l : h.lines)
            if (l.tone == 0 && l.t != ' ')
                if (const QString k = moveKey(l); !k.isEmpty()) ++(l.t == '-' ? removed : added)[k];

    for (DocHunk &h : hunks) {
        const size_t n = h.lines.size();
        std::vector<char> hit(n, 0);
        for (size_t i = 0; i < n; ++i) {
            const DocLine &l = h.lines[i];
            const QString k = l.tone == 0 && l.t != ' ' ? moveKey(l) : QString();
            hit[i] = !k.isEmpty() && (l.t == '-' ? added : removed).contains(k);
        }
        for (size_t i = 0; i < n;) {
            const char t = h.lines[i].t;
            size_t j = i;
            int hits = 0, solid = 0;
            for (; j < n && h.lines[j].t == t && t != ' ' && h.lines[j].tone == 0; ++j) {
                hits += hit[j];
                solid += !moveKey(h.lines[j]).isEmpty();
            }
            for (size_t k = i; k < j; ++k)
                if ((hits >= 2 && 2 * hits >= solid) || (hit[k] && h.lines[k].text.trimmed().size() >= 30)) h.lines[k].tone = 'v';
            i = std::max(j, i + 1);
        }
    }
}

} // namespace

DiffDoc buildDiffDoc(DiffData &&d) {
    DiffDoc doc = {};
    int total = 0;
    for (const auto &h : d.hunks) total += int(h.lines.size());
    const bool rich = total <= highlightBudget;

    static QMutex hlMutex; // the syntax repository is not thread-safe
    QMutexLocker lock(&hlMutex);
    LineHighlighter hl;
    const KS::Definition def = rich ? syntaxRepo().definitionForFileName(d.path) : KS::Definition();
    const bool useHl = rich && def.isValid();
    if (useHl) {
        hl.setDefinition(def);
        const bool light = theme::light();
        KS::Theme th = syntaxRepo().theme(light ? QStringLiteral("Breeze Light") : QStringLiteral("Breeze Dark"));
        hl.setTheme(th.isValid() ? th : syntaxRepo().defaultTheme(light ? KS::Repository::LightTheme : KS::Repository::DarkTheme));
    }

    for (auto &h : d.hunks) {
        DocHunk out = {};
        out.header = h.header;
        out.path = d.path;
        out.oldPath = d.oldPath;
        const size_t n = h.lines.size();
        out.lines.resize(n);
        KS::State oldSt, newSt;
        for (size_t i = 0; i < n; ++i) {
            DLine &l = h.lines[i];
            DocLine &o = out.lines[i];
            o.t = l.t;
            o.o = l.o;
            o.n = l.n;
            o.text = std::move(l.s);
            if (o.t == '+') ++doc.additions;
            if (o.t == '-') ++doc.deletions;
            doc.maxCols = std::max(doc.maxCols, int(o.text.size()));
            if (useHl) {
                if (o.t == '-')
                    oldSt = hl.run(o.text, oldSt);
                else {
                    newSt = hl.run(o.text, newSt);
                    if (o.t == ' ') oldSt = newSt;
                }
                o.spans = hl.spans;
            }
        }
        if (rich) markEdits(out);
        doc.hunks.push_back(std::move(out));
    }
    if (rich) markMoved(doc.hunks);
    d.hunks.clear();
    doc.meta = std::move(d);
    return doc;
}

DiffDoc buildAllDoc(std::vector<DiffData> &&files) {
    DiffDoc doc = {};
    doc.all = true;
    if (files.size() == 1 && !files.front().error.isEmpty()) {
        doc.meta = std::move(files.front());
        return doc;
    }
    for (DiffData &f : files) {
        DocHunk heading = {};
        heading.file = true;
        heading.status = f.status;
        heading.path = f.path;
        heading.oldPath = f.oldPath;
        heading.header = f.oldPath.isEmpty() ? f.path : f.oldPath + QStringLiteral(" \u2192 ") + f.path; // →
        if (f.image || f.binary) heading.header += f.image ? QStringLiteral("   (an image: open the file to see it)") : QStringLiteral("   (binary)");
        if (f.truncated) heading.header += f.hunks.empty() ? QStringLiteral("   (not shown: the view is full; open the file)") : QStringLiteral("   (cut short)");
        if (f.truncated) doc.meta.truncated = true;
        DiffDoc one = buildDiffDoc(std::move(f));
        doc.hunks.push_back(std::move(heading));
        for (DocHunk &h : one.hunks) doc.hunks.push_back(std::move(h));
        doc.additions += one.additions;
        doc.deletions += one.deletions;
        doc.maxCols = std::max(doc.maxCols, one.maxCols);
        ++doc.files;
    }
    return doc;
}
