#define UNICODE

#define _UNICODE

#define WIN32_LEAN_AND_MEAN

#include <windows.h>

#include <dwmapi.h>

#include <shellapi.h>

#include <shlobj.h>

#include <windowsx.h>

#include <algorithm>

#include <cstdio>

#include <cstring>

#include <cwctype>

#include <string>

#include <vector>

#pragma comment(lib, "user32.lib")

#pragma comment(lib, "gdi32.lib")

#pragma comment(lib, "shell32.lib")

#pragma comment(lib, "dwmapi.lib")

#pragma comment(lib, "advapi32.lib")

static std::wstring g_root_str, g_dbus_addr_str, g_dbus_exe_str, g_kde_daemon_str, g_kde_cli_str, g_cache_str, g_tmp_send_str;
static const wchar_t *kRoot = L".";
static const wchar_t *kDbusAddrFile = L"dbus.addr";
static const wchar_t *kDbusExe = L"dbus-daemon.exe";
static const wchar_t *kKdeDaemon = L"kdeconnectd.exe";
static const wchar_t *kKdeCli = L"kdeconnect-cli.exe";
static const wchar_t *kCacheFile = L"devices.cache";
static const wchar_t *kTmpSendDir = L"_tmp_send";

static void init_portable_paths() {
    wchar_t buf[MAX_PATH * 4] = {};
    DWORD len = GetModuleFileNameW(nullptr, buf, (DWORD)(sizeof(buf) / sizeof(buf[0])));
    std::wstring exe(buf, len);
    size_t slash = exe.find_last_of(L"\\/");
    g_root_str = (slash == std::wstring::npos) ? L"." : exe.substr(0, slash);
    g_dbus_addr_str = g_root_str + L"\\dbus.addr";
    g_dbus_exe_str = g_root_str + L"\\dbus-daemon.exe";
    g_kde_daemon_str = g_root_str + L"\\kdeconnectd.exe";
    g_kde_cli_str = g_root_str + L"\\kdeconnect-cli.exe";
    g_cache_str = g_root_str + L"\\devices.cache";
    g_tmp_send_str = g_root_str + L"\\_tmp_send";
    kRoot = g_root_str.c_str();
    kDbusAddrFile = g_dbus_addr_str.c_str();
    kDbusExe = g_dbus_exe_str.c_str();
    kKdeDaemon = g_kde_daemon_str.c_str();
    kKdeCli = g_kde_cli_str.c_str();
    kCacheFile = g_cache_str.c_str();
    kTmpSendDir = g_tmp_send_str.c_str();
}

static const UINT WM_DEVICES_READY = WM_APP + 1;

struct DeviceInfo {

    std::wstring id;

    std::wstring name;

};

static std::vector<DeviceInfo> g_devices;

static bool g_loading = false;

static int g_hover_idx = -1; // -2 = close button, -3 = scan again, >=0 = device card

static std::wstring g_selected_id;

static std::vector<std::wstring> g_paths;

static HWND g_hwnd = nullptr;

static HICON g_icon = nullptr;

static HFONT g_font_title = nullptr;

static HFONT g_font_item = nullptr;

static HFONT g_font_sub = nullptr;

static double g_dpi_scale = 1.0;

static int S(int px) {

    return (int)(px * g_dpi_scale + 0.5);

}

static std::wstring read_utf8_file(const wchar_t *path) {

    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);

    if (h == INVALID_HANDLE_VALUE) return L"";

    DWORD sz = GetFileSize(h, nullptr);

    if (sz == INVALID_FILE_SIZE || sz == 0 || sz > 1024 * 1024) {

        CloseHandle(h);

        return L"";

    }

    std::string buf(sz, '\0');

    DWORD got = 0;

    ReadFile(h, &buf[0], sz, &got, nullptr);

    CloseHandle(h);

    buf.resize(got);

    if (buf.size() >= 3 && (unsigned char)buf[0] == 0xEF && (unsigned char)buf[1] == 0xBB && (unsigned char)buf[2] == 0xBF) {

        buf.erase(0, 3);

    }

    int wlen = MultiByteToWideChar(CP_UTF8, 0, buf.data(), (int)buf.size(), nullptr, 0);

    std::wstring out(wlen, L'\0');

    MultiByteToWideChar(CP_UTF8, 0, buf.data(), (int)buf.size(), &out[0], wlen);

    return out;

}

