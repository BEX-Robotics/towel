#include "palette.h"
#include "theme.h"

#include <QApplication>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPointer>
#include <QShortcut>
#include <QStyledItemDelegate>
#include <QVBoxLayout>
#include <algorithm>

int paletteScore(const QString &title, const QString &query) {
    const QString t = title.toLower();
    int score = 0, at = 0, run = 0;
    for (const QChar q : query.toLower()) {
        if (q.isSpace()) continue;
        const int i = int(t.indexOf(q, at));
        if (i < 0) return -1;
        run = i == at && at ? run + 1 : 0;
        score += 1 + 3 * run + (!i || !t[i - 1].isLetterOrNumber() ? 4 : 0); // runs and word starts count
        at = i + 1;
    }
    return std::max(1, score * 8 - int(t.size())); // shorter titles first on a tie; a match never drops out
}

namespace {
// A command's title, and its hint dim at the right edge.
class PaletteItem : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void paint(QPainter *p, const QStyleOptionViewItem &option, const QModelIndex &index) const override {
        QStyleOptionViewItem opt = option;
        initStyleOption(&opt, index);
        const QString title = opt.text, hint = index.data(Qt::UserRole).toString();
        opt.text.clear();
        opt.widget->style()->drawControl(QStyle::CE_ItemViewItem, &opt, p, opt.widget);
        const QRect r = opt.rect.adjusted(theme::z(8), 0, -theme::z(8), 0);
        const QFontMetrics fm(opt.font);
        const int hintWidth = hint.isEmpty() ? 0 : std::min(fm.horizontalAdvance(hint) + theme::z(2), r.width() / 3);
        const int titleWidth = r.width() - (hintWidth ? hintWidth + theme::z(16) : 0);
        const bool selected = opt.state & QStyle::State_Selected;
        p->setFont(opt.font);
        p->setPen(selected ? opt.palette.highlightedText().color() : theme::text);
        p->drawText(QRect(r.left(), r.top(), titleWidth, r.height()), Qt::AlignVCenter | Qt::AlignLeft, fm.elidedText(title, Qt::ElideRight, titleWidth));
        p->setPen(theme::dim);
        p->drawText(r, Qt::AlignVCenter | Qt::AlignRight, fm.elidedText(hint, Qt::ElideLeft, hintWidth));
    }
};
} // namespace

CommandPalette::CommandPalette(QWidget *window, std::function<std::vector<PaletteCommand>()> commands) : QWidget(window) {
    for (const char *key : {"Ctrl+Shift+P", "F1"})
        connect(new QShortcut(QKeySequence(QString::fromLatin1(key)), window), &QShortcut::activated, this, [this, commands] { open(commands()); });
    setObjectName(QStringLiteral("palette"));
    setAttribute(Qt::WA_StyledBackground); // a plain QWidget paints no style sheet background otherwise
    new QVBoxLayout(this);
    m_edit = new QLineEdit(this);
    m_edit->setPlaceholderText(QStringLiteral("Type a command, a branch, a repository…"));
    m_edit->installEventFilter(this);
    window->installEventFilter(this); // follow its size
    connect(theme::Zoom::instance(), &theme::Zoom::changed, this, [this] {
        if (isVisible()) fit();
    });
    m_list = new QListWidget(this);
    m_list->setFocusPolicy(Qt::NoFocus);
    m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_list->setItemDelegate(new PaletteItem(m_list));
    layout()->addWidget(m_edit);
    layout()->addWidget(m_list);
    connect(m_edit, &QLineEdit::textChanged, this, &CommandPalette::filter);
    connect(m_list, &QListWidget::itemClicked, this, &CommandPalette::runCurrent);
    hide();
}

void CommandPalette::open(std::vector<PaletteCommand> commands, const QString &typed) {
    m_commands = std::move(commands);
    if (!isVisible()) m_returnFocus = QApplication::focusWidget();
    fit();
    m_edit->setText(typed);
    filter(typed);
    show();
    raise();
    m_edit->setFocus();
}

// Sizes at the zoom of the moment, centred near the top of the window.
void CommandPalette::fit() {
    setStyleSheet(QStringLiteral("QWidget#palette { background: %1; border: %4px solid %2; border-radius: %5px; }"
                                 "QListWidget { background: transparent; border: none; }"
                                 "QListWidget::item { padding: %6px %7px; border-radius: %8px; }"
                                 "QListWidget::item:selected { background: %3; }")
            .arg(theme::panel.name(), theme::border.name(), theme::selection.name())
            .arg(std::max(1, theme::z(1)))
            .arg(theme::z(10))
            .arg(theme::z(6))
            .arg(theme::z(8))
            .arg(theme::z(6)));
    layout()->setContentsMargins(theme::z(10), theme::z(10), theme::z(10), theme::z(10));
    m_edit->setFont(theme::uiFont(14));
    m_list->setFont(theme::uiFont(13));
    place();
}

void CommandPalette::place() {
    const QWidget *w = parentWidget();
    const int width = std::clamp(w->width() - theme::z(40), 1, theme::z(560));
    setGeometry((w->width() - width) / 2, theme::z(60), width, std::clamp(w->height() - theme::z(80), 1, theme::z(420)));
}

// Closing hands the keyboard back to whatever had it before.
void CommandPalette::close() {
    hide();
    if (m_returnFocus) m_returnFocus->setFocus();
}

void CommandPalette::filter(const QString &text) {
    std::vector<std::pair<int, int>> ranked; // score, command
    for (int i = 0; i < int(m_commands.size()); ++i)
        if (const int s = text.trimmed().isEmpty() ? 0 : paletteScore(m_commands[i].title, text); s >= 0) ranked.emplace_back(s, i);
    std::stable_sort(ranked.begin(), ranked.end(), [](const auto &a, const auto &b) { return a.first > b.first; });
    m_list->clear();
    m_shown.clear();
    for (const auto &[score, i] : ranked) {
        const PaletteCommand &c = m_commands[i];
        auto *item = new QListWidgetItem(c.title, m_list);
        item->setData(Qt::UserRole, c.hint);
        item->setToolTip(c.hint); // the hint may be cut short
        m_shown.push_back(i);
    }
    m_list->setCurrentRow(0);
}

void CommandPalette::runCurrent() {
    const int row = m_list->currentRow();
    if (row < 0 || row >= int(m_shown.size())) return;
    const std::function<void()> run = m_commands[m_shown[row]].run; // a copy: running may reopen the palette
    close();
    run();
}

bool CommandPalette::eventFilter(QObject *o, QEvent *e) {
    if (o == parentWidget()) {
        if (e->type() == QEvent::Resize && isVisible()) place();
        return false;
    }
    if (o != m_edit) return QWidget::eventFilter(o, e);
    if (e->type() == QEvent::ShortcutOverride) { // every key is the palette's while it is open: no Ctrl+Tab or Ctrl+Return behind it
        e->accept();
        return true;
    }
    if (e->type() == QEvent::FocusOut) hide(); // focus is going somewhere the user chose: leave it there
    if (e->type() != QEvent::KeyPress) return false;
    const int key = static_cast<QKeyEvent *>(e)->key();
    const int n = m_list->count();
    if (key == Qt::Key_Down || key == Qt::Key_Up) {
        if (n) m_list->setCurrentRow((m_list->currentRow() + (key == Qt::Key_Down ? 1 : n - 1)) % n);
        return true;
    }
    if (key == Qt::Key_Return || key == Qt::Key_Enter) {
        runCurrent();
        return true;
    }
    if (key == Qt::Key_Escape) {
        close();
        return true;
    }
    return false;
}
