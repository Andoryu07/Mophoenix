// Mophoenix for Linux and other systems with SDL2: puts the interface into a
// window.
#include <SDL.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <map>
#include <utility>

#include "frontend.h"
#include "version.h"

using namespace mpx;

namespace {

std::string dataFolder() {
    if (const char* p = std::getenv("MOPHOENIX_HOME")) return p;
    if (const char* p = std::getenv("XDG_DATA_HOME")) return std::string(p) + "/mophoenix";
    const char* home = std::getenv("HOME");
    return std::string(home ? home : ".") + "/.local/share/mophoenix";
}

std::string fileUrl(const std::string& path) {
    static const char hex[] = "0123456789ABCDEF";
    std::string out = "file://";
    for (unsigned char c : path) {
        if (std::isalnum(c) || std::strchr("/-_.~", c)) out += char(c);
        else out += '%', out += hex[c >> 4], out += hex[c & 15];
    }
    return out;
}

// In the order of actions().
std::vector<Codes> keyboardDefaults() {
    std::vector<Codes> d = {{SDLK_UP}, {SDLK_DOWN}, {SDLK_LEFT}, {SDLK_RIGHT}, {SDLK_RETURN, SDLK_SPACE, SDLK_z}, {SDLK_x, SDLK_LCTRL}, {SDLK_c, SDLK_LSHIFT}};
    for (int i = 0; i < 9; i++) d.push_back({SDLK_1 + i, SDLK_KP_1 + i});
    d.push_back({SDLK_0, SDLK_KP_0});
    d.push_back({SDLK_KP_MULTIPLY, SDLK_MINUS});
    d.push_back({SDLK_KP_DIVIDE, SDLK_EQUALS});
    return d;
}
Nav navOf(SDL_Keycode k) {
    switch (k) {
    case SDLK_UP: return Nav::Up;
    case SDLK_DOWN: return Nav::Down;
    case SDLK_LEFT: return Nav::Left;
    case SDLK_RIGHT: return Nav::Right;
    case SDLK_RETURN: case SDLK_KP_ENTER: return Nav::Enter;
    case SDLK_ESCAPE: return Nav::Esc;
    case SDLK_DELETE: return Nav::Delete;
    case SDLK_INSERT: return Nav::Insert;
    case SDLK_HOME: return Nav::Home;
    case SDLK_END: return Nav::End;
    case SDLK_PAGEUP: return Nav::PageUp;
    case SDLK_PAGEDOWN: return Nav::PageDown;
    case SDLK_F2: return Nav::F2;
    case SDLK_F3: case SDLK_APPLICATION: return Nav::F3;
    case SDLK_F5: return Nav::F5;
    case SDLK_F8: return Nav::F8;
    case SDLK_F11: return Nav::F11;
    case SDLK_F12: return Nav::F12;
    case SDLK_LGUI: case SDLK_RGUI: return Nav::Reserved;
    case SDLK_TAB: return Nav::Tab;
    case SDLK_PAUSE: return Nav::Pause;
    case SDLK_p: return Nav::P;
    case SDLK_KP_0: return Nav::Digit0;
    default: break;
    }
    if (k >= SDLK_F1 && k <= SDLK_F12) return Nav::Reserved;
    if (k >= SDLK_0 && k <= SDLK_9) return Nav(int(Nav::Digit0) + int(k - SDLK_0));
    if (k >= SDLK_KP_1 && k <= SDLK_KP_9) return Nav(int(Nav::Digit1) + int(k - SDLK_KP_1));
    return Nav::None;
}

class App final : public Host {
public:
    int run(const std::string& file, int quitAfter);

