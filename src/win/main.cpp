// Mophoenix for Windows: puts the interface into a window, with Direct2D.
#include <windows.h>
#include <windowsx.h>

#include <commdlg.h>
#include <d2d1.h>
#include <dwmapi.h>
#include <mmsystem.h>
#include <shellapi.h>
#include <shlobj.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <cmath>

#include "audio_out.h"
#include "controls.h"
#include "frontend.h"
#include "version.h"

using namespace mpx;
using Microsoft::WRL::ComPtr;

namespace {

constexpr UINT WM_GAME_CHANGED = WM_APP + 1;
constexpr UINT_PTR kTimer = 1;

std::wstring wide(const std::string& s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring w(size_t(n), 0);
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n);
    return w;
}

std::string utf8(const std::wstring& w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(size_t(n), 0);
    WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

std::string environment(const wchar_t* name) {
    wchar_t b[MAX_PATH] = {};
    DWORD n = GetEnvironmentVariableW(name, b, MAX_PATH);
    return n && n < MAX_PATH ? utf8(b) : "";
}

std::string dataFolder() {
    std::string custom = environment(L"MOPHOENIX_HOME");
    if (!custom.empty()) return custom;
    wchar_t exe[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::string dir = utf8(exe);
    dir.resize(dir.find_last_of('\\'));
    if (fileExists(dir + "\\portable.txt")) return dir + "\\data";
    PWSTR p = nullptr;
    std::string out = dir;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &p))) out = utf8(p) + "\\Mophoenix";
    CoTaskMemFree(p);
    return out;
}

std::wstring windowsPath(const std::string& path) {
    std::wstring w = wide(path);
    std::replace(w.begin(), w.end(), L'/', L'\\');
    return w;
}

Nav navOf(int vk) {
    switch (vk) {
    case VK_UP: return Nav::Up;
    case VK_DOWN: return Nav::Down;
    case VK_LEFT: return Nav::Left;
    case VK_RIGHT: return Nav::Right;
    case VK_RETURN: return Nav::Enter;
    case VK_ESCAPE: return Nav::Esc;
    case VK_DELETE: return Nav::Delete;
    case VK_INSERT: return Nav::Insert;
    case VK_HOME: return Nav::Home;
    case VK_END: return Nav::End;
    case VK_PRIOR: return Nav::PageUp;
    case VK_NEXT: return Nav::PageDown;
    case VK_F2: return Nav::F2;
    case VK_F3: case VK_APPS: return Nav::F3;
    case VK_F5: return Nav::F5;
    case VK_F8: return Nav::F8;
    case VK_F11: return Nav::F11;
    case VK_F12: return Nav::F12;
    case VK_LWIN: case VK_RWIN: return Nav::Reserved;
    case VK_TAB: return Nav::Tab;
    case VK_PAUSE: return Nav::Pause;
    case 'P': return Nav::P;
    default: break;
    }
    if (vk >= VK_F1 && vk <= VK_F24) return Nav::Reserved;
    if (vk >= '0' && vk <= '9') return Nav(int(Nav::Digit0) + vk - '0');
    if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) return Nav(int(Nav::Digit0) + vk - VK_NUMPAD0);
    return Nav::None;
}

