#include "startrepo.h"
#include "theme.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QProcess>
#include <QProcessEnvironment>
#include <QPushButton>
#include <QRegularExpression>
#include <QSettings>

namespace {

// "git@github.com:a/b.git", "https://host/a/b/" -> "b"
QString repoName(const QString &url) {
    QString s = url.trimmed();
    while (s.endsWith(QLatin1Char('/'))) s.chop(1);
    if (s.endsWith(QLatin1String(".git"))) s.chop(4);
    return s.section(QRegularExpression(QStringLiteral("[/:\\\\]")), -1);
}

// Where new repositories go, remembered between runs: ~/dev or ~/src when there is one.
QString parentFolder() {
    const QString saved = QSettings().value("cloneParent").toString();
    if (!saved.isEmpty() && QDir(saved).exists()) return saved;
    for (const char *d : {"dev", "src", "code", "projects"})
        if (QDir(QDir::home().filePath(QString::fromLatin1(d))).exists()) return QDir::home().filePath(QString::fromLatin1(d));
    return QDir::homePath();
}

bool usableTarget(const QString &dir) {
    const QDir d(dir);
    return !d.exists() || d.isEmpty(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System);
}

// The clone dialog's widgets, so the check that enables Clone can see them all.
struct CloneForm {
    QLineEdit *url = 0, *parent = 0, *name = 0;
    QLabel *note = 0;
    QPushButton *ok = 0;
    bool nameEdited = false;
};

// The folder typed, absolute: "~" is the home folder, a relative path is under it.
QString absoluteParent(const QString &typed) {
    QString t = QDir::fromNativeSeparators(typed.trimmed());
    if (t == QLatin1String("~") || t.startsWith(QLatin1String("~/"))) t = QDir::homePath() + t.mid(1);
    return QDir::cleanPath(QDir(QDir::homePath()).absoluteFilePath(t));
}

void checkClone(CloneForm &f) {
    if (!f.nameEdited) f.name->setText(repoName(f.url->text()));
    const QString dir = QDir(absoluteParent(f.parent->text())).filePath(f.name->text().trimmed());
    const bool free = usableTarget(dir);
    f.note->setText(free ? QDir::toNativeSeparators(dir) : QStringLiteral("%1 exists and is not empty").arg(QDir::toNativeSeparators(dir)));
    f.ok->setEnabled(!f.url->text().trimmed().isEmpty() && !f.name->text().trimmed().isEmpty() && free);
}

} // namespace

std::optional<CloneTarget> askClone(QWidget *parent) {
    QDialog dlg(parent);
    dlg.setWindowTitle(QStringLiteral("Clone a repository"));
    dlg.setMinimumWidth(560);
    auto *form = new QFormLayout(&dlg);
    CloneForm f = {};
    f.url = new QLineEdit(&dlg);
    f.url->setPlaceholderText(QStringLiteral("https://github.com/owner/repo.git  or  git@host:owner/repo.git"));
    f.parent = new QLineEdit(QDir::toNativeSeparators(parentFolder()), &dlg);
    auto *browse = new QPushButton(QStringLiteral("Browse…"), &dlg);
    auto *where = new QHBoxLayout;
    where->addWidget(f.parent, 1);
    where->addWidget(browse);
    f.name = new QLineEdit(&dlg);
    f.note = new QLabel(&dlg);
    f.note->setStyleSheet(QStringLiteral("color:%1").arg(theme::dim.name()));
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, &dlg);
    f.ok = buttons->addButton(QStringLiteral("Clone"), QDialogButtonBox::AcceptRole);
    form->addRow(QStringLiteral("URL"), f.url);
    form->addRow(QStringLiteral("Into folder"), where);
    form->addRow(QStringLiteral("Name"), f.name);
    form->addRow(QString(), f.note);
    form->addRow(buttons);

    QObject::connect(f.url, &QLineEdit::textChanged, &dlg, [&f] { checkClone(f); });
    QObject::connect(f.parent, &QLineEdit::textChanged, &dlg, [&f] { checkClone(f); });
    QObject::connect(f.name, &QLineEdit::textEdited, &dlg, [&f] {
        f.nameEdited = !f.name->text().isEmpty();
        checkClone(f);
    });
    QObject::connect(browse, &QPushButton::clicked, &dlg, [&dlg, &f] {
        const QString d = QFileDialog::getExistingDirectory(&dlg, QStringLiteral("Clone into"), f.parent->text());
        if (!d.isEmpty()) f.parent->setText(QDir::toNativeSeparators(d));
    });
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    checkClone(f);
    if (dlg.exec() != QDialog::Accepted) return std::nullopt;
    const QString parentDir = absoluteParent(f.parent->text());
    QSettings().setValue("cloneParent", parentDir);
    return CloneTarget{f.url->text().trimmed(), QDir(parentDir).filePath(f.name->text().trimmed())};
}

