#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX

#include <windows.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <windowsx.h>

#include <algorithm>
#include <string>
#include <vector>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "dwmapi.lib")

static const wchar_t *kWndClass = L"KDEExactShareToastWnd";
static const UINT_PTR kTimerAutoClose = 1;
static const int kTimeoutMs = 30000;

struct ToastArgs {
    std::wstring id;
    std::wstring title = L"KDE Connect";
    std::wstring message;
    std::wstring pipeName;
    std::vector<std::wstring> buttons;
    bool isClose = false;
    bool isInstall = false;
};

static ToastArgs g_args;
static int g_hoverBtn = -2; // -2 none, -1 close X, >=0 button index
static bool g_sentResponse = false;
static int g_dpi = 96;
static HFONT g_fontTitle = nullptr;
static HFONT g_fontBody = nullptr;
static HFONT g_fontBtn = nullptr;

static int S(int px) { return MulDiv(px, g_dpi, 96); }

static std::wstring to_lower_w(std::wstring s) {
    for (auto &c : s) {
        if (c >= L'A' && c <= L'Z') c = (wchar_t)(c - L'A' + L'a');
    }
    return s;
}

static void send_pipe_response(const std::wstring &action, const std::wstring &button = L"") {
    if (g_sentResponse) return;
    g_sentResponse = true;
    if (g_args.pipeName.empty() || g_args.id.empty()) return;

    std::wstring payload = L"action=" + action + L";notificationId=" + g_args.id + L";";
    if (!button.empty()) {
        payload += L"button=" + button + L";";
    }

    HANDLE hPipe = CreateFileW(
        g_args.pipeName.c_str(),
        GENERIC_WRITE,
        0,
        nullptr,
        OPEN_EXISTING,
        0,
        nullptr);
    if (hPipe != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(hPipe, payload.data(), (DWORD)(payload.size() * sizeof(wchar_t)), &written, nullptr);
        FlushFileBuffers(hPipe);
        CloseHandle(hPipe);
    }
}

static RECT get_close_rect(int w) {
    return {w - S(12) - S(22), S(10), w - S(12), S(10) + S(22)};
}

static std::vector<RECT> get_button_rects(int w, int h) {
    std::vector<RECT> rects;
    int n = (int)g_args.buttons.size();
    if (n <= 0) return rects;
    int pad = S(16);
    int gap = S(10);
    int btnH = S(34);
    int top = h - pad - btnH;
    int totalW = w - pad * 2 - gap * (n - 1);
    int btnW = std::max(S(60), totalW / n);
    int x = pad;
    for (int i = 0; i < n; ++i) {
        int right = (i == n - 1) ? (w - pad) : (x + btnW);
        rects.push_back({x, top, right, top + btnH});
        x = right + gap;
    }
    return rects;
}

static void draw_round_rect(HDC hdc, RECT r, int radius, COLORREF fill, COLORREF border) {
    HBRUSH br = CreateSolidBrush(fill);
    HPEN pen = CreatePen(PS_SOLID, 1, border);
    HGDIOBJ oldBr = SelectObject(hdc, br);
    HGDIOBJ oldPen = SelectObject(hdc, pen);
    RoundRect(hdc, r.left, r.top, r.right, r.bottom, radius, radius);
    SelectObject(hdc, oldBr);
    SelectObject(hdc, oldPen);
    DeleteObject(br);
    DeleteObject(pen);
}

