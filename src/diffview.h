#pragma once
#include <array>
#include "diffdoc.h"
#include <QAbstractScrollArea>
#include <QSet>
#include <QWidget>

class QLabel;
class QToolButton;

// What the diff's right-click menu asks to undo: the whole file, some lines
// (old numbers of '-', new of '+'), or one change inside an edited line.
struct RevertWhat {
    QString path, oldPath;
    bool whole = false;
    QSet<int> del, add;
    int oldNo = -1, newNo = -1; // one change: the removed and the added line
    std::array<int, 4> run = {};
    bool keep = false; // taken out of an unpushed commit: kept in the working files, uncommitted
    QString what = {}; // for the menu and the op strip: "this block", "the removal of “== 0”"
};

// Paints a DiffDoc on a monospace grid: unified or split, wrapped or not.
class DiffArea : public QAbstractScrollArea {
    Q_OBJECT
public:
    explicit DiffArea(QWidget *parent = nullptr);
    void setDoc(const DiffDoc *doc, bool loading);
    void setSplit(bool s);
    void setWrap(bool w);
    bool split() const { return m_split; }
    bool wrap() const { return m_wrap; }

    // 0 = read-only, 1 = unstaged (hunks can be staged), 2 = staged (unstaged)
    void setStaging(int mode);

    // What undoing a change means here, for the right-click menu: none, taken out of
    // an unpushed commit, reverted in the working files, or discarded (uncommitted).
    enum class Revert { None, TakeOut, InFiles, Discard };
    void setRevert(Revert r) { m_revert = r; }

    // the next setDoc calls are a reload of the same file: keep scroll and hunk
    void keepPlace() { m_keepPlace = true; }
    void selectRows(int from, int to); // dev aid / tests: like a gutter drag

signals:
    // changed lines of one hunk to stage/unstage: old line numbers of '-', new of '+'
    void applyHunk(const QSet<int> &del, const QSet<int> &add);
    void blameClicked(const QString &id); // a blamed line's commit
    void revertRequested(const RevertWhat &what);

protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void keyPressEvent(QKeyEvent *) override;
    bool event(QEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void contextMenuEvent(QContextMenuEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void leaveEvent(QEvent *) override;
    void scrollContentsBy(int, int) override { viewport()->update(); }

private:
    struct Row {
        int kind;                   // 0 hunk, 1 context, 2 change (split pair / unified add or del)
        const DocLine *a = nullptr; // unified: the line; split: left (old)
        const DocLine *b = nullptr; // split: right (new)
        const QString *header = nullptr;
        const DocHunk *file = nullptr; // a file's heading (all files in one view)
        const DocHunk *hunk = nullptr; // the hunk the row is of
    };

    // a stageable hunk: contiguous changes, split where the context gap is > 6 lines
    struct Unit {
        int first, last; // row range of the changed lines
        QSet<int> del, add;
    };
    void rebuildRows();
    void addUnifiedRows(const DocHunk &h);
    void addSplitRows(const DocHunk &h, size_t i, size_t j, size_t k);
    void buildUnits();
    int unitAtRow(int row) const;
    int rowAtY(int y) const;
    QRect buttonRect(int unit) const;
    void setCurrent(int unit, bool scroll);
    QRect chipRect() const; // "Stage N lines" for the line selection
    void emitSelection();
    void selectTo(int row);
    void applyCurrent();
    void relayout();
    int visualLines(const DocLine *l, int cols) const;
    static std::vector<int> breaks(const QString &text, int cols); // start column of each visual line
    void paintText(QPainter &p, const DocLine &l, int from, int to, qreal x, qreal top) const;
    void paintBlame(QPainter &p, int row, int top, int h) const;
    void paintHeading(QPainter &p, const Row &r, int top, int vw, int h, int sh) const;
    void paintFileHeading(QPainter &p, const DocHunk &f, int top, int vw, int h) const;
    void paintSelection(QPainter &p, int sv, int vh) const;
    int blameAt(int row) const;
    bool editAt(int row, QPoint pos, RevertWhat *out) const;
    QString revertLabel(const QString &thing, bool keep) const;

    const DiffDoc *m_doc = nullptr;
    bool m_loading = false;
    bool m_split = false, m_wrap = false;
    bool m_userSplit = false; // the toolbar's choice; a blame shows one column regardless
    bool m_blame = false;
    std::vector<Row> m_rows;
    std::vector<int> m_y; // top of each row, in pixels; m_y.back() = total height
    QFont m_font, m_bold, m_italic;
    qreal m_cw = 8;
    int m_lh = 18;
    int m_cols = 80; // wrap columns (unified) or per side (split)
    std::vector<Unit> m_units;
    int m_staging = 0, m_current = -1, m_hoverUnit = -1;
    bool m_keepPlace = false;
    Revert m_revert = Revert::None;

    // line selection (unified view): rows of changed lines
    QSet<int> m_sel;
    int m_selAnchor = -1;
    bool m_dragging = false, m_dragAdd = true, m_hoverChip = false;
    QSet<int> m_selBase; // selection before the current drag
};

class DiffView : public QWidget {
    Q_OBJECT
public:
    explicit DiffView(QWidget *parent = nullptr);
    void setDoc(const DiffDoc *doc, bool loading);
    void setOptions(bool full, bool split, bool wrap);
    bool full() const { return m_full; }
    void setModeLabel(const QString &mode); // "Staged" / "Unstaged" / ""
    DiffArea *area() const { return m_area; }

signals:
    void closeRequested();
    void stepFile(int delta);
    void jumpTo(const QString &id); // a blamed line clicked: its commit
    void optionsChanged(bool full, bool split, bool wrap);

protected:
    void resizeEvent(QResizeEvent *) override;

private:
    void fitToolbar();
    DiffArea *m_area;
    QLabel *m_status, *m_path, *m_stats, *m_mode;
    QToolButton *m_hunks = 0, *m_fullBtn = 0, *m_unified = 0, *m_splitBtn = 0, *m_wrapBtn = 0, *m_viewBtn = 0;
    bool m_full = false;
    bool m_blameMode = false;
};