static void write_utf8_file(const wchar_t *path, const std::wstring &ws) {

    int ulen = WideCharToMultiByte(CP_UTF8, 0, ws.data(), (int)ws.size(), nullptr, 0, nullptr, nullptr);

    std::string out(ulen, '\0');

    WideCharToMultiByte(CP_UTF8, 0, ws.data(), (int)ws.size(), &out[0], ulen, nullptr, nullptr);

    HANDLE h = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);

    if (h == INVALID_HANDLE_VALUE) return;

    DWORD written = 0;

    WriteFile(h, out.data(), (DWORD)out.size(), &written, nullptr);

    CloseHandle(h);

}

static std::wstring trim_ws(const std::wstring &s) {

    size_t a = 0, b = s.size();

    while (a < b && (s[a] == L' ' || s[a] == L'\t' || s[a] == L'\r' || s[a] == L'\n')) ++a;

    while (b > a && (s[b - 1] == L' ' || s[b - 1] == L'\t' || s[b - 1] == L'\r' || s[b - 1] == L'\n')) --b;

    return s.substr(a, b - a);

}

static std::vector<DeviceInfo> load_cache() {

    std::vector<DeviceInfo> list;

    std::wstring txt = read_utf8_file(kCacheFile);

    size_t pos = 0;

    while (pos < txt.size()) {

        size_t nl = txt.find(L'\n', pos);

        std::wstring line = trim_ws(nl == std::wstring::npos ? txt.substr(pos) : txt.substr(pos, nl - pos));

        size_t bar = line.find(L'|');

        if (bar != std::wstring::npos && bar > 0) {

            list.push_back({trim_ws(line.substr(0, bar)), trim_ws(line.substr(bar + 1))});

        }

        if (nl == std::wstring::npos) break;

        pos = nl + 1;

    }

    return list;

}

static void save_cache(const std::vector<DeviceInfo> &list) {

    std::wstring out;

    for (const auto &d : list) {

        out += d.id + L"|" + d.name + L"\r\n";

    }

    write_utf8_file(kCacheFile, out);

}

static void apply_kde_env() {

    std::wstring xdg = std::wstring(kRoot) + L"\\bin\\data";

    SetEnvironmentVariableW(L"XDG_DATA_DIRS", xdg.c_str());
    wchar_t curPath[32768] = {};
    GetEnvironmentVariableW(L"PATH", curPath, 32767);
    std::wstring newPath = std::wstring(kRoot) + L";" + curPath;
    SetEnvironmentVariableW(L"PATH", newPath.c_str());

    std::wstring addr = trim_ws(read_utf8_file(kDbusAddrFile));

    if (!addr.empty()) {

        SetEnvironmentVariableW(L"DBUS_SESSION_BUS_ADDRESS", addr.c_str());

    }

}

