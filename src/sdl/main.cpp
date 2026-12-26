// Mophoenix for Linux and other systems with SDL2. The library is a plain
// list drawn with the emulator's own font.
#include <SDL.h>

#include <algorithm>
#include <cstdlib>
#include <ctime>
#include <iostream>
#include <map>

#include "controls_view.h"
#include "demo.h"
#include "library.h"
#include "png.h"
#include "session.h"
#include "settings.h"

using namespace mpx;

namespace {

std::string dataFolder() {
    if (const char* p = std::getenv("MOPHOENIX_HOME")) return p;
    if (const char* p = std::getenv("XDG_DATA_HOME")) return std::string(p) + "/mophoenix";
    const char* home = std::getenv("HOME");
    return std::string(home ? home : ".") + "/.local/share/mophoenix";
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
std::string keyName(int code) {
    const std::string s = SDL_GetKeyName(SDL_Keycode(code));
    return s.empty() ? "Key " + std::to_string(code) : s;
}

class App {
public:
    App() : library_(dataFolder()), settings_(dataFolder() + "/settings.ini") {}
    int run(const std::string& file, int quitAfter);

private:
    void play(const std::string& id);
    void leave();
    void add(const std::string& file, bool start);
    void event(const SDL_Event& e);
    void key(SDL_Keycode k);
    void updateInput();
    std::set<int> readPads() const;
    void openControls();
    void closeControls();
    bool toCanvas(int x, int y, int& cx, int& cy) const;
    void draw();
    void drawLibrary();
    void show(const std::vector<Color>& pixels, int w, int h);
    void toast(const std::string& s) { toast_ = s, toastUntil_ = SDL_GetTicks() + 3000; }
    void screenshot();
    static void SDLCALL sound(void* self, Uint8* out, int bytes) {
        App* a = static_cast<App*>(self);
        if (a->session_) a->session_->audio().render(reinterpret_cast<s16*>(out), bytes / 4);
        else std::memset(out, 0, size_t(bytes));
    }

    Library library_;
    Settings settings_;
    std::unique_ptr<Session> session_; // only changed while the audio callback is locked out
    SDL_Window* window_ = nullptr;
    SDL_Renderer* renderer_ = nullptr;
    SDL_Texture* texture_ = nullptr;
    int textureW_ = 0, textureH_ = 0;
    SDL_AudioDeviceID audio_ = 0;
    std::map<SDL_JoystickID, SDL_GameController*> pads_;
    std::set<int> down_, held_; // keys and gamepad buttons
    Bindings keys_{settings_, "key.", keyboardDefaults()}, padKeys_{settings_, "pad.", padDefaults()};
    ControlsView controls_{keys_, padKeys_, keyName};
    bool inControls_ = false, wasPaused_ = false;
    SDL_Rect canvas_ = {}; // where show() put the picture
    std::vector<std::pair<SDL_Rect, int>> rows_; // games on screen; -1 is the controls button
    int selected_ = 0;
    bool quit_ = false, fullscreen_ = false;
    std::string toast_;
    Uint32 toastUntil_ = 0;
};

void App::play(const std::string& id) {
    leave();
    const Game* found = library_.find(id);
    if (!found) return;
    try {
        Session::Options o;
        o.device = settings_.get("device." + id, found->device);
        o.maxFps = std::max(1, settings_.get("fps." + id, 30));
        auto s = std::make_unique<Session>(library_, *found, o);
        s->audio().volume = settings_.get("volume", 80);
        SDL_LockAudioDevice(audio_);
        session_ = std::move(s);
        SDL_UnlockAudioDevice(audio_);
        SDL_SetWindowTitle(window_, (found->title + " - Mophoenix").c_str());
    } catch (const std::exception& e) {
        toast(e.what());
    }
}

void App::leave() {
    if (!session_) return;
    SDL_LockAudioDevice(audio_);
    std::unique_ptr<Session> old = std::move(session_);
    SDL_UnlockAudioDevice(audio_);
    SDL_SetWindowTitle(window_, "Mophoenix");
}

void App::add(const std::string& file, bool start) {
    try {
        const std::string id = library_.add(file);
        for (size_t i = 0; i < library_.games().size(); i++)
            if (library_.games()[i].id == id) selected_ = int(i);
        if (start) play(id);
        else toast("Game added");
    } catch (const std::exception& e) {
        toast(e.what());
    }
}

void App::screenshot() {
    const Picture p = session_->picture();
    const Bytes png = encodePng(p.pixels.data(), p.width, p.height, 3);
    char stamp[32];
    const std::time_t now = std::time(nullptr);
    std::strftime(stamp, sizeof stamp, "%Y-%m-%d %H-%M-%S", std::localtime(&now));
    const std::string file = library_.screenshotDir() + "/" + safeFileName(session_->game().title + " " + stamp) + ".png";
    toast(writeFile(file, png.data(), png.size()) ? "Screenshot saved" : "The screenshot could not be saved");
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

void App::updateInput() {
    const std::set<int> before = held_;
    held_ = readPads();
    auto pressed = [&](int code) { return held_.count(code) && !before.count(code); };
    if (inControls_) {
        for (int code : held_)
            if (!before.count(code)) controls_.press(code, true);
        return;
    }
    if (!session_) {
        if (pressed(PadUp) || pressed(StickUp)) key(SDLK_UP);
        if (pressed(PadDown) || pressed(StickDown)) key(SDLK_DOWN);
        if (pressed(PadA)) key(SDLK_RETURN);
        return;
    }
    if (pressed(PadStart) && padKeys_.owner(PadStart) < 0) session_->setPaused(!session_->paused());
    if (pressed(PadBack) && padKeys_.owner(PadBack) < 0) return leave();
    Input in;
    keys_.apply(down_, in);
    padKeys_.apply(held_, in);
    session_->setInput(in);
    session_->setFast((down_.count(SDLK_TAB) && keys_.owner(SDLK_TAB) < 0) || (held_.count(PadRT) && padKeys_.owner(PadRT) < 0));
}

void App::openControls() {
    if (session_) wasPaused_ = session_->paused(), session_->setInput({}), session_->setPaused(true);
    controls_.open();
    inControls_ = true;
    down_.clear();
}

void App::closeControls() {
    if (session_) session_->setPaused(wasPaused_);
    inControls_ = false;
    down_.clear();
}

bool App::toCanvas(int x, int y, int& cx, int& cy) const {
    int ww = 1, wh = 1, rw = 1, rh = 1; // they differ on high resolution displays
    SDL_GetWindowSize(window_, &ww, &wh);
    SDL_GetRendererOutputSize(renderer_, &rw, &rh);
    if (canvas_.w <= 0 || canvas_.h <= 0 || ww <= 0 || wh <= 0) return false;
    cx = (x * rw / ww - canvas_.x) * textureW_ / canvas_.w;
    cy = (y * rh / wh - canvas_.y) * textureH_ / canvas_.h;
    return true;
}

void App::key(SDL_Keycode k) {
    const int count = int(library_.games().size());
    if (k == SDLK_F11) {
        fullscreen_ = !fullscreen_;
        SDL_SetWindowFullscreen(window_, fullscreen_ ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
        return;
    }
    if (inControls_) {
        const bool reserved = k >= SDLK_F1 && k <= SDLK_F12;
        if (k == SDLK_ESCAPE) controls_.back();
        else if (controls_.listening() && reserved) toast("This key has another job. Pick a different one");
        else if (controls_.press(k, false)) down_.clear(); // light up only on the next press
        return;
    }
    if (k == SDLK_F2) return openControls();
    if (!session_) {
        if (k == SDLK_UP && selected_ > 0) selected_--;
        if (k == SDLK_DOWN && selected_ + 1 < count) selected_++;
        if ((k == SDLK_RETURN || k == SDLK_SPACE) && selected_ < count) play(std::string(library_.games()[size_t(selected_)].id));
        if (k == SDLK_ESCAPE) quit_ = true;
        return;
    }
    try {
        switch (k) {
        case SDLK_ESCAPE: leave(); break;
        case SDLK_p:
            if (keys_.owner(k) < 0) session_->setPaused(!session_->paused());
            break;
        case SDLK_F5: session_->saveState(), toast("State saved"); break;
        case SDLK_F8: session_->loadState(), toast("State loaded"); break;
        case SDLK_F12: screenshot(); break;
        case SDLK_RETURN:
            if (session_->status() != Session::Status::Running) play(std::string(session_->game().id));
            break;
        default: break;
        }
    } catch (const std::exception& e) {
        toast(e.what());
    }
}

void App::event(const SDL_Event& e) {
    switch (e.type) {
    case SDL_QUIT: quit_ = true; break;
    case SDL_KEYDOWN:
        if (e.key.repeat && (session_ || inControls_)) break;
        down_.insert(e.key.keysym.sym);
        key(e.key.keysym.sym);
        break;
    case SDL_KEYUP: down_.erase(e.key.keysym.sym); break;
    case SDL_WINDOWEVENT:
        if (e.window.event == SDL_WINDOWEVENT_FOCUS_LOST) down_.clear();
        break;
    case SDL_DROPFILE:
        leave();
        inControls_ = false;
        add(e.drop.file, false);
        SDL_free(e.drop.file);
        break;
    case SDL_CONTROLLERDEVICEADDED:
        if (SDL_GameController* c = SDL_GameControllerOpen(e.cdevice.which))
            pads_[SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(c))] = c;
        break;
    case SDL_CONTROLLERDEVICEREMOVED:
        if (pads_.count(e.cdevice.which)) SDL_GameControllerClose(pads_[e.cdevice.which]), pads_.erase(e.cdevice.which);
        break;
    case SDL_MOUSEMOTION: {
        int x = 0, y = 0;
        if (inControls_ && toCanvas(e.motion.x, e.motion.y, x, y)) controls_.move(x, y);
        break;
    }
    case SDL_MOUSEBUTTONUP: {
        int x = 0, y = 0;
        if (e.button.button != SDL_BUTTON_LEFT || !toCanvas(e.button.x, e.button.y, x, y)) break;
        if (inControls_) {
            controls_.click(x, y);
        } else if (!session_) {
            const SDL_Point at = {x, y};
            const auto rows = rows_;
            for (auto& row : rows)
                if (SDL_PointInRect(&at, &row.first)) {
                    if (row.second < 0) openControls();
                    else selected_ = row.second, key(SDLK_RETURN);
                    break;
                }
        }
        break;
    }
    default: break;
    }
}

void App::show(const std::vector<Color>& pixels, int w, int h) {
    if (!texture_ || w != textureW_ || h != textureH_) {
        if (texture_) SDL_DestroyTexture(texture_);
        texture_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, w, h);
        textureW_ = w;
        textureH_ = h;
    }
    int ww = 0, wh = 0;
    SDL_GetRendererOutputSize(renderer_, &ww, &wh);
    double scale = std::min(double(ww) / w, double(wh) / h);
    if (scale >= 1 && settings_.get("scale", 0) == 0) scale = double(int(scale));
    const int dw = int(w * scale), dh = int(h * scale);
    const SDL_Rect to = {(ww - dw) / 2, (wh - dh) / 2, dw, dh};
    canvas_ = to;
    SDL_UpdateTexture(texture_, nullptr, pixels.data(), w * 4);
    SDL_RenderCopy(renderer_, texture_, nullptr, &to);
}

void App::drawLibrary() {
    Screen s(256, 208);
    const FontRequest small{11, false, false, false, false}, large{18, false, false, false, false};
    s.clear(rgb(20, 22, 29));
    auto text = [&](int x, int y, const std::string& t, const FontRequest& f, Color c) { s.text(x, y, decodeUtf8(t), builtinFont(), f, c); };
    text(10, 8, "Mophoenix", large, rgb(255, 122, 42));
    rows_.clear();
    rows_.push_back({SDL_Rect{178, 7, 72, 17}, -1});
    s.fillRect(178, 7, 249, 23, rgb(42, 47, 61));
    text(184, 12, "Controls F2", small, rgb(241, 243, 249));
    const auto& games = library_.games();
    const int rows = 13, first = clampv(selected_ - rows / 2, 0, std::max(0, int(games.size()) - rows));
    for (int i = first; i < int(games.size()) && i < first + rows; i++) {
        const int y = 34 + (i - first) * 12;
        const bool active = i == selected_;
        if (active) s.fillRect(6, y - 1, 250, y + 11, rgb(255, 122, 42));
        rows_.push_back({SDL_Rect{6, y - 1, 245, 12}, i});
        const Game& g = games[size_t(i)];
        text(10, y, g.title + (g.version != g.title ? "  (" + g.version + ")" : ""), small, active ? rgb(20, 12, 4) : rgb(241, 243, 249));
    }
    text(10, 194, games.size() > 1 ? "Enter: play   Esc: quit   Drop files to add" : "Drop your .mpn or .zip games here", small, rgb(154, 163, 184));
    show(s.pixels, s.width, s.height);
}

void App::draw() {
    SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 255);
    SDL_RenderClear(renderer_);
    if (inControls_) {
        Screen s(ControlsView::kWidth, ControlsView::kHeight);
        const Picture p = session_ ? session_->picture() : Picture();
        controls_.draw(s, down_, held_, session_ ? &p : nullptr);
        show(s.pixels, s.width, s.height);
        const std::string message = controls_.takeMessage();
        if (!message.empty()) toast(message);
        if (controls_.done()) closeControls();
    } else if (session_) {
        const Picture p = session_->picture();
        show(p.pixels, p.width, p.height);
        if (session_->status() == Session::Status::Failed) toast(session_->error() + " (Enter: play again, Esc: library)");
        else if (session_->status() == Session::Status::Ended) toast("The game has ended (Enter: play again, Esc: library)");
        else if (session_->paused()) toast("Paused (P: continue)");
    } else {
        drawLibrary();
    }
    if (SDL_GetTicks() < toastUntil_) {
        const std::vector<u32> t = decodeUtf8(toast_);
        const FontRequest font{11, false, false, false, false};
        Screen s(textWidth(t, builtinFont(), font) + 10, 15);
        s.clear(rgb(0, 0, 0));
        s.text(5, 3, t, builtinFont(), font, rgb(255, 255, 255));
        int ww = 0, wh = 0;
        SDL_GetRendererOutputSize(renderer_, &ww, &wh);
        const double scale = std::min(2.0, double(ww) / s.width);
        const int dw = int(s.width * scale), dh = int(s.height * scale);
        const SDL_Rect to = {(ww - dw) / 2, wh - dh - 12, dw, dh};
        if (SDL_Texture* x = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, s.width, s.height)) {
            SDL_UpdateTexture(x, nullptr, s.pixels.data(), s.width * 4);
            SDL_RenderCopy(renderer_, x, nullptr, &to);
            SDL_DestroyTexture(x);
        }
    }
    SDL_RenderPresent(renderer_);
}

