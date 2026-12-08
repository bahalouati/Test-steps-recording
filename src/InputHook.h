#pragma once

#include <QObject>
#include <QPoint>
#include <QString>

// System-wide mouse / keyboard listener (low level hooks on Windows, XRecord on X11).
// Signals are always delivered in the GUI thread.
class InputHook : public QObject
{
    Q_OBJECT
public:
    enum Button { LeftButton = 1, RightButton = 2, MiddleButton = 3 };

    using QObject::QObject;
    ~InputHook() override = default;

    static InputHook *create(QObject *parent);

    virtual bool start(QString *error) = 0;
    virtual void stop() = 0;

signals:
    void mouseButton(const QPoint &globalPos, int button, bool pressed);
    // key: a Qt::Key value (0 when unknown); text: the produced character(s), may be empty
    void keyPressed(int key, const QString &text, Qt::KeyboardModifiers modifiers);
};