void initRepo(QWidget *parent, const std::function<void(const QString &dir, const QString &error)> &done) {
    const QString dir = QFileDialog::getExistingDirectory(parent, QStringLiteral("New repository in folder"), parentFolder());
    if (dir.isEmpty()) return;
    if (QFileInfo(QDir(dir).filePath(QStringLiteral(".git"))).exists()) return done(dir, {}); // already one: just open it
    auto *p = new QProcess(parent);
    p->setWorkingDirectory(dir);
    QObject::connect(p, &QProcess::finished, parent, [p, dir, done](int code, QProcess::ExitStatus status) {
        p->deleteLater();
        const QString err = QString::fromUtf8(p->readAllStandardError()).trimmed();
        if (status == QProcess::NormalExit && !code)
            done(dir, {});
        else
            done({}, err.isEmpty() ? QStringLiteral("git init failed") : err);
    });
    QObject::connect(p, &QProcess::errorOccurred, parent, [p, done](QProcess::ProcessError e) {
        if (e != QProcess::FailedToStart) return;
        p->deleteLater();
        done({}, QStringLiteral("could not start git"));
    });
    p->start(QStringLiteral("git"), {QStringLiteral("init")});
}

void Cloner::start(const CloneTarget &target) {
    m_dir = target.dir;
    m_existed = QDir(m_dir).exists();
    m_partial.clear();
    m_last.clear();
    m_error.clear();
    m_cancelled = false;
    m_proc = new QProcess(this);
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("GIT_TERMINAL_PROMPT"), QStringLiteral("0")); // no terminal to ask on: fail instead of hanging
    m_proc->setProcessEnvironment(env);
    m_proc->setWorkingDirectory(QFileInfo(m_dir).absolutePath());
    QDir().mkpath(m_proc->workingDirectory());
    connect(m_proc, &QProcess::readyReadStandardError, this, &Cloner::readProgress);
    connect(m_proc, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        const bool ok = status == QProcess::NormalExit && !code; // a cancel that came too late keeps the finished clone
        m_proc->deleteLater();
        m_proc = 0;
        if (!ok && m_cancelled && !m_existed) QDir(m_dir).removeRecursively(); // what a killed git left behind
        const QString why = m_cancelled ? QStringLiteral("Clone cancelled") : !m_error.isEmpty() ? m_error : m_last;
        emit finished(ok, ok ? m_dir : why);
    });
    connect(m_proc, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e != QProcess::FailedToStart) return;
        m_proc->deleteLater();
        m_proc = 0;
        emit finished(false, QStringLiteral("could not start git"));
    });
    m_proc->start(QStringLiteral("git"), {QStringLiteral("clone"), QStringLiteral("--progress"), QStringLiteral("--"), target.url, m_dir});
}

// git writes progress to stderr, each update ending in \r; a line may arrive in pieces.
void Cloner::readProgress() {
    m_partial += QString::fromUtf8(m_proc->readAllStandardError());
    const QStringList lines = m_partial.split(QRegularExpression(QStringLiteral("[\r\n]")));
    m_partial = lines.last();
    for (int i = 0; i + 1 < lines.size(); ++i) {
        const QString line = lines[i].trimmed();
        if (line.isEmpty()) continue;
        m_last = line;
        if (line.startsWith(QLatin1String("fatal:")) || line.startsWith(QLatin1String("error:"))) m_error = line;
        emit progress(line);
    }
}

// Stops the clone. Asked politely (SIGTERM), git removes the half-made folder
// itself; Windows has no such signal for a console program, so it is killed.
void Cloner::cancel() {
    if (!m_proc) return;
    m_cancelled = true;
#ifdef Q_OS_WIN
    m_proc->kill();
#else
    m_proc->terminate();
#endif
}