int App::run(const std::string& file, int quitAfter) {
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER) != 0) return std::cerr << SDL_GetError() << "\n", 1;
    window_ = SDL_CreateWindow("Mophoenix", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, 768, 672, SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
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
    if (!settings_.get("demoAdded", 0)) {
        settings_.set("demoAdded", 1);
        library_.addFile("Star Catcher.mpn", buildDemo());
    }
    if (!file.empty()) add(file, true);

    const Uint32 started = SDL_GetTicks();
    while (!quit_) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) event(e);
        updateInput();
        draw();
        SDL_Delay(8);
        if (quitAfter && SDL_GetTicks() - started > Uint32(quitAfter)) {
            // Used by the automatic tests: show that the game is alive, then leave.
            const bool ok = file.empty() || (session_ && session_->status() == Session::Status::Running);
            if (session_) screenshot();
            leave();
            quit_ = true;
            if (!ok) return std::cerr << "The game is not running: " << toast_ << "\n", 1;
        }
    }
    leave();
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
        else if (a == "--help" || a == "-h") return std::cout << "Usage: mophoenix [GAME.mpn | GAMES.zip]\n", 0;
        else file = a;
    }
    try {
        return App().run(file, quitAfter);
    } catch (const std::exception& e) {
        std::cerr << e.what() << "\n";
        return 1;
    }
}
