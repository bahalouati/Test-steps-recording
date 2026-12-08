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
// COM / OLE must be declared before the UI Automation headers (they use the
// `interface` keyword and BSTR/SAFEARRAY), even if WIN32_LEAN_AND_MEAN is set.
#include <objbase.h>
#include <ole2.h>
#include <oleauto.h>
#include <dwmapi.h>

#if __has_include(<uiautomation.h>)
#  include <uiautomation.h>
#  define STEPREC_HAS_UIA 1
#endif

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

#ifdef STEPREC_HAS_UIA
// GUIDs spelled out so we do not depend on uuid.lib / import libraries.
const GUID kClsidCUIAutomation = {0xff48dba4, 0x60ef, 0x4201, {0xaa, 0x87, 0x54, 0x10, 0x3e, 0xef, 0x59, 0x4e}};
const GUID kIidIUIAutomation = {0x30cbe57d, 0xd9d0, 0x452a, {0xab, 0x13, 0x7a, 0xc5, 0xac, 0x48, 0x25, 0xee}};

IUIAutomation *automation()
{
    static IUIAutomation *uia = nullptr;
    static bool tried = false;
    if (!tried) {
        tried = true;
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);  // no-op if Qt already did it
        if (FAILED(CoCreateInstance(kClsidCUIAutomation, nullptr, CLSCTX_INPROC_SERVER, kIidIUIAutomation,
                                    reinterpret_cast<void **>(&uia))))
            uia = nullptr;
    }
    return uia;
}

QString takeBstr(BSTR s)
{
    if (!s)
        return {};
    QString r = QString::fromWCharArray(s, int(SysStringLen(s)));
    SysFreeString(s);
    return r;
}
#endif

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
#ifdef STEPREC_HAS_UIA
    IUIAutomation *uia = automation();
    if (!uia)
        return {};
    IUIAutomationElement *el = nullptr;
    if (FAILED(uia->ElementFromPoint(POINT{pos.x(), pos.y()}, &el)) || !el)
        return {};
    BSTR name = nullptr, type = nullptr;
    el->get_CurrentName(&name);
    el->get_CurrentLocalizedControlType(&type);
    el->Release();
    ElementInfo info;
    info.name = takeBstr(name).simplified();
    info.type = takeBstr(type).simplified();
    if (info.name.size() > 80)
        info.name = info.name.left(77) + QStringLiteral("...");
    return info;
#else
    Q_UNUSED(pos);
    return {};
#endif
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
