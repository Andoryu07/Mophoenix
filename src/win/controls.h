// Keyboard and gamepad mapping.
#pragma once
#include <set>
#include <string>
#include <vector>

#include "machine.h"
#include "settings.h"

namespace mpx {

struct Action {
    const char* id;
    const wchar_t* label;
    u32 button; // joystick button, or
    u32 key;    // phone key
    std::vector<int> defaults;
};
const std::vector<Action>& actions();

class Controls {
public:
    explicit Controls(Settings& settings);
    void bind(size_t action, int vk); // takes the key away from other actions
    void reset();
    const std::vector<int>& keys(size_t action) const { return keys_[action]; }
    std::wstring describe(size_t action) const;
    bool isBound(int vk) const;
    Input input(const std::set<int>& down) const;

private:
    void load();
    Settings& settings_;
    std::vector<std::vector<int>> keys_;
};

// Merged state of all connected gamepads.
struct PadState {
    u32 buttons = 0;     // Button flags
    bool back = false, menu = false, fast = false;
    std::set<u32> keys;
};
PadState readGamepads();
void rumble(bool on);

} // namespace mpx
