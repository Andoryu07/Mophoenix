// Which keys and gamepad buttons work the phone's buttons, and where those
// buttons sit on the picture of a phone in the controls screen.
#pragma once
#include <set>

#include "machine.h"
#include "settings.h"

namespace mpx {

struct Spot { // on the phone picture, which is kPhoneWidth by kPhoneHeight
    float x, y, w, h;
};
constexpr float kPhoneWidth = 220, kPhoneHeight = 400;
constexpr Spot kPhoneScreen = {22, 20, 176, 122};

struct Action {
    const char* id;
    const char* label; // in full, for the panel
    const char* face;  // printed on the button
    u32 button;        // joystick button, or
    u32 key;           // phone key
    Spot spot;
};
const std::vector<Action>& actions();

using Codes = std::vector<int>;

// Inputs are plain numbers: key codes of the system, or PadButton.
class Bindings {
public:
    Bindings(Settings& settings, std::string prefix, std::vector<Codes> defaults);
    const Codes& codes(size_t action) const { return codes_[action]; }
    // An input works one button only. Returns the action that lost it, or -1.
    int add(size_t action, int code);
    void remove(size_t action, int code);
    void reset();
    int owner(int code) const; // -1 when unused
    void apply(const std::set<int>& down, Input& in) const;

private:
    void load();
    void store(size_t action) { settings_.setList(prefix_ + actions()[action].id, codes_[action]); }
    Settings& settings_;
    std::string prefix_;
    std::vector<Codes> defaults_, codes_;
};

// Gamepad buttons, named as on Xbox controllers.
enum PadButton : int {
    PadUp, PadDown, PadLeft, PadRight, PadA, PadB, PadX, PadY, PadLB, PadRB, PadLT, PadRT, PadBack, PadStart, PadLS, PadRS,
    StickUp, StickDown, StickLeft, StickRight, Stick2Up, Stick2Down, Stick2Left, Stick2Right, PadCount
};
const char* padName(int code);
std::vector<Codes> padDefaults();

} // namespace mpx
