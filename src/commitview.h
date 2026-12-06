#pragma once
#include "theme.h"
#include <QAbstractScrollArea>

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

signals:
    void currentChanged(int row);
    void menuRequested(int row, const QPoint &globalPos);
    void compareRequested(int row); // Ctrl+click; -1 when a plain click ends the comparison

protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void contextMenuEvent(QContextMenuEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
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
    void paintRow(QPainter &p, int row, int y);
    void paintRefColumn(QPainter &p, const QList<RefGroup> &refs, const QColor &lane, int col, qreal cy);
    void paintMessage(QPainter &p, int row, int x, int y, int avail);
    void paintColumns(QPainter &p, int row, int y);
    QRect blastRect(int y) const;
    void paintGraph(QPainter &p, int row, const QRectF &cell);
    void paintNode(QPainter &p, const CommitRow *r, qreal x, qreal mid);
    qreal paintChip(QPainter &p, const RefGroup &g, const QColor &lane, qreal x, qreal cy, qreal maxW);

    CommitModel *m_model;
    int m_current = -1;
    int m_hover = -1;
    int m_compare = -1;
    // row = one line of message text plus padding that grows slower than the text
    static int rowHeight() { return theme::lineHeight(13) + theme::zp(8); }
    static int nodeSize() { return std::min(theme::z(20), rowHeight() - 4); }
    static int laneWidth() { return nodeSize() - theme::zp(2); }
};
