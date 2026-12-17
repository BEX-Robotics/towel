#include "conflictview.h"
#include "gitload.h"
#include "theme.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSaveFile>
#include <QScrollArea>
#include <QScrollBar>
#include <QtConcurrent/QtConcurrentRun>

namespace {

constexpr int contextShown = 3; // agreed lines kept on each side of a conflict
constexpr int markerSize = 7;   // git's default conflict-marker-size

// A line without its ending (\n or \r\n).
QByteArray bare(const QByteArray &line) {
    QByteArray b = line;
    while (b.endsWith('\n') || b.endsWith('\r')) b.chop(1);
    return b;
}

// Exactly seven of `c`, then the end or a space and a label: "<<<<<<< HEAD".
// Longer runs (a Markdown underline, an inner conflict of a recursive merge)
// are content.
bool isMarker(const QByteArray &line, char c) {
    const QByteArray b = bare(line);
    for (int i = 0; i < markerSize; ++i)
        if (i >= b.size() || b[i] != c) return false;
    return b.size() == markerSize || b[markerSize] == ' ';
}

QString markerLabel(const QByteArray &line) { return QString::fromUtf8(bare(line).mid(markerSize)).trimmed(); }

QString display(const QList<QByteArray> &lines) {
    QStringList out;
    for (const QByteArray &l : lines) out << gitload::displayText(l.constData(), int(l.size())); // shown only; never written back
    return out.join(QLatin1Char('\n'));
}

QPlainTextEdit *sideText(QWidget *parent, const QList<QByteArray> &lines, const QColor &tint) {
    auto *t = new QPlainTextEdit(display(lines), parent);
    t->setReadOnly(true);
    t->setFont(theme::monoFont(12));
    t->setLineWrapMode(QPlainTextEdit::NoWrap);
    t->setStyleSheet(QStringLiteral("QPlainTextEdit { background: %1; border-radius: 6px; }").arg(tint.name()));
    constexpr int maxShown = 18; // a longer side scrolls inside its box
    const int shown = std::clamp(int(lines.size()), 1, maxShown);
    if (lines.size() <= maxShown) t->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    const int height = QFontMetrics(t->font()).lineSpacing() * shown + int(2 * t->document()->documentMargin()) + theme::z(10);
    t->setFixedHeight(height);
    QScrollBar *bar = t->horizontalScrollBar(); // a line too long for the box: room for the bar, under the last line, not over it
    QObject::connect(bar, &QScrollBar::rangeChanged, t, [t, bar, height](int, int max) { t->setFixedHeight(height + (max > 0 ? bar->sizeHint().height() : 0)); });
    return t;
}

QList<QByteArray> splitLines(const QByteArray &data) {
    QList<QByteArray> lines;
    qsizetype from = 0;
    while (from < data.size()) {
        const qsizetype nl = data.indexOf('\n', from);
        const qsizetype end = nl < 0 ? data.size() : nl + 1;
        lines << data.mid(from, end - from);
        from = end;
    }
    return lines;
}

ConflictFile readConflicts(const QString &file) {
    QFile f(file);
    if (!f.open(QIODevice::ReadOnly)) return {};
    const QByteArray data = f.readAll();
    ConflictFile c = parseConflicts(data);
    c.size = data.size();
    c.mtime_ms = QFileInfo(file).lastModified().toMSecsSinceEpoch();

    return c;
}

} // namespace

int ConflictFile::conflicts() const {
    return int(std::count_if(parts.begin(), parts.end(), [](const Part &p) { return p.conflict; }));
}

int ConflictFile::open() const {
    return int(std::count_if(parts.begin(), parts.end(), [](const Part &p) { return p.conflict && p.choice < 0; }));
}

