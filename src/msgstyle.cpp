#include "msgstyle.h"

#include "theme.h"

#include <QLabel>
#include <QPlainTextEdit>
#include <QSyntaxHighlighter>
#include <QTextDocument>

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

} // namespace

namespace msgstyle {

void attach(QPlainTextEdit *edit, QLabel *hint) {
    new Highlighter(edit->document());
    if (!hint)
        return;

    QObject::connect(edit, &QPlainTextEdit::textChanged, hint, [edit, hint] { updateHint(edit, hint); });
    updateHint(edit, hint);
}

} // namespace msgstyle
