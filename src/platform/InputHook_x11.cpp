#include "InputHook.h"

#include <QThread>

#include <X11/XKBlib.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xproto.h>
#include <X11/extensions/record.h>
#include <X11/keysym.h>

namespace {

int qtKeyFromKeysym(KeySym ks)
{
    if (ks >= XK_a && ks <= XK_z)
        return Qt::Key_A + int(ks - XK_a);
    if (ks >= XK_A && ks <= XK_Z)
        return Qt::Key_A + int(ks - XK_A);
    if (ks >= XK_0 && ks <= XK_9)
        return Qt::Key_0 + int(ks - XK_0);
    if (ks >= XK_F1 && ks <= XK_F24)
        return Qt::Key_F1 + int(ks - XK_F1);
    switch (ks) {
    case XK_Return: return Qt::Key_Return;
    case XK_KP_Enter: return Qt::Key_Enter;
    case XK_Tab: case XK_ISO_Left_Tab: return Qt::Key_Tab;
    case XK_Escape: return Qt::Key_Escape;
    case XK_BackSpace: return Qt::Key_Backspace;
    case XK_Delete: case XK_KP_Delete: return Qt::Key_Delete;
    case XK_Insert: return Qt::Key_Insert;
    case XK_Home: return Qt::Key_Home;
    case XK_End: return Qt::Key_End;
    case XK_Page_Up: return Qt::Key_PageUp;
    case XK_Page_Down: return Qt::Key_PageDown;
    case XK_Left: return Qt::Key_Left;
    case XK_Right: return Qt::Key_Right;
    case XK_Up: return Qt::Key_Up;
    case XK_Down: return Qt::Key_Down;
    case XK_space: return Qt::Key_Space;
    case XK_Print: return Qt::Key_Print;
    case XK_Menu: return Qt::Key_Menu;
    case XK_Pause: return Qt::Key_Pause;
    default: return 0;
    }
}

bool isModifierKeysym(KeySym ks)
{
    return IsModifierKey(ks) || ks == XK_ISO_Level3_Shift || ks == XK_ISO_Level5_Shift || ks == XK_Mode_switch;
}

QString textFromKeysym(KeySym ks)
{
    if ((ks >= 0x20 && ks <= 0x7e) || (ks >= 0xa0 && ks <= 0xff))
        return QString(QChar(uint(ks)));
    if ((ks & 0xff000000) == 0x01000000) {
        const uint ucs4 = uint(ks & 0x00ffffff);
        return QString::fromUcs4(&ucs4, 1);
    }
    if (ks >= XK_KP_0 && ks <= XK_KP_9)
        return QString(QChar('0' + int(ks - XK_KP_0)));
    return {};
}

class InputHookX11;

// Runs XRecordEnableContext (blocking) on its own display connection.
class RecordThread : public QThread
{
public:
    RecordThread(InputHookX11 *owner, XRecordContext ctx) : m_owner(owner), m_ctx(ctx) {}
    void run() override;
    Display *data = nullptr;

private:
    static void callback(XPointer closure, XRecordInterceptData *d);
    InputHookX11 *m_owner;
    XRecordContext m_ctx;
};

class InputHookX11 : public InputHook
{
public:
    using InputHook::InputHook;
    ~InputHookX11() override
    {
        stop();
        if (m_lookup)
            XCloseDisplay(m_lookup);
    }

    bool start(QString *error) override
    {
        if (m_thread)
            return true;
        if (!m_lookup)
            m_lookup = XOpenDisplay(nullptr);
        m_ctrl = XOpenDisplay(nullptr);
        if (!m_ctrl || !m_lookup) {
            if (error)
                *error = QStringLiteral("Cannot open the X display.");
            stop();
            return false;
        }
        int major = 0, minor = 0;
        if (!XRecordQueryVersion(m_ctrl, &major, &minor)) {
            if (error)
                *error = QStringLiteral("The X server does not support the RECORD extension.");
            stop();
            return false;
        }
        XRecordRange *range = XRecordAllocRange();
        range->device_events.first = KeyPress;
        range->device_events.last = ButtonRelease;
        XRecordClientSpec clients = XRecordAllClients;
        m_ctx = XRecordCreateContext(m_ctrl, 0, &clients, 1, &range, 1);
        XFree(range);
        if (!m_ctx) {
            if (error)
                *error = QStringLiteral("XRecordCreateContext failed.");
            stop();
            return false;
        }
        XSync(m_ctrl, False);
        m_thread = new RecordThread(this, m_ctx);
        m_thread->start();
        return true;
    }

