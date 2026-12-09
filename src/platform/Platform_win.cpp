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

#include "Platform.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QHash>

#include <windows.h>
#include <objbase.h>
#include <ole2.h>
#include <oleauto.h>
#include <oleacc.h>   // MSAA: name / role of the control under the mouse
#include <dwmapi.h>

namespace Platform {
namespace {

QString processNameOf(DWORD pid)
{
    static QHash<DWORD, QString> cache;
    if (cache.size() > 512)
        cache.clear();
    auto it = cache.constFind(pid);
    if (it != cache.constEnd())
        return *it;

    QString name;
    if (HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
        wchar_t buf[MAX_PATH];
        DWORD size = MAX_PATH;
        if (QueryFullProcessImageNameW(h, 0, buf, &size))
            name = QFileInfo(QString::fromWCharArray(buf, int(size))).fileName();
        CloseHandle(h);
    }
    cache.insert(pid, name);
    return name;
}

QRect windowRect(HWND h)
{
    RECT r{};
    // Extended frame bounds exclude the invisible resize border / drop shadow.
    if (FAILED(DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r))))
        GetWindowRect(h, &r);
    return QRect(QPoint(r.left, r.top), QPoint(r.right - 1, r.bottom - 1));
}

QString titleOf(HWND h)
{
    wchar_t buf[512];
    const int n = GetWindowTextW(h, buf, 512);
    return QString::fromWCharArray(buf, n);
}

WindowInfo makeInfo(HWND h)
{
    WindowInfo w;
    if (!h || !IsWindow(h))
        return w;
    w.id = reinterpret_cast<quintptr>(h);
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    w.pid = pid;
    w.title = titleOf(h);
    if (w.title.isEmpty()) {
        // Popup menus, drop downs... : use the title of the owning window.
        HWND owner = GetAncestor(h, GA_ROOTOWNER);
        if (owner && owner != h)
            w.title = titleOf(owner);
    }
    w.processName = processNameOf(pid);
    w.rect = windowRect(h);
    return w;
}

bool isCloaked(HWND h)
{
    DWORD cloaked = 0;
    return SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked;
}

BOOL CALLBACK enumProc(HWND h, LPARAM lp)
{
    auto *list = reinterpret_cast<QList<WindowInfo> *>(lp);
    if (!IsWindowVisible(h) || GetWindow(h, GW_OWNER) != nullptr || isCloaked(h))
        return TRUE;
    if (GetWindowLongW(h, GWL_EXSTYLE) & WS_EX_TOOLWINDOW)
        return TRUE;
    if (GetWindowTextLengthW(h) == 0)
        return TRUE;
    WindowInfo w = makeInfo(h);
    if (w.pid == QCoreApplication::applicationPid())
        return TRUE;
    list->append(w);
    return TRUE;
}

QString takeBstr(BSTR s)
{
    if (!s)
        return {};
    QString r = QString::fromWCharArray(s, int(SysStringLen(s)));
    SysFreeString(s);
    return r;
}

// Roles that describe a container rather than something the user clicked on.
bool isGenericRole(long role)
{
    return role == ROLE_SYSTEM_CLIENT || role == ROLE_SYSTEM_WINDOW || role == ROLE_SYSTEM_PANE
        || role == ROLE_SYSTEM_GROUPING || role == ROLE_SYSTEM_APPLICATION;
}

