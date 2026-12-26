#include "controls.h"

#include <windows.h>

#include <xinput.h>

namespace mpx {

// In the order of actions().
std::vector<Codes> keyboardDefaults() {
    std::vector<Codes> d = {{VK_UP}, {VK_DOWN}, {VK_LEFT}, {VK_RIGHT}, {VK_RETURN, VK_SPACE, 'Z'}, {'X', VK_CONTROL}, {'C', VK_SHIFT}};
    for (int digit : {1, 2, 3, 4, 5, 6, 7, 8, 9, 0}) d.push_back({'0' + digit, VK_NUMPAD0 + digit});
    d.push_back({VK_MULTIPLY, VK_OEM_MINUS});
    d.push_back({VK_DIVIDE, VK_OEM_PLUS});
    return d;
}

std::wstring keyName(int vk) {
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

std::set<int> readGamepads(bool* connected) {
    std::set<int> out;
    if (!xinput().getState) return out;
    static ULONGLONG nextSearch = 0;
    const ULONGLONG now = GetTickCount64();
    const bool search = now >= nextSearch; // asking for absent pads is slow
    if (search) nextSearch = now + 2000;
    static const struct { int mask, code; } buttons[] = {
        {XINPUT_GAMEPAD_DPAD_UP, PadUp}, {XINPUT_GAMEPAD_DPAD_DOWN, PadDown}, {XINPUT_GAMEPAD_DPAD_LEFT, PadLeft},
        {XINPUT_GAMEPAD_DPAD_RIGHT, PadRight}, {XINPUT_GAMEPAD_A, PadA}, {XINPUT_GAMEPAD_B, PadB}, {XINPUT_GAMEPAD_X, PadX},
        {XINPUT_GAMEPAD_Y, PadY}, {XINPUT_GAMEPAD_LEFT_SHOULDER, PadLB}, {XINPUT_GAMEPAD_RIGHT_SHOULDER, PadRB},
        {XINPUT_GAMEPAD_BACK, PadBack}, {XINPUT_GAMEPAD_START, PadStart}, {XINPUT_GAMEPAD_LEFT_THUMB, PadLS},
        {XINPUT_GAMEPAD_RIGHT_THUMB, PadRS}};
    for (DWORD i = 0; i < XUSER_MAX_COUNT; i++) {
        if (!g_present[i] && !search) continue;
        XINPUT_STATE s = {};
        g_present[i] = xinput().getState(i, &s) == ERROR_SUCCESS;
        if (!g_present[i]) continue;
        *connected = true;
        const XINPUT_GAMEPAD& p = s.Gamepad;
        for (auto& b : buttons)
            if (p.wButtons & b.mask) out.insert(b.code);
        if (p.bLeftTrigger > 100) out.insert(PadLT);
        if (p.bRightTrigger > 100) out.insert(PadRT);
        const int dead = 12000;
        auto stick = [&](int x, int y, int first) {
            if (y > dead) out.insert(first);
            if (y < -dead) out.insert(first + 1);
            if (x < -dead) out.insert(first + 2);
            if (x > dead) out.insert(first + 3);
        };
        stick(p.sThumbLX, p.sThumbLY, StickUp);
        stick(p.sThumbRX, p.sThumbRY, Stick2Up);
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
