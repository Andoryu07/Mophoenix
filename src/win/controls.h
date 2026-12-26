// Keyboard and gamepads as Windows sees them.
#pragma once
#include <string>

#include "bindings.h"

namespace mpx {

std::vector<Codes> keyboardDefaults();
std::wstring keyName(int vk);

// Buttons that are held down on any connected gamepad, as PadButton.
std::set<int> readGamepads(bool* connected);
void rumble(bool on);

} // namespace mpx
