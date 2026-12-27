// Writes one of our own games to a file: makedemo [--3d | --paddles | --treasure] OUT.mpn
#include <iostream>
#include <string>

#include "demo.h"

int main(int argc, char** argv) {
    const std::string which = argc == 3 ? argv[1] : "";
    if (argc != 2 && which != "--3d" && which != "--paddles" && which != "--treasure") return std::cerr << "Usage: makedemo [--3d | --paddles | --treasure] OUT.mpn\n", 2;
    const char* path = argv[argc - 1];
    mpx::Bytes game = which == "--3d" ? mpx::buildScene3D() : which == "--paddles" ? mpx::buildPaddles() : which == "--treasure" ? mpx::buildTreasure() : mpx::buildDemo();
    if (!mpx::writeFile(path, game.data(), game.size())) return std::cerr << "Cannot write " << path << "\n", 1;
}