static std::wstring run_process_capture(const std::wstring &cmd, DWORD timeout_ms, DWORD *exit_code) {

    SECURITY_ATTRIBUTES sa {sizeof(sa), nullptr, TRUE};

    HANDLE hRead = nullptr, hWrite = nullptr;

    if (!CreatePipe(&hRead, &hWrite, &sa, 0)) {

        if (exit_code) *exit_code = (DWORD)-1;

        return L"";

    }

    SetHandleInformation(hRead, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si {sizeof(si)};

    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;

    si.wShowWindow = SW_HIDE;

    si.hStdOutput = hWrite;

    si.hStdError = hWrite;

    PROCESS_INFORMATION pi {};

    std::wstring mutable_cmd = cmd;

    BOOL ok = CreateProcessW(nullptr, &mutable_cmd[0], nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, kRoot, &si, &pi);

    CloseHandle(hWrite);

    if (!ok) {

        CloseHandle(hRead);

        if (exit_code) *exit_code = (DWORD)-1;

        return L"";

    }

    std::string raw;

    char buf[2048];

    DWORD got = 0;

    while (ReadFile(hRead, buf, sizeof(buf), &got, nullptr) && got > 0) {

        raw.append(buf, got);

    }

    CloseHandle(hRead);

    WaitForSingleObject(pi.hProcess, timeout_ms);

    DWORD ec = 0;

    GetExitCodeProcess(pi.hProcess, &ec);

    if (exit_code) *exit_code = ec;

    CloseHandle(pi.hThread);

    CloseHandle(pi.hProcess);

    int wlen = MultiByteToWideChar(CP_UTF8, 0, raw.data(), (int)raw.size(), nullptr, 0);

    std::wstring out(wlen, L'\0');

    MultiByteToWideChar(CP_UTF8, 0, raw.data(), (int)raw.size(), &out[0], wlen);

    return out;

}

static void sync_tailscale() {

    DWORD ec = 0;

    std::wstring json = run_process_capture(L"tailscale status --json", 3500, &ec);

    if (ec != 0 || json.empty()) return;

    std::vector<std::wstring> ips;

    size_t pos = 0;

    while ((pos = json.find(L"\"100.", pos)) != std::wstring::npos) {

        size_t endq = json.find(L'"', pos + 1);

        if (endq == std::wstring::npos) break;

        std::wstring ip = json.substr(pos + 1, endq - pos - 1);

        // Quick IPv4 check (3 dots)

        int dots = 0;

        bool valid = true;

        for (wchar_t c : ip) {

            if (c == L'.') ++dots;

            else if (c < L'0' || c > L'9') { valid = false; break; }

        }

        if (valid && dots == 3 && std::find(ips.begin(), ips.end(), ip) == ips.end()) {

            ips.push_back(ip);

        }

        pos = endq + 1;

    }

    if (ips.empty()) return;

    wchar_t local_app[MAX_PATH] = {};

    SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, local_app);

    std::wstring cfg_path = std::wstring(local_app) + L"\\kdeconnect\\config";

    std::wstring cfg = read_utf8_file(cfg_path.c_str());

    if (cfg.empty()) cfg = L"[General]\r\n";

    std::wstring val = L"customDevices=";

    for (size_t i = 0; i < ips.size(); ++i) {

        if (i > 0) val += L",";

        val += ips[i];

    }

    std::wstring new_cfg;

    bool found = false;

    size_t p = 0;

    while (p < cfg.size()) {

        size_t nl = cfg.find(L'\n', p);

        std::wstring line = trim_ws(nl == std::wstring::npos ? cfg.substr(p) : cfg.substr(p, nl - p));

        if (!line.empty()) {

            if (line.rfind(L"customDevices=", 0) == 0) {

                new_cfg += val + L"\r\n";

                found = true;

            } else {

                new_cfg += line + L"\r\n";

            }

        }

        if (nl == std::wstring::npos) break;

        p = nl + 1;

    }

    if (!found) new_cfg += val + L"\r\n";

    if (new_cfg != cfg) write_utf8_file(cfg_path.c_str(), new_cfg);

}

