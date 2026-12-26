// Mophoenix for Windows: game library, player and settings in one window,
// drawn with Direct2D.
#include <windows.h>
#include <windowsx.h>

#include <commctrl.h>
#include <commdlg.h>
#include <d2d1.h>
#include <dwmapi.h>
#include <dwrite.h>
#include <mmsystem.h>
#include <shellapi.h>
#include <shlobj.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <ctime>
#include <map>

#include "audio_out.h"
#include "controls.h"
#include "demo.h"
#include "library.h"
#include "png.h"
#include "session.h"
#include "settings.h"
#include "version.h"

using namespace mpx;
using Microsoft::WRL::ComPtr;

namespace {

constexpr UINT WM_GAME_CHANGED = WM_APP + 1;
constexpr UINT_PTR kTimer = 1;
constexpr wchar_t kUrl[] = L"https://github.com/Andoryu07/Mophoenix";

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

// Dark popup menus, to match the window. Windows has no documented call for
// this; the functions below exist by number since version 1903.
void darkMenus() {
    using GetVersionFn = LONG(WINAPI*)(OSVERSIONINFOW*);
    OSVERSIONINFOW v = {sizeof v};
    const HMODULE nt = GetModuleHandleW(L"ntdll.dll");
    const auto getVersion = nt ? reinterpret_cast<GetVersionFn>(reinterpret_cast<void*>(GetProcAddress(nt, "RtlGetVersion"))) : nullptr;
    if (!getVersion || getVersion(&v) != 0 || v.dwMajorVersion < 10 || v.dwBuildNumber < 18362) return;
    const HMODULE theme = LoadLibraryExW(L"uxtheme.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!theme) return;
    const auto setMode = reinterpret_cast<int(WINAPI*)(int)>(reinterpret_cast<void*>(GetProcAddress(theme, MAKEINTRESOURCEA(135))));
    const auto flush = reinterpret_cast<void(WINAPI*)()>(reinterpret_cast<void*>(GetProcAddress(theme, MAKEINTRESOURCEA(136))));
    if (setMode) setMode(2 /* always dark */);
    if (flush) flush();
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

namespace palette {
constexpr u32 Back = 0x14161D, Panel = 0x1E212B, PanelHot = 0x2A2F3D, Line = 0x343A4B, Text = 0xF1F3F9, Dim = 0x9AA3B8,
              Accent = 0xFF7A2A, AccentHot = 0xFF9450, OnAccent = 0x1A0D04;
}

enum Command {
    CmdNone, CmdAdd, CmdOptions, CmdPlay, CmdContext, CmdLibrary, CmdPause, CmdSave, CmdLoad, CmdRestart, CmdChoose, CmdUnbindKey,
    CmdUnbindPad, CmdListen, CmdCancel, CmdResetKeys, CmdControls, CmdDone,
    // Popup menus
    CmdFullscreen = 100, CmdScreenshot, CmdGamesFolder, CmdShotsFolder, CmdAbout, CmdFast, CmdShowFile, CmdRemove,
    CmdDevice = 200, CmdFps = 300, CmdVolume = 400, CmdScale = 600, CmdMusic = 610,
};

struct Hot {
    D2D1_RECT_F area;
    int command;
    int param;
};

class App {
public:
    App() : root_(dataFolder()), library_(root_), settings_(root_ + "/settings.ini") {}

    int run(HINSTANCE instance, int show, const std::wstring& file);

private:
    enum class View { Library, Game, Controls };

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

    // Drawing
    bool prepare();
    void discard();
    void paint();
    void paintLibrary();
    void paintGame();
    void paintControls();
    void paintPhone(D2D1_RECT_F area);
    float chips(const Bindings& b, float x, float y, float right, int command);
    void paintToast();
    ComPtr<ID2D1Bitmap> bitmap(const Picture& p);
    void fill(D2D1_RECT_F r, u32 color, float radius = 0, float alpha = 1);
    void text(const std::wstring& s, D2D1_RECT_F r, IDWriteTextFormat* f, u32 color,
              DWRITE_TEXT_ALIGNMENT align = DWRITE_TEXT_ALIGNMENT_LEADING, bool wrap = false);
    float measure(const std::wstring& s, IDWriteTextFormat* f);
    float button(const std::wstring& label, float x, float y, int command, bool primary = false, bool enabled = true, bool right = false);
    bool hot(const D2D1_RECT_F& r) const { return mouse_.x >= r.left && mouse_.x < r.right && mouse_.y >= r.top && mouse_.y < r.bottom; }
    void redraw() { InvalidateRect(window_, nullptr, FALSE); }
    float dpi() const { return float(GetDpiForWindow(window_)); }
    int columns() const { return std::max(1, int((size_.width - 2 * kMargin + kGap) / (kCard + kGap))); }

    // Behaviour
    void run(int command, int param = 0);
    void keyDown(int vk, bool repeat);
    void tick();
    void play(const std::string& id);
    void leaveGame();
    void updateInput();
    void bind(Bindings& to, int code, const std::wstring& name);
    std::set<int> pressedActions() const;
    void updateMusic();
    void add(const std::vector<std::string>& files, bool start);
    void browse();
    void optionsMenu();
    void contextMenu(int index);
    void setFullscreen(bool on);
    void screenshot();
    void about();
    void toast(const std::wstring& s) { toast_ = s, toastUntil_ = GetTickCount64() + 2500, redraw(); }
    void problem(const std::string& s) { MessageBoxW(window_, wide(s).c_str(), L"Mophoenix", MB_ICONWARNING); }
    void openFolder(const std::string& path);
    int deviceFor(const Game& g) const { return clampv(settings_.get("device." + g.id, g.device), 0, int(kDevices.size()) - 1); }
    void updateTitle();
    void keepVisible();

    static constexpr float kMargin = 28, kGap = 18, kCard = 168, kCardHeight = 236, kHeader = 76, kBar = 48;

    std::string root_;
    Library library_;
    Settings settings_;
    Bindings keys_{settings_, "key.", keyboardDefaults()}, pads_{settings_, "pad.", padDefaults()};
    std::unique_ptr<Session> session_;
    AudioOut audio_;
    HMIDIOUT midi_ = nullptr;

    HWND window_ = nullptr;
    ComPtr<ID2D1Factory> d2d_;
    ComPtr<IDWriteFactory> dwrite_;
    ComPtr<ID2D1HwndRenderTarget> rt_;
    ComPtr<ID2D1SolidColorBrush> brush_;
    ComPtr<IDWriteTextFormat> big_, normal_, strong_, small_;
    std::map<std::string, ComPtr<ID2D1Bitmap>> pictures_;

    View view_ = View::Library, controlsFrom_ = View::Library;
    D2D1_SIZE_F size_ = {};
    std::vector<Hot> hots_;
    D2D1_POINT_2F mouse_ = {-1, -1};
    float scroll_ = 0, maxScroll_ = 0;
    int selected_ = 0;
    int chosen_ = -1;        // button picked in the controls screen
    bool wasPaused_ = false; // before the controls screen opened
    bool listening_ = false; // waiting for a key for it
    std::wstring toast_;
    ULONGLONG toastUntil_ = 0;
    std::set<int> down_;
    std::set<int> pad_;
    std::atomic<bool> pending_{false};
    std::atomic<ULONGLONG> rumbleUntil_{0};
    bool rumbling_ = false, fullscreen_ = false, minimised_ = false;
    WINDOWPLACEMENT placement_ = {sizeof(WINDOWPLACEMENT)};
};

// ----------------------------------------------------------------- drawing

bool App::prepare() {
    if (rt_) return true;
    RECT r;
    GetClientRect(window_, &r);
    if (FAILED(d2d_->CreateHwndRenderTarget(D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT, D2D1::PixelFormat(), dpi(), dpi()),
                                            D2D1::HwndRenderTargetProperties(window_, D2D1::SizeU(UINT32(r.right), UINT32(r.bottom))), &rt_)))
        return false;
    rt_->CreateSolidColorBrush(D2D1::ColorF(0), &brush_);
    rt_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);
    return true;
}

void App::discard() {
    pictures_.clear();
    brush_.Reset();
    rt_.Reset();
}

void App::fill(D2D1_RECT_F r, u32 color, float radius, float alpha) {
    brush_->SetColor(D2D1::ColorF(color, alpha));
    if (radius > 0) rt_->FillRoundedRectangle({r, radius, radius}, brush_.Get());
    else rt_->FillRectangle(r, brush_.Get());
}

void App::text(const std::wstring& s, D2D1_RECT_F r, IDWriteTextFormat* f, u32 color, DWRITE_TEXT_ALIGNMENT align, bool wrap) {
    f->SetTextAlignment(align);
    f->SetWordWrapping(wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
    brush_->SetColor(D2D1::ColorF(color));
    rt_->DrawTextW(s.c_str(), UINT32(s.size()), f, r, brush_.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
}

float App::measure(const std::wstring& s, IDWriteTextFormat* f) {
    ComPtr<IDWriteTextLayout> layout;
    DWRITE_TEXT_METRICS m = {};
    if (SUCCEEDED(dwrite_->CreateTextLayout(s.c_str(), UINT32(s.size()), f, 4096, 100, &layout))) layout->GetMetrics(&m);
    return m.widthIncludingTrailingWhitespace;
}

// Returns the width. With `right`, x is the right edge.
float App::button(const std::wstring& label, float x, float y, int command, bool primary, bool enabled, bool right) {
    const float w = std::ceil(measure(label, strong_.Get())) + 28, h = 32;
    if (right) x -= w;
    D2D1_RECT_F r = {x, y, x + w, y + h};
    const bool over = enabled && hot(r);
    fill(r, primary ? (over ? palette::AccentHot : palette::Accent) : over ? palette::PanelHot : palette::Panel, 7, enabled ? 1 : 0.5f);
    text(label, r, strong_.Get(), primary ? palette::OnAccent : enabled ? palette::Text : 0x5C6478, DWRITE_TEXT_ALIGNMENT_CENTER);
    if (enabled) hots_.push_back({r, command, 0});
    return w;
}

ComPtr<ID2D1Bitmap> App::bitmap(const Picture& p) {
    ComPtr<ID2D1Bitmap> b;
    rt_->CreateBitmap(D2D1::SizeU(UINT32(p.width), UINT32(p.height)), p.pixels.data(), UINT32(p.width) * 4,
                      D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE)), &b);
    return b;
}

static D2D1_RECT_F fit(D2D1_RECT_F area, float w, float h) {
    const float s = std::min((area.right - area.left) / w, (area.bottom - area.top) / h);
    const float x = (area.left + area.right - w * s) / 2, y = (area.top + area.bottom - h * s) / 2;
    return {x, y, x + w * s, y + h * s};
}

void App::paint() {
    PAINTSTRUCT ps;
    BeginPaint(window_, &ps);
    if (prepare()) {
        size_ = rt_->GetSize();
        hots_.clear();
        rt_->BeginDraw();
        rt_->Clear(D2D1::ColorF(palette::Back));
        if (view_ == View::Library) paintLibrary();
        else if (view_ == View::Game) paintGame();
        else paintControls();
        paintToast();
        if (rt_->EndDraw() == D2DERR_RECREATE_TARGET) discard(), redraw();
    }
    EndPaint(window_, &ps);
}

void App::paintToast() {
    if (GetTickCount64() >= toastUntil_) return;
    const float w = measure(toast_, normal_.Get()) + 36, x = (size_.width - w) / 2, y = size_.height - 58;
    fill({x, y, x + w, y + 36}, 0x000000, 8, 0.82f);
    text(toast_, {x, y, x + w, y + 36}, normal_.Get(), palette::Text, DWRITE_TEXT_ALIGNMENT_CENTER);
}

void App::paintLibrary() {
    const auto& games = library_.games();
    const int cols = columns();
    const int rows = (int(games.size()) + cols - 1) / cols;
    maxScroll_ = std::max(0.f, rows * (kCardHeight + kGap) + kHeader + kMargin - kGap - size_.height);
    scroll_ = clampv(scroll_, 0.f, maxScroll_);

    rt_->PushAxisAlignedClip({0, kHeader - 2, size_.width, size_.height}, D2D1_ANTIALIAS_MODE_ALIASED);
    for (int i = 0; i < int(games.size()); i++) {
        const Game& g = games[size_t(i)];
        const float x = kMargin + float(i % cols) * (kCard + kGap), y = kHeader + float(i / cols) * (kCardHeight + kGap) - scroll_;
        const D2D1_RECT_F card = {x, y, x + kCard, y + kCardHeight};
        if (card.bottom < kHeader || card.top > size_.height) continue;
        const D2D1_RECT_F visible = {card.left, std::max(card.top, kHeader), card.right, card.bottom};
        fill(card, hot(visible) ? palette::PanelHot : palette::Panel, 10);
        if (i == selected_) {
            brush_->SetColor(D2D1::ColorF(palette::Accent));
            rt_->DrawRoundedRectangle({card, 10, 10}, brush_.Get(), 2);
        }
        const D2D1_RECT_F frame = {x + 10, y + 10, x + kCard - 10, y + 176};
        fill(frame, 0x0C0D12, 6);
        if (!pictures_.count(g.id)) {
            Picture p;
            pictures_[g.id] = library_.loadPicture(g, p) ? bitmap(p) : nullptr;
        }
        if (ID2D1Bitmap* b = pictures_[g.id].Get()) {
            const D2D1_SIZE_F s = b->GetSize();
            const D2D1_SIZE_U px = b->GetPixelSize();
            rt_->DrawBitmap(b, fit(frame, float(px.width), float(px.height)), 1, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, D2D1_RECT_F{0, 0, s.width, s.height});
        } else {
            text(wide(g.title).substr(0, 1), frame, big_.Get(), palette::Accent, DWRITE_TEXT_ALIGNMENT_CENTER);
        }
        text(wide(g.title), {x + 12, y + 180, x + kCard - 10, y + 206}, strong_.Get(), palette::Text);
        text(wide(g.version), {x + 12, y + 204, x + kCard - 10, y + 226}, small_.Get(), palette::Dim);
        hots_.push_back({visible, CmdPlay, i});
    }
    rt_->PopAxisAlignedClip();

    if (maxScroll_ > 0) {
        const float view = size_.height - kHeader, bar = std::max(30.f, view * view / (view + maxScroll_));
        const float y = kHeader + (view - bar) * scroll_ / maxScroll_;
        fill({size_.width - 8, y, size_.width - 3, y + bar}, palette::Line, 2);
    }
    text(L"Mophoenix", {kMargin, 0, 400, kHeader}, big_.Get(), palette::Text);
    const float w = button(L"Add game", size_.width - kMargin, 22, CmdAdd, true, true, true);
    const float o = button(L"Options", size_.width - kMargin - w - 10, 22, CmdOptions, false, true, true);
    button(L"Controls", size_.width - kMargin - w - o - 20, 22, CmdControls, false, true, true);

    if (games.size() <= 1) {
        const float top = games.empty() ? kHeader + 60 : kHeader + kCardHeight + 30;
        text(L"Drop your .mpn or .zip games into this window, or click \u201CAdd game\u201D.", {kMargin, top, size_.width - kMargin, top + 60},
             normal_.Get(), palette::Dim, games.empty() ? DWRITE_TEXT_ALIGNMENT_CENTER : DWRITE_TEXT_ALIGNMENT_LEADING, true);
    }
}

void App::paintGame() {
    const float top = fullscreen_ ? 0 : kBar;
    const Session::Status status = session_->status();
    const Picture p = session_->picture();
    const D2D1_RECT_F area = {0, top, size_.width, size_.height};
    fill(area, 0x000000);
    if (ComPtr<ID2D1Bitmap> b = bitmap(p)) {
        const int mode = settings_.get("scale", 0); // 0 whole multiples, 1 fill, 2 fill and smooth
        const float px = dpi() / 96;                // physical pixels per unit
        D2D1_RECT_F to = fit(area, float(p.width), float(p.height));
        const float factor = (to.right - to.left) * px / float(p.width);
        if (mode == 0 && factor >= 1) {
            const float w = float(p.width) * std::floor(factor) / px, h = float(p.height) * std::floor(factor) / px;
            const float x = std::round((size_.width - w) / 2 * px) / px, y = std::round((top + size_.height - h) / 2 * px) / px;
            to = {x, y, x + w, y + h};
        }
        rt_->DrawBitmap(b.Get(), to, 1, mode == 2 ? D2D1_BITMAP_INTERPOLATION_MODE_LINEAR : D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
    }
    if (!fullscreen_) {
        const bool running = status == Session::Status::Running;
        float x = 12;
        x += button(L"\u2039 Library", x, 8, CmdLibrary) + 8;
        x += button(session_->paused() ? L"Resume" : L"Pause", x, 8, CmdPause, session_->paused(), running) + 8;
        x += button(L"Save", x, 8, CmdSave, false, running) + 8;
        button(L"Load", x, 8, CmdLoad, false, status != Session::Status::Failed && session_->hasState());
        const float w = button(L"Options", size_.width - 12, 8, CmdOptions, false, true, true);
        button(L"Controls", size_.width - 20 - w, 8, CmdControls, false, true, true);
    }
    if (status != Session::Status::Running) {
        const bool failed = status == Session::Status::Failed;
        const float w = std::min(440.f, size_.width - 24), h = failed ? 190.f : 130.f;
        const float x = (size_.width - w) / 2, y = std::max(top + 8, (top + size_.height - h) / 2);
        fill({x, y, x + w, y + h}, palette::Panel, 12, 0.97f);
        text(failed ? L"The game stopped working" : L"The game has ended", {x + 20, y + 14, x + w - 20, y + 46}, strong_.Get(), palette::Text);
        if (failed) text(wide(session_->error()), {x + 20, y + 48, x + w - 20, y + 128}, normal_.Get(), palette::Dim, DWRITE_TEXT_ALIGNMENT_LEADING, true);
        const float b = button(L"Play again", x + 20, y + h - 52, CmdRestart, true);
        button(L"Library", x + 30 + b, y + h - 52, CmdLibrary);
    } else if (session_->paused()) {
        const float w = 120, x = (size_.width - w) / 2, y = (top + size_.height) / 2 - 20;
        fill({x, y, x + w, y + 40}, 0x000000, 8, 0.8f);
        text(L"Paused", {x, y, x + w, y + 40}, strong_.Get(), palette::Text, DWRITE_TEXT_ALIGNMENT_CENTER);
    }
}

// The buttons that the keys held right now stand for.
std::set<int> App::pressedActions() const {
    std::set<int> out;
    for (int k : down_) out.insert(keys_.owner(k));
    for (int k : pad_) out.insert(pads_.owner(k));
    return out;
}

void App::paintPhone(D2D1_RECT_F area) {
    const D2D1_RECT_F body = fit(area, kPhoneWidth, kPhoneHeight);
    const float s = (body.right - body.left) / kPhoneWidth;
    auto place = [&](const Spot& p) {
        return D2D1_RECT_F{body.left + p.x * s, body.top + p.y * s, body.left + (p.x + p.w) * s, body.top + (p.y + p.h) * s};
    };
    fill(body, palette::Line, 26 * s);
    fill({body.left + 2, body.top + 2, body.right - 2, body.bottom - 2}, palette::Panel, 25 * s);
    const D2D1_RECT_F screen = place(kPhoneScreen);
    fill(screen, 0x0C0D12, 6 * s);
    if (session_) {
        const Picture p = session_->picture();
        if (ComPtr<ID2D1Bitmap> b = bitmap(p))
            rt_->DrawBitmap(b.Get(), fit({screen.left + 4, screen.top + 4, screen.right - 4, screen.bottom - 4}, float(p.width), float(p.height)), 1);
    } else {
        text(L"Mophoenix", screen, strong_.Get(), palette::Accent, DWRITE_TEXT_ALIGNMENT_CENTER);
    }

    const std::set<int> pressed = listening_ ? std::set<int>() : pressedActions();
    for (int i = 0; i < int(actions().size()); i++) {
        const Action& a = actions()[size_t(i)];
        const D2D1_RECT_F r = place(a.spot);
        const bool chosen = i == chosen_, lit = pressed.count(i) != 0;
        fill(r, lit ? palette::AccentHot : chosen ? palette::Accent : hot(r) ? 0x46506A : palette::PanelHot, 7 * s);
        if (chosen && lit) {
            brush_->SetColor(D2D1::ColorF(palette::Text));
            rt_->DrawRoundedRectangle({r, 7 * s, 7 * s}, brush_.Get(), 2);
        }
        const u32 ink = chosen || lit ? palette::OnAccent : palette::Text;
        // Number keys also show what works them, if there is room.
        std::wstring keys;
        for (int k : keys_.codes(size_t(i))) keys += (keys.empty() ? L"" : L", ") + keyName(k);
        const bool roomy = a.key && r.right - r.left >= 74;
        if (roomy) {
            text(wide(a.face), {r.left + 10, r.top, r.left + 30, r.bottom}, strong_.Get(), ink);
            text(keys, {r.left + 28, r.top, r.right - 8, r.bottom}, small_.Get(), chosen || lit ? ink : palette::Dim, DWRITE_TEXT_ALIGNMENT_TRAILING);
        } else {
            text(wide(a.face), r, r.right - r.left < 40 ? small_.Get() : strong_.Get(), ink, DWRITE_TEXT_ALIGNMENT_CENTER);
        }
        hots_.push_back({r, CmdChoose, i});
    }
}

// One label per key, each with a cross to take it away. Returns the new y.
float App::chips(const Bindings& b, float left, float y, float right, int command) {
    float x = left;
    for (int code : b.codes(size_t(chosen_))) {
        const std::wstring name = command == CmdUnbindKey ? keyName(code) : wide(padName(code));
        const float w = std::min(measure(name, strong_.Get()) + 46, right - left);
        if (x > left && x + w > right) x = left, y += 38;
        const D2D1_RECT_F r = {x, y, x + w, y + 32};
        const bool over = hot(r);
        fill(r, over ? palette::PanelHot : palette::Panel, 16);
        text(name, {x + 14, y, x + w - 28, y + 32}, strong_.Get(), palette::Text);
        text(L"\u2715", {x + w - 28, y, x + w - 8, y + 32}, small_.Get(), over ? palette::AccentHot : palette::Dim, DWRITE_TEXT_ALIGNMENT_CENTER);
        hots_.push_back({r, command, code});
        x += w + 8;
    }
    if (b.codes(size_t(chosen_)).empty()) text(L"None", {left, y, right, y + 32}, normal_.Get(), palette::Dim);
    return y + 32;
}

void App::paintControls() {
    text(L"Controls", {kMargin, 0, 400, kHeader}, big_.Get(), palette::Text);
    const float w = button(L"Done", size_.width - kMargin, 22, CmdDone, true, true, true);
    button(L"Reset all", size_.width - kMargin - w - 10, 22, CmdResetKeys, false, true, true);

    const float height = std::min(size_.height - kHeader - 24, 680.f), width = std::min(height * kPhoneWidth / kPhoneHeight, size_.width * 0.46f);
    paintPhone({kMargin, kHeader, kMargin + width, kHeader + height});

    const float left = kMargin + width + 32, right = size_.width - kMargin;
    float y = kHeader;
    if (chosen_ < 0) {
        text(L"Pick a button", {left, y, right, y + 36}, big_.Get(), palette::Text);
        text(L"Click a button on the phone, then press the key or gamepad button that should work it.\n\n"
             L"To test your setup, press any key: its button lights up.",
             {left, y + 40, right, y + 170}, normal_.Get(), palette::Dim, DWRITE_TEXT_ALIGNMENT_LEADING, true);
    } else {
        text(wide(actions()[size_t(chosen_)].label), {left, y, right, y + 36}, big_.Get(), palette::Text);
        y += 46;
        if (listening_) {
            fill({left, y, right, y + 74}, palette::Accent, 8);
            text(L"Press a key or gamepad button\u2026", {left + 14, y, right - 14, y + 42}, strong_.Get(), palette::OnAccent);
            text(L"Esc to cancel", {left + 14, y + 36, right - 14, y + 66}, small_.Get(), palette::OnAccent);
            hots_.push_back({{left, y, right, y + 74}, CmdCancel, 0});
            y += 88;
        } else {
            button(L"Add a key or button", left, y, CmdListen, true);
            y += 46;
        }
        text(L"Keyboard", {left, y, right, y + 22}, small_.Get(), palette::Dim);
        y = chips(keys_, left, y + 24, right, CmdUnbindKey) + 14;
        text(L"Gamepad", {left, y, right, y + 22}, small_.Get(), palette::Dim);
        y = chips(pads_, left, y + 24, right, CmdUnbindPad);
    }
    const wchar_t* help = L"While playing\nF5 save state, F8 load state, F11 full screen, F12 screenshot, Esc library\n"
                          L"P pause and Tab fast forward, unless given to a button\n"
                          L"Gamepad: Start pause, Back library, RT fast forward";
    if (size_.height - y > 150)
        text(help, {left, size_.height - 134, right, size_.height - 24}, small_.Get(), palette::Dim, DWRITE_TEXT_ALIGNMENT_LEADING, true);
}

// --------------------------------------------------------------- behaviour

void App::updateTitle() {
    SetWindowTextW(window_, session_ ? (wide(session_->game().title) + L" \u2013 Mophoenix").c_str() : L"Mophoenix");
}

void App::play(const std::string& id) {
    leaveGame();
    const Game* found = library_.find(id);
    if (!found) return;
    const Game g = *found;
    try {
        Session::Options o;
        o.device = deviceFor(g);
        o.maxFps = settings_.get("fps." + g.id, 30);
        o.changed = [this] {
            if (!pending_.exchange(true)) PostMessageW(window_, WM_GAME_CHANGED, 0, 0);
        };
        o.vibrate = [this](int ms) { rumbleUntil_ = ms > 0 ? GetTickCount64() + ULONGLONG(std::min(ms, 3000)) : 0; };
        session_ = std::make_unique<Session>(library_, g, o);
    } catch (const std::exception& e) {
        problem(e.what());
        return;
    }
    session_->audio().volume = settings_.get("volume", 80);
    updateMusic();
    audio_.setSource(&session_->audio());
    view_ = View::Game;
    down_.clear();
    updateTitle();
    redraw();
}

void App::leaveGame() {
    if (!session_) return;
    audio_.setSource(nullptr);
    session_->audio().setMidiOut(nullptr);
    if (midi_) midiOutClose(midi_), midi_ = nullptr;
    if (session_->status() == Session::Status::Running) {
        library_.storePicture(session_->game(), session_->picture());
        pictures_.erase(session_->game().id);
    }
    session_.reset();
    rumbleUntil_ = 0;
    view_ = View::Library;
    updateTitle();
    redraw();
}

void App::updateMusic() {
    if (!session_) return;
    session_->audio().setMidiOut(nullptr);
    if (midi_) midiOutClose(midi_), midi_ = nullptr;
    if (settings_.get("systemMusic", 0) && midiOutOpen(&midi_, MIDI_MAPPER, 0, 0, CALLBACK_NULL) == MMSYSERR_NOERROR)
        session_->audio().setMidiOut([m = midi_](u32 msg) { midiOutShortMsg(m, msg); });
}

void App::updateInput() {
    if (!session_) return;
    Input in;
    bool fast = false;
    if (view_ == View::Game) {
        keys_.apply(down_, in);
        pads_.apply(pad_, in);
        fast = (down_.count(VK_TAB) && keys_.owner(VK_TAB) < 0) || (pad_.count(PadRT) && pads_.owner(PadRT) < 0);
    }
    session_->setInput(in);
    session_->setFast(fast);
}

void App::bind(Bindings& to, int code, const std::wstring& name) {
    const int before = to.add(size_t(chosen_), code);
    if (before >= 0) toast(name + L" was moved here from \u201C" + wide(actions()[size_t(before)].label) + L"\u201D");
    listening_ = false;
    down_.clear(); // light up only on the next press
    redraw();
}

void App::add(const std::vector<std::string>& files, bool start) {
    std::string first, errors;
    int added = 0;
    for (const std::string& f : files) {
        try {
            std::string id = library_.add(f);
            if (first.empty()) first = id;
            added++;
        } catch (const std::exception& e) {
            errors += (errors.empty() ? "" : "\n\n") + std::string(e.what());
        }
    }
    for (size_t i = 0; i < library_.games().size(); i++)
        if (library_.games()[i].id == first) selected_ = int(i);
    if (start && !first.empty()) play(first);
    else if (added) keepVisible(), toast(added == 1 ? L"Game added" : std::to_wstring(added) + L" games added");
    redraw();
    if (!errors.empty()) problem(errors);
}

void App::browse() {
    std::vector<wchar_t> b(65536);
    OPENFILENAMEW o = {sizeof o};
    o.hwndOwner = window_;
    o.lpstrFilter = L"Mophun games (*.mpn, *.zip)\0*.mpn;*.zip\0All files\0*.*\0";
    o.lpstrFile = b.data();
    o.nMaxFile = DWORD(b.size());
    o.lpstrTitle = L"Add games";
    o.Flags = OFN_FILEMUSTEXIST | OFN_ALLOWMULTISELECT | OFN_EXPLORER | OFN_NOCHANGEDIR | OFN_HIDEREADONLY;
    if (!GetOpenFileNameW(&o)) return;
    std::vector<std::string> files;
    const std::wstring first = b.data();
    const wchar_t* p = b.data() + first.size() + 1;
    if (!*p) files.push_back(utf8(first));
    for (; *p; p += wcslen(p) + 1) files.push_back(utf8(first + L"\\" + p));
    add(files, false);
}

void App::openFolder(const std::string& path) {
    std::wstring w = wide(path);
    std::replace(w.begin(), w.end(), L'/', L'\\');
    ShellExecuteW(window_, L"open", w.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

static void item(HMENU m, int id, const wchar_t* label, bool checked = false, bool enabled = true) {
    AppendMenuW(m, MF_STRING | (checked ? MF_CHECKED : 0) | (enabled ? 0 : MF_GRAYED), UINT_PTR(id), label);
}

void App::optionsMenu() {
    HMENU menu = CreatePopupMenu();
    if (session_) {
        const Game& g = session_->game();
        HMENU phones = CreatePopupMenu(), rate = CreatePopupMenu();
        for (size_t i = 0; i < kDevices.size(); i++) {
            const DeviceProfile& d = kDevices[i];
            std::wstring label = wide(d.name) + L"\t" + std::to_wstring(d.width) + L" \u00D7 " + std::to_wstring(d.height);
            item(phones, CmdDevice + int(i), label.c_str(), int(i) == deviceFor(g));
        }
        const int fps = settings_.get("fps." + g.id, 30);
        for (int f : {15, 20, 30, 60}) item(rate, CmdFps + f, (std::to_wstring(f) + L" pictures per second").c_str(), f == fps);
        AppendMenuW(menu, MF_POPUP, UINT_PTR(phones), L"Phone model (restarts the game)");
        AppendMenuW(menu, MF_POPUP, UINT_PTR(rate), L"Speed limit for this game");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    }
    HMENU scale = CreatePopupMenu(), volume = CreatePopupMenu(), music = CreatePopupMenu();
    const wchar_t* modes[] = {L"Sharp, whole multiples", L"Fill the window", L"Fill the window, smooth"};
    for (int i = 0; i < 3; i++) item(scale, CmdScale + i, modes[i], settings_.get("scale", 0) == i);
    for (int v : {100, 80, 60, 40, 20, 0}) item(volume, CmdVolume + v, v ? (std::to_wstring(v) + L"%").c_str() : L"Off", settings_.get("volume", 80) == v);
    item(music, CmdMusic, L"Phone sound chip", !settings_.get("systemMusic", 0));
    item(music, CmdMusic + 1, L"Windows synthesizer", settings_.get("systemMusic", 0) != 0);
    AppendMenuW(menu, MF_POPUP, UINT_PTR(scale), L"Picture size");
    AppendMenuW(menu, MF_POPUP, UINT_PTR(volume), L"Volume");
    AppendMenuW(menu, MF_POPUP, UINT_PTR(music), L"Music");
    item(menu, CmdControls, L"Controls\u2026");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    item(menu, CmdFullscreen, L"Full screen\tF11", fullscreen_);
    if (session_) item(menu, CmdScreenshot, L"Take screenshot\tF12");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    item(menu, CmdGamesFolder, L"Open games folder");
    item(menu, CmdShotsFolder, L"Open screenshots folder");
    item(menu, CmdAbout, L"About Mophoenix");
    POINT p;
    GetCursorPos(&p);
    const int chosen = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, p.x, p.y, 0, window_, nullptr);
    DestroyMenu(menu);
    if (chosen) run(chosen);
}

void App::contextMenu(int index) {
    selected_ = index;
    redraw();
    HMENU menu = CreatePopupMenu();
    item(menu, CmdPlay, L"Play");
    item(menu, CmdShowFile, L"Show in folder");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    item(menu, CmdRemove, L"Remove from library\u2026");
    POINT p;
    GetCursorPos(&p);
    const int chosen = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, p.x, p.y, 0, window_, nullptr);
    DestroyMenu(menu);
    if (chosen) run(chosen, index);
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
        if (view_ == View::Game) toast(L"Press Esc or F11 to leave full screen");
    } else {
        SetWindowLongW(window_, GWL_STYLE, style | WS_OVERLAPPEDWINDOW);
        SetWindowPlacement(window_, &placement_);
        SetWindowPos(window_, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
    }
    redraw();
}

void App::screenshot() {
    if (!session_) return;
    const Picture p = session_->picture();
    const Bytes png = encodePng(p.pixels.data(), p.width, p.height, 3);
    char stamp[32];
    const std::time_t now = std::time(nullptr);
    std::tm t = {};
    localtime_s(&t, &now);
    std::strftime(stamp, sizeof stamp, "%Y-%m-%d %H-%M-%S", &t);
    const std::string file = library_.screenshotDir() + "/" + safeFileName(session_->game().title + " " + stamp) + ".png";
    toast(writeFile(file, png.data(), png.size()) ? L"Screenshot saved" : L"The screenshot could not be saved");
}

void App::about() {
    const std::wstring title = L"Mophoenix " + wide(MPX_VERSION);
    const std::wstring body = std::wstring(L"Plays games made for mophun, the mobile game platform of the early 2000s.\n\n"
                              L"Free software under the GNU GPL, version 3. It comes without games and without any warranty.\n\n<a href=\"") +
                              kUrl + L"\">Project page, help and updates</a>";
    TASKDIALOGCONFIG c = {sizeof c};
    c.hwndParent = window_;
    c.dwFlags = TDF_ENABLE_HYPERLINKS | TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW;
    c.dwCommonButtons = TDCBF_CLOSE_BUTTON;
    c.pszWindowTitle = L"About Mophoenix";
    c.hInstance = GetModuleHandleW(nullptr);
    c.pszMainIcon = MAKEINTRESOURCEW(1);
    c.pszMainInstruction = title.c_str();
    c.pszContent = body.c_str();
    c.pfCallback = [](HWND w, UINT m, WPARAM, LPARAM lp, LONG_PTR) -> HRESULT {
        if (m == TDN_HYPERLINK_CLICKED) ShellExecuteW(w, L"open", reinterpret_cast<LPCWSTR>(lp), nullptr, nullptr, SW_SHOWNORMAL);
        return S_OK;
    };
    TaskDialogIndirect(&c, nullptr, nullptr, nullptr);
}

void App::keepVisible() {
    if (!rt_) return;
    const float y = float(selected_ / columns()) * (kCardHeight + kGap), view = size_.height - kHeader - kMargin;
    if (y < scroll_) scroll_ = y;
    if (y + kCardHeight > scroll_ + view) scroll_ = y + kCardHeight - view;
}

void App::run(int command, int param) {
    const auto& games = library_.games();
    const bool validGame = param >= 0 && param < int(games.size());
    if (command >= CmdDevice && command < CmdDevice + int(kDevices.size()) && session_) {
        const std::string id = session_->game().id;
        settings_.set("device." + id, command - CmdDevice);
        play(id);
    } else if (command > CmdFps && command <= CmdFps + 60 && session_) {
        settings_.set("fps." + session_->game().id, command - CmdFps);
        session_->setMaxFps(command - CmdFps);
    } else if (command >= CmdVolume && command <= CmdVolume + 100) {
        settings_.set("volume", command - CmdVolume);
        if (session_) session_->audio().volume = command - CmdVolume;
    } else if (command >= CmdScale && command < CmdScale + 3) {
        settings_.set("scale", command - CmdScale);
    } else if (command == CmdMusic || command == CmdMusic + 1) {
        settings_.set("systemMusic", command - CmdMusic);
        updateMusic();
    }
    switch (command) {
    case CmdAdd: browse(); break;
    case CmdOptions: optionsMenu(); break;
    case CmdPlay:
        if (validGame) selected_ = param, play(games[size_t(param)].id);
        break;
    case CmdLibrary: leaveGame(); break;
    case CmdPause:
        if (session_ && session_->status() == Session::Status::Running) session_->setPaused(!session_->paused());
        break;
    case CmdSave:
    case CmdLoad:
        if (!session_) break;
        try {
            if (command == CmdSave) session_->saveState();
            else session_->loadState();
            toast(command == CmdSave ? L"State saved" : L"State loaded");
        } catch (const std::exception& e) {
            toast(wide(e.what()));
        }
        break;
    case CmdRestart:
        if (session_) play(std::string(session_->game().id));
        break;
    case CmdControls:
        if (view_ == View::Controls) break;
        controlsFrom_ = view_;
        view_ = View::Controls;
        chosen_ = -1;
        listening_ = false;
        down_.clear();
        if (session_) wasPaused_ = session_->paused(), session_->setPaused(true);
        break;
    case CmdChoose:
        chosen_ = param;
        listening_ = true;
        break;
    case CmdListen: listening_ = chosen_ >= 0; break;
    case CmdCancel: listening_ = false; break;
    case CmdUnbindKey:
    case CmdUnbindPad:
        if (chosen_ >= 0) (command == CmdUnbindKey ? keys_ : pads_).remove(size_t(chosen_), param);
        listening_ = false;
        break;
    case CmdResetKeys:
        listening_ = false;
        if (MessageBoxW(window_, L"Put all keys and gamepad buttons back to how they were at first?", L"Mophoenix",
                        MB_ICONQUESTION | MB_YESNO | MB_DEFBUTTON2) != IDYES)
            break;
        keys_.reset();
        pads_.reset();
        break;
    case CmdDone:
        listening_ = false;
        down_.clear();
        view_ = session_ ? controlsFrom_ : View::Library;
        if (session_) session_->setPaused(wasPaused_);
        break;
    case CmdFullscreen: setFullscreen(!fullscreen_); break;
    case CmdScreenshot: screenshot(); break;
    case CmdGamesFolder: openFolder(library_.gamesDir()); break;
    case CmdShotsFolder: openFolder(library_.screenshotDir()); break;
    case CmdAbout: about(); break;
    case CmdShowFile:
        if (validGame) {
            std::wstring w = wide(games[size_t(param)].path);
            std::replace(w.begin(), w.end(), L'/', L'\\');
            ShellExecuteW(window_, L"open", L"explorer.exe", (L"/select,\"" + w + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
        }
        break;
    case CmdRemove:
        if (validGame) {
            const std::wstring q = L"Remove \u201C" + wide(games[size_t(param)].title) + L"\u201D from the library?\n\nThe copy in the library is deleted. Your saves are kept.";
            if (MessageBoxW(window_, q.c_str(), L"Mophoenix", MB_ICONQUESTION | MB_YESNO | MB_DEFBUTTON2) != IDYES) break;
            try {
                library_.remove(std::string(games[size_t(param)].id));
            } catch (const std::exception& e) {
                problem(e.what());
            }
            selected_ = clampv(selected_, 0, std::max(0, int(library_.games().size()) - 1));
        }
        break;
    default: break;
    }
    updateInput();
    redraw();
}

void App::keyDown(int vk, bool repeat) {
    if (view_ == View::Controls) {
        if (repeat) return;
        const bool reserved = (vk >= VK_F1 && vk <= VK_F24) || vk == VK_LWIN || vk == VK_RWIN;
        if (vk == VK_ESCAPE) run(listening_ ? CmdCancel : CmdDone);
        else if (listening_ && reserved) toast(L"This key has another job. Pick a different one");
        else if (listening_) bind(keys_, vk, keyName(vk));
        else down_.insert(vk), redraw();
        return;
    }
    if (vk == VK_F11 && !repeat) return run(CmdFullscreen);
    if (view_ == View::Library) {
        const int count = int(library_.games().size());
        if (!count) return;
        int next = selected_;
        switch (vk) {
        case VK_LEFT: next--; break;
        case VK_RIGHT: next++; break;
        case VK_UP: next -= columns(); break;
        case VK_DOWN: next += columns(); break;
        case VK_RETURN:
            if (!repeat) run(CmdPlay, selected_);
            return;
        case VK_DELETE: return run(CmdRemove, selected_);
        case VK_ESCAPE: return setFullscreen(false);
        default: return;
        }
        if (next >= 0 && next < count) selected_ = next;
        keepVisible();
        redraw();
        return;
    }
    if (repeat) return;
    down_.insert(vk);
    updateInput();
    if (session_->status() != Session::Status::Running && vk == VK_RETURN) return run(CmdRestart);
    switch (vk) {
    case VK_F5: return run(CmdSave);
    case VK_F8: return run(CmdLoad);
    case VK_F12: return run(CmdScreenshot);
    case VK_ESCAPE:
        if (fullscreen_) setFullscreen(false);
        else run(CmdLibrary);
        return;
    case 'P':
    case VK_PAUSE:
        if (keys_.owner(vk) < 0) run(CmdPause);
        return;
    default: return;
    }
}

void App::tick() {
    const std::set<int> before = pad_;
    pad_ = GetForegroundWindow() == window_ ? readGamepads() : std::set<int>();
    auto pressed = [&](int code) { return pad_.count(code) && !before.count(code); };
    if (view_ == View::Library) {
        if (pressed(PadLeft) || pressed(StickLeft)) keyDown(VK_LEFT, false);
        if (pressed(PadRight) || pressed(StickRight)) keyDown(VK_RIGHT, false);
        if (pressed(PadUp) || pressed(StickUp)) keyDown(VK_UP, false);
        if (pressed(PadDown) || pressed(StickDown)) keyDown(VK_DOWN, false);
        if (pressed(PadA)) keyDown(VK_RETURN, false);
    } else if (view_ == View::Game) {
        if (pressed(PadStart) && pads_.owner(PadStart) < 0) run(CmdPause);
        if (pressed(PadBack) && pads_.owner(PadBack) < 0) run(CmdLibrary);
        updateInput();
    } else if (pad_ != before) {
        for (int code : pad_)
            if (listening_ && !before.count(code)) bind(pads_, code, wide(padName(code)));
        redraw();
    }
    const bool shake = view_ == View::Game && GetTickCount64() < rumbleUntil_;
    if (shake != rumbling_) rumble(rumbling_ = shake);
    if (toastUntil_ && GetTickCount64() >= toastUntil_) toastUntil_ = 0, redraw();
}

LRESULT App::handle(UINT m, WPARAM wp, LPARAM lp) {
    const float px = window_ ? dpi() / 96 : 1;
    switch (m) {
    case WM_PAINT: paint(); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_SIZE:
        if (rt_) rt_->Resize(D2D1::SizeU(LOWORD(lp), HIWORD(lp)));
        if (session_ && view_ == View::Game) {
            if (wp == SIZE_MINIMIZED && !session_->paused()) session_->setPaused(true), minimised_ = true;
            else if (wp != SIZE_MINIMIZED && minimised_) session_->setPaused(false), minimised_ = false;
        }
        redraw();
        return 0;
    case WM_DPICHANGED: {
        const RECT* r = reinterpret_cast<const RECT*>(lp);
        SetWindowPos(window_, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        discard();
        redraw();
        return 0;
    }
    case WM_GETMINMAXINFO: {
        MINMAXINFO* i = reinterpret_cast<MINMAXINFO*>(lp);
        i->ptMinTrackSize = {LONG(540 * px), LONG(440 * px)};
        return 0;
    }
    case WM_GAME_CHANGED:
        pending_ = false;
        if (view_ == View::Game) redraw();
        return 0;
    case WM_TIMER: tick(); return 0;
    case WM_MOUSEMOVE: {
        mouse_ = {float(GET_X_LPARAM(lp)) / px, float(GET_Y_LPARAM(lp)) / px};
        TRACKMOUSEEVENT t = {sizeof t, TME_LEAVE, window_, 0};
        TrackMouseEvent(&t);
        redraw();
        return 0;
    }
    case WM_MOUSELEAVE:
        mouse_ = {-1, -1};
        redraw();
        return 0;
    case WM_LBUTTONUP:
    case WM_RBUTTONUP: {
        mouse_ = {float(GET_X_LPARAM(lp)) / px, float(GET_Y_LPARAM(lp)) / px};
        const std::vector<Hot> hots = hots_;
        for (auto h = hots.rbegin(); h != hots.rend(); ++h)
            if (hot(h->area)) {
                if (m == WM_LBUTTONUP) run(h->command, h->param);
                else if (h->command == CmdPlay) contextMenu(h->param);
                return 0;
            }
        if (listening_) run(CmdCancel); // clicked beside everything
        return 0;
    }
    case WM_LBUTTONDBLCLK:
        if (view_ == View::Game && std::none_of(hots_.begin(), hots_.end(), [&](const Hot& h) { return hot(h.area); })) run(CmdFullscreen);
        return 0;
    case WM_MOUSEWHEEL:
        if (view_ == View::Library) scroll_ = clampv(scroll_ - float(GET_WHEEL_DELTA_WPARAM(wp)) * 0.8f, 0.f, maxScroll_), redraw();
        return 0;
    case WM_SYSKEYDOWN:
        if (wp == VK_RETURN && !(lp & (1 << 30))) return run(CmdFullscreen), 0;
        if (wp != VK_F10) break;
        [[fallthrough]];
    case WM_KEYDOWN: keyDown(int(wp), (lp & (1 << 30)) != 0); return 0;
    case WM_SYSCHAR: return 0; // no beep on Alt+Enter
    case WM_KEYUP:
    case WM_SYSKEYUP:
        if (down_.erase(int(wp))) updateInput();
        if (view_ == View::Controls) redraw();
        if (m == WM_SYSKEYUP) break;
        return 0;
    case WM_KILLFOCUS:
        down_.clear();
        updateInput();
        return 0;
    case WM_DROPFILES: {
        const HDROP drop = reinterpret_cast<HDROP>(wp);
        std::vector<std::string> files;
        const UINT count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
        for (UINT i = 0; i < count; i++) {
            std::wstring f(DragQueryFileW(drop, i, nullptr, 0) + 1, 0);
            DragQueryFileW(drop, i, f.data(), UINT(f.size()));
            f.pop_back();
            files.push_back(utf8(f));
        }
        DragFinish(drop);
        if (session_) leaveGame();
        view_ = View::Library;
        add(files, false);
        return 0;
    }
    case WM_CLOSE:
        leaveGame();
        if (!fullscreen_) {
            GetWindowPlacement(window_, &placement_);
            const RECT& r = placement_.rcNormalPosition;
            settings_.set("window.width", int(float(r.right - r.left) / px));
            settings_.set("window.height", int(float(r.bottom - r.top) / px));
            settings_.set("window.maximized", placement_.showCmd == SW_SHOWMAXIMIZED);
        }
        DestroyWindow(window_);
        return 0;
    case WM_ENDSESSION:
        if (wp) leaveGame();
        return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    default: break;
    }
    return DefWindowProcW(window_, m, wp, lp);
}

int App::run(HINSTANCE instance, int show, const std::wstring& file) {
    D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2d_.GetAddressOf());
    DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(dwrite_.GetAddressOf()));
    if (!d2d_ || !dwrite_) return MessageBoxW(nullptr, L"Direct2D is not available on this computer.", L"Mophoenix", MB_ICONERROR), 1;
    const struct { ComPtr<IDWriteTextFormat>* f; float size; DWRITE_FONT_WEIGHT weight; } fonts[] = {
        {std::addressof(big_), 26, DWRITE_FONT_WEIGHT_SEMI_BOLD}, {std::addressof(normal_), 14, DWRITE_FONT_WEIGHT_NORMAL},
        {std::addressof(strong_), 14, DWRITE_FONT_WEIGHT_SEMI_BOLD}, {std::addressof(small_), 12, DWRITE_FONT_WEIGHT_NORMAL}};
    for (auto& f : fonts) {
        dwrite_->CreateTextFormat(L"Segoe UI", nullptr, f.weight, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, f.size, L"", f.f->GetAddressOf());
        IDWriteTextFormat* t = f.f->Get();
        t->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        ComPtr<IDWriteInlineObject> dots;
        dwrite_->CreateEllipsisTrimmingSign(t, &dots);
        const DWRITE_TRIMMING trim = {DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
        t->SetTrimming(&trim, dots.Get());
    }

    darkMenus();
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
    const int w = std::min(int(float(settings_.get("window.width", 820)) * px), int(screen.right - screen.left));
    const int h = std::min(int(float(settings_.get("window.height", 760)) * px), int(screen.bottom - screen.top));
    CreateWindowExW(WS_EX_ACCEPTFILES, c.lpszClassName, L"Mophoenix", WS_OVERLAPPEDWINDOW, screen.left + (screen.right - screen.left - w) / 2,
                    screen.top + (screen.bottom - screen.top - h) / 2, w, h, nullptr, nullptr, instance, this);
    if (!window_) return 1;
    const BOOL dark = TRUE;
    DwmSetWindowAttribute(window_, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof dark);
    ShowWindow(window_, show == SW_SHOWDEFAULT || show == SW_SHOWNORMAL ? (settings_.get("window.maximized", 0) ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL) : show);
    SetTimer(window_, kTimer, 16, nullptr);

    if (!settings_.get("demoAdded", 0)) {
        settings_.set("demoAdded", 1);
        try {
            library_.addFile("Star Catcher.mpn", buildDemo());
        } catch (const std::exception&) {
        }
        redraw();
    }
    if (!file.empty()) add({utf8(file)}, true);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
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
