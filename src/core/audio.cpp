#include "audio.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace mpx {

static constexpr float kPi = 3.14159265f;

// ------------------------------------------------------------- IMA ADPCM

static std::vector<s16> decodeAdpcmOrder(const u8* data, size_t size, bool highFirst, double& roughness, bool rounded = true) {
    static const s16 steps[89] = {
        7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97,
        107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796,
        876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871,
        5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623,
        27086, 29794, 32767};
    static const s8 adjust[8] = {-1, -1, -1, -1, 2, 4, 6, 8};
    std::vector<s16> out;
    out.reserve(size * 2);
    int value = 0, index = 0;
    roughness = 0;
    for (size_t i = 0; i < size * 2; i++) {
        int n = (data[i / 2] >> ((i & 1) == size_t(highFirst) ? 0 : 4)) & 15;
        int step = steps[index], diff = rounded ? step >> 3 : 0, last = value;
        if (n & 4) diff += step;
        if (n & 2) diff += step >> 1;
        if (n & 1) diff += step >> 2;
        value = clampv(value + (n & 8 ? -diff : diff), -32768, 32767);
        index = clampv(index + adjust[n & 7], 0, 88);
        roughness += std::abs(value - last);
        out.push_back(s16(value));
    }
    return out;
}

std::vector<s16> decodeAdpcm(const u8* data, size_t size) {
    // Sources disagree on which half of a byte comes first. The wrong order
    // turns any recording into harsh noise, so take the smoother result.
    double low = 0, high = 0;
    std::vector<s16> a = decodeAdpcmOrder(data, size, false, low);
    std::vector<s16> b = decodeAdpcmOrder(data, size, true, high);
    return high < low ? b : a;
}

std::vector<s16> decodeTrackerAdpcm(const u8* data, size_t size) {
    double unused = 0;
    return decodeAdpcmOrder(data, size, false, unused, false);
}

// ------------------------------------------------------------- MIDI files

bool parseMidi(const Bytes& d, MidiSong& song) {
    if (d.size() < 14 || std::memcmp(d.data(), "MThd", 4) != 0) return false;
    auto be16 = [&](size_t p) { return u32(d[p] << 8 | d[p + 1]); };
    auto be32 = [&](size_t p) { return be16(p) << 16 | be16(p + 2); };
    song = MidiSong();
    u32 tracks = be16(10);
    song.division = be16(12);
    if (song.division == 0 || (song.division & 0x8000)) song.division = 96;
    size_t p = 8 + size_t(be32(4));
    for (u32 t = 0; t < tracks && p + 8 <= d.size(); t++) {
        bool isTrack = std::memcmp(&d[p], "MTrk", 4) == 0;
        size_t end = std::min(d.size(), p + 8 + size_t(be32(p + 4)));
        size_t q = p + 8;
        p = end;
        if (!isTrack) continue;
        auto byte = [&]() -> u32 { return q < end ? d[q++] : 0; };
        auto varlen = [&] {
            u32 v = 0;
            for (int i = 0; i < 4; i++) {
                u32 b = byte();
                v = (v << 7) | (b & 127);
                if (!(b & 128)) break;
            }
            return v;
        };
        u32 tick = 0, running = 0;
        while (q < end) {
            tick += varlen();
            u32 status = byte();
            if (status < 0x80) {
                if (!running) break;
                q--;
                status = running;
            }
            if (status == 0xFF) {
                u32 type = byte(), len = varlen();
                if (type == 0x51 && len == 3 && q + 3 <= end) {
                    u32 tempo = u32(d[q]) << 16 | u32(d[q + 1]) << 8 | d[q + 2];
                    if (tempo) song.events.push_back({tick, 0xFF, tempo});
                }
                if (type == 0x2F) break;
                q = std::min<size_t>(end, q + len);
            } else if (status == 0xF0 || status == 0xF7) {
                u32 len = varlen();
                q = std::min<size_t>(end, q + len);
            } else if (status < 0xF0) {
                running = status;
                u32 a = byte() & 127;
                u32 b = (status & 0xE0) == 0xC0 ? 0 : byte() & 127;
                song.events.push_back({tick, status | a << 8 | b << 16, 0});
            }
        }
        song.endTick = std::max(song.endTick, tick);
    }
    std::stable_sort(song.events.begin(), song.events.end(),
                     [](const MidiEvent& a, const MidiEvent& b) { return a.tick < b.tick; });
    return !song.events.empty();
}

