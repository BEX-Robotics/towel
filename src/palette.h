#pragma once
#include <QPointer>
#include <QWidget>
#include <functional>
#include <vector>

class QLineEdit;
class QListWidget;

struct PaletteCommand {
    QString title, hint; // hint: a shortcut or where it leads, shown dim on the right
    std::function<void()> run;
};

// Ctrl+Shift+P: every command by typing a few letters of it, in order
// ("pll" finds Pull, "co fe" Checkout feature). Floats over the window.
class CommandPalette : public QWidget {
    Q_OBJECT
public:
    // `commands` is asked each time it opens, so branches and repositories are current
    CommandPalette(QWidget *window, std::function<std::vector<PaletteCommand>()> commands);
    void open(std::vector<PaletteCommand> commands, const QString &typed = {});

protected:
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    void fit();   // zoom-dependent style and fonts, then place()
    void place(); // centred near the top of the window
    void close();
    void filter(const QString &text);
    void runCurrent();

    QLineEdit *m_edit;
    QListWidget *m_list;
    std::vector<PaletteCommand> m_commands;
    std::vector<int> m_shown;       // list row -> command
    QPointer<QWidget> m_returnFocus; // had the keyboard before it opened
};

// How well `query` matches `title`: its letters in order, scored higher for
// runs and word starts; -1 when they are not all there.
int paletteScore(const QString &title, const QString &query);