    void stop() override
    {
        if (m_thread) {
            XRecordDisableContext(m_ctrl, m_ctx);
            XSync(m_ctrl, False);
            m_thread->wait(3000);
            delete m_thread;
            m_thread = nullptr;
        }
        if (m_ctx) {
            XRecordFreeContext(m_ctrl, m_ctx);
            m_ctx = 0;
        }
        if (m_ctrl) {
            XCloseDisplay(m_ctrl);
            m_ctrl = nullptr;
        }
    }

    // Called in the GUI thread.
    void handleKey(unsigned keycode, unsigned state)
    {
        int level = (state & ShiftMask) ? 1 : 0;
        if (state & Mod5Mask)  // AltGr (ISO_Level3_Shift)
            level += 2;
        KeySym ks = XkbKeycodeToKeysym(m_lookup, KeyCode(keycode), 0, level);
        if (ks == NoSymbol && level > 0)
            ks = XkbKeycodeToKeysym(m_lookup, KeyCode(keycode), 0, 0);
        if (ks == NoSymbol || isModifierKeysym(ks))
            return;
        QString text = textFromKeysym(ks);
        if ((state & LockMask) && text.size() == 1 && text.at(0).isLetter())
            text = text.at(0).isUpper() ? text.toLower() : text.toUpper();

        Qt::KeyboardModifiers mods;
        if (state & ShiftMask) mods |= Qt::ShiftModifier;
        if (state & ControlMask) mods |= Qt::ControlModifier;
        if (state & Mod1Mask) mods |= Qt::AltModifier;
        if (state & Mod4Mask) mods |= Qt::MetaModifier;

        const int key = qtKeyFromKeysym(ks);
        if (key || !text.isEmpty())
            emit keyPressed(key, text, mods);
    }

private:
    Display *m_ctrl = nullptr;
    Display *m_lookup = nullptr;
    XRecordContext m_ctx = 0;
    RecordThread *m_thread = nullptr;

    friend class RecordThread;
};

void RecordThread::run()
{
    data = XOpenDisplay(nullptr);
    if (!data)
        return;
    XRecordEnableContext(data, m_ctx, &RecordThread::callback, reinterpret_cast<XPointer>(m_owner));
    XCloseDisplay(data);
    data = nullptr;
}

void RecordThread::callback(XPointer closure, XRecordInterceptData *d)
{
    auto *self = reinterpret_cast<InputHookX11 *>(closure);
    if (d->category == XRecordFromServer && d->data) {
        const auto *ev = reinterpret_cast<const xEvent *>(d->data);
        const int type = ev->u.u.type & 0x7f;
        const unsigned detail = ev->u.u.detail;
        const QPoint pos(ev->u.keyButtonPointer.rootX, ev->u.keyButtonPointer.rootY);
        const unsigned state = ev->u.keyButtonPointer.state;

        if ((type == ButtonPress || type == ButtonRelease) && detail >= 1 && detail <= 3) {
            // X11: 1 = left, 2 = middle, 3 = right
            const int button = detail == 1 ? InputHook::LeftButton
                             : detail == 3 ? InputHook::RightButton : InputHook::MiddleButton;
            const bool pressed = type == ButtonPress;
            QMetaObject::invokeMethod(self, [self, pos, button, pressed] {
                emit self->mouseButton(pos, button, pressed);
            }, Qt::QueuedConnection);
        } else if (type == KeyPress) {
            QMetaObject::invokeMethod(self, [self, detail, state] { self->handleKey(detail, state); },
                                      Qt::QueuedConnection);
        }
    }
    XRecordFreeData(d);
}

} // namespace

InputHook *InputHook::create(QObject *parent)
{
    return new InputHookX11(parent);
}