// --------------------------------------------------------------- FM synth

namespace {
struct Patch {
    float ratio, index, indexDecay; // modulator: frequency ratio, depth, seconds
    float feedback;
    float attack, decay, sustain, release; // seconds, except sustain (level)
};
// One patch for each of the 16 General MIDI instrument families.
const Patch kPatches[16] = {
    {1, 1.6f, 0.5f, 0.1f, 0.002f, 1.4f, 0.0f, 0.15f},  // piano
    {3.5f, 1.4f, 0.4f, 0, 0.001f, 0.9f, 0.0f, 0.3f},   // chromatic percussion
    {2, 0.9f, 9, 0.2f, 0.005f, 0.2f, 0.8f, 0.05f},     // organ
    {1, 1.9f, 0.3f, 0.2f, 0.002f, 0.9f, 0.05f, 0.1f},  // guitar
    {1, 2.0f, 0.25f, 0.2f, 0.002f, 0.8f, 0.25f, 0.06f},// bass
    {1, 1.2f, 9, 0.35f, 0.06f, 0.3f, 0.8f, 0.2f},      // strings
    {1, 1.0f, 9, 0.3f, 0.08f, 0.3f, 0.8f, 0.25f},      // ensemble
    {1, 1.8f, 9, 0.35f, 0.02f, 0.2f, 0.75f, 0.08f},    // brass
    {2, 1.2f, 9, 0.2f, 0.02f, 0.2f, 0.75f, 0.08f},     // reed
    {1, 0.35f, 9, 0.05f, 0.03f, 0.2f, 0.85f, 0.1f},    // pipe
    {1, 2.0f, 9, 0.6f, 0.004f, 0.2f, 0.8f, 0.06f},     // synth lead
    {1, 0.9f, 2, 0.3f, 0.12f, 0.5f, 0.7f, 0.5f},       // synth pad
    {1.5f, 1.5f, 1.5f, 0.2f, 0.03f, 1.0f, 0.4f, 0.4f}, // synth effects
    {3, 1.5f, 0.2f, 0.1f, 0.002f, 0.7f, 0.0f, 0.1f},   // ethnic
    {1.41f, 2.0f, 0.15f, 0, 0.001f, 0.5f, 0.0f, 0.1f}, // percussive
    {0.7f, 4.0f, 0.8f, 0.7f, 0.01f, 1.0f, 0.2f, 0.3f}, // sound effects
};
float rate(float seconds) { return 1.f - std::exp(-5.f / (std::max(seconds, 0.0005f) * kSampleRate)); }
} // namespace

void FmSynth::reset() {
    for (Voice& v : voices_) v = Voice();
    for (Channel& c : channels_) c = Channel();
}

void FmSynth::noteOn(int ch, int note, int velocity) {
    Voice* v = nullptr;
    for (Voice& x : voices_)
        if (!x.active) { v = &x; break; }
    if (!v) { // steal: prefer released voices, then the oldest
        v = &voices_[0];
        for (Voice& x : voices_)
            if (x.released != v->released ? x.released : x.age < v->age) v = &x;
    }
    *v = Voice();
    v->active = v->attacking = true;
    v->channel = u8(ch);
    v->note = u8(note);
    v->age = ++clock_;
    float vel = velocity / 127.f;
    v->gain = vel * vel * 0.8f + vel * 0.2f;
    if (ch == 9) {
        v->drum = true;
        float hz = 200, decay = 0.12f;
        v->noise = 0.8f;
        if (note <= 36) hz = 110, decay = 0.22f, v->noise = 0.05f, v->pitchDrop = 0.99965f;
        else if (note == 38 || note == 40) hz = 190, decay = 0.16f, v->noise = 0.75f;
        else if (note == 42 || note == 44) hz = 6000, decay = 0.05f, v->noise = 1;
        else if (note == 46) hz = 6000, decay = 0.25f, v->noise = 1;
        else if (note == 49 || note == 57 || note == 51 || note == 55 || note == 59) hz = 5000, decay = 0.7f, v->noise = 0.95f;
        else if (note >= 41 && note <= 50) hz = 80.f + (note - 41) * 18, decay = 0.25f, v->noise = 0.1f, v->pitchDrop = 0.9999f;
        else if (note >= 60) hz = 300.f + (note - 60) * 40, decay = 0.12f, v->noise = 0.1f;
        v->step = hz / kSampleRate;
        v->attack = 1;
        v->decay = rate(decay * 2);
        v->release = v->decay;
        return;
    }
    const Patch& p = kPatches[channels_[ch].program >> 3];
    v->step = 440.f * std::pow(2.f, (note - 69) / 12.f) / kSampleRate;
    v->modRatio = p.ratio;
    // High notes need less modulation or they alias.
    v->modIndex = p.index * clampv(1.6f - note / 100.f, 0.2f, 1.3f) * (0.6f + 0.4f * vel);
    v->modDecay = p.indexDecay > 5 ? 0 : rate(p.indexDecay * 2);
    v->feedbackAmount = p.feedback;
    v->attack = 1.f / (p.attack * kSampleRate);
    v->decay = rate(p.decay * (note < 60 ? 1.6f : 1.f));
    v->sustain = p.sustain;
    v->release = rate(p.release * 2);
}

