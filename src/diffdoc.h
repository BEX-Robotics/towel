#pragma once
#include "data.h"
#include <QColor>
#include <vector>

// A file diff prepared for painting on a monospace grid: per line, syntax
// color spans and the characters that changed (both in character columns).
struct ColorSpan {
    int off, len;
    QRgb color; // 0 = default text color
    bool bold, italic;
};

using Ranges = std::vector<std::pair<int, int>>;

struct DocLine {
    char t; // '+', '-', ' '
    int o, n;
    QString text;
    std::vector<ColorSpan> spans;
    Ranges marks = {}; // changed characters; an empty range is a point where text was only inserted

    // how a changed line changed: 0 added or removed, 'm' edited (paired with a line
    // on the other side, `marks` say where), 'w' only its whitespace, 'v' moved here or away
    char tone = 0;
    int pair = -1; // 'm' and 'w': the index in its hunk of the line on the other side
};

struct DocHunk {
    QString header;
    std::vector<DocLine> lines;
    bool file = false; // all files in one view: a file's heading (header: its path), no lines
    QString status = {}; // of the file heading: A, M, D, R...
};

struct DiffDoc {
    DiffData meta = {}; // hunks moved out into `hunks` below
    std::vector<DocHunk> hunks;
    int additions = 0, deletions = 0, maxCols = 0;
    bool all = false; // all files of a change in one view
    int files = 0;    // and how many
};

DiffDoc buildDiffDoc(DiffData &&d);
DiffDoc buildAllDoc(std::vector<DiffData> &&files); // every file of a change, one after another
