// mophun API: tones, sound effects and music.
#include <algorithm>

#include "machine.h"

namespace mpx {

void Machine::vBeep() { audio_.beep(s32(arg(0)), s32(arg(1))); }

void Machine::vPlayResource() {
    const u32 flags = arg(2);
    ret(1);
    if (flags & 0x400) return audio_.stopMidi();
    Bytes data;
    if (flags & 0x200) { // from a stream
        Stream* s = stream(s32(arg(0)));
        if (!s) return ret(0);
        u32 n = std::min(arg(1), u32(s->data.size()) - s->pos);
        data.assign(s->data.begin() + s->pos, s->data.begin() + s->pos + n);
        s->pos += n;
    } else {
        const u8* p = mem_.ptr(arg(0), arg(1));
        if (!p) return ret(0);
        data.assign(p, p + arg(1));
    }
    if (!audio_.playMidi(std::move(data), (flags & 0x100) != 0)) log("Unsupported music format");
}

void Machine::vSoundInit() { ret(0); }

// "SHDR", size, format, loop start/end, rate, bits, channels, priority, pad,
// "BODY", size, samples.
void Machine::vSoundGetHandle() {
    const u32 a = arg(0);
    const u32 format = mem_.r32(a + 8), rate = mem_.r32(a + 20), bits = mem_.r8(a + 24), channels = mem_.r8(a + 25);
    const u32 size = mem_.r32(a + 32);
    const u8* body = mem_.ptr(a + 36, size);
    if (!body || !size || size > 16u << 20) return ret(~0u);
    std::vector<s16> pcm;
    if (format == 2) {
        pcm = decodeAdpcm(body, size);
    } else if (bits == 16) {
        for (u32 i = 0; i + 1 < size; i += 2) pcm.push_back(s16(rd16(body + i)));
    } else {
        for (u32 i = 0; i < size; i++) pcm.push_back(s16((body[i] - 128) * 256));
    }
    ret(u32(audio_.load(std::move(pcm), int(channels), rate ? int(std::min(rate, 96000u)) : 8000, mem_.r32(a + 12), mem_.r32(a + 16))));
}

void Machine::vSoundCtrl() { ret(u32(audio_.control(s32(arg(0)), s32(arg(1)), 0))); }
void Machine::vSoundCtrlEx() { ret(u32(audio_.control(s32(arg(0)), s32(arg(1)), s32(arg(2))))); }
void Machine::vSoundDispose() {
    audio_.unloadAll();
    ret(0);
}
void Machine::vSoundDisposeHandle() {
    audio_.unload(s32(arg(0)));
    ret(0);
}

// Tracker music (the vMusic module) stays silent, but games are told that all
// is well: some give up when their music cannot be loaded.
const std::vector<Machine::Api>& Machine::soundApi() {
#define API(n) {#n, &Machine::n}
    static const std::vector<Api> list = {
        API(vPlayResource), API(vBeep), API(vSoundInit), API(vSoundGetHandle), {"vSoundLoad", &Machine::vSoundGetHandle},
        API(vSoundCtrl), API(vSoundCtrlEx), API(vSoundDispose), API(vSoundDisposeHandle),
        {"vMusicInit", &Machine::returnZero}, {"vMusicLoad", &Machine::returnOne},
        {"vMusicGetHandle", &Machine::returnOne}, {"vMusicCtrl", &Machine::returnZero},
        {"vMusicCtrlEx", &Machine::returnZero}, {"vMusicDispose", &Machine::returnZero},
        {"vMusicDisposeHandle", &Machine::returnZero},
    };
#undef API
    return list;
}

} // namespace mpx