void FmSynth::noteOff(int ch, int note) {
    for (Voice& v : voices_)
        if (v.active && !v.released && !v.drum && v.channel == ch && v.note == note) {
            if (channels_[ch].pedal) v.held = true;
            else v.released = true;
        }
}

void FmSynth::message(u32 m) {
    int ch = int(m & 15), a = int((m >> 8) & 127), b = int((m >> 16) & 127);
    Channel& c = channels_[ch];
    switch (m & 0xF0) {
    case 0x80: noteOff(ch, a); break;
    case 0x90: b ? noteOn(ch, a, b) : noteOff(ch, a); break;
    case 0xB0:
        if (a == 7) c.volume = b / 127.f;
        else if (a == 10) c.pan = b / 127.f;
        else if (a == 11) c.expression = b / 127.f;
        else if (a == 64) {
            c.pedal = b >= 64;
            if (!c.pedal)
                for (Voice& v : voices_)
                    if (v.held && v.channel == ch) v.held = false, v.released = true;
        } else if (a == 120 || a == 123) {
            for (Voice& v : voices_)
                if (v.active && v.channel == ch) a == 120 ? v.active = false : v.released = true;
        } else if (a == 121) {
            u8 program = c.program;
            c = Channel();
            c.program = program;
        }
        break;
    case 0xC0: c.program = u8(a); break;
    case 0xE0: c.bend = std::pow(2.f, ((b << 7 | a) - 8192) / 8192.f * 2 / 12.f); break;
    }
}

void FmSynth::render(float* out, int frames) {
    for (Voice& v : voices_) {
        if (!v.active) continue;
        const Channel& c = channels_[v.channel];
        float amp = v.gain * c.volume * c.volume * c.expression * 0.28f;
        float left = amp * std::sqrt(1 - c.pan) * 1.41f, right = amp * std::sqrt(c.pan) * 1.41f;
        float step = v.drum ? v.step : v.step * c.bend;
        for (int i = 0; i < frames; i++) {
            if (v.attacking) {
                v.level += v.attack;
                if (v.level >= 1) v.level = 1, v.attacking = false;
            } else if (v.released) {
                v.level -= v.level * v.release;
            } else {
                v.level += (v.sustain - v.level) * v.decay;
            }
            if (!v.attacking && v.level < 0.0008f) {
                v.active = false;
                break;
            }
            float s;
            if (v.drum) {
                noiseSeed_ = noiseSeed_ * 1664525u + 1013904223u;
                float n = s32(noiseSeed_) / 2147483648.f;
                s = std::sin(v.phase * 2 * kPi) * (1 - v.noise) * 1.6f + n * v.noise * 0.7f;
                v.step *= v.pitchDrop;
                step = v.step;
            } else {
                float mod = std::sin(v.modPhase * 2 * kPi + v.feedback * v.feedbackAmount * 2);
                v.feedback = mod;
                s = std::sin(v.phase * 2 * kPi + mod * v.modIndex);
                v.modIndex -= v.modIndex * v.modDecay;
                v.modPhase += step * v.modRatio;
                v.modPhase -= std::floor(v.modPhase);
            }
            v.phase += step;
            v.phase -= std::floor(v.phase);
            s *= v.level;
            out[i * 2] += s * left;
            out[i * 2 + 1] += s * right;
        }
    }
}

// ------------------------------------------------------------------ mixer