// git's markers, in the default "merge" style or diff3/zdiff3 (a ||||||| base
// section, dropped here: the choice is between the two sides).
ConflictFile parseConflicts(const QByteArray &data) {
    ConflictFile f = {};
    if (data.contains(char(0))) {
        f.state = ConflictFile::State::Binary;
        return f;
    }
    enum { Outside, Ours, Base, Theirs } state = Outside;
    ConflictFile::Part cur = {};
    for (const QByteArray &line : splitLines(data)) {
        if (state == Outside && isMarker(line, '<')) {
            if (!cur.lines.isEmpty()) f.parts.push_back(cur);
            cur = {};
            cur.conflict = true;
            cur.oursLabel = markerLabel(line);
            state = Ours;
        } else if (state == Ours && isMarker(line, '|'))
            state = Base;
        else if ((state == Ours || state == Base) && isMarker(line, '='))
            state = Theirs;
        else if (state == Theirs && isMarker(line, '>')) {
            cur.theirsLabel = markerLabel(line);
            f.parts.push_back(cur);
            cur = {};
            state = Outside;
        } else if (state == Ours)
            cur.ours << line;
        else if (state == Theirs)
            cur.theirs << line;
        else if (state == Outside)
            cur.lines << line;
    }
    if (state != Outside) {
        f = {};
        f.state = ConflictFile::State::Unterminated;
        return f;
    }
    if (!cur.lines.isEmpty()) f.parts.push_back(cur);
    f.state = ConflictFile::State::Read;

    return f;
}

QByteArray ConflictFile::resolved() const {
    QByteArray out;
    for (const Part &p : parts) {
        for (const QByteArray &l : p.lines) out += l;
        if (p.choice == 0 || p.choice == 2)
            for (const QByteArray &l : p.ours) out += l;
        if (p.choice == 1 || p.choice == 2)
            for (const QByteArray &l : p.theirs) out += l;
    }
    return out;
}

ConflictView::ConflictView(QWidget *parent) : QWidget(parent) {
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    auto *bar = new QWidget(this);
    bar->setFixedHeight(theme::z(40));
    bar->setObjectName(QStringLiteral("conflictBar"));
    theme::followStyle(bar, [] { return QStringLiteral("QWidget#conflictBar { background: %1; }").arg(theme::panel.name()); }); // not its buttons
    auto *h = new QHBoxLayout(bar);
    h->setContentsMargins(theme::z(8), 0, theme::z(8), 0);
    auto *backBtn = new QPushButton(QStringLiteral("←"), bar);
    backBtn->setToolTip(QStringLiteral("Back to the graph, nothing written"));
    connect(backBtn, &QPushButton::clicked, this, &ConflictView::back);
    m_title = new QLabel(bar);
    m_title->setFont(theme::uiFont(13, true));
    m_count = new QLabel(bar);
    m_count->setFont(theme::uiFont(12));
    m_save = new QPushButton(QStringLiteral("Save and mark resolved"), bar);
    m_save->setProperty("primary", true);
    connect(m_save, &QPushButton::clicked, this, &ConflictView::save);
    h->addWidget(backBtn);
    h->addWidget(m_title);
    h->addSpacing(theme::z(12));
    h->addWidget(m_count, 1);
    h->addWidget(m_save);
    v->addWidget(bar);

    auto *scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    m_body = new QWidget;
    m_body->setObjectName(QStringLiteral("conflictBody"));
    theme::followStyle(m_body, [] { return QStringLiteral("QWidget#conflictBody { background: %1; }").arg(theme::bg.name()); });
    m_bodyLayout = new QVBoxLayout(m_body);
    m_bodyLayout->setContentsMargins(theme::z(16), theme::z(12), theme::z(16), theme::z(16));
    m_bodyLayout->setSpacing(theme::z(10));
    scroll->setWidget(m_body);
    v->addWidget(scroll, 1);
}

void ConflictView::open(const QString &root, const QString &path) {
    m_root = root;
    m_path = path;
    m_file = {};
    m_saving = false;
    m_title->setText(path);
    m_count->setText(QStringLiteral("Reading…"));
    m_save->setEnabled(false);
    const quint64 gen = ++m_gen;
    QtConcurrent::run([file = QDir(root).filePath(path)] { return readConflicts(file); }).then(this, [this, gen](ConflictFile parsed) {
        if (gen != m_gen) return;
        m_file = std::move(parsed);
        rebuild();
    });
}