static LRESULT CALLBACK ToastWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc;
        GetClientRect(hwnd, &rc);
        int w = rc.right - rc.left;
        int h = rc.bottom - rc.top;

        HDC mem = CreateCompatibleDC(hdc);
        HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
        HGDIOBJ oldBmp = SelectObject(mem, bmp);

        HBRUSH bg = CreateSolidBrush(RGB(28, 28, 34));
        FillRect(mem, &rc, bg);
        DeleteObject(bg);

        // Subtle border
        HPEN bpen = CreatePen(PS_SOLID, 1, RGB(64, 68, 82));
        HGDIOBJ oldPen = SelectObject(mem, bpen);
        HGDIOBJ oldBr = SelectObject(mem, GetStockObject(NULL_BRUSH));
        Rectangle(mem, 0, 0, w, h);
        SelectObject(mem, oldBr);
        SelectObject(mem, oldPen);
        DeleteObject(bpen);

        // Left accent bar
        RECT accent = {0, 0, S(4), h};
        HBRUSH abr = CreateSolidBrush(RGB(61, 174, 233));
        FillRect(mem, &accent, abr);
        DeleteObject(abr);

        SetBkMode(mem, TRANSPARENT);

        // Close button X
        RECT cr = get_close_rect(w);
        if (g_hoverBtn == -1) {
            draw_round_rect(mem, cr, S(6), RGB(62, 64, 74), RGB(80, 82, 94));
        }
        SetTextColor(mem, RGB(200, 204, 214));
        SelectObject(mem, g_fontBtn);
        DrawTextW(mem, L"\u00D7", -1, &cr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

        // Title
        RECT tr = {S(18), S(12), w - S(42), S(36)};
        SetTextColor(mem, RGB(242, 245, 250));
        SelectObject(mem, g_fontTitle);
        DrawTextW(mem, g_args.title.c_str(), -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

        // Message
        int msgBottom = g_args.buttons.empty() ? (h - S(14)) : (h - S(62));
        RECT mr = {S(18), S(38), w - S(18), msgBottom};
        SetTextColor(mem, RGB(196, 202, 214));
        SelectObject(mem, g_fontBody);
        DrawTextW(mem, g_args.message.c_str(), -1, &mr, DT_LEFT | DT_WORDBREAK | DT_END_ELLIPSIS);

        // Action buttons
        auto rects = get_button_rects(w, h);
        SelectObject(mem, g_fontBtn);
        for (int i = 0; i < (int)rects.size(); ++i) {
            bool hov = (g_hoverBtn == i);
            std::wstring lbl = to_lower_w(g_args.buttons[i]);
            bool isAccept = (lbl.find(L"accept") != std::wstring::npos || lbl.find(L"pair") != std::wstring::npos || lbl.find(L"allow") != std::wstring::npos || i == 0);
            bool isReject = (lbl.find(L"reject") != std::wstring::npos || lbl.find(L"deny") != std::wstring::npos || lbl.find(L"cancel") != std::wstring::npos);

            COLORREF fill, border, textCol;
            if (isReject) {
                fill = hov ? RGB(92, 42, 48) : RGB(64, 34, 38);
                border = hov ? RGB(170, 74, 84) : RGB(110, 54, 60);
                textCol = RGB(248, 214, 218);
            } else if (isAccept) {
                fill = hov ? RGB(42, 138, 92) : RGB(32, 114, 76);
                border = hov ? RGB(72, 186, 128) : RGB(52, 152, 102);
                textCol = RGB(245, 255, 248);
            } else {
                fill = hov ? RGB(66, 70, 84) : RGB(48, 50, 60);
                border = hov ? RGB(104, 110, 128) : RGB(74, 78, 92);
                textCol = RGB(236, 240, 246);
            }
            draw_round_rect(mem, rects[i], S(8), fill, border);
            SetTextColor(mem, textCol);
            DrawTextW(mem, g_args.buttons[i].c_str(), -1, &rects[i], DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }

        BitBlt(hdc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
        SelectObject(mem, oldBmp);
        DeleteObject(bmp);
        DeleteDC(mem);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_MOUSEMOVE: {
        POINT pt = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        RECT rc;
        GetClientRect(hwnd, &rc);
        int w = rc.right - rc.left;
        int h = rc.bottom - rc.top;
        int hit = -2;
        RECT cr = get_close_rect(w);
        if (PtInRect(&cr, pt)) {
            hit = -1;
        } else {
            auto rects = get_button_rects(w, h);
            for (int i = 0; i < (int)rects.size(); ++i) {
                if (PtInRect(&rects[i], pt)) {
                    hit = i;
                    break;
                }
            }
        }
        if (hit != g_hoverBtn) {
            g_hoverBtn = hit;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        TRACKMOUSEEVENT tme = {sizeof(tme), TME_LEAVE, hwnd, 0};
        TrackMouseEvent(&tme);
        return 0;
    }
    case WM_MOUSELEAVE:
        if (g_hoverBtn != -2) {
            g_hoverBtn = -2;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    case WM_SETCURSOR:
        if (LOWORD(lParam) == HTCLIENT && g_hoverBtn >= -1) {
            SetCursor(LoadCursorW(nullptr, IDC_HAND));
            return TRUE;
        }
        break;
    case WM_LBUTTONUP: {
        POINT pt = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        RECT rc;
        GetClientRect(hwnd, &rc);
        int w = rc.right - rc.left;
        int h = rc.bottom - rc.top;
        RECT cr = get_close_rect(w);
        if (PtInRect(&cr, pt)) {
            send_pipe_response(L"dismissed");
            DestroyWindow(hwnd);
            return 0;
        }
        auto rects = get_button_rects(w, h);
        for (int i = 0; i < (int)rects.size(); ++i) {
            if (PtInRect(&rects[i], pt)) {
                send_pipe_response(L"buttonClicked", g_args.buttons[i]);
                DestroyWindow(hwnd);
                return 0;
            }
        }
        if (g_args.buttons.empty()) {
            send_pipe_response(L"clicked");
            DestroyWindow(hwnd);
        }
        return 0;
    }
    case WM_KEYDOWN:
        if (wParam == VK_ESCAPE) {
            send_pipe_response(L"dismissed");
            DestroyWindow(hwnd);
            return 0;
        }
        break;
    case WM_TIMER:
        if (wParam == kTimerAutoClose) {
            send_pipe_response(L"timedout");
            DestroyWindow(hwnd);
            return 0;
        }
        break;
    case WM_CLOSE:
        send_pipe_response(L"dismissed");
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

static void parse_args() {
    int argc = 0;
    LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return;
    for (int i = 1; i < argc; ++i) {
        std::wstring a = to_lower_w(argv[i]);
        auto next = [&]() -> std::wstring {
            return (i + 1 < argc) ? std::wstring(argv[++i]) : L"";
        };
        if (a == L"-id") g_args.id = next();
        else if (a == L"-t") g_args.title = next();
        else if (a == L"-m") g_args.message = next();
        else if (a == L"-pipename") g_args.pipeName = next();
        else if (a == L"-b") {
            std::wstring btns = next();
            size_t pos = 0;
            while (pos <= btns.size()) {
                size_t sep = btns.find(L';', pos);
                std::wstring part = (sep == std::wstring::npos) ? btns.substr(pos) : btns.substr(pos, sep - pos);
                if (!part.empty()) g_args.buttons.push_back(part);
                if (sep == std::wstring::npos) break;
                pos = sep + 1;
            }
        } else if (a == L"-close") {
            g_args.isClose = true;
            g_args.id = next();
        } else if (a == L"-install" || a == L"--install") {
            g_args.isInstall = true;
        } else if (a == L"-p" || a == L"-appid" || a == L"-pid" || a == L"-d" || a == L"-s" || a == L"-application") {
            next();
        }
    }
    LocalFree(argv);
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, LPWSTR, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    parse_args();

    if (g_args.isInstall) return 0;

    std::wstring wndTitle = L"KDEToast_" + g_args.id;
    if (g_args.isClose) {
        HWND existing = FindWindowW(kWndClass, wndTitle.c_str());
        if (existing) PostMessageW(existing, WM_CLOSE, 0, 0);
        return 0;
    }

    if (g_args.message.empty() && g_args.buttons.empty() && g_args.pipeName.empty()) {
        return 0;
    }

    // Close any prior toast with same ID
    HWND prev = FindWindowW(kWndClass, wndTitle.c_str());
    if (prev) PostMessageW(prev, WM_CLOSE, 0, 0);

    HDC screen = GetDC(nullptr);
    g_dpi = GetDeviceCaps(screen, LOGPIXELSX);
    ReleaseDC(nullptr, screen);

    g_fontTitle = CreateFontW(-S(15), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    g_fontBody = CreateFontW(-S(13), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    g_fontBtn = CreateFontW(-S(13), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");

    WNDCLASSEXW wc = {sizeof(wc)};
    wc.lpfnWndProc = ToastWndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kWndClass;
    RegisterClassExW(&wc);

    int w = S(360);
    int h = g_args.buttons.empty() ? S(100) : S(142);

    RECT wa;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int x = wa.right - w - S(16);
    int y = wa.bottom - h - S(16);

    HWND hwnd = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        kWndClass,
        wndTitle.c_str(),
        WS_POPUP,
        x, y, w, h,
        nullptr, nullptr, hInst, nullptr);

    if (!hwnd) return 1;

    DWORD corner = 2; // DWMWCP_ROUND
    DwmSetWindowAttribute(hwnd, 33, &corner, sizeof(corner));

    ShowWindow(hwnd, SW_SHOWNOACTIVATE);
    UpdateWindow(hwnd);
    SetTimer(hwnd, kTimerAutoClose, kTimeoutMs, nullptr);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    DeleteObject(g_fontTitle);
    DeleteObject(g_fontBody);
    DeleteObject(g_fontBtn);
    return 0;
}
