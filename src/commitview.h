#pragma once
#include "theme.h"
#include <QAbstractScrollArea>

class QLabel;
class QPushButton;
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
    void setCompare(int row); // the second commit of a comparison, outlined; -1 for none
    void endReorder();        // after the rebase that applied a reorder: show history as it is
    void demoDrag(int fromRow, int toRow, bool release); // dev aid: drag a row onto another, as a mouse would
    void demoApply();                      // dev aid: the Apply button

signals:
    void currentChanged(int row);
    void menuRequested(int row, const QPoint &globalPos);
    void compareRequested(int row); // Ctrl+click; -1 when a plain click ends the comparison

    // Apply on a reorder: rebase onto `base` (empty: the root) with `ids`, newest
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
    int graphWidth() const;
    int m_graphWidthCache = 60;
    int m_rowHAtZoom = rowHeight(); // row height before the last zoom, to keep the top row in place
    int refsWidth() const;          // left column with branch/tag chips; 0 when narrow (chips go inline)
    int authorWidth() const;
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
    void startDrag();
    void dragTo(int y);
    void endDrag(bool keep); // keep: the order it reached, else the one before it
    void moveCurrent(int delta);
    void cancelReorder();
    void buildBar();
    void updateBar();
    void placeBar();
    std::vector<int> m_order; // content row per slot while a reorder is pending, else empty

    // The pending order by commit id, cached at each change: rows renumber on a
    // reload, and the order is carried over when the movable ids are the same.
    QStringList m_orderChain; // the movable ids it was made for
    QStringList m_orderIds;   // the commits in it, newest first
    std::vector<int> m_beforeDrag;
    int m_dragAt = -1;    // slot index of the dragged commit
    int m_pressSlot = -1; // the slot the left button went down on, while it is down
    int m_pressY = 0;
    int m_grab = 0;   // mouse y minus the dragged row's top
    int m_mouseY = 0; // while dragging
    QString m_moved;  // the commit the reorder popup sits under: the last one dragged or moved
    int m_barX = -1;  // where the reorder popup centres: the x the drag ended at, -1 by the message
    bool m_dragging = false;
    bool m_applying = false; // Apply pressed, rebase running
    QTimer *m_edgeScroll = 0; // keeps scrolling while the mouse rests near an edge
    QWidget *m_bar = 0;
    QLabel *m_barText = 0;
    QPushButton *m_apply = 0;
    QPushButton *m_cancel = 0;

    CommitModel *m_model;
    int m_current = -1;
    int m_hover = -1;
    int m_compare = -1;
    // row = one line of message text plus padding that grows slower than the text
    static int rowHeight() { return theme::lineHeight(13) + theme::zp(8); }
    static int nodeSize() { return std::min(theme::z(20), rowHeight() - 4); }
    static int laneWidth() { return nodeSize() - theme::zp(2); }
};