    void gameChanged() override { redraw_ = true; }
    void vibrate(int ms) override { rumble_ = ms; }
    void refresh() override { redraw_ = true; }
    void setTitle(const std::string& title) override {
        if (window_) SDL_SetWindowTitle(window_, title.empty() ? "Mophoenix" : (title + " - Mophoenix").c_str());
    }
    void connect(Session* session) override { // changed only while the audio callback is locked out
        if (audio_) SDL_LockAudioDevice(audio_);
        session_ = session;
        if (audio_) SDL_UnlockAudioDevice(audio_);
    }
    std::string keyName(int code) override {
        const std::string s = SDL_GetKeyName(SDL_Keycode(code));
        return s.empty() ? "Key " + std::to_string(code) : s;
    }
    bool browse() override { return false; }
    void openFolder(const std::string& path) override { SDL_OpenURL(fileUrl(path).c_str()); }
    void showFile(const std::string& path) override { openFolder(path.substr(0, path.find_last_of('/'))); }
    void openPage(const std::string& url) override { SDL_OpenURL(url.c_str()); }
    void copy(const std::string& s) override { SDL_SetClipboardText(s.c_str()); }
    std::string copied() override {
        char* p = SDL_GetClipboardText();
        const std::string s = p ? p : "";
        SDL_free(p);
        return s;
    }
    bool fullscreen() const override { return fullscreen_; }
    void setFullscreen(bool on) override {
        fullscreen_ = on;
        SDL_SetWindowFullscreen(window_, on ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
    }
    void quit() override { quit_ = true; }
    bool battery(int& percent, bool& charging) override {
        const SDL_PowerState s = SDL_GetPowerInfo(nullptr, &percent);
        charging = s == SDL_POWERSTATE_CHARGING || s == SDL_POWERSTATE_CHARGED;
        return (charging || s == SDL_POWERSTATE_ON_BATTERY) && percent >= 0;
    }

private:
    void event(const SDL_Event& e);
    void draw();
    int zoom() const;
    void toCanvas(int& x, int& y) const;
    std::set<int> readPads() const;
    static void SDLCALL sound(void* self, Uint8* out, int bytes) {
        App* a = static_cast<App*>(self);
        if (a->session_) a->session_->audio().render(reinterpret_cast<s16*>(out), bytes / 4);
        else std::memset(out, 0, size_t(bytes));
    }

    // A texture that is made again when its size changes
    struct Texture {
        SDL_Texture* t = nullptr;
        int w = 0, h = 0;
        SDL_Texture* update(SDL_Renderer* r, const Color* pixels, int width, int height);
    };

    SDL_Window* window_ = nullptr;
    SDL_Renderer* renderer_ = nullptr;
    Texture canvas_, game_;
    SDL_AudioDeviceID audio_ = 0;
    Session* session_ = nullptr;
    std::map<SDL_JoystickID, SDL_GameController*> pads_;
    std::atomic<bool> redraw_{true};
    std::atomic<int> rumble_{-1};
    bool quit_ = false, fullscreen_ = false;
    std::vector<std::string> dropped_;
    std::unique_ptr<Frontend> ui_;
};

SDL_Texture* App::Texture::update(SDL_Renderer* r, const Color* pixels, int width, int height) {
    if (!t || w != width || h != height) {
        if (t) SDL_DestroyTexture(t);
        t = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, width, height);
        w = width, h = height;
    }
    if (t) SDL_UpdateTexture(t, nullptr, pixels, width * 4);
    return t;
}

int App::zoom() const {
    int w = 0, h = 0, pw = 0, ph = 0; // they differ on high resolution displays
    SDL_GetWindowSize(window_, &w, &h);
    SDL_GetRendererOutputSize(renderer_, &pw, &ph);
    const int normal = std::max(1, int(std::lround(2.0 * pw / std::max(1, w))));
    return std::max(normal, std::min(pw / 480, ph / 340)); // bigger in big windows
}

void App::toCanvas(int& x, int& y) const {
    int w = 0, h = 0, pw = 0, ph = 0;
    SDL_GetWindowSize(window_, &w, &h);
    SDL_GetRendererOutputSize(renderer_, &pw, &ph);
    x = x * pw / std::max(1, w) / zoom();
    y = y * ph / std::max(1, h) / zoom();
}

void App::draw() {
    int w = 0, h = 0;
    SDL_GetRendererOutputSize(renderer_, &w, &h);
    if (w <= 0 || h <= 0) return;
    const int k = zoom();
    const Frontend::Frame& f = ui_->draw((w + k - 1) / k, (h + k - 1) / k);
    auto colour = [&](Color c) { SDL_SetRenderDrawColor(renderer_, Uint8(c >> 16), Uint8(c >> 8), Uint8(c), 255); };
    colour(ui_->theme().back);
    SDL_RenderClear(renderer_);
    if (f.hasGame) {
        const SDL_Rect area = {f.area.x * k, f.area.y * k, std::min(w - f.area.x * k, f.area.w * k), std::min(h - f.area.y * k, f.area.h * k)};
        colour(f.surround);
        SDL_RenderFillRect(renderer_, &area);
        double s = std::min(double(area.w) / f.game.width, double(area.h) / f.game.height);
        if (f.scaling == 0 && s >= 1) s = std::floor(s);
        const int gw = int(std::lround(f.game.width * s)), gh = int(std::lround(f.game.height * s));
        const SDL_Rect to = {area.x + (area.w - gw) / 2, area.y + (area.h - gh) / 2, gw, gh};
        ui_->placeGame(double(to.x) / k, double(to.y) / k, double(to.w) / k, double(to.h) / k);
        if (SDL_Texture* t = game_.update(renderer_, f.game.pixels.data(), f.game.width, f.game.height)) {
            SDL_SetTextureScaleMode(t, f.scaling == 2 ? SDL_ScaleModeLinear : SDL_ScaleModeNearest);
            SDL_RenderCopy(renderer_, t, nullptr, &to);
        }
    }
    if (SDL_Texture* t = canvas_.update(renderer_, f.canvas->pixels.data(), f.canvas->width, f.canvas->height)) {
        SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND); // the game shows through
        const SDL_Rect to = {0, 0, f.canvas->width * k, f.canvas->height * k};
        SDL_RenderCopy(renderer_, t, nullptr, &to);
    }
    SDL_RenderPresent(renderer_);
}

