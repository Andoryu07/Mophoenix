// The interface's own pixel art: a proportional font and icons.
#pragma once
#include <functional>

#include "gfx.h"

namespace mpx {

// Capitals are 7 pixels high. Bold works; from 20 pixels up it is doubled.
FontSource& uiFont();
// Draws characters the font does not have, if the system can. `size` is the
// height of a line; false when there is no such character.
using GlyphFallback = std::function<bool(u32 codepoint, int size, Glyph& out)>;
void setUiFontFallback(GlyphFallback f);

enum class Icon {
    Joystick, Cube, Speaker, Gamepad, Folder, Phone, Light, Note, Size, Speed, Camera, Trash, Info, Play, Keys, Full, Disk, Plus,
    Tick, Up, Down, Left, Right, Phoenix, Warning, Bluetooth, Globe, Letter, Count
};
const Glyph& icon(Icon i);

} // namespace mpx
