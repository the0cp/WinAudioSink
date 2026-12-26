#include "audio.h"
#include <DispatcherQueue.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <gdiplus.h>
#include <shellapi.h>
#include <windowsx.h>
#include <algorithm>
#include <array>
#include <cstdlib>
#include <string_view>
#include <utility>

namespace {
constexpr wchar_t appName[] = L"WinAudioSink";
// Keep the window class shared with earlier portable builds for single-instance activation.
constexpr wchar_t windowClass[] = L"BluetoothReceiver.Flyout";
constexpr wchar_t runKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t runName[] = L"BluetoothReceiver";
constexpr UINT trayMessage = WM_APP + 1;
constexpr UINT showMessage = WM_APP + 2;
const UINT taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
constexpr DWORD windowStyle = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN;
constexpr DWORD windowExStyle = WS_EX_APPWINDOW;
constexpr int margin = 18;
constexpr int textLeft = margin + 32;
constexpr int headerHeight = 44;
constexpr int rowHeight = 64;
constexpr int footerHeight = 48;
constexpr int navigationHeight = 40;
constexpr int settingHeight = 48;
enum Command {
    More = 101,
    Back,
    Pair,
    Retry,
    Login,
    AutoConnect,
    Quit,
    Open,
    Hide,
    CloseToTray,
    Previous,
    Next,
    ShowActive,
    Device = 1000
};
enum Face { Text, Semibold, Small, Caption, Icon, Symbol, Count };
enum Style {
    Plain,
    DeviceName,
    Secondary,
    Accent,
    Foot,
    OutputName,
    NormalButton,
    Link,
    Switch,
    IconButton,
    PrimaryButton,
    PageButton
};

struct Palette {
    COLORREF base, footer, ink, sub, blue, button, line, hover, pressed, onBlue;
};
constexpr Palette light = {0xf9f9f9, 0xf1f1f1, 0x191919, 0x606060, RGB(0, 95, 184),
                           0xffffff, 0xdedede, 0xeaeaea, 0xdedede, 0xffffff};
constexpr Palette dark = {0x2c2c2c, 0x252525, 0xf7f7f7, 0xc8c8c8, RGB(112, 200, 255),
                          0x393939, 0x494949, 0x424242, 0x505050, 0x141414};

bool readFlag(const wchar_t* key, const wchar_t* name, bool fallback = false) {
    DWORD value = 0, size = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER, key, name, RRF_RT_REG_DWORD, nullptr, &value, &size) != ERROR_SUCCESS)
        return fallback;
    return value != 0;
}