std::set<int> App::readPads() const {
    static const std::pair<SDL_GameControllerButton, int> buttons[] = {
        {SDL_CONTROLLER_BUTTON_DPAD_UP, PadUp}, {SDL_CONTROLLER_BUTTON_DPAD_DOWN, PadDown}, {SDL_CONTROLLER_BUTTON_DPAD_LEFT, PadLeft},
        {SDL_CONTROLLER_BUTTON_DPAD_RIGHT, PadRight}, {SDL_CONTROLLER_BUTTON_A, PadA}, {SDL_CONTROLLER_BUTTON_B, PadB},
        {SDL_CONTROLLER_BUTTON_X, PadX}, {SDL_CONTROLLER_BUTTON_Y, PadY}, {SDL_CONTROLLER_BUTTON_LEFTSHOULDER, PadLB},
        {SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, PadRB}, {SDL_CONTROLLER_BUTTON_BACK, PadBack}, {SDL_CONTROLLER_BUTTON_START, PadStart},
        {SDL_CONTROLLER_BUTTON_LEFTSTICK, PadLS}, {SDL_CONTROLLER_BUTTON_RIGHTSTICK, PadRS}};
    std::set<int> out;
    for (auto& p : pads_) {
        SDL_GameController* c = p.second;
        for (auto& b : buttons)
            if (SDL_GameControllerGetButton(c, b.first)) out.insert(b.second);
        auto axis = [&](SDL_GameControllerAxis a, int low, int high) {
            const int v = SDL_GameControllerGetAxis(c, a);
            if (v > 12000) out.insert(high);
            if (v < -12000) out.insert(low);
        };
        axis(SDL_CONTROLLER_AXIS_LEFTX, StickLeft, StickRight);
        axis(SDL_CONTROLLER_AXIS_LEFTY, StickUp, StickDown);
        axis(SDL_CONTROLLER_AXIS_RIGHTX, Stick2Left, Stick2Right);
        axis(SDL_CONTROLLER_AXIS_RIGHTY, Stick2Up, Stick2Down);
        axis(SDL_CONTROLLER_AXIS_TRIGGERLEFT, PadLT, PadLT);
        axis(SDL_CONTROLLER_AXIS_TRIGGERRIGHT, PadRT, PadRT);
    }
    return out;
}

void App::event(const SDL_Event& e) {
    switch (e.type) {
    case SDL_QUIT: quit_ = true; break;
    case SDL_KEYDOWN:
        if (e.key.keysym.sym == SDLK_RETURN && (e.key.keysym.mod & KMOD_ALT)) ui_->keyDown(SDLK_F11, Nav::F11, e.key.repeat != 0);
        else ui_->keyDown(e.key.keysym.sym, navOf(e.key.keysym.sym), e.key.repeat != 0);
        break;
    case SDL_KEYUP: ui_->keyUp(e.key.keysym.sym); break;
    case SDL_WINDOWEVENT:
        redraw_ = true;
        if (e.window.event == SDL_WINDOWEVENT_FOCUS_LOST) ui_->releaseKeys();
        if (e.window.event == SDL_WINDOWEVENT_LEAVE) ui_->mouseMove(-1, -1);
        if (e.window.event == SDL_WINDOWEVENT_MINIMIZED) ui_->setMinimised(true);
        if (e.window.event == SDL_WINDOWEVENT_RESTORED) ui_->setMinimised(false);
        break;
    case SDL_MOUSEMOTION: {
        int x = e.motion.x, y = e.motion.y;
        toCanvas(x, y);
        ui_->mouseMove(x, y);
        break;
    }
    case SDL_MOUSEBUTTONDOWN: {
        int x = e.button.x, y = e.button.y;
        toCanvas(x, y);
        if (e.button.button != SDL_BUTTON_LEFT) break;
        SDL_CaptureMouse(SDL_TRUE); // so that it also ends outside
        ui_->press(x, y);
        break;
    }
    case SDL_MOUSEBUTTONUP: {
        int x = e.button.x, y = e.button.y;
        toCanvas(x, y);
        if (e.button.button == SDL_BUTTON_LEFT) SDL_CaptureMouse(SDL_FALSE), ui_->release();
        if (e.button.button == SDL_BUTTON_RIGHT) ui_->rightClick(x, y);
        if (e.button.button == SDL_BUTTON_LEFT) {
            if (e.button.clicks == 2) ui_->doubleClick(x, y);
            ui_->click(x, y);
        }
        break;
    }
    case SDL_MOUSEWHEEL:
        if (e.wheel.y) ui_->wheel(e.wheel.y > 0 ? 1 : -1);
        break;
    case SDL_DROPFILE:
        dropped_.push_back(e.drop.file);
        SDL_free(e.drop.file);
        break;
    case SDL_DROPCOMPLETE:
        if (!dropped_.empty()) ui_->add(std::exchange(dropped_, {}), false);
        break;
    case SDL_CONTROLLERDEVICEADDED:
        if (SDL_GameController* c = SDL_GameControllerOpen(e.cdevice.which)) pads_[SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(c))] = c;
        break;
    case SDL_CONTROLLERDEVICEREMOVED:
        if (pads_.count(e.cdevice.which)) SDL_GameControllerClose(pads_[e.cdevice.which]), pads_.erase(e.cdevice.which);
        break;
    default: break;
    }
}

