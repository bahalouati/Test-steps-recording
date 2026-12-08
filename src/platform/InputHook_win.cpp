// Target Windows 10 APIs (DWM cloaking, QueryFullProcessImageName...) whatever
// default the toolchain uses. Must come before any Windows header.
#if !defined(_WIN32_WINNT) || _WIN32_WINNT < 0x0A00
#  undef _WIN32_WINNT
#  define _WIN32_WINNT 0x0A00
#endif
#if !defined(WINVER) || WINVER < 0x0A00
#  undef WINVER
#  define WINVER 0x0A00
#endif

#include "InputHook.h"

#include <windows.h>

namespace {

class InputHookWin;
InputHookWin *s_instance = nullptr;

int vkToQtKey(DWORD vk)
{
    if (vk >= 'A' && vk <= 'Z')
        return Qt::Key_A + int(vk - 'A');
    if (vk >= '0' && vk <= '9')
        return Qt::Key_0 + int(vk - '0');
    if (vk >= VK_F1 && vk <= VK_F24)
        return Qt::Key_F1 + int(vk - VK_F1);
    switch (vk) {
    case VK_RETURN: return Qt::Key_Return;
    case VK_TAB: return Qt::Key_Tab;
    case VK_ESCAPE: return Qt::Key_Escape;
    case VK_BACK: return Qt::Key_Backspace;
    case VK_DELETE: return Qt::Key_Delete;
    case VK_INSERT: return Qt::Key_Insert;
    case VK_HOME: return Qt::Key_Home;
    case VK_END: return Qt::Key_End;
    case VK_PRIOR: return Qt::Key_PageUp;
    case VK_NEXT: return Qt::Key_PageDown;
    case VK_LEFT: return Qt::Key_Left;
    case VK_RIGHT: return Qt::Key_Right;
    case VK_UP: return Qt::Key_Up;
    case VK_DOWN: return Qt::Key_Down;
    case VK_SPACE: return Qt::Key_Space;
    case VK_SNAPSHOT: return Qt::Key_Print;
    case VK_APPS: return Qt::Key_Menu;
    case VK_PAUSE: return Qt::Key_Pause;
    default: return 0;
    }
}

bool isModifierVk(DWORD vk)
{
    switch (vk) {
    case VK_SHIFT: case VK_LSHIFT: case VK_RSHIFT:
    case VK_CONTROL: case VK_LCONTROL: case VK_RCONTROL:
    case VK_MENU: case VK_LMENU: case VK_RMENU:
    case VK_LWIN: case VK_RWIN:
    case VK_CAPITAL: case VK_NUMLOCK: case VK_SCROLL:
        return true;
    default:
        return false;
    }
}

inline bool down(int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; }

class InputHookWin : public InputHook
{
public:
    using InputHook::InputHook;
    ~InputHookWin() override { stop(); }

    bool start(QString *error) override
    {
        if (m_mouse)
            return true;
        s_instance = this;
        HINSTANCE mod = GetModuleHandleW(nullptr);
        m_mouse = SetWindowsHookExW(WH_MOUSE_LL, &InputHookWin::mouseProc, mod, 0);
        m_keyboard = SetWindowsHookExW(WH_KEYBOARD_LL, &InputHookWin::keyboardProc, mod, 0);
        if (!m_mouse || !m_keyboard) {
            if (error)
                *error = QStringLiteral("SetWindowsHookEx failed (error %1)").arg(GetLastError());
            stop();
            return false;
        }
        return true;
    }

    void stop() override
    {
        if (m_mouse)
            UnhookWindowsHookEx(m_mouse);
        if (m_keyboard)
            UnhookWindowsHookEx(m_keyboard);
        m_mouse = m_keyboard = nullptr;
        if (s_instance == this)
            s_instance = nullptr;
    }

private:
    // Hook procedures must return quickly: they only post the event to the GUI thread.
    static LRESULT CALLBACK mouseProc(int code, WPARAM wParam, LPARAM lParam)
    {
        if (code == HC_ACTION && s_instance) {
            const auto *ms = reinterpret_cast<const MSLLHOOKSTRUCT *>(lParam);
            int button = 0;
            bool pressed = false;
            switch (wParam) {
            case WM_LBUTTONDOWN: button = LeftButton; pressed = true; break;
            case WM_LBUTTONUP: button = LeftButton; break;
            case WM_RBUTTONDOWN: button = RightButton; pressed = true; break;
            case WM_RBUTTONUP: button = RightButton; break;
            case WM_MBUTTONDOWN: button = MiddleButton; pressed = true; break;
            case WM_MBUTTONUP: button = MiddleButton; break;
            default: break;
            }
            if (button) {
                InputHookWin *self = s_instance;
                const QPoint pos(ms->pt.x, ms->pt.y);
                QMetaObject::invokeMethod(self, [self, pos, button, pressed] {
                    emit self->mouseButton(pos, button, pressed);
                }, Qt::QueuedConnection);
            }
        }
        return CallNextHookEx(nullptr, code, wParam, lParam);
    }

    static LRESULT CALLBACK keyboardProc(int code, WPARAM wParam, LPARAM lParam)
    {
        if (code == HC_ACTION && s_instance && (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN)) {
            const auto *kb = reinterpret_cast<const KBDLLHOOKSTRUCT *>(lParam);
            const DWORD vk = kb->vkCode;
            if (!isModifierVk(vk)) {
                Qt::KeyboardModifiers mods;
                const bool shift = down(VK_SHIFT);
                const bool ctrl = down(VK_CONTROL);
                const bool alt = down(VK_MENU);
                if (shift) mods |= Qt::ShiftModifier;
                if (ctrl) mods |= Qt::ControlModifier;
                if (alt) mods |= Qt::AltModifier;
                if (down(VK_LWIN) || down(VK_RWIN)) mods |= Qt::MetaModifier;

                // Translate with the layout of the focused application.
                BYTE state[256] = {};
                if (shift) state[VK_SHIFT] = 0x80;
                state[VK_CAPITAL] = BYTE(GetKeyState(VK_CAPITAL) & 1);
                if (ctrl && alt) {  // AltGr
                    state[VK_CONTROL] = 0x80;
                    state[VK_MENU] = 0x80;
                }
                HKL layout = GetKeyboardLayout(GetWindowThreadProcessId(GetForegroundWindow(), nullptr));
                wchar_t buf[8] = {};
                // flag 0x4: do not change the keyboard state (keeps dead keys working, Win10 1607+)
                const int n = ToUnicodeEx(vk, kb->scanCode, state, buf, 8, 0x4, layout);
                const QString text = n > 0 ? QString::fromWCharArray(buf, n) : QString();
                const int key = vkToQtKey(vk);

                if (key || !text.isEmpty()) {
                    InputHookWin *self = s_instance;
                    QMetaObject::invokeMethod(self, [self, key, text, mods] {
                        emit self->keyPressed(key, text, mods);
                    }, Qt::QueuedConnection);
                }
            }
        }
        return CallNextHookEx(nullptr, code, wParam, lParam);
    }

    HHOOK m_mouse = nullptr;
    HHOOK m_keyboard = nullptr;
};

} // namespace

InputHook *InputHook::create(QObject *parent)
{
    return new InputHookWin(parent);
}
