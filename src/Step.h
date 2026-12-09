#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QImage>
#include <QString>
#include <QVector>

// A comment the tester attached to a step (expected result, defect, remark...).
struct StepComment
{
    QDateTime time;
    QString text;
};

// In a brief description, this token stands for Step::elementImage
// (the picture of a control that has no readable name).
inline QString iconToken() { return QStringLiteral("[icon]"); }

// One recorded user action.
struct Step
{
    int id = 0;               // stable id (indices shift when steps are deleted)
    QDateTime time;
    QString action;           // short label: "Left click", "Keyboard input", "Comment", ...
    QString brief;            // short one-line summary, e.g. Click "Save" button (editable)
    QString description;      // full detailed sentence
    bool briefEdited = false; // the tester rewrote the brief: never overwrite it
    QVector<StepComment> comments;  // any number of tester comments, in the order they were added
    QString program;          // process name of the target window
    QString windowTitle;
    // Still screenshot. To keep memory low (32-bit builds), it is compressed to
    // PNG in the background soon after the step is created: then `image` is
    // emptied and `imagePng` holds it. Use picture() to get it either way.
    QImage image;
    QByteArray imagePng;
    QSize imageSize;          // size of the screenshot
    int imageVersion = 0;     // bumped whenever the screenshot changes
    QImage thumbnail;         // small copy for the step list
    QImage elementImage;      // picture of the clicked control, shown where the brief says [icon]
    QByteArray gif;           // animated GIF bytes (only in GIF capture mode)
    bool gifPending = false;  // GIF still being captured / encoded

    QImage picture() const
    {
        if (!image.isNull() || imagePng.isEmpty())
            return image;
        QImage decoded;
        decoded.loadFromData(imagePng, "PNG");
        return decoded;
    }
};