// Characters that the interface's own font lacks, such as Chinese ones, in a
// system font without smoothing.
bool systemGlyph(u32 cp, int size, Glyph& g) {
    if (cp < 32 || cp > 0x10FFFF) return false;
    wchar_t s[3] = {wchar_t(cp)};
    int n = 1;
    if (cp > 0xFFFF) s[0] = wchar_t(0xD7C0 + (cp >> 10)), s[1] = wchar_t(0xDC00 + (cp & 0x3FF)), n = 2;
    BITMAPINFO info = {{sizeof(BITMAPINFOHEADER), 32, -size, 1, 32, BI_RGB}};
    void* bits = nullptr;
    const HDC dc = CreateCompatibleDC(nullptr);
    const HBITMAP bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    const HFONT font = CreateFontW(-(size - 1), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, NONANTIALIASED_QUALITY, 0, L"Segoe UI");
    SIZE extent = {};
    bool ok = false;
    if (dc && bitmap && font) {
        const HGDIOBJ oldBitmap = SelectObject(dc, bitmap), oldFont = SelectObject(dc, font);
        GetTextExtentPoint32W(dc, s, n, &extent);
        SetBkColor(dc, 0);
        SetTextColor(dc, 0xFFFFFF);
        ok = TextOutW(dc, 0, (size - extent.cy) / 2, s, n) && extent.cx > 0;
        GdiFlush();
        g.width = std::min(32, int(extent.cx)), g.height = size, g.advance = g.width + 1;
        for (int y = 0; y < size; y++)
            for (int x = 0; x < g.width; x++) g.bits.push_back((static_cast<const u32*>(bits)[y * 32 + x] & 0xFFFFFF) != 0);
        SelectObject(dc, oldBitmap);
        SelectObject(dc, oldFont);
    }
    DeleteObject(font);
    DeleteObject(bitmap);
    DeleteDC(dc);
    return ok;
}

class App final : public Host {
public:
    int run(HINSTANCE instance, int show, const std::wstring& file);

    void gameChanged() override {
        if (!pending_.exchange(true)) PostMessageW(window_, WM_GAME_CHANGED, 0, 0);
    }
    void vibrate(int ms) override { rumbleUntil_ = ms > 0 ? GetTickCount64() + ULONGLONG(std::min(ms, 3000)) : 0; }
    void refresh() override { if (window_) InvalidateRect(window_, nullptr, FALSE); }
    void setTitle(const std::string& title) override { SetWindowTextW(window_, title.empty() ? L"Mophoenix" : (wide(title) + L" \u2013 Mophoenix").c_str()); }
    void connect(Session* session) override;
    std::string keyName(int code) override { return utf8(mpx::keyName(code)); }
    bool browse() override;
    void openFolder(const std::string& path) override { ShellExecuteW(window_, L"open", windowsPath(path).c_str(), nullptr, nullptr, SW_SHOWNORMAL); }
    void showFile(const std::string& path) override {
        ShellExecuteW(window_, L"open", L"explorer.exe", (L"/select,\"" + windowsPath(path) + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
    }
    void openPage(const std::string& url) override { ShellExecuteW(window_, L"open", wide(url).c_str(), nullptr, nullptr, SW_SHOWNORMAL); }
    void copy(const std::string& s) override {
        const std::wstring w = wide(s);
        if (!OpenClipboard(window_)) return;
        EmptyClipboard();
        if (HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, (w.size() + 1) * sizeof(wchar_t))) {
            if (void* p = GlobalLock(h)) {
                memcpy(p, w.c_str(), (w.size() + 1) * sizeof(wchar_t));
                GlobalUnlock(h);
                if (SetClipboardData(CF_UNICODETEXT, h)) h = nullptr; // belongs to the system now
            }
            if (h) GlobalFree(h);
        }
        CloseClipboard();
    }
    std::string copied() override {
        std::wstring w;
        if (!OpenClipboard(window_)) return "";
        if (HANDLE h = GetClipboardData(CF_UNICODETEXT))
            if (const auto* p = static_cast<const wchar_t*>(GlobalLock(h))) {
                w.assign(p, wcsnlen(p, std::min<size_t>(GlobalSize(h) / sizeof(wchar_t), 20000)));
                GlobalUnlock(h);
            }
        CloseClipboard();
        return utf8(w);
    }
    bool fullscreen() const override { return fullscreen_; }
    void setFullscreen(bool on) override;
    void quit() override {} // Esc would close the program too easily
    bool hasSystemMusic() const override { return true; }
    void musicChanged() override;
    bool battery(int& percent, bool& charging) override;

private:
    static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
        App* app = reinterpret_cast<App*>(GetWindowLongPtrW(w, GWLP_USERDATA));
        if (m == WM_NCCREATE) {
            app = static_cast<App*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
            app->window_ = w;
            SetWindowLongPtrW(w, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
        }
        return app ? app->handle(m, wp, lp) : DefWindowProcW(w, m, wp, lp);
    }
    LRESULT handle(UINT m, WPARAM wp, LPARAM lp);
    void paint();
    void colourTitle();
    void tick();
    void dropped(HDROP drop);
    float dpi() const { return float(GetDpiForWindow(window_)) / 96; }
    int zoom() const; // screen pixels per pixel of the interface
    ComPtr<ID2D1Bitmap> bitmap(const Color* pixels, int w, int h, D2D1_ALPHA_MODE alpha);

    HWND window_ = nullptr;
    ComPtr<ID2D1Factory> d2d_;
    ComPtr<ID2D1HwndRenderTarget> rt_;
    ComPtr<ID2D1SolidColorBrush> brush_;
    AudioOut audio_;
    HMIDIOUT midi_ = nullptr;
    Session* session_ = nullptr;
    const Theme* title_ = nullptr; // the colours of the title bar now
    std::atomic<bool> pending_{false};
    std::atomic<ULONGLONG> rumbleUntil_{0};
    bool rumbling_ = false, fullscreen_ = false;
    WINDOWPLACEMENT placement_ = {sizeof(WINDOWPLACEMENT)};
    std::unique_ptr<Frontend> ui_;
};

int App::zoom() const {
    RECT r;
    GetClientRect(window_, &r);
    const int normal = std::max(1, int(std::lround(dpi() * 2)));
    return std::max(normal, int(std::min(r.right / 480, r.bottom / 340))); // bigger in big windows
}

ComPtr<ID2D1Bitmap> App::bitmap(const Color* pixels, int w, int h, D2D1_ALPHA_MODE alpha) {
    ComPtr<ID2D1Bitmap> b;
    rt_->CreateBitmap(D2D1::SizeU(UINT32(w), UINT32(h)), pixels, UINT32(w) * 4,
                      D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, alpha)), &b);
    return b;
}

