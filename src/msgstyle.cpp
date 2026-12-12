#include "msgstyle.h"

#include "theme.h"

#include <QEvent>
#include <QHelpEvent>
#include <QLabel>
#include <QPlainTextEdit>
#include <QSyntaxHighlighter>
#include <QTextDocument>
#include <QToolTip>

#include <algorithm>

namespace {

constexpr int titleMax = 72;

// Block state: no title yet (blank lines before it), in the title, or past it.
enum State { before = 0, inTitle = 1, after = 2 };

// The first non-blank line: git's cleanup drops blank lines above the subject.
QTextBlock titleBlock(const QTextDocument *doc) {
    QTextBlock b = doc->firstBlock();
    while (b.isValid() && b.text().trimmed().isEmpty())
        b = b.next();

    return b;
}

class Highlighter : public QSyntaxHighlighter {
public:
    using QSyntaxHighlighter::QSyntaxHighlighter;

protected:
    void highlightBlock(const QString &line) override {
        const int prev = std::max(previousBlockState(), int(before));
        const bool blank = line.trimmed().isEmpty();
        if (prev == after || (prev == inTitle && blank)) {
            setCurrentBlockState(after);
            return;
        }

        setCurrentBlockState(blank ? before : inTitle);
        if (blank)
            return;

        QTextCharFormat bold;
        bold.setFontWeight(QFont::Bold);

        // a second title line: git joins it into the subject, usually by accident
        if (prev == inTitle)
            bold.setForeground(theme::yellow);

        setFormat(0, int(line.size()), bold);
        if (prev == before && line.size() > titleMax) {
            QTextCharFormat over = bold; // marked like a spelling mistake: still readable, not greyed out
            over.setUnderlineStyle(QTextCharFormat::WaveUnderline);
            over.setUnderlineColor(theme::yellow);
            setFormat(titleMax, int(line.size()) - titleMax, over);
        }
    }
};

void updateHint(QPlainTextEdit *edit, QLabel *hint) {
    const QTextBlock title = titleBlock(edit->document());
    const int len = title.isValid() ? int(title.text().trimmed().size()) : 0;
    QString text = QStringLiteral("Title %1/%2").arg(len).arg(titleMax);
    if (title.isValid() && title.next().isValid() && !title.next().text().trimmed().isEmpty())
        text += QStringLiteral(" · leave a blank line before the description");
    hint->setText(text);
}

// The character under `pos`, or a null cursor over empty space.
// cursorForPosition gives the nearest gap between characters instead.
QTextCursor charAt(const QPlainTextEdit *edit, const QPoint &pos) {
    QTextCursor at = edit->cursorForPosition(pos);
    const QRect gap = edit->cursorRect(at); // above the mouse: a wrap, the gap starts the next screen line
    if ((pos.x() < gap.left() || pos.y() < gap.top()) && at.positionInBlock() > 0)
        at.movePosition(QTextCursor::Left);
    if (at.positionInBlock() >= at.block().length() - 1)
        return {}; // right of the line's last character

    const QRect left = edit->cursorRect(at);
    QTextCursor next = at;
    next.movePosition(QTextCursor::Right);
    const QRect right = edit->cursorRect(next);
    const bool sameLine = right.top() == left.top();
    if (pos.y() < left.top() || pos.y() > left.bottom() || pos.x() < left.left() || (sameLine && pos.x() >= right.left()))
        return {};

    return at;
}

// What the highlighter's marks mean, on hover: the text past column 72, and a
// title line with no blank line above the description.
QString markTip(const QTextCursor &at) {
    const QTextBlock b = at.block();
    if (at.isNull() || b.userState() != inTitle)
        return {};

    const QTextBlock prev = b.previous();
    if (prev.isValid() && prev.userState() == inTitle)
        return QStringLiteral("No blank line above this line, so git joins it into the title.\n"
                              "Leave an empty line before it to make it the description.");
    if (at.positionInBlock() >= titleMax)
        return QStringLiteral("Past 72 characters: git log --oneline and GitHub cut the title here.\n"
                              "Move the rest into the description, after a blank line.");
    return {};
}

class TipFilter : public QObject {
public:
    explicit TipFilter(QPlainTextEdit *edit) : QObject(edit), m_edit(edit) {}

protected:
    bool eventFilter(QObject *, QEvent *e) override {
        if (e->type() != QEvent::ToolTip)
            return false;

        auto *he = static_cast<QHelpEvent *>(e);
        const QString tip = markTip(charAt(m_edit, he->pos()));
        if (tip.isEmpty()) {
            QToolTip::hideText(); // a mark's tip shown a moment ago
            return false;         // the edit's own tooltip, if it has one
        }

        QToolTip::showText(he->globalPos(), tip, m_edit->viewport());
        return true;
    }

private:
    QPlainTextEdit *m_edit;
};

} // namespace

namespace msgstyle {

void attach(QPlainTextEdit *edit, QLabel *hint) {
    new Highlighter(edit->document());
    edit->viewport()->installEventFilter(new TipFilter(edit));
    if (!hint)
        return;

    QObject::connect(edit, &QPlainTextEdit::textChanged, hint, [edit, hint] { updateHint(edit, hint); });
    updateHint(edit, hint);
}

} // namespace msgstyle