void Audio::setMidiOut(std::function<void(u32)> out) {
    std::lock_guard<std::mutex> g(lock_);
    silence();
    midiOut_ = std::move(out);
    // Bring the new receiver up to date with instruments and volumes.
    if (songPlaying_)
        for (size_t i = 0; i < songEvent_; i++) {
            u32 kind = song_.events[i].message & 0xF0;
            if (kind == 0xB0 || kind == 0xC0) send(song_.events[i].message);
        }
}

void Audio::send(u32 msg) { midiOut_ ? midiOut_(msg) : synth_.message(msg); }

void Audio::silence() {
    if (midiOut_)
        for (u32 ch = 0; ch < 16; ch++) {
            midiOut_(0xB0 | ch | 123 << 8);
            midiOut_(0xB0 | ch | 120 << 8);
        }
    else
        for (u32 ch = 0; ch < 16; ch++) synth_.message(0xB0 | ch | 120 << 8);
}

void Audio::setPaused(bool p) {
    std::lock_guard<std::mutex> g(lock_);
    if (p && !paused_ && midiOut_) silence();
    paused_ = p;
}

int Audio::load(std::vector<s16> pcm, int channels, int hz, u32 loopStart, u32 loopEnd) {
    std::lock_guard<std::mutex> g(lock_);
    Sound s;
    s.channels = channels == 2 ? 2 : 1;
    u32 frames = u32(pcm.size() / size_t(s.channels));
    s.pcm = std::move(pcm);
    s.rate = clampv(hz, 1000, 96000);
    s.loopEnd = loopEnd > 0 && loopEnd <= frames ? loopEnd : frames;
    s.loopStart = loopStart < s.loopEnd ? loopStart : 0;
    s.step = double(s.rate) / kSampleRate;
    sounds_[nextSound_] = std::move(s);
    return nextSound_++;
}

void Audio::unload(int h) {
    std::lock_guard<std::mutex> g(lock_);
    sounds_.erase(h);
}

void Audio::unloadAll() {
    std::lock_guard<std::mutex> g(lock_);
    sounds_.clear();
}

int Audio::control(int h, int cmd, int param) {
    std::lock_guard<std::mutex> g(lock_);
    if (cmd == 12) { // master volume
        if (param == -1) return int(master_ * 127);
        master_ = clampv(param, 0, 127) / 127.f;
        return 0;
    }
    if (cmd == 14) return 0;
    auto it = sounds_.find(h);
    if (it == sounds_.end()) return -1;
    Sound& s = it->second;
    switch (cmd) {
    case 0: return 0;
    case 1: {
        int loops = param & 0xFFFF;
        s.loops = loops == 0xFFFF ? -1 : loops;
        s.pos = 0;
        s.playing = !s.pcm.empty();
        return 0;
    }
    case 2: s.playing = false; s.pos = 0; return 0;
    case 3: s.playing = false; return 0;
    case 4: s.playing = !s.pcm.empty(); return 0;
    case 5:
        if (param == -1) return int(s.volume * 127 + 0.5f);
        s.volume = clampv(param, 0, 127) / 127.f;
        return 0;
    case 6:
        if (param == -1) return s.rate;
        if (param > 0) {
            s.rate = clampv(param, 100, 192000);
            s.step = double(s.rate) / kSampleRate;
        }
        return 0;
    case 7:
        if (param == -1) return int(s.pan * 127);
        s.pan = clampv(param, -127, 127) / 127.f;
        return 0;
    case 8: return s.playing;
    case 9: s.loops = 0; return 0;
    case 10: return int(s.pos);
    default: return 0;
    }
}

void Audio::beep(int hz, int ms) {
    std::lock_guard<std::mutex> g(lock_);
    if (hz <= 0 || ms <= 0) {
        beepLeft_ = 0;
        return;
    }
    beepStep_ = double(clampv(hz, 20, 15000)) / kSampleRate;
    beepLeft_ = clampv(ms, 1, 5000) * (kSampleRate / 100) / 10;
}

void Audio::rewindSong() {
    songEvent_ = 0;
    songTick_ = 0;
    songTempo_ = 500000;
}

