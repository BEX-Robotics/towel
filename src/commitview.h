#pragma once
#include "theme.h"
#include <QAbstractScrollArea>
#include <QElapsedTimer>

class QTimer;
class CommitModel;
struct CommitRow;
struct RefGroup;

// The history: graph | refs + message | author | date, painted directly from
// the compact rows. Only visible rows are touched.
class CommitView : public QAbstractScrollArea {
    Q_OBJECT
public:
    explicit CommitView(CommitModel *model, QWidget *parent = nullptr);

    int current() const { return m_current; }
    void setCurrent(int row, bool ensureVisible = true);
    void extendTo(int row);       // the selection from where it started to `row`
    QList<int> selection() const; // rows selected (a Shift range or Ctrl+clicked ones), newest first; else the current one
    void setCompare(int row); // the second commit of a comparison, outlined; -1 for none
    void endReorder();        // after the rebase that applied a reorder: show history as it is
    bool canMove(int delta) const; // the selected commit can go one place up (-1) or down (1) among the unpushed ones
    void moveCurrent(int delta);   // Ctrl+Shift+Up/Down
    void demoDrag(int fromRow, int toRow, bool release); // dev aid: drag a row onto another, as a mouse would
    void demoHover(int row, bool onPush);                // dev aid: the mouse resting on a row, or on its push button

    // Unpushed commits get a push button while hovered: `remote` is the branch's
    // upstream ("origin/main"; empty: none), at commit `remoteID`, `ahead`
    // commits below HEAD.
    void setPushTarget(const QString &remote, const QString &remoteID, int ahead);

    // A push is running up to the unpushed commit `depth` below the branch's
    // tip: the upstream's label shows there at once and the commits it sends
    // pulse, until cleared (-1). A depth, as a rebase before the push keeps it.
    void setPendingPush(int depth);
    int pendingPush() const { return m_pendingPush; }

signals:
    void currentChanged(int row);
    void pickedChanged(); // a Ctrl+click changed the selection
    void menuRequested(int row, const QPoint &globalPos);
    void compareRequested(int row); // -1: a click ends the comparison the menu started
    void pushRequested(int row);    // the hover button: push the branch up to this commit

    // A commit dropped in a new place: rebase onto `base` (empty: the root) with `ids`, newest
    // first, provided the branch still ends at `tip`
    void reorderRequested(const QString &base, const QStringList &ids, const QString &tip);

protected:
    bool event(QEvent *) override;
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void contextMenuEvent(QContextMenuEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void leaveEvent(QEvent *) override;
    void keyPressEvent(QKeyEvent *) override;
    bool viewportEvent(QEvent *) override;
    void scrollContentsBy(int, int) override;

private:
    void relayout();
    int rowAt(int y) const;
    int graphWidth(int minLanes) const;
    int titleGap() const { return theme::z(10); } // from the graph to the title
    int m_graphWidthCache = 60;
    int m_refsWidthCache = 0; // set with the graph's by fitColumns, on each paint
    void fitColumns();
    bool titlesCut() const; // a title on or near the screen does not fit at the roomy widths
    int refsNeeded() const;
    int refsWidthFull() const;
    qreal chipTextWidth(const RefGroup &g, qreal maxW) const;
    qreal chipWidth(const RefGroup &g, qreal maxW) const;
    RefGroup shownRef(const QList<RefGroup> &refs) const;
    static int moreWidth(int count);
    int m_rowHAtZoom = rowHeight(); // row height before the last zoom, to keep the top row in place
    int refsWidth() const { return m_refsWidthCache; } // left column with branch/tag chips; 0 when narrow (chips go inline)
    int authorWidth() const { return m_authorWidthCache; }
    int authorWidthFull() const;
    int authorsNeeded() const;
    int m_authorWidthCache = 0; // set by fitColumns, on each paint
    int dateWidth() const;
    int blastWidth() const; // the blast radius icon left of the date
    void paintRow(QPainter &p, int slot, int y);
    void paintLifted(QPainter &p);
    void paintRefColumn(QPainter &p, const QList<RefGroup> &refs, const QColor &lane, int col, qreal cy);
    void paintDropGap(QPainter &p, const QRectF &area);
    void paintMessage(QPainter &p, int row, int x, int y, int avail);
    void paintColumns(QPainter &p, int row, int y);
    QRect blastRect(int y) const;
    void paintGraph(QPainter &p, int slot, int content, const QRectF &cell); // content -1: lines only
    void paintNode(QPainter &p, const CommitRow *r, qreal x, qreal mid);
    qreal paintChip(QPainter &p, const RefGroup &g, const QColor &lane, qreal x, qreal cy, qreal maxW);

    // Reordering by drag. The movable rows (the model's, newest first) are
    // slots: each keeps its graph lines and branch labels, and shows the commit
    // m_order puts there. m_current and m_compare are commits (rows of the
    // model), m_hover a slot.
    int chainIndex(int slot) const; // -1: not a movable row
    int contentAt(int slot) const;
    int slotOf(int content) const;
    bool reordered() const;
    int deepestChanged() const; // the lowest slot whose commit moved; -1 for none
    QStringList chainIDs() const; // the movable commits, newest first
    int chainAddedOnTop() const;
    void carryDrag(int added);
    void startDrag();
    void dragTo(int y);
    void endDrag(bool keep); // keep: the order it reached, else the one before it
    bool selected(int slot) const;
    void togglePicked(int row);
    void applyOrder();
    std::vector<int> m_order; // content row per slot while a reorder is made or applied, else empty
    std::vector<int> m_beforeDrag;
    int m_dragAt = -1;    // slot index of the dragged commit
    int m_pressSlot = -1; // the slot the left button went down on, while it is down
    int m_pressY = 0;
    std::vector<int> m_pressChain; // the movable rows at the press, to follow them through a reload
    QStringList m_pressChainIDs;
    int m_grab = 0;   // mouse y minus the dragged row's top
    int m_mouseY = 0; // while dragging
    bool m_dragging = false;
    bool m_applying = false; // the rebase of a new order is running
    QTimer *m_edgeScroll = 0; // keeps scrolling while the mouse rests near an edge

    CommitModel *m_model;
    int m_current = -1;
    int m_anchor = -1;       // where a Shift-selection started; -1: none
    QList<int> m_picked;     // rows Ctrl+clicked into the selection, the current one among them; empty: none
    bool m_extending = false; // setCurrent keeps the selection
    int m_hover = -1;

    // the hover push button
    int pushCount(int slot) const; // commits a push up to the one in `slot` sends; 0: no button there
    QRect pushButtonRect(int slot) const;
    void paintPushButton(QPainter &p, int slot, int y, const QColor &rowBg);
    void paintPushPreview(QPainter &p);
    QList<RefGroup> refsShown(int slot) const; // the slot's labels, the upstream's moved to a pending push
    void paintPushPending(QPainter &p);
    QString m_pushRemote, m_pushRemoteID;
    int m_pendingPush = -1;
    QTimer *m_pulse = 0;
    QElapsedTimer m_pulseClock = {};
    int m_pushAhead = 0;
    bool m_hoverPush = false; // the mouse is on the button of the hovered row
    int m_compare = -1;
    // row = one line of message text plus padding that grows slower than the text
    static int rowHeight() { return theme::lineHeight(13) + theme::zp(8); }
    static int nodeSize() { return std::min(theme::z(20), rowHeight() - 4); }
    static int laneWidth() { return nodeSize() - theme::zp(2); }
};
