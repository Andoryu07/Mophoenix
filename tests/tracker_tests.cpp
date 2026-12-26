// Tests of the tracker music: songs are put together here, played, and the
// pitch, timing and volume of the sound are measured.
#include <cmath>

#include "asm.h"
#include "check.h"
#include "machine.h"

using namespace mpx;
using A = Asm;

namespace {

constexpr double kPi2 = 6.283185307179586;

struct Cell {
    u8 note = 0, instrument = 0, effect = 0xFF, param = 0, volume = 0;
};

struct Sample {
    Bytes data;
    u32 loopStart = 0, loopEnd = 0;
    u8 flags = 0, volume = 64;
    s16 finetune = 0;
    s8 relative = 0;
};

struct Instrument {
    std::vector<std::pair<int, int>> volume, panning; // envelope points
    u8 volumeType = 1, volumeSustain = 0, volumeLoopStart = 0, volumeLoopEnd = 0;
    u16 fade = 0;
    u8 vibrato[4] = {}; // type, sweep, depth, rate
    u8 sample = 0;
};

// A song in mophun's format.
struct Song {
    int channels = 1, speed = 6, bpm = 125;
    bool linear = true, ownRows = false;
    std::vector<u8> orders = {0};
    std::vector<std::vector<Cell>> patterns; // rows * channels
    std::vector<Sample> samples;
    std::vector<Instrument> instruments = {Instrument()};

