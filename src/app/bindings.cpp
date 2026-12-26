#include "bindings.h"

#include <algorithm>

namespace mpx {

const std::vector<Action>& actions() {
    static const std::vector<Action> list = {
        {"up", "Up", "\u25B2", BtnUp, 0, {88, 154, 44, 25}},
        {"down", "Down", "\u25BC", BtnDown, 0, {88, 217, 44, 25}},
        {"left", "Left", "\u25C0", BtnLeft, 0, {62, 176, 25, 44}},
        {"right", "Right", "\u25B6", BtnRight, 0, {133, 176, 25, 44}},
        {"fire", "Fire / OK", "OK", BtnFire, 0, {89, 181, 42, 34}},
        {"fire2", "Second fire", "Fire 2", BtnFire2, 0, {160, 154, 42, 25}},
        {"select", "Select / menu", "Menu", BtnSelect, 0, {18, 154, 42, 25}},
        {"key1", "Phone key 1", "1", 0, '1', {18, 256, 56, 28}},
        {"key2", "Phone key 2", "2", 0, '2', {82, 256, 56, 28}},
        {"key3", "Phone key 3", "3", 0, '3', {146, 256, 56, 28}},
        {"key4", "Phone key 4", "4", 0, '4', {18, 290, 56, 28}},
        {"key5", "Phone key 5", "5", 0, '5', {82, 290, 56, 28}},
        {"key6", "Phone key 6", "6", 0, '6', {146, 290, 56, 28}},
        {"key7", "Phone key 7", "7", 0, '7', {18, 324, 56, 28}},
        {"key8", "Phone key 8", "8", 0, '8', {82, 324, 56, 28}},
        {"key9", "Phone key 9", "9", 0, '9', {146, 324, 56, 28}},
        {"key0", "Phone key 0", "0", 0, '0', {82, 358, 56, 28}},
        {"star", "Phone key *", "*", 0, '*', {18, 358, 56, 28}},
        {"hash", "Phone key #", "#", 0, '#', {146, 358, 56, 28}},
    };
    return list;
}

Bindings::Bindings(Settings& settings, std::string prefix, std::vector<Codes> defaults)
    : settings_(settings), prefix_(std::move(prefix)), defaults_(std::move(defaults)) {
    defaults_.resize(actions().size());
    load();
}

void Bindings::load() {
    codes_.clear();
    for (size_t i = 0; i < actions().size(); i++) codes_.push_back(settings_.getList(prefix_ + actions()[i].id, defaults_[i]));
}

int Bindings::add(size_t action, int code) {
    const int before = owner(code);
    if (before == int(action)) return -1;
    if (before >= 0) remove(size_t(before), code);
    codes_[action].push_back(code);
    store(action);
    return before;
}

void Bindings::remove(size_t action, int code) {
    Codes& c = codes_[action];
    c.erase(std::remove(c.begin(), c.end(), code), c.end());
    store(action);
}

void Bindings::reset() {
    for (const Action& a : actions()) settings_.erase(prefix_ + a.id);
    load();
}

int Bindings::owner(int code) const {
    for (size_t i = 0; i < codes_.size(); i++)
        if (std::find(codes_[i].begin(), codes_[i].end(), code) != codes_[i].end()) return int(i);
    return -1;
}

void Bindings::apply(const std::set<int>& down, Input& in) const {
    for (int code : down) {
        const int i = owner(code);
        if (i < 0) continue;
        in.buttons |= actions()[size_t(i)].button;
        if (const u32 key = actions()[size_t(i)].key) in.keys.insert(key);
    }
}

const char* padName(int code) {
    static const char* names[PadCount] = {
        "D-pad up", "D-pad down", "D-pad left", "D-pad right", "A", "B", "X", "Y", "LB", "RB", "LT", "RT", "Back", "Start",
        "Left stick click", "Right stick click", "Stick up", "Stick down", "Stick left", "Stick right",
        "Right stick up", "Right stick down", "Right stick left", "Right stick right"};
    return code >= 0 && code < PadCount ? names[code] : "?";
}

std::vector<Codes> padDefaults() {
    std::vector<Codes> d(actions().size());
    d[0] = {PadUp, StickUp};
    d[1] = {PadDown, StickDown};
    d[2] = {PadLeft, StickLeft};
    d[3] = {PadRight, StickRight};
    d[4] = {PadA};
    d[5] = {PadB};
    d[6] = {PadX};
    d[17] = {PadLB}; // * and #
    d[18] = {PadRB};
    return d;
}

} // namespace mpx
