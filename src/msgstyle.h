#pragma once

class QLabel;
class QPlainTextEdit;

namespace msgstyle {

// Git's subject is the first paragraph of the message: everything up to the
// first blank line. Draws it bold, underlines what runs past 72 columns, and keeps
// `hint` (if given) saying how long the title is. Hovering a mark says what it means.
void attach(QPlainTextEdit *edit, QLabel *hint = nullptr);

} // namespace msgstyle