// IID_IAccessible spelled out so no extra import library is needed.
const IID kIidIAccessible = {0x618736e0, 0x3c3d, 0x11cf, {0x81, 0x0c, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};

ElementInfo::Kind kindOf(long role)
{
    switch (role) {
    case ROLE_SYSTEM_PUSHBUTTON: case ROLE_SYSTEM_BUTTONDROPDOWN: case ROLE_SYSTEM_BUTTONMENU:
    case ROLE_SYSTEM_SPLITBUTTON: case ROLE_SYSTEM_BUTTONDROPDOWNGRID:
        return ElementInfo::Button;
    case ROLE_SYSTEM_COMBOBOX: return ElementInfo::ComboBox;
    case ROLE_SYSTEM_TEXT: return ElementInfo::Edit;
    case ROLE_SYSTEM_CHECKBUTTON: return ElementInfo::CheckBox;
    case ROLE_SYSTEM_RADIOBUTTON: return ElementInfo::RadioButton;
    case ROLE_SYSTEM_MENUITEM: return ElementInfo::MenuItem;
    case ROLE_SYSTEM_PAGETAB: return ElementInfo::Tab;
    case ROLE_SYSTEM_LISTITEM: return ElementInfo::ListItem;
    case ROLE_SYSTEM_OUTLINEITEM: return ElementInfo::TreeItem;
    case ROLE_SYSTEM_LINK: return ElementInfo::Link;
    case ROLE_SYSTEM_CELL: return ElementInfo::Cell;
    default: return isGenericRole(role) || role == 0 ? ElementInfo::Unknown : ElementInfo::Other;
    }
}

VARIANT selfChild()
{
    VARIANT v;
    VariantInit(&v);
    v.vt = VT_I4;
    v.lVal = CHILDID_SELF;
    return v;
}

long roleOf(IAccessible *acc, VARIANT child)
{
    VARIANT r;
    VariantInit(&r);
    long role = 0;
    if (SUCCEEDED(acc->get_accRole(child, &r)) && r.vt == VT_I4)
        role = r.lVal;
    VariantClear(&r);
    return role;
}

long stateOf(IAccessible *acc, VARIANT child)
{
    VARIANT r;
    VariantInit(&r);
    long state = 0;
    if (SUCCEEDED(acc->get_accState(child, &r)) && r.vt == VT_I4)
        state = r.lVal;
    VariantClear(&r);
    return state;
}

QString nameOf(IAccessible *acc, VARIANT child)
{
    BSTR b = nullptr;
    return SUCCEEDED(acc->get_accName(child, &b)) ? takeBstr(b).simplified() : QString();
}

QString valueOf(IAccessible *acc, VARIANT child)
{
    BSTR b = nullptr;
    return SUCCEEDED(acc->get_accValue(child, &b)) ? takeBstr(b).simplified() : QString();
}

QRect boundsOf(IAccessible *acc, VARIANT child)
{
    long x = 0, y = 0, w = 0, h = 0;
    if (FAILED(acc->accLocation(&x, &y, &w, &h, child)) || w <= 0 || h <= 0)
        return {};
    return QRect(int(x), int(y), int(w), int(h));
}

QString roleText(long role)
{
    if (!role || isGenericRole(role))
        return {};
    wchar_t buf[128];
    const UINT n = GetRoleTextW(DWORD(role), buf, 128);
    return QString::fromWCharArray(buf, int(n)).simplified();
}

// Parent of (acc, child). Returns a new reference in *parent.
bool parentOf(IAccessible *acc, VARIANT child, IAccessible **parent, VARIANT *parentChild)
{
    *parentChild = selfChild();
    *parent = nullptr;
    if (child.vt == VT_I4 && child.lVal != CHILDID_SELF) {  // simple child: its parent is acc itself
        acc->AddRef();
        *parent = acc;
        return true;
    }
    IDispatch *disp = nullptr;
    if (FAILED(acc->get_accParent(&disp)) || !disp)
        return false;
    const HRESULT hr = disp->QueryInterface(kIidIAccessible, reinterpret_cast<void **>(parent));
    disp->Release();
    return SUCCEEDED(hr) && *parent;
}

} // namespace

bool init(QString *)
{
    return true;
}

QList<WindowInfo> topLevelWindows()
{
    QList<WindowInfo> list;
    EnumWindows(enumProc, reinterpret_cast<LPARAM>(&list));
    return list;
}

WindowInfo windowInfo(quintptr id)
{
    return makeInfo(reinterpret_cast<HWND>(id));
}

