#pragma once
// Getting a repository to open: cloning one, or starting a new one.
#include <QObject>
#include <QString>
#include <functional>
#include <optional>

class QProcess;
class QWidget;

struct CloneTarget {
    QString url, dir; // dir: the new repository's folder, not yet there (or empty)
};

// Asks for the URL and where to put the clone; nothing when cancelled.
std::optional<CloneTarget> askClone(QWidget *parent);

// Asks for a folder and runs git init there; `done` gets the folder, or an
// empty one and why it failed. Not called when the user cancels.
void initRepo(QWidget *parent, const std::function<void(const QString &dir, const QString &error)> &done);

// One `git clone --progress`, reporting "Receiving objects  45%"-style lines.
// Credentials come from the user's helper, ssh agent or desktop password
// prompt (SSH_ASKPASS); never from a terminal, which a GUI app doesn't have.
class Cloner : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;
    void start(const CloneTarget &target);
    void cancel();
    bool running() const { return m_proc; }

signals:
    void progress(const QString &line);
    void finished(bool ok, const QString &dirOrError);

private:
    void readProgress();
    QProcess *m_proc = 0;
    QString m_dir, m_partial, m_last, m_error; // m_error: the last fatal:/error: line, the best reason to show
    bool m_cancelled = false;
    bool m_existed = false; // the target folder was there before: a cancel must not remove it
};