int App::run(const std::string& file, int quitAfter) {
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER) != 0) return std::cerr << SDL_GetError() << "\n", 1;
    window_ = SDL_CreateWindow("Mophoenix", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, 804, 720, SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
    if (window_) SDL_SetWindowMinimumSize(window_, Frontend::kMinWidth * 2, Frontend::kMinHeight * 2);
    if (window_) renderer_ = SDL_CreateRenderer(window_, -1, SDL_RENDERER_PRESENTVSYNC);
    if (window_ && !renderer_) renderer_ = SDL_CreateRenderer(window_, -1, SDL_RENDERER_SOFTWARE);
    if (!renderer_) return std::cerr << SDL_GetError() << "\n", 1;
    if (SDL_InitSubSystem(SDL_INIT_AUDIO) == 0) {
        SDL_AudioSpec want = {}, got;
        want.freq = kSampleRate;
        want.format = AUDIO_S16SYS;
        want.channels = 2;
        want.samples = 1024;
        want.callback = sound;
        want.userdata = this;
        audio_ = SDL_OpenAudioDevice(nullptr, 0, &want, &got, 0);
        if (audio_) SDL_PauseAudioDevice(audio_, 0);
    }
    if (!audio_) std::cerr << "No sound: " << SDL_GetError() << "\n";
    ui_ = std::make_unique<Frontend>(*this, dataFolder(), keyboardDefaults(), MPX_VERSION);
    if (!file.empty()) ui_->add({file}, true);

    const Uint32 started = SDL_GetTicks();
    while (!quit_) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) event(e);
        ui_->setPads(readPads(), !pads_.empty());
        const int ms = rumble_.exchange(-1);
        for (auto& p : pads_)
            if (ms >= 0) SDL_GameControllerRumble(p.second, ms ? 40000 : 0, ms ? 40000 : 0, Uint32(std::min(ms, 3000)));
        ui_->tick();
        if (redraw_.exchange(false)) draw();
        SDL_Delay(8);
        if (quitAfter && SDL_GetTicks() - started > Uint32(quitAfter)) {
            // Used by the automatic tests: show that the game is alive, then leave.
            const bool ok = file.empty() || (session_ && session_->status() == Session::Status::Running);
            if (session_) ui_->keyDown(SDLK_F12, Nav::F12, false);
            quit_ = true;
            if (!ok) {
                std::cerr << "The game is not running" << (session_ ? ": " + session_->error() : "") << "\n";
                ui_.reset();
                return 1;
            }
        }
    }
    ui_.reset(); // before the sound it uses
    if (audio_) SDL_CloseAudioDevice(audio_);
    SDL_Quit();
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    std::string file;
    int quitAfter = 0;
    for (int i = 1; i < argc; i++) {
        const std::string a = argv[i];
        if (a == "--quit-after" && i + 1 < argc) quitAfter = std::atoi(argv[++i]);
        else if (a == "--help" || a == "-h") return std::cout << "Usage: mophoenix [GAME.mpn | FILE.zip | FILE.sis | FILE.cab]\n", 0;
        else file = a;
    }
    try {
        return App().run(file, quitAfter);
    } catch (const std::exception& e) {
        std::cerr << e.what() << "\n";
        return 1;
    }
}
