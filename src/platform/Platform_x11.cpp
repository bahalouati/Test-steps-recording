#include "Platform.h"

#include <QCoreApplication>
#include <QFile>
#include <QGuiApplication>
#include <QPixmap>
#include <QScreen>

#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>

namespace Platform {
namespace {

Display *s_dpy = nullptr;
Window s_root = 0;

int ignoreXErrors(Display *, XErrorEvent *) { return 0; }  // windows can vanish at any time

Atom atom(const char *name)
{
    return XInternAtom(s_dpy, name, False);
}

QByteArray property(Window w, Atom prop, Atom type, int *format = nullptr, unsigned long *count = nullptr)
{
    Atom actualType;
    int actualFormat = 0;
    unsigned long n = 0, after = 0;
    unsigned char *data = nullptr;
    QByteArray result;
    if (XGetWindowProperty(s_dpy, w, prop, 0, 1 << 16, False, type, &actualType, &actualFormat, &n, &after,
                           &data) == Success && data) {
        // format 32 items are stored as longs client side
        const int itemSize = actualFormat == 32 ? int(sizeof(long)) : actualFormat / 8;
        result = QByteArray(reinterpret_cast<const char *>(data), int(n) * itemSize);
        XFree(data);
    }
    if (format)
        *format = actualFormat;
    if (count)
        *count = n;
    return result;
}

QList<unsigned long> longs(Window w, const char *prop, Atom type)
{
    unsigned long n = 0;
    const QByteArray d = property(w, atom(prop), type, nullptr, &n);
    QList<unsigned long> r;
    const auto *p = reinterpret_cast<const unsigned long *>(d.constData());
    for (unsigned long i = 0; i < n && (i + 1) * sizeof(long) <= size_t(d.size()); ++i)
        r.append(p[i]);
    return r;
}

bool hasWmState(Window w)
{
    unsigned long n = 0;
    property(w, atom("WM_STATE"), AnyPropertyType, nullptr, &n);
    return n > 0;
}

// Find the client window (the one with WM_STATE) inside a window manager frame.
Window findClient(Window w, int depth = 0)
{
    if (hasWmState(w))
        return w;
    if (depth > 4)
        return 0;
    Window rootRet, parent, *children = nullptr;
    unsigned int n = 0;
    Window found = 0;
    if (XQueryTree(s_dpy, w, &rootRet, &parent, &children, &n)) {
        for (int i = int(n) - 1; i >= 0 && !found; --i)
            found = findClient(children[i], depth + 1);
        if (children)
            XFree(children);
    }
    return found;
}

QString titleOf(Window w)
{
    QByteArray t = property(w, atom("_NET_WM_NAME"), atom("UTF8_STRING"));
    if (!t.isEmpty())
        return QString::fromUtf8(t);
    char *name = nullptr;
    if (XFetchName(s_dpy, w, &name) && name) {
        const QString r = QString::fromLocal8Bit(name);
        XFree(name);
        return r;
    }
    return {};
}

QRect geometryOf(Window w)
{
    XWindowAttributes attr;
    if (!XGetWindowAttributes(s_dpy, w, &attr))
        return {};
    int x = 0, y = 0;
    Window child;
    XTranslateCoordinates(s_dpy, w, s_root, 0, 0, &x, &y, &child);
    QRect r(x, y, attr.width, attr.height);
    const QList<unsigned long> ext = longs(w, "_NET_FRAME_EXTENTS", XA_CARDINAL);  // left right top bottom
    if (ext.size() == 4)
        r.adjust(-int(ext[0]), -int(ext[2]), int(ext[1]), int(ext[3]));
    return r;
}

WindowInfo makeInfo(Window w)
{
    WindowInfo info;
    if (!w)
        return info;
    info.id = w;
    info.title = titleOf(w);
    const QList<unsigned long> pid = longs(w, "_NET_WM_PID", XA_CARDINAL);
    if (!pid.isEmpty()) {
        info.pid = qint64(pid.first());
        QFile comm(QStringLiteral("/proc/%1/comm").arg(info.pid));
        if (comm.open(QIODevice::ReadOnly))
            info.processName = QString::fromUtf8(comm.readAll()).trimmed();
    }
    if (info.processName.isEmpty()) {
        XClassHint hint;
        if (XGetClassHint(s_dpy, w, &hint)) {
            info.processName = QString::fromLocal8Bit(hint.res_name);
            XFree(hint.res_name);
            XFree(hint.res_class);
        }
    }
    info.rect = geometryOf(w);
    return info;
}

} // namespace

bool init(QString *error)
{
    if (QGuiApplication::platformName() != QLatin1String("xcb")) {
        if (error)
            *error = QStringLiteral("Only X11 sessions are supported on Linux (current Qt platform: %1). "
                                    "Run with QT_QPA_PLATFORM=xcb under XWayland, or log into an X11 session.")
                         .arg(QGuiApplication::platformName());
        return false;
    }
    s_dpy = XOpenDisplay(nullptr);
    if (!s_dpy) {
        if (error)
            *error = QStringLiteral("Cannot open the X display.");
        return false;
    }
    s_root = DefaultRootWindow(s_dpy);
    XSetErrorHandler(ignoreXErrors);
    return true;
}

QList<WindowInfo> topLevelWindows()
{
    QList<WindowInfo> list;
    if (!s_dpy)
        return list;
    const qint64 self = QCoreApplication::applicationPid();
    for (unsigned long w : longs(s_root, "_NET_CLIENT_LIST", XA_WINDOW)) {
        WindowInfo info = makeInfo(Window(w));
        if (info.title.isEmpty() || info.pid == self)
            continue;
        list.append(info);
    }
    return list;
}

WindowInfo windowInfo(quintptr id)
{
    return s_dpy ? makeInfo(Window(id)) : WindowInfo();
}

WindowInfo topLevelWindowAt(const QPoint &pos)
{
    if (!s_dpy)
        return {};
    Window rootRet, parent, *children = nullptr;
    unsigned int n = 0;
    Window hit = 0;
    if (XQueryTree(s_dpy, s_root, &rootRet, &parent, &children, &n)) {
        for (int i = int(n) - 1; i >= 0; --i) {  // top-most first
            XWindowAttributes attr;
            if (!XGetWindowAttributes(s_dpy, children[i], &attr) || attr.map_state != IsViewable)
                continue;
            if (QRect(attr.x, attr.y, attr.width, attr.height).contains(pos)) {
                hit = children[i];
                break;
            }
        }
        if (children)
            XFree(children);
    }
    if (!hit)
        return {};
    const Window client = findClient(hit);
    return makeInfo(client ? client : hit);
}

WindowInfo foregroundWindow()
{
    if (!s_dpy)
        return {};
    const QList<unsigned long> active = longs(s_root, "_NET_ACTIVE_WINDOW", XA_WINDOW);
    return active.isEmpty() ? WindowInfo() : makeInfo(Window(active.first()));
}

QString elementDescriptionAt(const QPoint &)
{
    return {};  // AT-SPI support is not implemented
}

QRect virtualDesktop()
{
    QRect r;
    for (QScreen *s : QGuiApplication::screens())
        r = r.united(s->geometry());
    return r;
}

QImage grab(const QRect &rect)
{
    const QRect r = rect.intersected(virtualDesktop());
    if (r.isEmpty() || !QGuiApplication::primaryScreen())
        return {};
    return QGuiApplication::primaryScreen()
        ->grabWindow(WId(s_root), r.x(), r.y(), r.width(), r.height())
        .toImage()
        .convertToFormat(QImage::Format_RGB32);
}

} // namespace Platform