void App::paint() {
    PAINTSTRUCT ps;
    BeginPaint(window_, &ps);
    RECT r;
    GetClientRect(window_, &r);
    // One unit is one pixel of the screen.
    if (!rt_ && SUCCEEDED(d2d_->CreateHwndRenderTarget(D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT, D2D1::PixelFormat(), 96, 96),
                                                       D2D1::HwndRenderTargetProperties(window_, D2D1::SizeU(UINT32(r.right), UINT32(r.bottom))), &rt_)))
        rt_->CreateSolidColorBrush(D2D1::ColorF(0), &brush_);
    if (rt_ && ui_ && r.right > 0 && r.bottom > 0) {
        const int k = zoom();
        const Frontend::Frame& f = ui_->draw((int(r.right) + k - 1) / k, (int(r.bottom) + k - 1) / k);
        rt_->BeginDraw();
        rt_->Clear(D2D1::ColorF(ui_->theme().back & 0xFFFFFF));
        if (f.hasGame) {
            const D2D1_RECT_F area = {float(f.area.x * k), float(f.area.y * k), std::min(float(r.right), float((f.area.x + f.area.w) * k)),
                                      std::min(float(r.bottom), float((f.area.y + f.area.h) * k))};
            brush_->SetColor(D2D1::ColorF(f.surround & 0xFFFFFF));
            rt_->FillRectangle(area, brush_.Get());
            const float aw = area.right - area.left, ah = area.bottom - area.top;
            float s = std::min(aw / float(f.game.width), ah / float(f.game.height));
            if (f.scaling == 0 && s >= 1) s = std::floor(s);
            const float w = std::round(float(f.game.width) * s), h = std::round(float(f.game.height) * s);
            const float x = std::floor(area.left + (aw - w) / 2), y = std::floor(area.top + (ah - h) / 2);
            ui_->placeGame(double(x) / k, double(y) / k, double(w) / k, double(h) / k);
            if (ComPtr<ID2D1Bitmap> b = bitmap(f.game.pixels.data(), f.game.width, f.game.height, D2D1_ALPHA_MODE_IGNORE))
                rt_->DrawBitmap(b.Get(), D2D1_RECT_F{x, y, x + w, y + h}, 1, f.scaling == 2 ? D2D1_BITMAP_INTERPOLATION_MODE_LINEAR : D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
        }
        const Screen& c = *f.canvas;
        if (ComPtr<ID2D1Bitmap> b = bitmap(c.pixels.data(), c.width, c.height, D2D1_ALPHA_MODE_PREMULTIPLIED))
            rt_->DrawBitmap(b.Get(), D2D1_RECT_F{0, 0, float(c.width * k), float(c.height * k)}, 1, D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
        if (rt_->EndDraw() == D2DERR_RECREATE_TARGET) brush_.Reset(), rt_.Reset(), refresh();
        colourTitle();
    }
    EndPaint(window_, &ps);
}

// The title bar continues the status bar. Before Windows 11 it is only dark or light.
void App::colourTitle() {
    const Theme& t = ui_->theme();
    if (title_ == &t) return;
    title_ = &t;
    const BOOL dark = !t.night;
    auto swapped = [](Color c) { return COLORREF(((c >> 16) & 0xFF) | (c & 0xFF00) | ((c & 0xFF) << 16)); };
    const COLORREF back = swapped(t.ink), text = swapped(t.back);
    DwmSetWindowAttribute(window_, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof dark);
    DwmSetWindowAttribute(window_, 34 /* DWMWA_BORDER_COLOR */, &back, sizeof back);
    DwmSetWindowAttribute(window_, 35 /* DWMWA_CAPTION_COLOR */, &back, sizeof back);
    DwmSetWindowAttribute(window_, 36 /* DWMWA_TEXT_COLOR */, &text, sizeof text);
}

void App::connect(Session* session) {
    if (!session) {
        audio_.setSource(nullptr);
        if (session_) session_->audio().setMidiOut(nullptr);
        if (midi_) midiOutClose(midi_), midi_ = nullptr;
        session_ = nullptr;
        return;
    }
    session_ = session;
    musicChanged();
    audio_.setSource(&session->audio());
}

void App::musicChanged() {
    if (!session_) return;
    session_->audio().setMidiOut(nullptr);
    if (midi_) midiOutClose(midi_), midi_ = nullptr;
    if (ui_->settings().get("systemMusic", 0) && midiOutOpen(&midi_, MIDI_MAPPER, 0, 0, CALLBACK_NULL) == MMSYSERR_NOERROR)
        session_->audio().setMidiOut([m = midi_](u32 msg) { midiOutShortMsg(m, msg); });
}

bool App::battery(int& percent, bool& charging) {
    static SYSTEM_POWER_STATUS s = {};
    static ULONGLONG next = 0;
    if (GetTickCount64() >= next) GetSystemPowerStatus(&s), next = GetTickCount64() + 10000;
    if (s.BatteryFlag == 255 || (s.BatteryFlag & 128) || s.BatteryLifePercent > 100) return false;
    percent = s.BatteryLifePercent;
    charging = s.ACLineStatus == 1;
    return true;
}

bool App::browse() {
    std::vector<wchar_t> b(65536);
    OPENFILENAMEW o = {sizeof o};
    o.hwndOwner = window_;
    o.lpstrFilter = L"Mophun games (*.mpn, *.zip, *.sis, *.cab)\0*.mpn;*.zip;*.sis;*.cab\0All files\0*.*\0";
    o.lpstrFile = b.data();
    o.nMaxFile = DWORD(b.size());
    o.lpstrTitle = L"Add games";
    o.Flags = OFN_FILEMUSTEXIST | OFN_ALLOWMULTISELECT | OFN_EXPLORER | OFN_NOCHANGEDIR | OFN_HIDEREADONLY;
    if (!GetOpenFileNameW(&o)) return true;
    std::vector<std::string> files;
    const std::wstring first = b.data();
    const wchar_t* p = b.data() + first.size() + 1;
    if (!*p) files.push_back(utf8(first));
    for (; *p; p += wcslen(p) + 1) files.push_back(utf8(first + L"\\" + p));
    ui_->add(files, false);
    return true;
}

void App::setFullscreen(bool on) {
    if (on == fullscreen_) return;
    const LONG style = GetWindowLongW(window_, GWL_STYLE);
    fullscreen_ = on;
    if (on) {
        MONITORINFO mi = {sizeof mi};
        GetWindowPlacement(window_, &placement_);
        GetMonitorInfoW(MonitorFromWindow(window_, MONITOR_DEFAULTTONEAREST), &mi);
        SetWindowLongW(window_, GWL_STYLE, style & ~WS_OVERLAPPEDWINDOW);
        SetWindowPos(window_, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right - mi.rcMonitor.left,
                     mi.rcMonitor.bottom - mi.rcMonitor.top, SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
    } else {
        SetWindowLongW(window_, GWL_STYLE, style | WS_OVERLAPPEDWINDOW);
        SetWindowPlacement(window_, &placement_);
        SetWindowPos(window_, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
    }
    refresh();
}

void App::tick() {
    bool connected = false;
    std::set<int> pads = readGamepads(&connected);
    if (GetForegroundWindow() != window_) pads.clear();
    ui_->setPads(pads, connected);
    const bool shake = ui_->view() == Frontend::View::Game && GetTickCount64() < rumbleUntil_;
    if (shake != rumbling_) rumble(rumbling_ = shake);
    ui_->tick();
}

void App::dropped(HDROP drop) {
    std::vector<std::string> files;
    const UINT count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
    for (UINT i = 0; i < count; i++) {
        std::wstring f(DragQueryFileW(drop, i, nullptr, 0) + 1, 0);
        DragQueryFileW(drop, i, f.data(), UINT(f.size()));
        f.pop_back();
        files.push_back(utf8(f));
    }
    DragFinish(drop);
    ui_->add(files, false);
}

LRESULT App::handle(UINT m, WPARAM wp, LPARAM lp) {
    if (!ui_) return DefWindowProcW(window_, m, wp, lp);
    const auto x = [&] { return GET_X_LPARAM(lp) / zoom(); };
    const auto y = [&] { return GET_Y_LPARAM(lp) / zoom(); };
    switch (m) {
    case WM_PAINT: paint(); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_SIZE:
        if (rt_) rt_->Resize(D2D1::SizeU(LOWORD(lp), HIWORD(lp)));
        ui_->setMinimised(wp == SIZE_MINIMIZED);
        return 0;
    case WM_DPICHANGED: {
        const RECT* r = reinterpret_cast<const RECT*>(lp);
        SetWindowPos(window_, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        refresh();
        return 0;
    }
    case WM_GETMINMAXINFO: {
        const int k = std::max(1, int(std::lround(dpi() * 2)));
        RECT r = {0, 0, Frontend::kMinWidth * k, Frontend::kMinHeight * k};
        AdjustWindowRectExForDpi(&r, WS_OVERLAPPEDWINDOW, FALSE, 0, GetDpiForWindow(window_));
        reinterpret_cast<MINMAXINFO*>(lp)->ptMinTrackSize = {r.right - r.left, r.bottom - r.top};
        return 0;
    }
    case WM_GAME_CHANGED:
        pending_ = false;
        refresh();
        return 0;
    case WM_TIMER: tick(); return 0;
    case WM_MOUSEMOVE: {
        TRACKMOUSEEVENT t = {sizeof t, TME_LEAVE, window_, 0};
        TrackMouseEvent(&t);
        ui_->mouseMove(x(), y());
        return 0;
    }
    case WM_MOUSELEAVE: ui_->mouseMove(-1, -1); return 0;
    case WM_LBUTTONDOWN:
        SetCapture(window_); // so that it also ends outside
        ui_->press(x(), y());
        return 0;
    case WM_LBUTTONUP:
        ReleaseCapture();
        ui_->release();
        ui_->click(x(), y());
        return 0;
    case WM_CAPTURECHANGED: ui_->release(); return 0;
    case WM_RBUTTONUP: ui_->rightClick(x(), y()); return 0;
    case WM_LBUTTONDBLCLK:
        SetCapture(window_);
        ui_->press(x(), y());
        ui_->doubleClick(x(), y());
        return 0;
    case WM_MOUSEWHEEL: ui_->wheel(GET_WHEEL_DELTA_WPARAM(wp) > 0 ? 1 : -1); return 0;
    case WM_SYSKEYDOWN:
        if (wp == VK_RETURN && !(lp & (1 << 30))) return ui_->keyDown(VK_F11, Nav::F11, false), 0;
        if (wp != VK_F10) break;
        [[fallthrough]];
    case WM_KEYDOWN: ui_->keyDown(int(wp), navOf(int(wp)), (lp & (1 << 30)) != 0); return 0;
    case WM_SYSCHAR: return 0; // no beep on Alt+Enter
    case WM_KEYUP:
    case WM_SYSKEYUP:
        ui_->keyUp(int(wp));
        if (m == WM_SYSKEYUP) break;
        return 0;
    case WM_KILLFOCUS: ui_->releaseKeys(); return 0;
    case WM_DROPFILES: dropped(reinterpret_cast<HDROP>(wp)); return 0;
    case WM_CLOSE:
        ui_->leaveGame();
        if (!fullscreen_) {
            GetWindowPlacement(window_, &placement_);
            const RECT& r = placement_.rcNormalPosition;
            Settings& s = ui_->settings();
            s.set("window.width", int(float(r.right - r.left) / dpi()));
            s.set("window.height", int(float(r.bottom - r.top) / dpi()));
            s.set("window.maximized", placement_.showCmd == SW_SHOWMAXIMIZED);
        }
        DestroyWindow(window_);
        return 0;
    case WM_ENDSESSION:
        if (wp) ui_->leaveGame();
        return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    default: break;
    }
    return DefWindowProcW(window_, m, wp, lp);
}

int App::run(HINSTANCE instance, int show, const std::wstring& file) {
    D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2d_.GetAddressOf());
    if (!d2d_) return MessageBoxW(nullptr, L"Direct2D is not available on this computer.", L"Mophoenix", MB_ICONERROR), 1;
    setUiFontFallback(systemGlyph);
    ui_ = std::make_unique<Frontend>(*this, dataFolder(), keyboardDefaults(), MPX_VERSION);
    Settings& settings = ui_->settings();
    WNDCLASSEXW c = {sizeof c};
    c.style = CS_DBLCLKS;
    c.lpfnWndProc = proc;
    c.hInstance = instance;
    c.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(1));
    c.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    c.lpszClassName = L"Mophoenix";
    RegisterClassExW(&c);
    const float px = float(GetDpiForSystem()) / 96;
    RECT screen;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &screen, 0);
    const int w = std::min(int(float(settings.get("window.width", 820)) * px), int(screen.right - screen.left));
    const int h = std::min(int(float(settings.get("window.height", 760)) * px), int(screen.bottom - screen.top));
    CreateWindowExW(WS_EX_ACCEPTFILES, c.lpszClassName, L"Mophoenix", WS_OVERLAPPEDWINDOW, screen.left + (screen.right - screen.left - w) / 2,
                    screen.top + (screen.bottom - screen.top - h) / 2, w, h, nullptr, nullptr, instance, this);
    if (!window_) return 1;
    colourTitle();
    ShowWindow(window_, show == SW_SHOWDEFAULT || show == SW_SHOWNORMAL ? (settings.get("window.maximized", 0) ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL) : show);
    SetTimer(window_, kTimer, 16, nullptr);
    if (!file.empty()) ui_->add({utf8(file)}, true);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    ui_.reset(); // before the sound it uses
    return 0;
}

} // namespace

int WINAPI wWinMain(_In_ HINSTANCE instance, _In_opt_ HINSTANCE, _In_ PWSTR, _In_ int show) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    timeBeginPeriod(1);
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    const std::wstring file = argc > 1 ? argv[1] : L"";
    LocalFree(argv);
    int result = 1;
    try {
        result = App().run(instance, show, file);
    } catch (const std::exception& e) {
        MessageBoxW(nullptr, wide(e.what()).c_str(), L"Mophoenix", MB_ICONERROR);
    }
    timeEndPeriod(1);
    return result;
}
