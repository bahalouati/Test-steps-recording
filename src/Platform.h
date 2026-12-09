#pragma once

#include <QImage>
#include <QList>
#include <QPoint>
#include <QRect>
#include <QString>

// Thin OS abstraction. All coordinates are physical, global desktop pixels.
namespace Platform {

struct WindowInfo
{
    quintptr id = 0;
    qint64 pid = 0;
    QString title;
    QString processName;
    QRect rect;
    bool isValid() const { return id != 0; }
};

// Must be called once after QApplication is created. Returns false (and fills
// error) when the current session is not supported (e.g. pure Wayland).
bool init(QString *error);

QList<WindowInfo> topLevelWindows();          // windows the user can choose as a target
WindowInfo windowInfo(quintptr id);           // refreshed info (rect, title) of a window
WindowInfo topLevelWindowAt(const QPoint &pos);
WindowInfo foregroundWindow();

// Accessibility information of the UI element under the point.
// Everything is empty / Unknown when not available.
struct ElementInfo
{
    enum Kind { Unknown, Button, ComboBox, Edit, CheckBox, RadioButton, MenuItem, Tab,
                ListItem, TreeItem, Link, Cell, Other };
    Kind kind = Unknown;
    QString name;     // accessible name, e.g. "Save"
    QString type;     // localized role text, e.g. "push button"
    QString value;    // current value, e.g. the text shown in a combo box
    bool checked = false;
    QRect bounds;     // on screen, global coordinates
    bool isEmpty() const { return name.isEmpty() && type.isEmpty() && value.isEmpty(); }
};
ElementInfo elementAt(const QPoint &pos);

QRect virtualDesktop();
QImage grab(const QRect &rect);

} // namespace Platform