void ConflictView::rebuild() {
    while (QLayoutItem *it = m_bodyLayout->takeAt(0)) {
        delete it->widget();
        delete it;
    }
    m_cards.assign(m_file.parts.size(), 0);
    int number = 0;
    for (int i = 0; i < int(m_file.parts.size()); ++i) {
        const ConflictFile::Part &p = m_file.parts[i];
        QWidget *w = p.conflict ? conflictCard(i, ++number) : contextBlock(p.lines, i == 0, i + 1 == int(m_file.parts.size()));
        if (p.conflict) m_cards[i] = w;
        m_bodyLayout->addWidget(w);
    }
    using S = ConflictFile::State;
    const QString note = m_file.state == S::Unreadable     ? QStringLiteral("Could not read this file.")
                         : m_file.state == S::Binary       ? QStringLiteral("A binary file: there are no lines to choose between. Mark resolved stages the file as it is now.")
                         : m_file.state == S::Unterminated ? QStringLiteral("A conflict marker is not closed: fix this file in your editor.")
                         : !m_file.conflicts()             ? QStringLiteral("No conflict markers in this file (deleted on one side, or already edited). Mark resolved stages it as it is now.")
                                                           : QString();
    if (!note.isEmpty()) {
        auto *l = new QLabel(note, m_body);
        l->setWordWrap(true);
        l->setStyleSheet(QStringLiteral("color: %1;").arg(theme::dim.name()));
        m_bodyLayout->addWidget(l);
    }
    m_bodyLayout->addStretch(1);
    updateHeader();
}

// Agreed lines between conflicts, cut to a few next to each one.
QWidget *ConflictView::contextBlock(const QList<QByteArray> &lines, bool first, bool last) {
    QString text = display(lines);
    const int keepTop = first ? 0 : contextShown, keepBottom = last ? 0 : contextShown;
    if (lines.size() > keepTop + keepBottom + 1) {
        const int hidden = int(lines.size()) - keepTop - keepBottom;
        QStringList shown{display(lines.mid(0, keepTop))};
        shown << QStringLiteral("⋯  %1 unchanged lines  ⋯").arg(hidden) << display(lines.mid(lines.size() - keepBottom));
        shown.removeAll(QString());
        text = shown.join(QLatin1Char('\n'));
    }
    auto *l = new QLabel(text, m_body);
    l->setFont(theme::monoFont(12));
    l->setTextFormat(Qt::PlainText);
    l->setStyleSheet(QStringLiteral("color: %1;").arg(theme::faint.name()));

    return l;
}

QWidget *ConflictView::conflictCard(int part, int number) {
    const ConflictFile::Part &p = m_file.parts[part];
    auto *card = new QWidget(m_body);
    card->setObjectName(QStringLiteral("card"));
    card->setStyleSheet(QStringLiteral("QWidget#card { background: %1; border-radius: 8px; }").arg(theme::panel.name()));
    card->setProperty("number", number);
    auto *v = new QVBoxLayout(card);
    v->setContentsMargins(theme::z(12), theme::z(10), theme::z(12), theme::z(12));
    auto *head = new QHBoxLayout;
    auto *title = new QLabel(QStringLiteral("Conflict %1").arg(number), card);
    title->setFont(theme::uiFont(12, true));
    head->addWidget(title, 1);
    auto shortName = [](const QString &label, const QString &fallback) {
        return label.isEmpty() ? fallback : label.size() > 24 ? label.left(23) + QStringLiteral("…") : label;
    };
    const QString ours = shortName(p.oursLabel, QStringLiteral("ours")), theirs = shortName(p.theirsLabel, QStringLiteral("theirs"));
    const QStringList names{QStringLiteral("Take %1").arg(ours), QStringLiteral("Take %1").arg(theirs), QStringLiteral("Both")};
    for (int c = 0; c < 3; ++c) {
        auto *b = new QPushButton(names[c], card);
        b->setCheckable(true);
        b->setChecked(p.choice == c);
        b->setToolTip(c == 2 ? QStringLiteral("%1's lines, then %2's").arg(ours, theirs) : c ? p.theirsLabel : p.oursLabel);
        connect(b, &QPushButton::clicked, this, [this, part, c] { choose(part, c); });
        head->addWidget(b);
    }
    v->addLayout(head);
    auto *sides = new QHBoxLayout;
    const QColor oursTint = p.choice == 0 || p.choice == 2 ? theme::addBg : p.choice == 1 ? theme::delBg : theme::field;
    const QColor theirsTint = p.choice == 1 || p.choice == 2 ? theme::addBg : p.choice == 0 ? theme::delBg : theme::field;
    sides->addWidget(sideText(card, p.ours, oursTint), 1, Qt::AlignTop);
    sides->addWidget(sideText(card, p.theirs, theirsTint), 1, Qt::AlignTop);
    v->addLayout(sides);

    return card;
}