static std::vector<DeviceInfo> query_online_devices(bool force_refresh) {

    apply_kde_env();

    if (force_refresh) {

        DWORD ec = 0;

        run_process_capture(L"\"" + std::wstring(kKdeCli) + L"\" --refresh", 3000, &ec);

        Sleep(450);

    }

    DWORD ec = 0;

    std::wstring out = run_process_capture(L"\"" + std::wstring(kKdeCli) + L"\" --list-available", 4000, &ec);

    std::vector<DeviceInfo> list;

    size_t pos = 0;

    while (pos < out.size()) {

        size_t nl = out.find(L'\n', pos);

        std::wstring line = trim_ws(nl == std::wstring::npos ? out.substr(pos) : out.substr(pos, nl - pos));

        if (line.rfind(L"- ", 0) == 0 && line.find(L"paired") != std::wstring::npos && line.find(L"reachable") != std::wstring::npos) {

            size_t colon = line.rfind(L':');

            size_t paren = line.rfind(L'(');

            if (colon != std::wstring::npos && paren != std::wstring::npos && paren > colon) {

                std::wstring name = trim_ws(line.substr(2, colon - 2));

                std::wstring id = trim_ws(line.substr(colon + 1, paren - colon - 1));

                if (!name.empty() && !id.empty()) {

                    list.push_back({id, name});

                }

            }

        }

        if (nl == std::wstring::npos) break;

        pos = nl + 1;

    }

    save_cache(list);

    return list;

}

static DWORD WINAPI refresh_thread_proc(LPVOID param) {

    bool force = (param != nullptr);

    sync_tailscale();

    auto *fresh = new std::vector<DeviceInfo>(query_online_devices(force));

    if (g_hwnd && IsWindow(g_hwnd)) {

        PostMessageW(g_hwnd, WM_DEVICES_READY, 0, (LPARAM)fresh);

    } else {

        delete fresh;

    }

    return 0;

}

static void send_files(const std::wstring &device_id, const std::vector<std::wstring> &paths) {

    apply_kde_env();

    std::vector<std::wstring> tmp_zips;

    for (const auto &raw : paths) {

        DWORD attr = GetFileAttributesW(raw.c_str());

        if (attr == INVALID_FILE_ATTRIBUTES) continue;

        std::wstring target = raw;

        if (attr & FILE_ATTRIBUTE_DIRECTORY) {

            CreateDirectoryW(kTmpSendDir, nullptr);

            size_t slash = raw.find_last_of(L"\\/");

            std::wstring name = (slash == std::wstring::npos) ? raw : raw.substr(slash + 1);

            std::wstring zpath = std::wstring(kTmpSendDir) + L"\\" + name + L".zip";

            DeleteFileW(zpath.c_str());

            DWORD zec = 0;

            std::wstring zcmd = L"tar.exe -a -c -f \"" + zpath + L"\" -C \"" + raw.substr(0, slash) + L"\" \"" + name + L"\"";

            run_process_capture(zcmd, 60000, &zec);

            if (GetFileAttributesW(zpath.c_str()) != INVALID_FILE_ATTRIBUTES) {

                target = zpath;

                tmp_zips.push_back(zpath);

            }

        } else {

            // Qt treats Windows .lnk files as symlinks and fails or dereferences them;

            // send raw .lnk bytes with a .kdekeep suffix that our patched Android receiver strips back to .lnk.

            if (raw.size() >= 4) {

                std::wstring ext = raw.substr(raw.size() - 4);

                std::transform(ext.begin(), ext.end(), ext.begin(), ::towlower);

                if (ext == L".lnk") {

                    CreateDirectoryW(kTmpSendDir, nullptr);

                    size_t slash = raw.find_last_of(L"\\/");

                    std::wstring name = (slash == std::wstring::npos) ? raw : raw.substr(slash + 1);

                    std::wstring kpath = std::wstring(kTmpSendDir) + L"\\" + name + L".kdekeep";

                    if (CopyFileW(raw.c_str(), kpath.c_str(), FALSE)) {

                        target = kpath;

                        tmp_zips.push_back(kpath);

                    }

                }

            }

        }

        DWORD ec = 0;

        std::wstring cmd = L"\"" + std::wstring(kKdeCli) + L"\" -d " + device_id + L" --share \"" + target + L"\"";

        run_process_capture(cmd, 15000, &ec);

    }

    if (!tmp_zips.empty()) {

        Sleep(3000);

        for (const auto &zp : tmp_zips) DeleteFileW(zp.c_str());

    }

}

static int calc_window_width() {

    return S(310);

}

