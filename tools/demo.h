#pragma once
#include "util.h"

namespace mpx {
// "Star Catcher", a small free game that ships with the emulator.
Bytes buildDemo();
// "Twin Paddles", a small free game for two players over Bluetooth.
Bytes buildPaddles();
// A scene that uses the 3D functions, for tests.
Bytes buildScene3D();
}