void ConflictView::chooseConflict(int number, int choice) {
    for (int i = 0; i < int(m_file.parts.size()); ++i)
        if (m_file.parts[i].conflict && !--number) return choose(i, choice);
}

// Clicking the chosen button again undoes the choice. Only that card is redrawn.
void ConflictView::choose(int part, int choice) {
    if (m_saving) return;
    ConflictFile::Part &p = m_file.parts[part];
    p.choice = p.choice == choice ? -1 : choice;
    QWidget *old = m_cards[part];
    m_cards[part] = conflictCard(part, old->property("number").toInt());
    delete m_bodyLayout->replaceWidget(old, m_cards[part]);
    old->hide();
    old->deleteLater(); // its button is still emitting clicked
    updateHeader();
}

void ConflictView::back() {
    const int chosen = m_file.conflicts() - m_file.open();
    if (chosen && !m_saving
        && QMessageBox::question(this, QStringLiteral("Leave without saving"), QStringLiteral("Forget the choices made for %1?").arg(m_path)) != QMessageBox::Yes)
        return;
    emit closeRequested();
}

void ConflictView::updateHeader() {
    const int total = m_file.conflicts(), open = m_file.open();
    const bool asIs = m_file.state == ConflictFile::State::Binary || (m_file.state == ConflictFile::State::Read && !total);
    m_count->setText(total ? QStringLiteral("%1 of %2 conflicts resolved").arg(total - open).arg(total) : QString());
    m_count->setStyleSheet(QStringLiteral("color: %1;").arg((open ? theme::dim : theme::green).name()));
    m_save->setText(asIs ? QStringLiteral("Mark resolved") : QStringLiteral("Save and mark resolved"));
    m_save->setEnabled(!m_saving && (asIs || (m_file.state == ConflictFile::State::Read && !open)));
}

// Written atomically (QSaveFile) on a worker, and only when the file is still
// what was read; a file with nothing to choose is not written at all. Staging
// it is the caller's.
void ConflictView::save() {
    if (!m_save->isEnabled()) return; // the dev aid's way in too: never past an unreadable or unfinished file
    m_saving = true;
    updateHeader();
    const QString root = m_root, path = m_path, file = QDir(m_root).filePath(m_path);
    if (!m_file.conflicts()) return emit resolved(root, path);
    const QByteArray data = m_file.resolved();
    const qint64 size = m_file.size, mtime = m_file.mtime_ms;
    const quint64 gen = m_gen;
    QtConcurrent::run([file, data, size, mtime]() -> QString {
        const QFileInfo now(file);
        if (now.size() != size || now.lastModified().toMSecsSinceEpoch() != mtime) return QStringLiteral("The file changed on disk since it was opened: open it again.");
        QSaveFile f(file);
        if (f.open(QIODevice::WriteOnly) && f.write(data) == data.size() && f.commit()) return {};
        return QStringLiteral("Could not write the file: ") + f.errorString();
    }).then(this, [this, root, path, gen](const QString &error) {
        if (error.isEmpty()) return emit resolved(root, path); // staged even if another file is open by now
        if (gen != m_gen) return;
        m_saving = false;
        m_count->setText(error);
        m_count->setStyleSheet(QStringLiteral("color: %1;").arg(theme::red.name()));
        m_save->setEnabled(false);
    });
}