WindowInfo topLevelWindowAt(const QPoint &pos)
{
    HWND h = WindowFromPoint(POINT{pos.x(), pos.y()});
    if (!h)
        return {};
    HWND root = GetAncestor(h, GA_ROOT);
    return makeInfo(root ? root : h);
}

WindowInfo foregroundWindow()
{
    return makeInfo(GetForegroundWindow());
}

ElementInfo elementAt(const QPoint &pos)
{
    // Microsoft Active Accessibility. Windows bridges UI Automation providers
    // (WPF, WinForms, UWP, Qt, browsers...) to it, so it covers modern apps too.
    static const HRESULT comInit = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);  // no-op if Qt did it
    Q_UNUSED(comInit);

    IAccessible *acc = nullptr;
    VARIANT child;
    VariantInit(&child);
    if (FAILED(AccessibleObjectFromPoint(POINT{pos.x(), pos.y()}, &acc, &child)) || !acc)
        return {};

    ElementInfo info;
    const long role = roleOf(acc, child);
    info.kind = kindOf(role);
    info.type = roleText(role);
    if (info.kind != ElementInfo::Unknown) {  // a container's name is just the window title
        info.name = nameOf(acc, child);
        info.bounds = boundsOf(acc, child);
    }
    if (info.kind == ElementInfo::CheckBox || info.kind == ElementInfo::RadioButton)
        info.checked = stateOf(acc, child) & STATE_SYSTEM_CHECKED;

    // A click on a combo box usually lands on its text part or its drop-down
    // arrow: report the combo box itself, with the text it currently shows.
    if (info.kind == ElementInfo::ComboBox || info.kind == ElementInfo::Button || info.kind == ElementInfo::Edit
        || info.kind == ElementInfo::Unknown) {
        IAccessible *cur = acc;
        cur->AddRef();
        VARIANT cc = child;
        for (int depth = 0; depth < 4 && cur; ++depth) {
            if (roleOf(cur, cc) == ROLE_SYSTEM_COMBOBOX) {
                info.kind = ElementInfo::ComboBox;
                info.type = roleText(ROLE_SYSTEM_COMBOBOX);
                info.name = nameOf(cur, cc);
                info.value = valueOf(cur, cc);
                info.bounds = boundsOf(cur, cc);
                break;
            }
            IAccessible *parent = nullptr;
            VARIANT pc;
            const bool ok = parentOf(cur, cc, &parent, &pc);
            cur->Release();
            cur = ok ? parent : nullptr;
            cc = pc;
        }
        if (cur)
            cur->Release();
    }
    VariantClear(&child);
    acc->Release();

    if (info.name.size() > 80)
        info.name = info.name.left(77) + QStringLiteral("...");
    if (info.value.size() > 80)
        info.value = info.value.left(77) + QStringLiteral("...");
    return info;
}

QRect virtualDesktop()
{
    return QRect(GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN),
                 GetSystemMetrics(SM_CXVIRTUALSCREEN), GetSystemMetrics(SM_CYVIRTUALSCREEN));
}

QImage grab(const QRect &rect)
{
    const QRect r = rect.intersected(virtualDesktop());
    if (r.isEmpty())
        return {};

    HDC screen = GetDC(nullptr);
    HDC mem = CreateCompatibleDC(screen);
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = r.width();
    bmi.bmiHeader.biHeight = -r.height();  // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    void *bits = nullptr;
    HBITMAP bmp = CreateDIBSection(screen, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    QImage result;
    if (bmp && bits) {
        HGDIOBJ old = SelectObject(mem, bmp);
        BitBlt(mem, 0, 0, r.width(), r.height(), screen, r.x(), r.y(), SRCCOPY);
        GdiFlush();
        result = QImage(static_cast<const uchar *>(bits), r.width(), r.height(), r.width() * 4,
                        QImage::Format_RGB32).copy();
        SelectObject(mem, old);
    }
    if (bmp)
        DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(nullptr, screen);
    return result;
}

} // namespace Platform
