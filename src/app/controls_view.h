// The controls screen for systems without a native user interface: a phone to
// click on, drawn with the emulator's own graphics.
#pragma once
#include <functional>
#include <utility>

#include "bindings.h"
#include "library.h"

namespace mpx {

class ControlsView {
public:
    using NameOf = std::string (*)(int);
    ControlsView(Bindings& keys, Bindings& pads, NameOf keyName) : keys_(keys), pads_(pads), keyName_(keyName) {}

    static constexpr int kWidth = 384, kHeight = 330;
    void open();
    // `down` and `pads` are the inputs held right now, `game` may be null.
    void draw(Screen& s, const std::set<int>& down, const std::set<int>& pads, const Picture* game);
    void move(int x, int y) { mouseX_ = x, mouseY_ = y; }
    void click(int x, int y);
    // An input for the chosen button. False if none was asked for.
    bool press(int code, bool pad);
    void back(); // Esc: stop waiting for a key, or leave
    bool listening() const { return listening_; }
    bool done() const { return done_; }
    // Something worth telling, once.
    std::string takeMessage() { return std::exchange(message_, std::string()); }

private:
    struct Hot {
        int x0, y0, x1, y1;
        std::function<void()> run;
    };
    bool over(int x0, int y0, int x1, int y1) const { return mouseX_ >= x0 && mouseX_ <= x1 && mouseY_ >= y0 && mouseY_ <= y1; }
    int button(Screen& s, const std::string& label, int x, int y, bool primary, std::function<void()> run); // returns the width
    int chips(Screen& s, Bindings& b, int y, bool pad);

    Bindings &keys_, &pads_;
    NameOf keyName_;
    std::vector<Hot> hots_;
    int chosen_ = -1, mouseX_ = -1, mouseY_ = -1;
    bool listening_ = false, done_ = false, askReset_ = false;
    std::string message_;
};

} // namespace mpx
