#pragma once
#include <QByteArray>
#include <QList>
#include <QStringList>
#include <QWidget>
#include <vector>

class QLabel;
class QPushButton;
class QVBoxLayout;

// A file with merge conflicts, as git leaves it: the lines both sides agree on,
// and between <<<<<<< ======= >>>>>>> markers the two versions of each place
// they disagree. Each conflict gets one of: ours, theirs, both.
// Lines are kept as bytes with their own line endings, so whatever the
// encoding and however the endings mix, what is not a marker is written back
// exactly as read.
struct ConflictFile {
    struct Part {
        bool conflict = false;
        QList<QByteArray> lines, ours, theirs; // lines: agreed text; ours/theirs: a conflict's two sides
        QString oursLabel, theirsLabel;        // what git wrote after the markers: "HEAD", a branch, a commit
        int choice = -1;                       // -1 open, 0 ours, 1 theirs, 2 both (ours first)
    };
    enum class State { Read, Unreadable, Binary, Unterminated };
    State state = State::Unreadable;
    std::vector<Part> parts;
    qint64 size = -1, mtime_ms = 0; // as read, to refuse a save over a file changed since
    int conflicts() const;
    int open() const;
    QByteArray resolved() const; // the file with every conflict replaced by its choice
};

ConflictFile parseConflicts(const QByteArray &data);

// Resolving one conflicted file: a card per conflict with both sides and the
// three choices, then Save writes the file and stages it.
class ConflictView : public QWidget {
    Q_OBJECT
public:
    explicit ConflictView(QWidget *parent = nullptr);
    void open(const QString &root, const QString &path);
    void chooseConflict(int number, int choice); // dev aid: the number-th conflict (from 1), as its button
    void saveNow() { save(); }                   // dev aid
    QString path() const { return m_path; }

signals:
    void closeRequested();
    void resolved(const QString &root, const QString &path); // written (or nothing to write); the caller stages it, and leaves the view if it still shows this file

private:
    void rebuild();
    void choose(int part, int choice);
    void back();
    void updateHeader();
    void save();
    QWidget *contextBlock(const QList<QByteArray> &lines, bool first, bool last);
    QWidget *conflictCard(int part, int number);

    QString m_root, m_path;
    ConflictFile m_file = {};
    QLabel *m_title, *m_count;
    QPushButton *m_save;
    QWidget *m_body;
    QVBoxLayout *m_bodyLayout;
    std::vector<QWidget *> m_cards; // per part, the card shown for a conflict (0 for agreed text)
    quint64 m_gen = 0;
    bool m_saving = false;
};