bool Audio::playMidi(Bytes data, bool loop) {
    std::lock_guard<std::mutex> g(lock_);
    silence();
    songPlaying_ = false;
    if (!parseMidi(data, song_)) return false;
    for (u32 ch = 0; ch < 16; ch++) {
        send(0xB0 | ch | 121 << 8);
        send(0xB0 | ch | 7 << 8 | 100 << 16);
        send(0xB0 | ch | 10 << 8 | 64 << 16);
        send(0xC0 | ch);
        send(0xE0 | ch | 64 << 16);
    }
    songData_ = std::move(data);
    songLoop_ = loop;
    songPlaying_ = true;
    rewindSong();
    return true;
}

void Audio::stopMidi() {
    std::lock_guard<std::mutex> g(lock_);
    silence();
    songPlaying_ = false;
}

void Audio::runMidi(float* mix, int frames) {
    const bool audible = musicEnabled;
    int done = 0;
    while (done < frames) {
        int n = std::min(frames - done, 64);
        if (songPlaying_) {
            songTick_ += n * 1e6 / kSampleRate * song_.division / songTempo_;
            while (songEvent_ < song_.events.size() && song_.events[songEvent_].tick <= songTick_) {
                const MidiEvent& e = song_.events[songEvent_++];
                if (e.message == 0xFF) songTempo_ = e.tempo;
                else if (audible || (e.message & 0xF0) != 0x90) send(e.message);
            }
            if (songEvent_ >= song_.events.size() && songTick_ >= song_.endTick) {
                if (songLoop_ && song_.endTick > 0) rewindSong();
                else songPlaying_ = false;
            }
        }
        if (!midiOut_) synth_.render(mix + done * 2, n);
        done += n;
    }
}

int Audio::loadTracker(const u8* data, size_t size, bool& understood) {
    TrackerSong song;
    understood = parseTracker(data, size, song);
    std::lock_guard<std::mutex> g(lock_);
    Tracker& t = trackers_[nextTracker_];
    if (understood) {
        t.data.assign(data, data + song.size);
        t.player = std::make_unique<TrackerPlayer>(std::move(song));
    }
    return nextTracker_++;
}

void Audio::unloadTracker(int h) {
    std::lock_guard<std::mutex> g(lock_);
    trackers_.erase(h);
}

void Audio::unloadAllTrackers() {
    std::lock_guard<std::mutex> g(lock_);
    trackers_.clear();
}

int Audio::controlTracker(int h, int cmd, int param) {
    std::lock_guard<std::mutex> g(lock_);
    auto it = trackers_.find(h);
    if (it == trackers_.end()) return -1;
    Tracker& t = it->second;
    if (cmd == 5) {
        if (param == -1) return int(t.volume * 127 + 0.5f);
        t.volume = clampv(param, 0, 127) / 127.f;
    }
    if (!t.player) return 0;
    switch (cmd) {
    case 1: // play; goes on when it is already playing
        if (!t.player->playing()) t.player->rewind();
        t.player->play();
        break;
    case 2: t.player->pause(), t.player->rewind(); break;
    case 3: t.player->pause(); break;
    case 4: t.player->play(); break;
    }
    return 0;
}

