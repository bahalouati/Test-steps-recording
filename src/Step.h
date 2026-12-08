#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QImage>
#include <QString>

// One recorded user action.
struct Step
{
    int id = 0;               // stable id (indices shift when steps are deleted)
    QDateTime time;
    QString action;           // short label: "Left click", "Keyboard input", "Comment", ...
    QString description;      // full sentence shown in the report
    QString note;             // free text added by the tester (expected result, remark...)
    QString program;          // process name of the target window
    QString windowTitle;
    QImage image;             // still screenshot (always present, also used as thumbnail)
    QByteArray gif;           // animated GIF bytes (only in GIF capture mode)
    bool gifPending = false;  // GIF still being captured / encoded
};