void fill(HDC dc, const RECT& rect, COLORREF color) {
    SetDCBrushColor(dc, color);
    FillRect(dc, &rect, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
}

Gdiplus::Color colorOf(COLORREF value) {
    return Gdiplus::Color(GetRValue(value), GetGValue(value), GetBValue(value));
}

void rounded(HDC dc, RECT rect, int radius, COLORREF fillColor, COLORREF outline) {
    Gdiplus::Graphics canvas(dc);
    canvas.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    const int d = 2 * radius - 1;
    Gdiplus::GraphicsPath path;
    path.AddArc(rect.left, rect.top, d, d, 180, 90);
    path.AddArc(rect.right - d - 1, rect.top, d, d, 270, 90);
    path.AddArc(rect.right - d - 1, rect.bottom - d - 1, d, d, 0, 90);
    path.AddArc(rect.left, rect.bottom - d - 1, d, d, 90, 90);
    path.CloseFigure();
    Gdiplus::SolidBrush brush(colorOf(fillColor));
    Gdiplus::Pen pen(colorOf(outline));
    canvas.FillPath(&brush, &path);
    canvas.DrawPath(&pen, &path);
}

struct Panel {
    HWND window{};
    HWND tips{};
    Receiver audio;
    NOTIFYICONDATAW tray{sizeof(NOTIFYICONDATAW)};
    std::array<HFONT, Count> fonts{};
    Palette colors = light;
    UINT dpi = 96;
    int width = 0, height = 0, inset = 0;
    int fittedHeight = 0, manualHeight = 0;
    bool options = false;
    int first = 0, devicesPerPage = 1;
    int wheelDelta = 0;
    bool startup = false;
    bool automatic = readFlag(settingsKey, L"AutoConnect");
    bool closeToTray = readFlag(settingsKey, L"CloseToTray", true);
    bool trayReady = false;
    bool background = false;
    std::vector<HWND> controls;
    HWND hovered{};

    int px(int n) const { return MulDiv(n, dpi, 96); }

    void theme() {
        constexpr auto personalize = L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize";
        const BOOL isDark = !readFlag(personalize, L"AppsUseLightTheme", true);
        const int trayIcon = readFlag(personalize, L"SystemUsesLightTheme", true) ? 2 : 3;
        tray.hIcon = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(trayIcon),
                                                   IMAGE_ICON, GetSystemMetrics(SM_CXSMICON),
                                                   GetSystemMetrics(SM_CYSMICON), LR_SHARED));
        colors = isDark ? dark : light;
        DwmSetWindowAttribute(window, DWMWA_USE_IMMERSIVE_DARK_MODE, &isDark, sizeof(isDark));
        const DWM_WINDOW_CORNER_PREFERENCE corners = DWMWCP_ROUND;
        DwmSetWindowAttribute(window, DWMWA_WINDOW_CORNER_PREFERENCE, &corners, sizeof(corners));
    }

    void setFonts() {
        const auto dc = GetDC(window);
        const auto available = [dc](const wchar_t* name) {
            bool found = false;
            EnumFontFamiliesW(dc, name, [](const LOGFONTW*, const TEXTMETRICW*, DWORD, LPARAM data) {
                *reinterpret_cast<bool*>(data) = true;
                return 0;
            }, reinterpret_cast<LPARAM>(&found));
            return found;
        };
        const bool variable = available(L"Segoe UI Variable Text Semibold");
        const auto icons = available(L"Segoe Fluent Icons") ? L"Segoe Fluent Icons" : L"Segoe MDL2 Assets";
        ReleaseDC(window, dc);
        const auto text = variable ? L"Segoe UI Variable Text" : L"Segoe UI";
        // GDI maps FW_SEMIBOLD on the regular family to Bold. Select the named face.
        const auto semibold = variable ? L"Segoe UI Variable Text Semibold" : L"Segoe UI Semibold";
        const wchar_t* families[] = {text, semibold, text, text, icons, icons};
        const int sizes[] = {14, 14, 13, 12, 20, 16};
        for (int i = 0; i < Count; ++i) {
            if (fonts[i]) DeleteObject(fonts[i]);
            const int weight = i == Semibold ? FW_SEMIBOLD : FW_NORMAL;
            fonts[i] = CreateFontW(-px(sizes[i]), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                   OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH,
                                   families[i]);
        }
    }

    SIZE frameSize(int clientWidth, int clientHeight) const {
        RECT rect{0, 0, px(clientWidth), px(clientHeight)};
        AdjustWindowRectExForDpi(&rect, windowStyle, FALSE, windowExStyle, dpi);
        return {rect.right - rect.left, rect.bottom - rect.top};
    }

    RECT workArea() const {
        MONITORINFO monitor{sizeof(monitor)};
        GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor);
        return monitor.rcWork;
    }

    // Owner-drawn Win32 buttons do not consistently receive ODS_HOTLIGHT.
    static LRESULT CALLBACK buttonProc(HWND child, UINT msg, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR data) {
        auto& panel = *reinterpret_cast<Panel*>(data);
        if (msg == WM_MOUSEMOVE && panel.hovered != child) {
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, child, 0};
            TrackMouseEvent(&track);
            if (panel.hovered) InvalidateRect(panel.hovered, nullptr, FALSE);
            panel.hovered = child;
            InvalidateRect(child, nullptr, FALSE);
        }
        if ((msg == WM_MOUSELEAVE || msg == WM_NCDESTROY) && panel.hovered == child) {
            panel.hovered = nullptr;
            InvalidateRect(child, nullptr, FALSE);
        }
        return DefSubclassProc(child, msg, w, l);
    }

    // Use real child controls for keyboard navigation, screen readers and native click handling.
    void control(int id, const std::wstring& label, int x, int y, int w, int h, Style style, Face face = Text) {
        const bool button = style >= NormalButton;
        HWND child = GetDlgItem(window, id);
        if (!child) {
            const bool name = style == DeviceName || style == OutputName;
            const DWORD align = face == Icon || face == Symbol ? SS_CENTER : SS_LEFT;
            const DWORD kind = button ? WS_TABSTOP | BS_OWNERDRAW
                                      : SS_CENTERIMAGE | SS_ENDELLIPSIS | SS_NOPREFIX | align | (name ? SS_NOTIFY : 0);
            child = CreateWindowExW(0, button ? L"BUTTON" : L"STATIC", L"", WS_CHILD | kind, 0, 0, 0, 0, window,
                                    reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr),
                                    nullptr);
            if (button) SetWindowSubclass(child, buttonProc, 1, reinterpret_cast<DWORD_PTR>(this));
            if (style == IconButton || name) {
                TOOLINFOW info{sizeof(info)};
                info.hwnd = window;
                info.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
                info.uId = reinterpret_cast<UINT_PTR>(child);
                info.lpszText = LPSTR_TEXTCALLBACKW;
                SendMessageW(tips, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&info));
            }
        }
        SetWindowLongPtrW(child, GWLP_USERDATA, style);
        SetWindowTextW(child, label.c_str());
        SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(fonts[face]), FALSE);
        SetWindowPos(child, nullptr, px(inset + x), px(y), px(w), px(h),
                     SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        controls.push_back(child);
    }

    int minimumHeight() const {
        const int body = options ? 3 * 40 : rowHeight + (audio.devices.size() > 1 ? navigationHeight : 0);
        return headerHeight + body + footerHeight;
    }

    bool fitToContent(int count, int clientHeight) {
        if (IsZoomed(window) || IsIconic(window)) return false;
        // Preserve a user resize while allowing Settings to borrow room for its switches.
        if (fittedHeight && height != fittedHeight) manualHeight = height;
        const int rows = std::clamp(count, 1, 3);
        const int body = options ? 3 * settingHeight : rows * rowHeight + (count > rows ? navigationHeight : 0);
        fittedHeight = manualHeight ? std::max(manualHeight, minimumHeight()) : headerHeight + body + footerHeight;
        if (height == fittedHeight) return false;

        RECT bounds{};
        GetWindowRect(window, &bounds);
        const int target = bounds.bottom - bounds.top + px(fittedHeight) - clientHeight;
        const auto top = std::min(bounds.top, workArea().bottom - target);
        return SetWindowPos(window, nullptr, bounds.left, top, bounds.right - bounds.left, target,
                            SWP_NOZORDER | SWP_NOACTIVATE) != FALSE;
    }

    void layout() {
        RECT client{};
        GetClientRect(window, &client);
        height = MulDiv(client.bottom, 96, dpi);
        const int count = static_cast<int>(audio.devices.size());
        if (fitToContent(count, client.bottom)) return; // WM_SIZE runs layout at the new height.
        const int available = MulDiv(client.right, 96, dpi);
        width = std::min(available, 820);
        inset = (available - width) / 2;
        auto old = std::exchange(controls, {});
        const int footer = height - footerHeight;
        const int linkY = footer + (footerHeight - 32) / 2;
        const int linkRight = width - margin + 8;
        if (options) {
            const int row = std::min(54, (footer - headerHeight) / 3);
            const int left = margin - 8;
            const int span = width - 2 * left;
            control(Back, L"Back", left, 8, 32, 32, IconButton);
            control(10, L"Settings", textLeft, 14, width - textLeft - margin, 20, Plain, Semibold);
            control(Login, L"Start at sign-in", left, headerHeight, span, row - 2, Switch);
            control(AutoConnect, L"Connect to last device on startup", left, headerHeight + row, span, row - 2, Switch);
            control(CloseToTray, L"Close to tray", left, headerHeight + 2 * row, span, row - 2, Switch);
            control(Pair, L"Bluetooth settings", left, linkY, 128, 32, Link);
            control(Quit, L"Exit", linkRight - 52, linkY, 52, 32, Link);
        } else {
            control(11, L"Bluetooth devices", margin, 14, width - margin * 2 - 32, 20, Secondary, Semibold);
            control(More, L"Settings", linkRight - 32, 8, 32, 32, IconButton);
            const int space = footer - headerHeight;
            const bool paged = count > space / rowHeight;
            devicesPerPage = std::max(1, (space - (paged ? navigationHeight : 0)) / rowHeight);
            first = std::min(first, std::max(0, count - 1)) / devicesPerPage * devicesPerPage;
            const int rows = std::min(devicesPerPage, count - first);
            const int actionLeft = width - margin - 96;
            const int nameWidth = actionLeft - textLeft - 12;
            if (!count) {
                control(20, L"\uE8EA", margin, headerHeight, 20, rowHeight, Accent, Icon);
                control(21, audio.scanning ? L"Looking for devices…" : L"No audio sources", textLeft,
                        headerHeight + 13, nameWidth, 20, Plain);
                control(22, audio.error.empty() ? L"Pair a phone in Windows Settings" : audio.error, textLeft,
                        headerHeight + 33, nameWidth, 18, Secondary, Caption);
                control(Pair, L"Pair device", actionLeft, headerHeight + 16, 96, 32, PrimaryButton);
            }
            bool activeVisible = false;
            for (int i = 0; i < rows; ++i) {
                const auto& source = audio.devices[first + i];
                const bool current = audio.active == source.id;
                const int y = headerHeight + rowHeight * i;
                const int label = 200 + i * 3;
                const wchar_t* detail = audio.failed == source.id ? audio.error.c_str() : L"Paired";
                const wchar_t* action = audio.active.empty() ? L"Connect" : L"Switch";
                if (current) {
                    activeVisible = true;
                    action = audio.connecting ? L"Cancel" : L"Disconnect";
                    detail = audio.connecting ? L"Connecting…" : L"Connected";
                    if (!audio.error.empty()) detail = audio.error.c_str();
                }
                control(label, L"\uE8EA", margin, y, 20, rowHeight, current || count == 1 ? Accent : Secondary, Icon);
                control(label + 1, source.name, textLeft, y + 13, nameWidth, 20, DeviceName, Semibold);
                control(label + 2, detail, textLeft, y + 33, nameWidth, 18, current ? Accent : Secondary, Caption);
                control(Device + i, action, actionLeft, y + 16, 96, 32,
                        audio.active.empty() && count == 1 ? PrimaryButton : NormalButton);
            }
            if (paged) {
                const auto range = std::to_wstring(first + 1) + L"–" + std::to_wstring(first + rows) + L" of " +
                                   std::to_wstring(count);
                control(14, range, margin, footer - 36, 120, 32, Secondary, Small);
                if (first > 0) control(Previous, L"Previous", linkRight - 132, footer - 36, 76, 32, PageButton);
                if (first + rows < count) control(Next, L"Next", linkRight - 52, footer - 36, 52, 32, PageButton);
            }
            control(12, L"\uE767", margin, linkY, 20, 32, Foot, Symbol);
            control(13, audio.output, textLeft, linkY, linkRight - 136 - textLeft, 32, OutputName, Small);
            if (!audio.active.empty() && !activeVisible)
                control(ShowActive, L"Show active", linkRight - 96, linkY, 96, 32, Link);
            else if (activeVisible && !audio.connecting)
                control(Retry, L"Reconnect", linkRight - 88, linkY, 88, 32, Link);
            else if (count)
                control(Pair, L"Bluetooth settings", linkRight - 128, linkY, 128, 32, Link);
        }
        for (HWND child : old) {
            if (std::ranges::find(controls, child) != controls.end()) continue;
            const auto style = GetWindowLongPtrW(child, GWLP_USERDATA);
            if (style == IconButton || style == DeviceName || style == OutputName) {
                TOOLINFOW info{sizeof(info)};
                info.hwnd = window;
                info.uFlags = TTF_IDISHWND;
                info.uId = reinterpret_cast<UINT_PTR>(child);
                SendMessageW(tips, TTM_DELTOOLW, 0, reinterpret_cast<LPARAM>(&info));
            }
            DestroyWindow(child);
        }
        RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
    }

    void drawButton(const DRAWITEMSTRUCT& item) const {
        const auto dc = item.hDC;
        const auto style = GetWindowLongPtrW(item.hwndItem, GWLP_USERDATA);
        const bool pressed = (item.itemState & ODS_SELECTED) != 0;
        const bool hot = item.hwndItem == hovered || pressed;
        RECT rect = item.rcItem;
        const COLORREF highlight = pressed ? colors.pressed : colors.hover;
        const COLORREF surface = style == Link ? colors.footer : colors.base;
        fill(dc, rect, surface);
        SetBkMode(dc, TRANSPARENT);
        const bool link = style == Link || style == PageButton;
        SetTextColor(dc, link ? colors.blue : colors.ink);
        if (style == PrimaryButton) {
            const int fade = pressed ? 24 : hot ? 12 : 0;
            const auto mix = [fade](int a, int b) { return (a * (100 - fade) + b * fade) / 100; };
            const auto ink = colors.blue;
            const auto bg = RGB(mix(GetRValue(ink), GetRValue(surface)), mix(GetGValue(ink), GetGValue(surface)),
                                mix(GetBValue(ink), GetBValue(surface)));
            rounded(dc, rect, px(4), bg, bg);
            SetTextColor(dc, colors.onBlue);
        } else if (style == NormalButton) {
            rounded(dc, rect, px(4), hot ? highlight : colors.button, colors.line);
        } else if (hot) {
            rounded(dc, rect, px(4), highlight, highlight);
        }
        wchar_t label[100]{};
        GetWindowTextW(item.hwndItem, label, 100);
        SelectObject(dc, fonts[link ? Small : Text]);
        UINT flags = DT_SINGLELINE | DT_VCENTER | DT_CENTER;
        if (link) {
            flags = DT_SINGLELINE | DT_VCENTER | (options && item.CtlID == Pair ? DT_LEFT : DT_RIGHT);
            InflateRect(&rect, -px(8), 0);
        }
        if (style == Switch) {
            const bool on = item.CtlID == Login ? startup : item.CtlID == AutoConnect ? automatic : closeToTray;
            const int x = rect.right - px(48), y = (rect.bottom - px(20)) / 2;
            rounded(dc, {x, y, x + px(40), y + px(20)}, px(10), on ? colors.blue : colors.base,
                    on ? colors.blue : colors.sub);
            const int radius = px(hot ? 7 : 6);
            const int cx = x + px(on ? 30 : 10), cy = rect.bottom / 2;
            const auto dot = on ? colors.onBlue : colors.sub;
            rounded(dc, {cx - radius, cy - radius, cx + radius, cy + radius}, radius, dot, dot);
            flags = DT_SINGLELINE | DT_VCENTER | DT_LEFT;
            rect.left = px(8);
        }
        if (style == IconButton) {
            SelectObject(dc, fonts[Symbol]);
            label[0] = item.CtlID == More ? L'\uE713' : L'\uE72B';
            label[1] = 0;
        }
        DrawTextW(dc, label, -1, &rect, flags);
        if ((item.itemState & ODS_FOCUS) && !(item.itemState & ODS_NOFOCUSRECT)) {
            rect = item.rcItem;
            InflateRect(&rect, -2, -2);
            DrawFocusRect(dc, &rect);
        }
    }

    void updateTray(bool add = false) {
        std::wstring tip = appName;
        const auto it = std::ranges::find(audio.devices, audio.active, &Source::id);
        if (it != audio.devices.end())
            tip += (audio.connecting ? L" · Connecting to " : L" · Connected to ") + it->name;
        wcsncpy_s(tray.szTip, tip.c_str(), _TRUNCATE);
        trayReady = Shell_NotifyIconW(add ? NIM_ADD : NIM_MODIFY, &tray) != FALSE;
        if (add && trayReady) {
            tray.uVersion = NOTIFYICON_VERSION_4;
            Shell_NotifyIconW(NIM_SETVERSION, &tray);
        }
    }

    void show() {
        if (IsIconic(window)) {
            ShowWindow(window, SW_RESTORE);
        } else if (!IsWindowVisible(window)) {
            layout();
            // A background launch can supply SW_HIDE for the first call to ShowWindow.
            SetWindowPos(window, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_SHOWWINDOW);
        }
        SetForegroundWindow(window);
        SendMessageW(window, WM_CHANGEUISTATE, MAKEWPARAM(UIS_SET, UISF_HIDEFOCUS), 0);
        SetFocus(window);
    }

    void menu() {
        HMENU popup = CreatePopupMenu();
        if (IsWindowVisible(window) && !IsIconic(window))
            AppendMenuW(popup, MF_STRING, Hide, L"Hide to tray");
        else
            AppendMenuW(popup, MF_STRING, Open, L"Show WinAudioSink");
        AppendMenuW(popup, MF_STRING, Pair, L"Bluetooth settings");
        AppendMenuW(popup, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(popup, MF_STRING, Quit, L"Exit");
        POINT pt{};
        GetCursorPos(&pt);
        SetForegroundWindow(window);
        const int selected =
            TrackPopupMenu(popup, TPM_RIGHTBUTTON | TPM_RETURNCMD, pt.x, pt.y, 0, window, nullptr);
        DestroyMenu(popup);
        PostMessageW(window, WM_NULL, 0, 0);
        if (selected) command(selected);
    }

    void command(int id) {
        if (id >= Device) {
            const size_t i = first + id - Device;
            if (i >= audio.devices.size()) return;
            if (audio.devices[i].id == audio.active) {
                audio.disconnect();
                audio.changed();
            } else {
                audio.connect(audio.devices[i].id);
            }
            return;
        }
        switch (id) {
        case ShowActive: {
            const auto active = std::ranges::find(audio.devices, audio.active, &Source::id);
            if (active != audio.devices.end()) {
                first = static_cast<int>(active - audio.devices.begin());
                layout();
            }
            return;
        }
        case Previous:
        case Next:
            first = std::max(0, first + (id == Next ? devicesPerPage : -devicesPerPage));
            layout();
            return;
        case Open:
            show();
            return;
        case Hide:
            ShowWindow(window, trayReady ? SW_HIDE : SW_MINIMIZE);
            return;
        case Quit:
            DestroyWindow(window);
            return;
        case Pair:
            if (reinterpret_cast<INT_PTR>(ShellExecuteW(window, L"open", L"ms-settings:bluetooth", nullptr,
                                                        nullptr, SW_SHOWNORMAL)) <= 32)
                MessageBoxW(window, L"Couldn't open Bluetooth settings.", appName, MB_ICONWARNING);
            return;
        case Retry:
            if (!audio.active.empty()) audio.connect(audio.active);
            return;
        case More:
        case Back:
            options = id == More;
            layout();
            SetFocus(window);
            return;
        case Login: {
            LSTATUS result;
            if (startup) {
                result = RegDeleteKeyValueW(HKEY_CURRENT_USER, runKey, runName);
                if (result == ERROR_FILE_NOT_FOUND) result = ERROR_SUCCESS;
            } else {
                wchar_t path[MAX_PATH];
                GetModuleFileNameW(nullptr, path, MAX_PATH);
                const auto commandLine = L"\"" + std::wstring(path) + L"\" --background";
                result = RegSetKeyValueW(HKEY_CURRENT_USER, runKey, runName, REG_SZ, commandLine.c_str(),
                                         static_cast<DWORD>((commandLine.size() + 1) * sizeof(wchar_t)));
            }
            if (result == ERROR_SUCCESS)
                startup = !startup;
            else
                MessageBoxW(window, L"Couldn't change the sign-in setting.", appName, MB_ICONWARNING);
            break;
        }
        case AutoConnect:
        case CloseToTray: {
            auto& flag = id == AutoConnect ? automatic : closeToTray;
            const auto name = id == AutoConnect ? L"AutoConnect" : L"CloseToTray";
            const DWORD enabled = !flag;
            if (RegSetKeyValueW(HKEY_CURRENT_USER, settingsKey, name, REG_DWORD, &enabled,
                                sizeof(enabled)) == ERROR_SUCCESS)
                flag = !flag;
            else
                MessageBoxW(window, L"Couldn't save the setting.", appName, MB_ICONWARNING);
            break;
        }
        default:
            return;
        }
        InvalidateRect(GetDlgItem(window, id), nullptr, FALSE);
    }

    LRESULT handle(UINT message, WPARAM w, LPARAM l) {
        if (message == taskbarCreated) {
            updateTray(true);
            return 0;
        }
        switch (message) {
        case WM_MOUSEWHEEL:
            if (!options && static_cast<int>(audio.devices.size()) > devicesPerPage) {
                wheelDelta += GET_WHEEL_DELTA_WPARAM(w);
                if (std::abs(wheelDelta) >= WHEEL_DELTA) {
                    command(wheelDelta < 0 ? Next : Previous);
                    wheelDelta %= WHEEL_DELTA;
                }
                return 0;
            }
            break;
        case WM_GETMINMAXINFO: {
            const auto size = frameSize(436, minimumHeight());
            reinterpret_cast<MINMAXINFO*>(l)->ptMinTrackSize = {size.cx, size.cy};
            return 0;
        }
        case WM_SIZE:
            if (w != SIZE_MINIMIZED) layout();
            return 0;
        case WM_COMMAND:
            if (LOWORD(w) == IDCANCEL) {
                if (options) command(Back);
            } else if (HIWORD(w) == BN_CLICKED) {
                command(LOWORD(w));
            }
            return 0;
        case WM_CLOSE:
            command(closeToTray ? Hide : Quit);
            return 0;
        case WM_NOTIFY: {
            const auto info = reinterpret_cast<NMHDR*>(l);
            if (info->hwndFrom == tips && info->code == TTN_GETDISPINFOW) {
                auto& text = reinterpret_cast<NMTTDISPINFOW*>(l)->szText;
                GetWindowTextW(reinterpret_cast<HWND>(info->idFrom), text, static_cast<int>(std::size(text)));
            }
            return 0;
        }
        case WM_CTLCOLORSTATIC: {
            auto dc = reinterpret_cast<HDC>(w);
            auto style = GetWindowLongPtrW(reinterpret_cast<HWND>(l), GWLP_USERDATA);
            const bool muted = style == Secondary || style == Foot || style == OutputName;
            SetTextColor(dc, style == Accent ? colors.blue : muted ? colors.sub : colors.ink);
            SetDCBrushColor(dc, style == Foot || style == OutputName ? colors.footer : colors.base);
            SetBkMode(dc, TRANSPARENT);
            return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
        }
        case WM_DRAWITEM:
            drawButton(*reinterpret_cast<DRAWITEMSTRUCT*>(l));
            return TRUE;
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT paint;
            auto dc = BeginPaint(window, &paint);
            RECT r;
            GetClientRect(window, &r);
            fill(dc, r, colors.base);
            r.top = px(height - footerHeight);
            fill(dc, r, colors.line);
            r.top++;
            fill(dc, r, colors.footer);
            EndPaint(window, &paint);
            return 0;
        }
        case WM_DPICHANGED: {
            dpi = HIWORD(w);
            setFonts();
            const auto& bounds = *reinterpret_cast<const RECT*>(l);
            SetWindowPos(window, nullptr, bounds.left, bounds.top, bounds.right - bounds.left,
                         bounds.bottom - bounds.top, SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }
        case WM_SETTINGCHANGE:
        case WM_THEMECHANGED:
            theme();
            updateTray();
            RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
            return 0;
        case showMessage:
            show();
            return 0;
        case trayMessage:
            switch (LOWORD(l)) {
            case NIN_SELECT:
            case NIN_KEYSELECT:
                show();
                break;
            case WM_CONTEXTMENU:
                menu();
                break;
            }
            return 0;
        case WM_DESTROY:
            Shell_NotifyIconW(NIM_DELETE, &tray);
            PostQuitMessage(0);
            return 0;
        }
        return DefWindowProcW(window, message, w, l);
    }

    int run(HINSTANCE instance) {
        WNDCLASSW cls{};
        cls.hInstance = instance;
        cls.lpszClassName = windowClass;
        cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        cls.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(1));
        cls.lpfnWndProc = [](HWND hwnd, UINT msg, WPARAM w, LPARAM l) -> LRESULT {
            const auto self = reinterpret_cast<Panel*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
            if (!self) return DefWindowProcW(hwnd, msg, w, l);
            return self->handle(msg, w, l);
        };
        winrt::check_bool(RegisterClassW(&cls));
        window = CreateWindowExW(windowExStyle, windowClass, appName, windowStyle, CW_USEDEFAULT, CW_USEDEFAULT,
                                 CW_USEDEFAULT, CW_USEDEFAULT, nullptr, nullptr, instance, nullptr);
        winrt::check_pointer(window);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
        INITCOMMONCONTROLSEX common{sizeof(common), ICC_WIN95_CLASSES};
        InitCommonControlsEx(&common);
        tips = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX,
                               0, 0, 0, 0, window, nullptr, instance, nullptr);
        dpi = GetDpiForWindow(window);
        setFonts();
        theme();
        const auto work = workArea();
        const auto size = frameSize(464, minimumHeight());
        SetWindowPos(window, nullptr, work.left + (work.right - work.left - size.cx) / 2,
                     work.top + (work.bottom - work.top - size.cy) / 2, size.cx, size.cy,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        startup = RegGetValueW(HKEY_CURRENT_USER, runKey, runName, RRF_RT_REG_SZ, nullptr, nullptr, nullptr) ==
                  ERROR_SUCCESS;
        tray.hWnd = window;
        tray.uID = 1;
        tray.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP | NIF_SHOWTIP;
        tray.uCallbackMessage = trayMessage;
        updateTray(true);
        audio.changed = [this] {
            if (IsWindowVisible(window) && !IsIconic(window)) layout();
            updateTray();
        };
        audio.start(automatic);
        if (!background || !trayReady) show();
        MSG msg;
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
            if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) {
                if (options) command(Back);
                continue;
            }
            if (msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN && msg.hwnd != window) {
                SendMessageW(msg.hwnd, BM_CLICK, 0, 0);
                continue;
            }
            if (IsDialogMessageW(window, &msg)) continue;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        audio.stop();
        for (const auto font : fonts)
            DeleteObject(font);
        return 0;
    }
};
} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR args, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const bool background = std::wstring_view(args) == L"--background";
    if (const auto existing = FindWindowW(windowClass, nullptr)) {
        if (!background) {
            DWORD pid = 0;
            GetWindowThreadProcessId(existing, &pid);
            AllowSetForegroundWindow(pid);
            PostMessageW(existing, showMessage, 0, 0);
        }
        return 0;
    }
    try {
        winrt::init_apartment(winrt::apartment_type::single_threaded);
        winrt::Windows::System::DispatcherQueueController controller{nullptr};
        DispatcherQueueOptions opts{sizeof(opts), DQTYPE_THREAD_CURRENT, DQTAT_COM_STA};
        winrt::check_hresult(CreateDispatcherQueueController(
            opts,
            reinterpret_cast<ABI::Windows::System::IDispatcherQueueController**>(winrt::put_abi(controller))));
        ULONG_PTR gdiplus{};
        Gdiplus::GdiplusStartupInput input;
        if (Gdiplus::GdiplusStartup(&gdiplus, &input, nullptr) != Gdiplus::Ok) winrt::throw_hresult(E_FAIL);
        Panel panel;
        panel.background = background;
        const int result = panel.run(instance);
        Gdiplus::GdiplusShutdown(gdiplus);
        return result;
    } catch (const winrt::hresult_error& e) {
        const auto message =
            L"Couldn't start WinAudioSink.\nCheck your Bluetooth adapter and Windows version.\n\n" +
            std::wstring(e.message());
        MessageBoxW(nullptr, message.c_str(), appName, MB_ICONERROR);
        return 1;
    }
}
