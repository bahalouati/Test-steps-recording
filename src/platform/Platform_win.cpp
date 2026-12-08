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
    BSTR name = nullptr;
    if (SUCCEEDED(acc->get_accName(child, &name)))
        info.name = takeBstr(name).simplified();
    VARIANT role;
    VariantInit(&role);
    if (SUCCEEDED(acc->get_accRole(child, &role)) && role.vt == VT_I4 && !isGenericRole(role.lVal)) {
        wchar_t buf[128];
        const UINT n = GetRoleTextW(DWORD(role.lVal), buf, 128);
        info.type = QString::fromWCharArray(buf, int(n)).simplified();
    }
    VariantClear(&role);
    VariantClear(&child);
    acc->Release();

    if (info.name.size() > 80)
        info.name = info.name.left(77) + QStringLiteral("...");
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
