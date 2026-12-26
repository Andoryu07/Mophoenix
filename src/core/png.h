#pragma once
#include "gfx.h"
namespace mpx {
Bytes encodePng(const Color* pixels, int width, int height, int scale = 1);
}