static int calc_window_height() {

    int rows = (int)g_devices.size();

    int body_h = (rows > 0) ? (rows * S(46)) : (g_loading ? S(34) : S(76));

    return S(16) + S(32) + S(8) + body_h + S(12);

}

static RECT get_close_rect(int w) {

    return {w - S(16) - S(24), S(14), w - S(16), S(14) + S(24)};

}

static RECT get_card_rect(int idx, int w) {

    int top = S(16) + S(32) + S(8) + idx * S(46);

    return {S(16), top, w - S(16), top + S(40)};

}

static RECT get_rescan_rect(int w) {

    int top = S(16) + S(32) + S(8) + S(30);

    return {S(16), top, w - S(16), top + S(36)};

}

static void resize_and_center(HWND hwnd) {

    int w = calc_window_width();

    int h = calc_window_height();

    int sw = GetSystemMetrics(SM_CXSCREEN);

    int sh = GetSystemMetrics(SM_CYSCREEN);

    SetWindowPos(hwnd, HWND_TOPMOST, (sw - w) / 2, (sh - h) / 2, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);

    InvalidateRect(hwnd, nullptr, FALSE);

}

static void draw_round_rect(HDC hdc, RECT r, int radius, COLORREF fill, COLORREF border, bool has_border) {

    HBRUSH br = CreateSolidBrush(fill);

    HPEN pen = has_border ? CreatePen(PS_SOLID, 1, border) : (HPEN)GetStockObject(NULL_PEN);

    HGDIOBJ old_br = SelectObject(hdc, br);

    HGDIOBJ old_pen = SelectObject(hdc, pen);

    RoundRect(hdc, r.left, r.top, r.right, r.bottom, radius, radius);

    SelectObject(hdc, old_br);

    SelectObject(hdc, old_pen);

    DeleteObject(br);

    if (has_border) DeleteObject(pen);

}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {

    switch (msg) {

        case WM_PAINT: {

            PAINTSTRUCT ps;

            HDC hdc = BeginPaint(hwnd, &ps);

            RECT cr;

            GetClientRect(hwnd, &cr);

            int w = cr.right, h = cr.bottom;

            HDC mem = CreateCompatibleDC(hdc);

            HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);

            HGDIOBJ old_bmp = SelectObject(mem, bmp);

            // Background

            HBRUSH bg_br = CreateSolidBrush(RGB(28, 28, 30));

            FillRect(mem, &cr, bg_br);

            DeleteObject(bg_br);

            // Subtle outer border

            HPEN bpen = CreatePen(PS_SOLID, 1, RGB(68, 68, 72));

            HGDIOBJ old_pen = SelectObject(mem, bpen);

            HGDIOBJ old_br = SelectObject(mem, GetStockObject(NULL_BRUSH));

            Rectangle(mem, 0, 0, w, h);

            SelectObject(mem, old_pen);

            SelectObject(mem, old_br);

            DeleteObject(bpen);

            SetBkMode(mem, TRANSPARENT);

            // Icon + Header title

            if (g_icon) {

                DrawIconEx(mem, S(16), S(16), g_icon, S(20), S(20), 0, nullptr, DI_NORMAL);

            }

            std::wstring hdr_txt = L"KDE Connect  \x00B7  " + std::to_wstring(g_paths.size()) + (g_paths.size() == 1 ? L" item" : L" items");

            SelectObject(mem, g_font_title);

            SetTextColor(mem, RGB(242, 242, 247));

            RECT tr = {S(44), S(15), w - S(44), S(39)};

            DrawTextW(mem, hdr_txt.c_str(), -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

            // Close button

            RECT xrc = get_close_rect(w);

            SelectObject(mem, g_font_sub);

            SetTextColor(mem, g_hover_idx == -2 ? RGB(242, 242, 247) : RGB(142, 142, 147));

            DrawTextW(mem, L"\x2715", -1, &xrc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

            // Body

            if (!g_devices.empty()) {

                for (int i = 0; i < (int)g_devices.size(); ++i) {

                    RECT rc = get_card_rect(i, w);

                    COLORREF cfill = (g_hover_idx == i) ? RGB(58, 58, 60) : RGB(44, 44, 46);

                    draw_round_rect(mem, rc, S(10), cfill, 0, false);

                    // Green online dot

                    int dot_sz = S(8);

                    int dx = rc.left + S(12);

                    int dy = (rc.top + rc.bottom - dot_sz) / 2;

                    HBRUSH gbr = CreateSolidBrush(RGB(48, 209, 88));

                    HPEN gpen = CreatePen(PS_SOLID, 1, RGB(48, 209, 88));

                    SelectObject(mem, gbr);

                    SelectObject(mem, gpen);

                    Ellipse(mem, dx, dy, dx + dot_sz, dy + dot_sz);

                    DeleteObject(gbr);

                    DeleteObject(gpen);

                    SelectObject(mem, g_font_item);

                    SetTextColor(mem, RGB(242, 242, 247));

                    RECT nrc = {dx + dot_sz + S(10), rc.top, rc.right - S(10), rc.bottom};

                    DrawTextW(mem, g_devices[i].name.c_str(), -1, &nrc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

                }

            } else if (g_loading) {

                SelectObject(mem, g_font_sub);

                SetTextColor(mem, RGB(142, 142, 147));

                RECT lrc = {S(18), S(54), w - S(18), S(82)};

                DrawTextW(mem, L"Scanning devices...", -1, &lrc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

            } else {

                SelectObject(mem, g_font_sub);

                SetTextColor(mem, RGB(142, 142, 147));

                RECT erc = {S(18), S(52), w - S(18), S(78)};

                DrawTextW(mem, L"No online paired devices found.", -1, &erc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

                RECT rrc = get_rescan_rect(w);

                COLORREF rfill = (g_hover_idx == -3) ? RGB(58, 58, 60) : RGB(44, 44, 46);

                draw_round_rect(mem, rrc, S(10), rfill, 0, false);

                SelectObject(mem, g_font_title);

                SetTextColor(mem, RGB(77, 166, 255));

                DrawTextW(mem, L"\x21BB  Scan again", -1, &rrc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

            }

            BitBlt(hdc, 0, 0, w, h, mem, 0, 0, SRCCOPY);

            SelectObject(mem, old_bmp);

            DeleteObject(bmp);

            DeleteDC(mem);

            EndPaint(hwnd, &ps);

            return 0;

        }

        case WM_MOUSEMOVE: {

            TRACKMOUSEEVENT tme {sizeof(tme), TME_LEAVE, hwnd, 0};

            TrackMouseEvent(&tme);

            POINT pt {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};

            RECT cr;

            GetClientRect(hwnd, &cr);

            int w = cr.right;

            int nh = -1;

            RECT xrc = get_close_rect(w);

            if (PtInRect(&xrc, pt)) nh = -2;

            else if (!g_devices.empty()) {

                for (int i = 0; i < (int)g_devices.size(); ++i) {

                    RECT rc = get_card_rect(i, w);

                    if (PtInRect(&rc, pt)) { nh = i; break; }

                }

            } else if (!g_loading) {

                RECT rrc = get_rescan_rect(w);

                if (PtInRect(&rrc, pt)) nh = -3;

            }

            if (nh != g_hover_idx) {

                g_hover_idx = nh;

                SetCursor(LoadCursorW(nullptr, nh != -1 ? IDC_HAND : IDC_ARROW));

                InvalidateRect(hwnd, nullptr, FALSE);

            }

            return 0;

        }

        case WM_MOUSELEAVE:

            if (g_hover_idx != -1) {

                g_hover_idx = -1;

                InvalidateRect(hwnd, nullptr, FALSE);

            }

            return 0;

        case WM_LBUTTONDOWN: {

            POINT pt {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};

            RECT cr;

            GetClientRect(hwnd, &cr);

            int w = cr.right;

            RECT xrc = get_close_rect(w);

            if (PtInRect(&xrc, pt)) {

                DestroyWindow(hwnd);

                return 0;

            }

            if (!g_devices.empty()) {

                for (int i = 0; i < (int)g_devices.size(); ++i) {

                    RECT rc = get_card_rect(i, w);

                    if (PtInRect(&rc, pt)) {

                        g_selected_id = g_devices[i].id;

                        DestroyWindow(hwnd);

                        return 0;

                    }

                }

            } else if (!g_loading) {

                RECT rrc = get_rescan_rect(w);

                if (PtInRect(&rrc, pt)) {

                    g_loading = true;

                    InvalidateRect(hwnd, nullptr, FALSE);

                    CreateThread(nullptr, 0, refresh_thread_proc, (LPVOID)1, 0, nullptr);

                    return 0;

                }

            }

            return 0;

        }

        case WM_DEVICES_READY: {

            auto *fresh = reinterpret_cast<std::vector<DeviceInfo> *>(lp);

            g_devices = *fresh;

            delete fresh;

            g_loading = false;

            resize_and_center(hwnd);

            return 0;

        }

        case WM_KEYDOWN:

            if (wp == VK_ESCAPE) DestroyWindow(hwnd);

            return 0;

        case WM_ACTIVATE:

            if (LOWORD(wp) == WA_INACTIVE && g_selected_id.empty()) {

                DestroyWindow(hwnd);

            }

            return 0;

        case WM_DESTROY:

            PostQuitMessage(0);

            return 0;

    }

    return DefWindowProcW(hwnd, msg, wp, lp);

}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int) {

    SetProcessDPIAware();
    init_portable_paths();

    int argc = 0;

    LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);

    if (!argv || argc < 2) return 0;

    for (int i = 1; i < argc; ++i) g_paths.emplace_back(argv[i]);

    LocalFree(argv);

    HDC sdc = GetDC(nullptr);

    g_dpi_scale = GetDeviceCaps(sdc, LOGPIXELSX) / 96.0;

    ReleaseDC(nullptr, sdc);

    g_devices = load_cache();

    g_loading = g_devices.empty();

    g_icon = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, S(24), S(24), LR_DEFAULTCOLOR);

    g_font_title = CreateFontW(-S(14), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");

    g_font_item = CreateFontW(-S(14), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");

    g_font_sub = CreateFontW(-S(13), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");

    WNDCLASSW wc {};

    wc.lpfnWndProc = WndProc;

    wc.hInstance = hInst;

    wc.lpszClassName = L"KDEConnectSendPicker";

    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);

    RegisterClassW(&wc);

    int w = calc_window_width();

    int h = calc_window_height();

    int sw = GetSystemMetrics(SM_CXSCREEN);

    int sh = GetSystemMetrics(SM_CYSCREEN);

    g_hwnd = CreateWindowExW(

        WS_EX_TOPMOST | WS_EX_TOOLWINDOW,

        wc.lpszClassName, L"KDE Connect",

        WS_POPUP,

        (sw - w) / 2, (sh - h) / 2, w, h,

        nullptr, nullptr, hInst, nullptr

    );

    // Windows 11 rounded corners + dark mode

    int round_pref = 2;

    DwmSetWindowAttribute(g_hwnd, 33, &round_pref, sizeof(round_pref));

    int dark = 1;

    DwmSetWindowAttribute(g_hwnd, 20, &dark, sizeof(dark));

    ShowWindow(g_hwnd, SW_SHOW);

    SetForegroundWindow(g_hwnd);

    UpdateWindow(g_hwnd);

    // Background refresh of Tailscale IPs + online devices

    CreateThread(nullptr, 0, refresh_thread_proc, nullptr, 0, nullptr);

    MSG msg;

    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {

        TranslateMessage(&msg);

        DispatchMessageW(&msg);

    }

    if (!g_selected_id.empty()) {

        send_files(g_selected_id, g_paths);

    }

    return 0;

}

