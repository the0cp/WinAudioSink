#include "audio.h"
#include <DispatcherQueue.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <gdiplus.h>
#include <shellapi.h>
#include <windowsx.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <string_view>
#include <utility>

namespace {
constexpr wchar_t appName[] = L"WinAudioSink";
constexpr wchar_t windowClass[] = L"BluetoothReceiver.Flyout";
constexpr wchar_t runKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t runName[] = L"BluetoothReceiver";
constexpr UINT trayMessage = WM_APP + 1;
constexpr UINT showMessage = WM_APP + 2;
const UINT taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
constexpr UINT_PTR motionTimer = 1;
constexpr int devicesPerPage = 5;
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
    Dock,
    Previous,
    Next,
    ShowActive,
    Device = 1000
};
enum Face { Text, Title, Small, Icon, Symbol, CloseGlyph, Count };
enum Style {
    Plain,
    DeviceName,
    Secondary,
    Accent,
    Foot,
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
    int width = 344, height = 164;
    bool options = false;
    int page = 0;
    int wheelDelta = 0;
    bool startup = false;
    bool automatic = readFlag(settingsKey, L"AutoConnect");
    bool trayReady = false;
    bool background = false;
    std::vector<HWND> controls;
    HWND hovered{};
    bool floating = false;
    POINT destination{};
    int slide = 0;
    bool hiding = false;
    ULONGLONG motionStart = 0;
    float opacity = 0, initialOpacity = 0;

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
        const int sizes[] = {14, 15, 12, 22, 16, 10};
        for (int i = 0; i < Count; ++i) {
            if (fonts[i]) DeleteObject(fonts[i]);
            fonts[i] =
                CreateFontW(-px(sizes[i]), 0, 0, 0, i == Title ? FW_SEMIBOLD : FW_NORMAL, FALSE, FALSE, FALSE,
                            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                            DEFAULT_PITCH, i >= Icon ? L"Segoe MDL2 Assets" : L"Segoe UI");
        }
    }

    void place() const {
        const int offset = static_cast<int>(std::lround(slide * (1.0f - opacity)));
        SetWindowPos(window, HWND_TOPMOST, destination.x, destination.y + offset, px(width), px(height),
                     SWP_NOACTIVATE | SWP_NOOWNERZORDER);
    }

    void position() {
        RECT anchor{};
        NOTIFYICONIDENTIFIER icon{sizeof(icon)};
        icon.hWnd = window;
        icon.uID = tray.uID;
        const bool located = !floating && SUCCEEDED(Shell_NotifyIconGetRect(&icon, &anchor));
        if (!located) GetWindowRect(window, &anchor);
        MONITORINFO monitor{sizeof(monitor)};
        GetMonitorInfoW(MonitorFromRect(&anchor, MONITOR_DEFAULTTOPRIMARY), &monitor);
        const auto& work = monitor.rcWork;
        const int w = px(width), h = px(height);
        const bool top = located && anchor.bottom <= work.top;
        const int margin = floating ? 0 : px(12);
        const LONG x = floating ? anchor.left : (located ? anchor.right : work.right) - w;
        const LONG y = floating ? anchor.top : top ? work.top + margin : work.bottom - h - margin;
        destination.x = std::clamp(x, work.left + margin, std::max(work.left + margin, work.right - w - margin));
        destination.y = std::clamp(y, work.top + margin, std::max(work.top + margin, work.bottom - h - margin));
        slide = floating ? 0 : px(top ? -28 : 28);
        place();
    }

    void finishMotion() {
        KillTimer(window, motionTimer);
        motionStart = 0;
        opacity = hiding ? 0.0f : 1.0f;
        if (hiding)
            ShowWindow(window, SW_HIDE);
        else
            place();
        // Restore the normal DWM surface, including its shadow and rounded corners.
        SetWindowLongPtrW(window, GWL_EXSTYLE, GetWindowLongPtrW(window, GWL_EXSTYLE) & ~WS_EX_LAYERED);
    }

    void animate(bool hide) {
        hiding = hide;
        BOOL enabled = FALSE;
        SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &enabled, 0);
        if (!enabled || !SetTimer(window, motionTimer, 10, nullptr)) {
            finishMotion();
            return;
        }
        initialOpacity = opacity;
        motionStart = GetTickCount64();
        SetWindowLongPtrW(window, GWL_EXSTYLE, GetWindowLongPtrW(window, GWL_EXSTYLE) | WS_EX_LAYERED);
        SetLayeredWindowAttributes(window, 0, static_cast<BYTE>(opacity * 255), LWA_ALPHA);
    }

    void advanceMotion() {
        const float t = static_cast<float>(GetTickCount64() - motionStart) / (hiding ? 100.0f : 167.0f);
        if (t >= 1.0f) {
            finishMotion();
            return;
        }
        const float remaining = 1.0f - t;
        opacity = hiding ? initialOpacity * (1.0f - t * t)
                         : 1.0f - (1.0f - initialOpacity) * remaining * remaining * remaining;
        if (!floating) place();
        SetLayeredWindowAttributes(window, 0, static_cast<BYTE>(opacity * 255), LWA_ALPHA);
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
            const DWORD kind =
                button ? WS_TABSTOP | BS_OWNERDRAW
                       : SS_CENTERIMAGE | SS_ENDELLIPSIS | SS_NOPREFIX | (style == DeviceName ? SS_NOTIFY : 0);
            child = CreateWindowExW(0, button ? L"BUTTON" : L"STATIC", L"", WS_CHILD | kind, 0, 0, 0, 0, window,
                                    reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr),
                                    nullptr);
            if (button) SetWindowSubclass(child, buttonProc, 1, reinterpret_cast<DWORD_PTR>(this));
            if (style == IconButton || style == DeviceName) {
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
        SetWindowPos(child, nullptr, px(x), px(y), px(w), px(h), SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        controls.push_back(child);
    }

    void layout() {
        auto old = std::exchange(controls, {});
        const auto dc = GetDC(window);
        const auto previousFont = SelectObject(dc, fonts[Small]);
        SIZE outputSize{};
        GetTextExtentPoint32W(dc, audio.output.c_str(), static_cast<int>(audio.output.size()), &outputSize);
        SelectObject(dc, previousFont);
        ReleaseDC(window, dc);
        width = std::clamp(MulDiv(outputSize.cx, 96, dpi) + 176, 364, 454);
        control(Hide, L"Hide to tray", width - 46, 0, 46, 40, IconButton);
        if (options) {
            height = 202;
            control(Back, L"Back", 6, 4, 34, 32, IconButton);
            control(10, L"Settings", 46, 0, 180, 40, Plain, Title);
            control(Login, L"Start at sign-in", 8, 48, width - 16, 48, Switch);
            control(AutoConnect, L"Connect to last device on startup", 8, 98, width - 16, 48, Switch);
            control(Pair, L"Bluetooth settings", 10, 162, 120, 34, Link);
            control(Quit, L"Exit", width - 62, 162, 52, 34, Link);
        } else {
            const int count = static_cast<int>(audio.devices.size());
            page = std::clamp(page, 0, std::max(0, count - 1) / devicesPerPage);
            const int first = page * devicesPerPage;
            const int rows = std::min(devicesPerPage, count - first);
            height = 168 + std::max(0, rows - 1) * 64;
            control(11, appName, 18, 0, 184, 40, Plain, Title);
            control(More, L"Settings", width - 86, 4, 34, 32, IconButton);
            if (!count) {
                control(20, L"\uE8EA", 16, 57, 25, 36, Accent, Icon);
                control(21, audio.scanning ? L"Looking for devices…" : L"No audio sources", 51, 54, width - 172,
                        22, Plain);
                control(22, audio.error.empty() ? L"Pair a phone in Windows Settings" : audio.error, 51, 76,
                        width - 172, 19, Secondary, Small);
                control(Pair, L"Pair device", width - 116, 59, 98, 34, PrimaryButton);
            }
            bool activeVisible = false;
            for (int i = 0; i < rows; ++i) {
                const auto& source = audio.devices[first + i];
                const bool current = audio.active == source.id;
                const int y = 56 + 64 * i;
                const int label = 200 + i * 3;
                const wchar_t* detail = audio.failed == source.id ? audio.error.c_str() : L"Paired";
                const wchar_t* action = audio.active.empty() ? L"Connect" : L"Switch";
                if (current) {
                    activeVisible = true;
                    action = audio.connecting ? L"Cancel" : L"Disconnect";
                    detail = audio.connecting ? L"Connecting…" : L"Connected";
                    if (!audio.error.empty()) detail = audio.error.c_str();
                }
                control(label, L"\uE8EA", 16, y + 3, 25, 36, current || count == 1 ? Accent : Secondary, Icon);
                control(label + 1, source.name, 52, y, width - 180, 22, DeviceName);
                control(label + 2, detail, 52, y + 22, width - 180, 19, current ? Accent : Secondary, Small);
                control(Device + i, action, width - 116, y + 4, 98, 34,
                        audio.active.empty() && count == 1 ? PrimaryButton : NormalButton);
            }
            if (count > devicesPerPage) {
                height += 40;
                const auto range = std::to_wstring(first + 1) + L"–" + std::to_wstring(first + rows) + L" of " +
                                   std::to_wstring(count);
                control(14, range, 18, height - 86, 120, 32, Secondary, Small);
                if (first > 0) control(Previous, L"Previous", width - 148, height - 86, 76, 32, PageButton);
                if (first + rows < count) control(Next, L"Next", width - 70, height - 86, 62, 32, PageButton);
            }
            control(12, L"\uE767", 18, height - 39, 20, 32, Foot, Symbol);
            control(13, audio.output, 44, height - 39, width - 176, 32, Foot, Small);
            if (!audio.active.empty() && !activeVisible)
                control(ShowActive, L"Show active", width - 104, height - 40, 94, 34, Link);
            else if (activeVisible && !audio.connecting)
                control(Retry, L"Reconnect", width - 98, height - 40, 86, 34, Link);
            else if (count)
                control(Pair, L"Bluetooth settings", width - 128, height - 40, 116, 34, Link);
        }
        for (HWND child : old) {
            if (std::ranges::find(controls, child) != controls.end()) continue;
            const auto style = GetWindowLongPtrW(child, GWLP_USERDATA);
            if (style == IconButton || style == DeviceName) {
                TOOLINFOW info{sizeof(info)};
                info.hwnd = window;
                info.uFlags = TTF_IDISHWND;
                info.uId = reinterpret_cast<UINT_PTR>(child);
                SendMessageW(tips, TTM_DELTOOLW, 0, reinterpret_cast<LPARAM>(&info));
            }
            DestroyWindow(child);
        }
        if (IsWindowVisible(window)) position();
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
        if (item.CtlID == Hide && hot) {
            fill(dc, rect, pressed ? RGB(177, 19, 30) : RGB(196, 43, 28));
            SetTextColor(dc, RGB(255, 255, 255));
        } else if (style == PrimaryButton) {
            const int fade = pressed ? 24 : hot ? 12 : 0;
            const auto mix = [fade](int a, int b) { return (a * (100 - fade) + b * fade) / 100; };
            const auto ink = colors.blue;
            const auto bg = RGB(mix(GetRValue(ink), GetRValue(surface)), mix(GetGValue(ink), GetGValue(surface)),
                                mix(GetBValue(ink), GetBValue(surface)));
            rounded(dc, rect, px(5), bg, bg);
            SetTextColor(dc, colors.onBlue);
        } else if (style == NormalButton) {
            rounded(dc, rect, px(5), hot ? highlight : colors.button, colors.line);
        } else if (hot) {
            rounded(dc, rect, px(5), highlight, highlight);
        }
        wchar_t label[100]{};
        GetWindowTextW(item.hwndItem, label, 100);
        SelectObject(dc, fonts[link ? Small : Text]);
        UINT flags = DT_SINGLELINE | DT_VCENTER | DT_CENTER;
        if (style == Switch) {
            const bool on = item.CtlID == Login ? startup : automatic;
            const int x = rect.right - px(50), y = (rect.bottom - px(20)) / 2;
            rounded(dc, {x, y, x + px(40), y + px(20)}, px(10), on ? colors.blue : colors.base,
                    on ? colors.blue : colors.sub);
            const int radius = px(hot ? 7 : 6);
            const int cx = x + px(on ? 30 : 10), cy = rect.bottom / 2;
            const auto dot = on ? colors.onBlue : colors.sub;
            rounded(dc, {cx - radius, cy - radius, cx + radius, cy + radius}, radius, dot, dot);
            flags = DT_SINGLELINE | DT_VCENTER | DT_LEFT;
            rect.left = px(10);
        }
        if (style == IconButton) {
            SelectObject(dc, fonts[item.CtlID == Hide ? CloseGlyph : Symbol]);
            label[0] = item.CtlID == Hide ? L'\uE8BB' : item.CtlID == More ? L'\uE713' : L'\uE72B';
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
        const bool reveal = !IsWindowVisible(window) || hiding;
        options = false;
        layout();
        if (reveal) {
            position();
            animate(false);
            ShowWindow(window, SW_SHOW);
        }
        SetForegroundWindow(window);
        SendMessageW(window, WM_CHANGEUISTATE, MAKEWPARAM(UIS_SET, UISF_HIDEFOCUS), 0);
        SetFocus(window);
    }

    void menu() {
        HMENU popup = CreatePopupMenu();
        if (IsWindowVisible(window))
            AppendMenuW(popup, MF_STRING, Hide, L"Hide to tray");
        else
            AppendMenuW(popup, MF_STRING, Open, L"Show WinAudioSink");
        if (floating) AppendMenuW(popup, MF_STRING, Dock, L"Return to taskbar");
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
            const size_t i = page * devicesPerPage + id - Device;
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
                page = static_cast<int>(active - audio.devices.begin()) / devicesPerPage;
                layout();
            }
            return;
        }
        case Previous:
        case Next:
            page += id == Next ? 1 : -1;
            layout();
            return;
        case Open:
            show();
            return;
        case Hide:
            if (!hiding && IsWindowVisible(window)) animate(true);
            return;
        case Dock:
            floating = false;
            position();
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
        case AutoConnect: {
            DWORD enabled = !automatic;
            if (RegSetKeyValueW(HKEY_CURRENT_USER, settingsKey, L"AutoConnect", REG_DWORD, &enabled,
                                sizeof(enabled)) == ERROR_SUCCESS)
                automatic = !automatic;
            else
                MessageBoxW(window, L"Couldn't save the connection setting.", appName, MB_ICONWARNING);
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
            if (!options && audio.devices.size() > devicesPerPage) {
                wheelDelta += GET_WHEEL_DELTA_WPARAM(w);
                if (std::abs(wheelDelta) >= WHEEL_DELTA) {
                    command(wheelDelta < 0 ? Next : Previous);
                    wheelDelta %= WHEEL_DELTA;
                }
                return 0;
            }
            break;
        case WM_TIMER:
            if (w == motionTimer && motionStart) advanceMotion();
            return 0;
        case WM_NCHITTEST: {
            POINT point{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
            ScreenToClient(window, &point);
            if (point.y >= 0 && point.y < px(44)) {
                const auto child = ChildWindowFromPointEx(window, point, CWP_SKIPINVISIBLE);
                if (child == window || (child && GetWindowLongPtrW(child, GWLP_USERDATA) != IconButton))
                    return HTCAPTION;
            }
            break;
        }
        case WM_NCLBUTTONDBLCLK:
            if (w == HTCAPTION) command(Dock);
            return 0;
        case WM_ENTERSIZEMOVE:
            if (motionStart) finishMotion();
            return 0;
        case WM_MOVING:
            floating = true;
            return TRUE;
        case WM_EXITSIZEMOVE:
        case WM_DISPLAYCHANGE:
            position();
            return 0;
        case WM_COMMAND:
            if (LOWORD(w) == IDCANCEL)
                SendMessageW(window, WM_CLOSE, 0, 0);
            else if (HIWORD(w) == BN_CLICKED)
                command(LOWORD(w));
            return 0;
        case WM_CLOSE:
            command(Hide);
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
            SetTextColor(dc, style == Plain || style == DeviceName ? colors.ink
                             : style == Accent                     ? colors.blue
                                                                   : colors.sub);
            SetDCBrushColor(dc, style == Foot ? colors.footer : colors.base);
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
            r.top = px(height - 47);
            fill(dc, r, colors.line);
            r.top++;
            fill(dc, r, colors.footer);
            EndPaint(window, &paint);
            return 0;
        }
        case WM_DPICHANGED:
            dpi = HIWORD(w);
            if (floating) {
                const auto& bounds = *reinterpret_cast<const RECT*>(l);
                SetWindowPos(window, nullptr, bounds.left, bounds.top, bounds.right - bounds.left,
                             bounds.bottom - bounds.top, SWP_NOZORDER | SWP_NOACTIVATE);
            }
            setFonts();
            layout();
            return 0;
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
                command(IsWindowVisible(window) && !hiding ? Hide : Open);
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
        cls.style = CS_DROPSHADOW | CS_DBLCLKS;
        cls.lpfnWndProc = [](HWND hwnd, UINT msg, WPARAM w, LPARAM l) -> LRESULT {
            const auto self = reinterpret_cast<Panel*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
            if (!self) return DefWindowProcW(hwnd, msg, w, l);
            return self->handle(msg, w, l);
        };
        winrt::check_bool(RegisterClassW(&cls));
        window = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, windowClass, appName,
                                 WS_POPUP | WS_CLIPCHILDREN, 0, 0, 344, 164, nullptr, nullptr, instance, nullptr);
        winrt::check_pointer(window);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
        INITCOMMONCONTROLSEX common{sizeof(common), ICC_WIN95_CLASSES};
        InitCommonControlsEx(&common);
        tips = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX,
                               0, 0, 0, 0, window, nullptr, instance, nullptr);
        dpi = GetDpiForWindow(window);
        setFonts();
        theme();
        startup = RegGetValueW(HKEY_CURRENT_USER, runKey, runName, RRF_RT_REG_SZ, nullptr, nullptr, nullptr) ==
                  ERROR_SUCCESS;
        tray.hWnd = window;
        tray.uID = 1;
        tray.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP | NIF_SHOWTIP;
        tray.uCallbackMessage = trayMessage;
        updateTray(true);
        audio.changed = [this] {
            if (IsWindowVisible(window)) layout();
            updateTray();
        };
        audio.start(automatic);
        if (!background || !trayReady) show();
        MSG msg;
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
            if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) {
                command(Hide);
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
