// What can be said about a game that does not work: a text for problem
// reports, and a check that plays a game by itself for a while. Nothing of the
// game's contents gets into either, except for pictures of it.
#pragma once
#include "library.h"
#include "machine.h"

namespace mpx {

// The game, the phone, what the machine was doing and what it lacks
std::string describe(const Game& game, const Machine& machine);

struct Check {
    enum Verdict { Good, Unsure, Bad } verdict = Good;
    std::string title, file, phone;
    std::vector<std::string> remarks; // why it is not good
    std::vector<Picture> pictures;    // before any key is pressed, and three later ones
    std::string details;              // see describe(); empty when it does not start
    u32 frames = 0, played = 0;       // milliseconds of the game's time
    double speed = 0;                 // times as fast as the phone
    bool sound = false, together = false, online = false, texts = false; // what it has used or asked for
};

struct CheckOptions {
    int device = -1;    // -1: as suggested for the game
    u32 length = 60000; // milliseconds of the game's time
    int patience = 40;  // seconds
};

// Presses keys at random, the same ones every time. Keeps saves in memory.
// Connections find nobody, and nothing leaves this computer.
Check checkGame(const Library& library, const Game& game, const CheckOptions& options = {});

// A page that shows the results, worst first. The pictures go next to it.
bool writeChecks(const std::string& folder, std::vector<Check> checks, const std::string& version);

} // namespace mpx