void Audio::render(s16* out, int frames) {
    std::lock_guard<std::mutex> g(lock_);
    if (paused_) {
        std::memset(out, 0, size_t(frames) * 4);
        return;
    }
    mix_.assign(size_t(frames) * 2, 0.f);
    runMidi(mix_.data(), frames);
    for (auto& t : trackers_)
        if (t.second.player) t.second.player->render(mix_.data(), frames, musicEnabled ? t.second.volume * 0.35f : 0, kSampleRate);
    const bool effects = effectsEnabled;
    for (auto& entry : sounds_) {
        Sound& s = entry.second;
        if (!s.playing) continue;
        const u32 total = u32(s.pcm.size() / size_t(s.channels));
        float vol = effects ? s.volume * master_ * 0.7f / 32768 : 0;
        float left = vol * std::min(1.f, 1 - s.pan), right = vol * std::min(1.f, 1 + s.pan);
        for (int i = 0; i < frames; i++) {
            u32 end = s.loops ? s.loopEnd : total;
            if (s.pos >= end) {
                if (s.loops == 0) {
                    s.playing = false;
                    s.pos = 0;
                    break;
                }
                if (s.loops > 0) s.loops--;
                s.pos = s.loopStart + std::fmod(s.pos - end, double(std::max(1u, s.loopEnd - s.loopStart)));
            }
            u32 a = u32(s.pos), b = a + 1 < total ? a + 1 : a;
            float f = float(s.pos - a);
            float l, r;
            if (s.channels == 2) {
                l = s.pcm[a * 2] + (s.pcm[b * 2] - s.pcm[a * 2]) * f;
                r = s.pcm[a * 2 + 1] + (s.pcm[b * 2 + 1] - s.pcm[a * 2 + 1]) * f;
            } else {
                l = r = s.pcm[a] + (s.pcm[b] - s.pcm[a]) * f;
            }
            mix_[size_t(i) * 2] += l * left;
            mix_[size_t(i) * 2 + 1] += r * right;
            s.pos += s.step;
        }
    }
    for (int i = 0; i < frames && beepLeft_ > 0; i++, beepLeft_--) {
        beepPhase_ += beepStep_;
        beepPhase_ -= std::floor(beepPhase_);
        float s = !effects ? 0 : (beepPhase_ < 0.5 ? 0.12f : -0.12f) * std::min(1.f, beepLeft_ / 200.f) * master_;
        mix_[size_t(i) * 2] += s;
        mix_[size_t(i) * 2 + 1] += s;
    }
    float gain = volume / 100.f;
    for (int i = 0; i < frames * 2; i++) {
        float s = mix_[size_t(i)] * gain;
        s = s / (1 + std::fabs(s) * 0.25f); // soft limiter
        out[i] = s16(clampv(s, -1.f, 1.f) * 32767);
    }
}

void Audio::state(Archive& ar) {
    std::lock_guard<std::mutex> g(lock_);
    if (ar.loading()) silence();
    u32 n = u32(sounds_.size());
    ar.io(n);
    if (ar.loading()) sounds_.clear();
    auto it = sounds_.begin();
    for (u32 i = 0; i < n; i++) {
        int id = ar.loading() ? 0 : it->first;
        ar.io(id);
        Sound& s = ar.loading() ? sounds_[id] : (it++)->second;
        ar.vec(s.pcm);
        ar.io(s.channels);
        ar.io(s.rate);
        ar.io(s.loopStart);
        ar.io(s.loopEnd);
        ar.io(s.pos);
        ar.io(s.step);
        ar.io(s.loops);
        ar.io(s.volume);
        ar.io(s.pan);
        ar.io(s.playing);
        u32 frames = u32(s.pcm.size() / size_t(s.channels == 2 ? 2 : 1));
        if (s.channels < 1 || s.channels > 2 || s.loopEnd > frames || s.loopStart > s.loopEnd || !(s.pos >= 0) ||
            !(s.step > 0 && s.step < 1000))
            throw Error("Save state is damaged");
    }
    ar.io(nextSound_);
    ar.io(master_);
    ar.vec(songData_);
    ar.io(songPlaying_);
    ar.io(songLoop_);
    double tick = songTick_;
    ar.io(tick);
    if (ar.loading() && songPlaying_) {
        songPlaying_ = parseMidi(songData_, song_);
        rewindSong();
        // Replay everything but the notes up to the saved position.
        while (songPlaying_ && songEvent_ < song_.events.size() && song_.events[songEvent_].tick <= tick) {
            const MidiEvent& e = song_.events[songEvent_++];
            if (e.message == 0xFF) songTempo_ = e.tempo;
            else if ((e.message & 0xF0) >= 0xB0) send(e.message);
        }
        songTick_ = tick;
    }
}

void Audio::trackerState(Archive& ar) {
    std::lock_guard<std::mutex> g(lock_);
    u32 n = u32(trackers_.size());
    ar.io(n);
    if (ar.loading()) trackers_.clear();
    auto it = trackers_.begin();
    for (u32 i = 0; i < n; i++) {
        int id = ar.loading() ? 0 : it->first;
        ar.io(id);
        Tracker& t = ar.loading() ? trackers_[id] : (it++)->second;
        ar.vec(t.data);
        ar.io(t.volume);
        if (!(t.volume >= 0 && t.volume <= 1)) throw Error("Save state is damaged");
        if (t.data.empty()) continue;
        if (ar.loading()) {
            TrackerSong song;
            if (!parseTracker(t.data.data(), t.data.size(), song)) throw Error("Save state is damaged");
            t.player = std::make_unique<TrackerPlayer>(std::move(song));
        }
        t.player->state(ar);
    }
    ar.io(nextTracker_);
}

} // namespace mpx
