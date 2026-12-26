#include "controls.h"

#include <windows.h>

#include <xinput.h>

#include <algorithm>

namespace mpx {

const std::vector<Action>& actions() {
    static const std::vector<Action> list = [] {
        std::vector<Action> a = {
            {"up", L"Up", BtnUp, 0, {VK_UP}},
            {"down", L"Down", BtnDown, 0, {VK_DOWN}},
            {"left", L"Left", BtnLeft, 0, {VK_LEFT}},
            {"right", L"Right", BtnRight, 0, {VK_RIGHT}},
            {"fire", L"Fire / OK", BtnFire, 0, {VK_RETURN, VK_SPACE, 'Z'}},
            {"fire2", L"Second fire", BtnFire2, 0, {'X', VK_CONTROL}},
            {"select", L"Select / menu", BtnSelect, 0, {'C', VK_SHIFT}},
        };
        static const char* ids[] = {"key1", "key2", "key3", "key4", "key5", "key6", "key7", "key8", "key9", "key0"};
        static const wchar_t* labels[] = {L"1", L"2", L"3", L"4", L"5", L"6", L"7", L"8", L"9", L"0"};
        for (int i = 0; i < 10; i++) {
            int digit = (i + 1) % 10;
            a.push_back({ids[i], labels[i], 0, u32('0' + digit), {'0' + digit, VK_NUMPAD0 + digit}});
        }
        a.push_back({"star", L"*", 0, '*', {VK_MULTIPLY, VK_OEM_MINUS}});
        a.push_back({"hash", L"#", 0, '#', {VK_DIVIDE, VK_OEM_PLUS}});
        return a;
    }();
    return list;
}

Controls::Controls(Settings& settings) : settings_(settings) { load(); }

void Controls::load() {
    keys_.clear();
    for (const Action& a : actions()) keys_.push_back(settings_.getList(std::string("key.") + a.id, a.defaults));
}

void Controls::bind(size_t action, int vk) {
    for (size_t i = 0; i < keys_.size(); i++) {
        auto& k = keys_[i];
        auto it = std::find(k.begin(), k.end(), vk);
        if (it == k.end() || i == action) continue;
        k.erase(it);
        settings_.setList(std::string("key.") + actions()[i].id, k);
    }
    keys_[action] = {vk};
    settings_.setList(std::string("key.") + actions()[action].id, keys_[action]);
}

void Controls::reset() {
    for (const Action& a : actions()) settings_.erase(std::string("key.") + a.id);
    load();
}

static std::wstring keyName(int vk) {
    UINT scan = MapVirtualKeyW(UINT(vk), MAPVK_VK_TO_VSC_EX);
    LONG l = LONG((scan & 0xFF) << 16);
    switch (vk) { // share scan codes with the number pad
    case VK_UP: case VK_DOWN: case VK_LEFT: case VK_RIGHT: case VK_INSERT: case VK_DELETE: case VK_HOME: case VK_END:
    case VK_PRIOR: case VK_NEXT: case VK_DIVIDE:
        l |= 1 << 24;
        break;
    default:
        if (scan & 0xFF00) l |= 1 << 24;
    }
    wchar_t name[64] = {};
    if (GetKeyNameTextW(l, name, 64) == 0) swprintf_s(name, L"Key %d", vk);
    return name;
}

std::wstring Controls::describe(size_t action) const {
    std::wstring s;
    for (int vk : keys_[action]) s += (s.empty() ? L"" : L", ") + keyName(vk);
    return s.empty() ? L"not set" : s;
}

bool Controls::isBound(int vk) const {
    for (auto& k : keys_)
        if (std::find(k.begin(), k.end(), vk) != k.end()) return true;
    return false;
}

Input Controls::input(const std::set<int>& down) const {
    Input in;
    for (size_t i = 0; i < keys_.size(); i++)
        for (int vk : keys_[i])
            if (down.count(vk)) {
                in.buttons |= actions()[i].button;
                if (actions()[i].key) in.keys.insert(actions()[i].key);
            }
    return in;
}

// XInput is looked up at run time, as not every Windows has the same version.
namespace {
struct XInput {
    decltype(&XInputGetState) getState = nullptr;
    decltype(&XInputSetState) setState = nullptr;
    XInput() {
        for (const wchar_t* dll : {L"xinput1_4.dll", L"xinput9_1_0.dll"})
            if (HMODULE m = LoadLibraryExW(dll, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)) {
                getState = reinterpret_cast<decltype(getState)>(reinterpret_cast<void*>(GetProcAddress(m, "XInputGetState")));
                setState = reinterpret_cast<decltype(setState)>(reinterpret_cast<void*>(GetProcAddress(m, "XInputSetState")));
                if (getState) break;
            }
    }
};
XInput& xinput() {
    static XInput x;
    return x;
}
bool g_present[XUSER_MAX_COUNT];
} // namespace

PadState readGamepads() {
    PadState out;
    if (!xinput().getState) return out;
    static ULONGLONG nextSearch = 0;
    const ULONGLONG now = GetTickCount64();
    const bool search = now >= nextSearch; // asking for absent pads is slow
    if (search) nextSearch = now + 2000;
    for (DWORD i = 0; i < XUSER_MAX_COUNT; i++) {
        if (!g_present[i] && !search) continue;
        XINPUT_STATE s = {};
        g_present[i] = xinput().getState(i, &s) == ERROR_SUCCESS;
        if (!g_present[i]) continue;
        const XINPUT_GAMEPAD& p = s.Gamepad;
        const int dead = 12000;
        if ((p.wButtons & XINPUT_GAMEPAD_DPAD_UP) || p.sThumbLY > dead) out.buttons |= BtnUp;
        if ((p.wButtons & XINPUT_GAMEPAD_DPAD_DOWN) || p.sThumbLY < -dead) out.buttons |= BtnDown;
        if ((p.wButtons & XINPUT_GAMEPAD_DPAD_LEFT) || p.sThumbLX < -dead) out.buttons |= BtnLeft;
        if ((p.wButtons & XINPUT_GAMEPAD_DPAD_RIGHT) || p.sThumbLX > dead) out.buttons |= BtnRight;
        if (p.wButtons & XINPUT_GAMEPAD_A) out.buttons |= BtnFire;
        if (p.wButtons & XINPUT_GAMEPAD_B) out.buttons |= BtnFire2;
        if (p.wButtons & XINPUT_GAMEPAD_X) out.buttons |= BtnSelect;
        if (p.wButtons & XINPUT_GAMEPAD_LEFT_SHOULDER) out.keys.insert('*');
        if (p.wButtons & XINPUT_GAMEPAD_RIGHT_SHOULDER) out.keys.insert('#');
        out.back |= (p.wButtons & XINPUT_GAMEPAD_BACK) != 0;
        out.menu |= (p.wButtons & XINPUT_GAMEPAD_START) != 0;
        out.fast |= p.bRightTrigger > 100;
    }
    return out;
}

void rumble(bool on) {
    if (!xinput().setState) return;
    XINPUT_VIBRATION v = {WORD(on ? 40000 : 0), WORD(on ? 40000 : 0)};
    for (DWORD i = 0; i < XUSER_MAX_COUNT; i++)
        if (g_present[i]) xinput().setState(i, &v);
}

} // namespace mpx