    Bytes build() const {
        Bytes b = {'M', 'H', 'D', 'R'};
        auto h = [&](u32 v) { b.push_back(u8(v)), b.push_back(u8(v >> 8)); };
        auto w = [&](u32 v) { h(v & 0xFFFF), h(v >> 16); };
        auto rows = [&](size_t i) { return u32(patterns[i].size()) / u32(channels); };
        h(u32(28 + orders.size() + (ownRows ? patterns.size() * 2 : 0)));
        h(linear);
        for (int v : {1, channels, int(patterns.size()), int(samples.size()), int(instruments.size()), 0, speed, bpm, 0, int(orders.size())}) b.push_back(u8(v));
        h(rows(0)), w(0), w(0);
        for (size_t i = 0; ownRows && i < patterns.size(); i++) h(rows(i));
        b.insert(b.end(), orders.begin(), orders.end());

        // LZ data that only uses literals: a 0 bit before each byte
        Bytes packed;
        int bit = 0;
        auto put = [&](int v) {
            if (!bit) packed.push_back(0);
            packed.back() |= u8(v << (7 - bit));
            bit = (bit + 1) & 7;
        };
        for (auto& p : patterns)
            for (auto& c : p)
                for (u8 v : {c.note, c.instrument, c.effect, c.param, c.volume}) {
                    put(0);
                    for (int i = 7; i >= 0; i--) put(v >> i & 1);
                }
        h(8), h(12), w(u32(packed.size()));
        b.insert(b.end(), packed.begin(), packed.end());

        for (auto& s : samples) {
            h(20), w(u32(s.data.size())), w(s.loopStart), w(s.loopEnd);
            b.push_back(s.flags), b.push_back(s.volume);
            h(u16(s.finetune));
            b.push_back(u8(s.relative)), b.push_back(0);
            b.insert(b.end(), s.data.begin(), s.data.end());
        }
        for (auto& i : instruments) {
            h(6);
            b.push_back(u8((i.volume.empty() ? 0 : 1) | (i.panning.empty() ? 0 : 2) | (i.vibrato[2] ? 4 : 0)));
            b.push_back(96);
            h(i.fade);
            b.insert(b.end(), 96, i.sample);
            if (i.vibrato[2]) b.insert(b.end(), i.vibrato, i.vibrato + 4);
            for (auto* e : {&i.volume, &i.panning}) {
                if (e->empty()) continue;
                const bool vol = e == &i.volume;
                for (int v : {int(e->size()), vol ? int(i.volumeType) : 1, 0, vol ? int(i.volumeLoopStart) : 0, vol ? int(i.volumeLoopEnd) : 0, vol ? int(i.volumeSustain) : 0}) b.push_back(u8(v));
                for (auto& p : *e) h(u32(p.first)), h(u32(p.second));
            }
        }
        return b;
    }
};

Sample sine(int length = 64) { // 16 bits, repeats
    Sample s;
    for (int i = 0; i < length; i++) {
        const int v = int(std::lround(std::sin(i * kPi2 / length) * 16000));
        s.data.push_back(u8(v)), s.data.push_back(u8(v >> 8));
    }
    s.loopEnd = u32(length);
    s.flags = 4 | 1;
    return s;
}

constexpr double kC4 = 8363.0 / 64; // the pitch of that sample at note 49

// One channel, the given rows, then empty ones.
Song tune(std::vector<Cell> cells, size_t rows = 64) {
    Song s;
    cells.resize(std::max(rows, cells.size()));
    s.patterns = {cells};
    s.samples = {sine()};
    return s;
}

struct Sound {
    std::vector<float> s;
    double row = 0.12; // seconds
    size_t at(double t) const { return size_t(t * kSampleRate) * 2; }
    double level(double from, double to, int side = 0) const {
        double sum = 0;
        size_t n = 0;
        for (size_t i = at(from); i < at(to); i += 2, n++) sum += double(s[i + size_t(side)]) * s[i + size_t(side)];
        return n ? std::sqrt(sum / double(n)) : 0;
    }
    // Pitch, from the first to the last time the wave goes up through zero.
    double pitch(double from, double to) const {
        double first = -1, last = -1;
        int waves = -1;
        for (size_t i = at(from); i + 2 < at(to); i += 2)
            if (s[i] < 0 && s[i + 2] >= 0) {
                last = double(i / 2) + s[i] / (s[i] - s[i + 2]);
                if (first < 0) first = last;
                waves++;
            }
        return waves > 0 ? waves * double(kSampleRate) / (last - first) : 0;
    }
};

Sound play(const Song& song, double seconds) {
    TrackerSong t;
    const Bytes b = song.build();
    CHECK(parseTracker(b.data(), b.size(), t));
    CHECK_EQ(t.size, b.size());
    Sound r;
    if (t.orders.empty()) return r.s.resize(size_t(kSampleRate * seconds + 100) * 2), r;
    TrackerPlayer p(std::move(t));
    p.play();
    const int frames = int(kSampleRate * seconds) + 100;
    r.s.resize(size_t(frames) * 2);
    for (int i = 0; i < frames;) { // in uneven pieces, as a sound card might ask
        const int n = std::min(frames - i, 1 + i * 7 % 900);
        p.render(&r.s[size_t(i) * 2], n, 1, kSampleRate);
        i += n;
    }
    return r;
}

bool near(double a, double b, double tolerance) {
    if (std::fabs(a - b) <= std::fabs(b) * tolerance) return true;
    std::cerr << "  " << a << " instead of " << b << "\n";
    return false;
}
double semitones(double n) { return std::pow(2.0, n / 12); }

void testPitch() {
    for (bool linear : {true, false}) {
        Song s = tune({{49, 1}, {}, {61}, {}, {42}, {}});
        s.linear = linear;
        const Sound r = play(s, 0.8);
        CHECK(near(r.pitch(0.02, 0.23), kC4, 0.003));
        CHECK(near(r.pitch(0.26, 0.47), kC4 * 2, 0.003));
        CHECK(near(r.pitch(0.50, 0.71), kC4 * semitones(-7), 0.003));
        s.samples[0].finetune = 64; // half a semitone
        s.samples[0].relative = 5;
        CHECK(near(play(s, 0.3).pitch(0.02, 0.23), kC4 * semitones(5.5), 0.003));
    }
}

void testFormats() {
    Song s = tune({{49, 1}});
    const double level = play(s, 0.5).level(0.05, 0.45);
    CHECK(level > 0.1);
    // Loop points in bytes, as in XM files
    s.samples[0].loopEnd = 128;
    CHECK(near(play(s, 0.5).pitch(0.05, 0.45), kC4, 0.003));

    Song eight = s; // 8 bits, signed
    Bytes& d = eight.samples[0].data;
    for (size_t i = 0; i < 64; i++) d[i] = s.samples[0].data[i * 2 + 1];
    d.resize(64);
    eight.samples[0].loopEnd = 64;
    eight.samples[0].flags = 1;
    Sound r = play(eight, 0.5);
    CHECK(near(r.pitch(0.05, 0.45), kC4, 0.003));
    CHECK(near(r.level(0.05, 0.45), level, 0.05));

    Song pingPong = s; // half a wave there and back: a cosine
    Bytes half;
    for (int i = 0; i < 32; i++) {
        const int v = int(std::cos((i + 0.5) * kPi2 / 64) * 16000);
        half.push_back(u8(v)), half.push_back(u8(v >> 8));
    }
    pingPong.samples[0].data = half;
    pingPong.samples[0].loopEnd = 32;
    pingPong.samples[0].flags = 4 | 2;
    r = play(pingPong, 0.5);
    CHECK(near(r.pitch(0.05, 0.45), kC4, 0.004));
    CHECK(near(r.level(0.05, 0.45), level, 0.05));

    // ADPCM: a rising line, low half of each byte first. The steps are 7 + 3
    // and 11 + 5 without the usual rounding.
    const u8 packed[] = {0x77, 0x07};
    const std::vector<s16> pcm = decodeTrackerAdpcm(packed, 2);
    CHECK_EQ(pcm.size(), 4u);
    CHECK_EQ(pcm[0], 7 + 3 + 1);
    CHECK_EQ(pcm[1], 11 + 16 + 8 + 4);
    CHECK_EQ(pcm[3], pcm[2]);
    Song adpcm = s;
    adpcm.samples[0].data = Bytes(400, 0x17);
    adpcm.samples[0].flags = 8;
    CHECK(play(adpcm, 0.2).level(0, 0.1) > 0);

    // A sample without a loop ends.
    s.samples[0].flags = 4;
    r = play(s, 0.5);
    CHECK(r.level(0, 0.007) > 0.05);
    CHECK(r.level(0.05, 0.4) < 0.0001);
}

void testTiming() {
    // Rows take speed * 2.5 / bpm seconds.
    Song s = tune({{49, 1}, {0, 0, 0xB, 0}, {0, 0, 0xD, 3}, {0, 0, 0xB, 64}, {0, 0, 0xD, 150}, {0, 0, 0xB, 0}}); // speed 3, 150 bpm, volume
    Sound r = play(s, 1);
    CHECK(r.level(0.02, 0.115) > 0.1);
    CHECK(r.level(0.13, 0.295) < 0.002);  // off after one row of 0.12 s
    CHECK(r.level(0.31, 0.405) > 0.1);    // back at 0.3 s: the second row took 0.12 s, the third 0.06 s
    CHECK(r.level(0.42, 0.9) < 0.002);    // rows of 0.06 and 0.05 s

    // Order, jumps, breaks and loops, told apart by pitch
    s = tune({{49, 1}, {}}, 2);
    s.patterns.push_back({{61}, {}, {0, 0, 0xC, 1}, {}});     // breaks to row 1
    s.patterns.push_back({{37}, {54}, {0, 0, 0xA, 1}, {}});   // jumps to order 1
    s.orders = {0, 1, 2, 0};
    s.ownRows = true;
    r = play(s, 2);
    CHECK(near(r.pitch(0.01, 0.23), kC4, 0.004));
    CHECK(near(r.pitch(0.25, 0.59), kC4 * 2, 0.004));
    CHECK(near(r.pitch(0.61, 0.83), kC4 * semitones(5), 0.004));
    CHECK(near(r.pitch(0.85, 1.19), kC4 * 2, 0.004));

    s = tune({{49, 1}, {0, 0, 0x12, 0}, {61}, {0, 0, 0x12, 2}, {37}}, 6); // plays rows 1-3 three times
    r = play(s, 1.5);
    CHECK(near(r.pitch(0.25, 0.47), kC4 * 2, 0.004));
    CHECK(near(r.pitch(0.85, 1.19), kC4 * 2, 0.004));
    CHECK(near(r.pitch(1.21, 1.31), kC4 / 2, 0.02));

    s = tune({{49, 1}, {61, 0, 0x18, 3}, {37, 0, 0x19, 1}, {49}}, 4); // delayed note, delayed row; then repeats
    r = play(s, 0.75);
    CHECK(near(r.pitch(0.13, 0.175), kC4, 0.02));
    CHECK(near(r.pitch(0.185, 0.235), kC4 * 2, 0.02));
    CHECK(near(r.pitch(0.25, 0.47), kC4 / 2, 0.01));
    CHECK(near(r.pitch(0.49, 0.59), kC4, 0.01));

    s = tune({{49, 1}, {0, 0, 0xD, 0}}); // the end of the song
    r = play(s, 0.5);
    CHECK(r.level(0.01, 0.11) > 0.1);
    CHECK(r.level(0.15, 0.5) == 0);
}

void testSlides() {
    // Up by 16 * 4 / 64 = 1 semitone in each of the 5 later ticks
    Song s = tune({{49, 1}, {0, 0, 1, 16}, {}, {0, 0, 2, 16}, {0, 0, 2, 0}, {}});
    Sound r = play(s, 0.8);
    CHECK(near(r.pitch(0.25, 0.35), kC4 * semitones(5), 0.004));
    CHECK(near(r.pitch(0.61, 0.71), kC4 * semitones(-5), 0.01));
    s = tune({{49, 1}, {0, 0, 0xE, 15}, {0, 0, 0xF, 0x4F}, {}}); // fine: once, 15 / 16 of a semitone
    r = play(s, 0.5);
    CHECK(near(r.pitch(0.13, 0.23), kC4 * semitones(0.9375), 0.004));
    CHECK(near(r.pitch(0.25, 0.47), kC4, 0.004));
    // To a note, where it stops
    s = tune({{49, 1}, {54, 0, 3, 32}, {}, {42, 0, 0xFF, 0, 0xF2}, {}});
    r = play(s, 0.6);
    CHECK(near(r.pitch(0.18, 0.35), kC4 * semitones(5), 0.004));
    CHECK(near(r.pitch(0.49, 0.59), kC4 * semitones(-5), 0.02)); // 5 * 2 of 12 semitones
    // Amiga slides: 5 * 16 * 4 of a wavelength of 1712
    s = tune({{49, 1}, {0, 0, 1, 16}, {}});
    s.linear = false;
    CHECK(near(play(s, 0.5).pitch(0.25, 0.45), kC4 * 1712 / (1712 - 320), 0.004));
    // Arpeggio: base, +4 and +7 in turn
    s = tune({{49, 1, 0, 0x47}});
    s.bpm = 40; // ticks of 62.5 ms
    r = play(s, 0.4);
    CHECK(near(r.pitch(0.001, 0.06), kC4, 0.02));
    CHECK(near(r.pitch(0.065, 0.123), kC4 * semitones(4), 0.02));
    CHECK(near(r.pitch(0.127, 0.186), kC4 * semitones(7), 0.02));
    // Vibrato goes around the note
    s = tune({{73, 1, 4, 0x48}, {0, 0, 4, 0}, {0, 0, 4, 0}, {0, 0, 4, 0}});
    r = play(s, 0.5);
    double low = 1e9, high = 0;
    for (double t = 0.02; t < 0.45; t += 0.01) {
        const double p = r.pitch(t, t + 0.02);
        low = std::min(low, p), high = std::max(high, p);
    }
    CHECK(near(high, kC4 * 4 * semitones(1), 0.02)); // 255 * 8 / 32 of 64
    CHECK(near(low, kC4 * 4 * semitones(-1), 0.02));
    // The instrument's own, slowly growing
    s = tune({{73, 1}});
    s.instruments[0].vibrato[2] = 15;
    s.instruments[0].vibrato[3] = 8;
    r = play(s, 0.7);
    high = 0;
    for (double t = 0.02; t < 0.65; t += 0.01) high = std::max(high, r.pitch(t, t + 0.02));
    CHECK(near(high, kC4 * 4 * semitones(15 / 64.0), 0.004));
}

void testVolume() {
    Song s = tune({{49, 1}, {0, 0, 0xB, 32}, {0, 0, 0xFF, 0, 0x20}, {0, 0, 9, 0x40}, {}, {0, 0, 9, 0x01}, {}, {0, 0, 0x15, 8}, {0, 0, 0xFF, 0, 0x84}, {0, 0, 0x17, 3}, {49, 1}});
    const Sound r = play(s, 1.4);
    auto row = [&](int i) { return r.level(i * 0.12 + 0.02, i * 0.12 + 0.115); };
    const double full = row(0);
    CHECK(near(row(1), full / 2, 0.02));
    CHECK(near(row(2), full / 4, 0.02));
    CHECK(near(row(4), full * 36 / 64, 0.02)); // + 5 * 4
    CHECK(near(row(6), full * 31 / 64, 0.02)); // - 5
    CHECK(near(row(7), full * 39 / 64, 0.02)); // + 8 once
    CHECK(near(row(8), full * 35 / 64, 0.02));
    CHECK(r.level(1.10, 1.135) > full / 3);
    CHECK(r.level(1.16, 1.19) < full / 50);    // cut at tick 3
    CHECK(near(row(10), full, 0.02));

    // Panning: left, right, and in the middle at first
    s = tune({{49, 1}, {0, 0, 0xFF, 0, 0xC0}, {0, 0, 0xFF, 0, 0xCF}});
    const Sound p = play(s, 0.4);
    CHECK(near(p.level(0.02, 0.11, 1), p.level(0.02, 0.11, 0), 0.001));
    CHECK(p.level(0.15, 0.23, 0) > full && p.level(0.15, 0.23, 1) < full / 20);
    CHECK(p.level(0.27, 0.35, 1) > full && p.level(0.27, 0.35, 0) < full / 10);
}

void testEnvelopes() {
    Song s = tune({{49, 1}, {}, {}, {97}, {}, {}});
    Sound r = play(s, 0.7);
    const double full = r.level(0.05, 0.35);
    CHECK(r.level(0.39, 0.7) < full / 100); // without an envelope notes stop at once

    Instrument& i = s.instruments[0];
    i.volume = {{0, 64}, {5, 32}, {25, 0}}; // ticks of 20 ms
    i.volumeType = 1 | 2;
    i.volumeSustain = 1;
    r = play(s, 1);
    CHECK(near(r.level(0.13, 0.35), full / 2, 0.02));
    CHECK(near(r.level(0.55, 0.57), full / 4, 0.1)); // half way down after the key is let go
    CHECK(r.level(0.8, 0.95) < full / 100);

    i.volume = {{0, 64}, {100, 64}};
    i.volumeType = 1;
    i.fade = 3277; // gone in ten ticks
    r = play(s, 1);
    CHECK(near(r.level(0.45, 0.47), full * 0.5, 0.15));
    CHECK(r.level(0.6, 0.9) < full / 100);

    i.volume = {{0, 64}, {4, 64}, {5, 0}, {8, 0}}; // on and off
    i.volumeType = 1 | 4;
    i.volumeLoopEnd = 3;
    r = play(s, 0.36);
    int changes = 0;
    bool on = false;
    for (double t = 0; t < 0.34; t += 0.02) {
        const bool now = r.level(t + 0.008, t + 0.02) > full / 2;
        changes += now != on;
        on = now;
    }
    CHECK_EQ(changes, 5);

    i = Instrument();
    i.panning = {{0, 0}, {10, 0}};
    r = play(s, 0.3);
    CHECK(r.level(0.05, 0.3, 0) > full && r.level(0.05, 0.3, 1) < full / 50);
}

Song busySong() {
    Song s;
    s.channels = 4;
    std::vector<Cell> cells(64 * 4);
    u32 seed = 7;
    for (auto& c : cells) {
        seed = seed * 1664525 + 1013904223;
        if ((seed >> 28) < 6) c.note = u8(30 + (seed >> 8) % 40), c.instrument = 1;
        if ((seed >> 24 & 15) < 6) c.effect = u8((seed >> 16) % 26), c.param = u8(seed >> 12);
        if (c.effect == 0xA || (c.effect == 0xD && c.param < 2)) c.effect = 0xFF;
        c.volume = u8(seed >> 4);
    }
    s.patterns = {cells};
    s.samples = {sine()};
    s.instruments[0].volume = {{0, 64}, {10, 30}, {40, 10}};
    s.instruments[0].fade = 500;
    s.instruments[0].vibrato[2] = 3;
    return s;
}

// Damaged songs are refused or play somehow, but never crash.
void testDamagedSongs() {
    const Bytes good = busySong().build();
    u32 seed = 99;
    auto random = [&] { return seed = seed * 1664525 + 1013904223, seed >> 8; };
    int played = 0;
    std::vector<float> out(2 * 4096);
    for (int round = 0; round < 1500; round++) {
        Bytes bad = good;
        if (round % 10 == 0) bad.resize(random() % bad.size());
        else for (u32 n = 1 + random() % 8; n; n--) {
            const size_t at = random() % 3 ? random() % bad.size() : random() % 40;
            bad[at] = u8(random());
        }
        TrackerSong t;
        if (!parseTracker(bad.data(), bad.size(), t)) continue;
        TrackerPlayer p(std::move(t));
        p.play();
        for (int i = 0; i < 8; i++) p.render(out.data(), 4096, 1, kSampleRate);
        for (float& v : out) CHECK(std::isfinite(v)), v = 0;
        played++;
    }
    CHECK(played > 150);
    TrackerSong t;
    CHECK(!parseTracker(nullptr, 0, t));
}

std::vector<s16> listen(Audio& a, int frames) {
    std::vector<s16> b(size_t(frames) * 2);
    a.render(b.data(), frames);
    return b;
}
double level(const std::vector<s16>& b) {
    double sum = 0;
    for (s16 v : b) sum += double(v) * v;
    return std::sqrt(sum / double(b.size()));
}

void testControl() {
    Audio a;
    bool ok = false;
    const Bytes song = tune({{49, 1}}).build();
    const int h = a.loadTracker(song.data(), song.size(), ok);
    CHECK(ok && h > 0);
    CHECK(level(listen(a, 4000)) == 0); // not before it is told to
    CHECK_EQ(a.controlTracker(h, 1, 0), 0);
    const double full = level(listen(a, 8000));
    CHECK(full > 1000);
    CHECK_EQ(a.controlTracker(h, 5, 64), 0);
    CHECK_EQ(a.controlTracker(h, 5, -1), 64);
    listen(a, 1000);
    CHECK(near(level(listen(a, 8000)), full / 2, 0.1));
    a.controlTracker(h, 3, 0);
    CHECK(level(listen(a, 4000)) == 0);
    a.controlTracker(h, 4, 0);
    CHECK(level(listen(a, 4000)) > 100);
    a.musicEnabled = false;
    CHECK(level(listen(a, 4000)) == 0);
    a.musicEnabled = true;
    a.controlTracker(h, 2, 0);
    CHECK(level(listen(a, 4000)) == 0);
    a.unloadTracker(h);
    CHECK_EQ(a.controlTracker(h, 1, 0), -1);
    const int silent = a.loadTracker(song.data(), 50, ok);
    CHECK(!ok && silent > 0);
    CHECK_EQ(a.controlTracker(silent, 1, 0), 0);
    CHECK(level(listen(a, 4000)) == 0);
}

// Games load songs from memory, from a resource or from an open stream.
void testGame() {
    const Bytes song = busySong().build();
    for (int way = 0; way < 4; way++) {
        Asm a;
        const u32 data = a.bytes(song);
        a.resources.push_back(Asm::meta({{"Title", "Music"}, {"Vendor", "Test"}}));
        a.resources.push_back(way == 3 ? Bytes(50, 7) : song);
        a.call("vMusicInit");
        if (way == 0) {
            a.address(A::P0, data);
            a.call("vMusicGetHandle");
        } else if (way == 2) {
            a.set(A::P0, 0), a.set(A::P1, 0x100 | 7 | 1 << 16);
            a.call("vStreamOpen");
            a.mov(A::P0, A::R0), a.set(A::P1, 0);
            a.call("vMusicLoad");
        } else {
            a.call("vMusicLoad", 1u, 1u);
        }
        a.mov(A::S0, A::R0);
        a.call("vMusicCtrl", A::S0, 1u);
        a.mov(A::S1, A::R0);
        a.label("loop");
        a.call("vFlipScreen", 1u);
        a.jump("loop");
        u32 now = 0;
        bool complained = false;
        MachineConfig c;
        c.clock = [&] { return now; };
        c.log = [&](const std::string& s) { complained |= s.find("music") != std::string::npos; };
        auto exe = std::make_shared<Executable>(a.build());
        Machine m(exe, c);
        for (int i = 0; i < 5; i++) m.run(20000), now += 33;
        CHECK(s32(m.cpu().reg[A::S0]) > 0);
        CHECK_EQ(m.cpu().reg[A::S1], 0u);
        CHECK(m.missingFunctions().empty());
        CHECK_EQ(complained, way == 3);
        const double loud = level(listen(m.audio(), 44100));
        CHECK(way == 3 ? loud == 0 : loud > 100);
        if (way != 1) continue;

        // The music goes on from a save state exactly as it was.
        const Bytes state = m.saveState();
        const std::vector<s16> after = listen(m.audio(), 60000);
        listen(m.audio(), 12345);
        m.loadState(state);
        CHECK(listen(m.audio(), 60000) == after);
        Machine other(exe, c);
        other.loadState(state);
        CHECK(listen(other.audio(), 60000) == after);

        // Damaged music in a save state is noticed, or does no harm.
        u32 seed = 5;
        for (int round = 0; round < 150; round++) {
            Bytes bad = state;
            for (int i = 0; i < 3; i++) {
                seed = seed * 1664525 + 1013904223;
                bad[bad.size() - 1 - (seed >> 8) % 9000] = u8(seed >> 24);
            }
            try {
                other.loadState(bad);
            } catch (const Error&) {
            }
            listen(other.audio(), 3000);
        }
    }
}

} // namespace

int main() {
    const std::pair<const char*, void (*)()> tests[] = {
        {"pitch", testPitch}, {"formats", testFormats}, {"timing", testTiming}, {"slides", testSlides}, {"volume", testVolume},
        {"envelopes", testEnvelopes}, {"damaged songs", testDamagedSongs}, {"control", testControl}, {"game", testGame},
    };
    return runTests(tests);
}
