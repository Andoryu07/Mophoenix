#include "tracker.h"

#include <algorithm>
#include <cmath>

#include "audio.h"
#include "compress.h"

namespace mpx {

// -------------------------------------------------------------- file format
//
// "MHDR", size of this header, flags, counts, the length of each pattern
// (unless all are the same) and the order of the patterns. Then all patterns
// as one block of LZ data, the samples and the instruments. Notes take five
// bytes: note, instrument, effect, parameter, volume.

namespace {

class Reader {
public:
    Reader(const u8* d, size_t n) : d_(d), n_(n) {}
    const u8* take(size_t n) {
        if (n > n_ - pos) throw Error("The song is truncated");
        pos += n;
        return d_ + pos - n;
    }
    u8 b() { return *take(1); }
    u16 h() { return u16(rd16(take(2))); }
    u32 w() { return rd32(take(4)); }
    size_t pos = 0;

private:
    const u8* d_;
    size_t n_;
};

// Effects are numbered like those of XM files, but without gaps: panning and
// everything else that phones could not do is left out.
u8 xmEffect(u8 e) {
    static const u8 table[] = {0x0, 0x1, 0x2, 0x3, 0x4, 0x5, 0x6, 0x7, 0x9, 0xA, 0xB, 0xC, 0xD, 0xF,
                               0xE1, 0xE2, 0xE4, 0xE5, 0xE6, 0xE7, 0xE9, 0xEA, 0xEB, 0xEC, 0xED, 0xEE};
    return e < sizeof table ? table[e] : 0xFF;
}

TrackerEnvelope readEnvelope(Reader& in) {
    TrackerEnvelope e;
    const int count = in.b();
    e.flags = in.b();
    in.b();
    e.loopStart = in.b();
    e.loopEnd = in.b();
    e.sustain = in.b();
    int last = 0;
    for (int i = 0; i < count; i++) {
        const int x = s16(in.h()), y = s16(in.h());
        last = std::max(last, x); // positions only ever grow
        e.points.push_back({last, clampv(y, 0, 64)});
    }
    if (count < 2) e.flags = 0;
    if (e.sustain >= count) e.flags &= u8(~TrackerEnvelope::Sustain);
    if (e.loopEnd >= count || e.loopStart > e.loopEnd) e.flags &= u8(~TrackerEnvelope::Loop);
    return e;
}

void readSong(Reader& in, TrackerSong& s) {
    if (std::memcmp(in.take(4), "MHDR", 4) != 0) throw Error("Not a song");
    const u32 headerSize = in.h();
    s.linear = (in.h() & 1) != 0;
    in.b(); // kind of song
    s.channels = in.b();
    const int patterns = in.b(), samples = in.b(), instruments = in.b();
    in.b();
    s.speed = in.b();
    s.bpm = in.b();
    in.b();
    const int length = in.b();
    const int rows = in.h();
    in.take(8);
    if (s.channels < 1 || s.channels > 32 || !length) throw Error("Not a song");
    if (!s.speed) s.speed = 6;
    s.bpm = std::max(s.bpm, 32);

    s.patterns.resize(size_t(patterns));
    const bool ownRows = headerSize >= in.pos + size_t(length) + size_t(patterns) * 2;
    u64 notes = 0;
    for (auto& p : s.patterns) p.rows = ownRows ? in.h() : rows, notes += u64(p.rows) * u64(s.channels);
    if (notes > 1u << 20) throw Error("The song is unreasonably large");
    const u8* order = in.take(size_t(length));
    s.orders.assign(order, order + length);
    if (headerSize > in.pos) in.take(headerSize - in.pos);

    LzHeader lz;
    const u32 lengthBits = in.h(), offsetBits = in.h();
    if (lengthBits > 24 || offsetBits > 24) throw Error("The song is damaged");
    lz.maxLengthBits = u8(lengthBits);
    lz.offsetBits = u8(offsetBits);
    lz.packedSize = in.w();
    lz.unpackedSize = u32(notes * 5);
    const Bytes packed = lzDecompress(lz, in.take(lz.packedSize), lz.packedSize);
    if (packed.size() != lz.unpackedSize) throw Error("The song is damaged");
    const u8* n = packed.data();
    for (auto& p : s.patterns) {
        p.notes.resize(size_t(p.rows) * size_t(s.channels));
        for (auto& note : p.notes) {
            note = {n[0], n[1], xmEffect(n[2]), n[3], n[4]};
            if (note.effect >= 0xE0) note.param &= 15;
            n += 5;
        }
        if (!p.rows) p.rows = 64, p.notes.resize(64 * size_t(s.channels));
    }
    // An order may name a pattern that does not exist: it is an empty one.
    for (u8& o : s.orders)
        if (o >= patterns) {
            if (int(s.patterns.size()) == patterns) s.patterns.push_back({64, std::vector<TrackerNote>(64 * size_t(s.channels))});
            o = u8(patterns);
        }

    for (int i = 0; i < samples; i++) {
        TrackerSample p;
        const size_t start = in.pos, end = start + in.h();
        const u32 size = in.w();
        p.loopStart = in.w();
        p.loopEnd = in.w();
        const u8 flags = in.b();
        p.volume = std::min<int>(in.b(), 64);
        p.finetune = clampv<int>(s16(in.h()), -128, 127);
        if (end > in.pos) p.relativeNote = s8(in.b());
        if (end > in.pos) in.take(end - in.pos);
        const u8* data = in.take(size);
        if (flags & 8) {
            p.pcm = decodeTrackerAdpcm(data, size);
        } else if (flags & 4) {
            for (u32 k = 0; k + 1 < size; k += 2) p.pcm.push_back(s16(rd16(data + k)));
            // XM files count loops in bytes; so do some songs.
            if (p.loopEnd > p.pcm.size()) p.loopStart /= 2, p.loopEnd /= 2;
        } else {
            for (u32 k = 0; k < size; k++) p.pcm.push_back(s16(s8(data[k]) * 256));
        }
        p.loopEnd = std::min(p.loopEnd, u32(p.pcm.size()));
        if ((flags & 3) && p.loopStart < p.loopEnd) p.loop = flags & 2 ? TrackerSample::Loop::PingPong : TrackerSample::Loop::Forward;
        s.samples.push_back(std::move(p));
    }

    for (int i = 0; i < instruments; i++) {
        TrackerInstrument p;
        in.h();
        const u8 flags = in.b();
        const size_t count = in.b();
        p.fade = in.h();
        const u8* map = in.take(count);
        p.sampleOf.assign(map, map + count);
        if (flags & 4) p.vibratoType = in.b(), p.vibratoSweep = in.b(), p.vibratoDepth = in.b(), p.vibratoRate = in.b();
        if (flags & 1) p.volume = readEnvelope(in);
        if (flags & 2) p.panning = readEnvelope(in);
        s.instruments.push_back(std::move(p));
    }
    s.size = in.pos;
}

} // namespace

bool parseTracker(const u8* data, size_t size, TrackerSong& song) {
    try {
        TrackerSong s;
        Reader in(data, size);
        readSong(in, s);
        song = std::move(s);
        return true;
    } catch (const Error&) {
        return false;
    }
}

float TrackerEnvelope::at(int frame) const {
    for (size_t i = 1; i < points.size(); i++)
        if (frame < points[i].x) {
            const Point a = points[i - 1], b = points[i];
            if (frame <= a.x) return float(a.y);
            return a.y + (b.y - a.y) * float(frame - a.x) / float(b.x - a.x);
        }
    return points.empty() ? 64.f : float(points.back().y);
}

int TrackerEnvelope::next(int frame, bool released) const {
    if ((flags & Sustain) && !released && frame == points[size_t(sustain)].x) return frame;
    frame++;
    if ((flags & Loop) && frame >= points[size_t(loopEnd)].x && frame <= points[size_t(loopEnd)].x + 1 &&
        !(released && (flags & Sustain) && sustain == loopEnd))
        return points[size_t(loopStart)].x;
    return std::min(frame, points.back().x);
}

// ---------------------------------------------------------------- playback
//
// As in FastTracker 2, periods have 64 steps for a semitone in songs with
// linear slides, and are proportional to the length of a wave in others.

void TrackerPlayer::rewind() {
    const s32 playing = s_.playing;
    s_ = State();
    s_.playing = playing;
    s_.speed = song_.speed;
    s_.bpm = song_.bpm;
    s_.row = -1; // the first tick moves to the first row
    s_.tick = s_.speed;
}

float TrackerPlayer::period(int note, int fine) const {
    if (song_.linear) return 7680.f - note * 64 - fine / 2.f;
    return 1712.f * std::pow(2.f, (48 - note - fine / 128.f) / 12.f);
}

static float waveform(int type, int pos) { // -1 to 1, `pos` from 0 to 255
    pos &= 255;
    switch (type & 3) {
    case 0: return std::sin(pos * 6.2831853f / 256);
    case 1: return 1 - pos / 128.f;
    default: return pos < 128 ? 1.f : -1.f;
    }
}

void TrackerPlayer::nextRow() {
    if (s_.nextOrder >= 0 || s_.nextRow >= 0) {
        if (s_.nextOrder >= 0) s_.order = s_.nextOrder;
        s_.row = std::max(0, s_.nextRow);
        s_.nextOrder = s_.nextRow = -1;
    } else if (++s_.row >= song_.patterns[song_.orders[size_t(s_.order)]].rows) {
        s_.row = 0;
        s_.order++;
    }
    if (s_.order >= int(song_.orders.size())) s_.order = 0; // songs repeat
    const TrackerPattern& p = song_.patterns[song_.orders[size_t(s_.order)]];
    if (s_.row >= p.rows) s_.row = 0;
    for (int i = 0; i < song_.channels; i++) s_.channels[i].row = p.notes[size_t(s_.row * song_.channels + i)];
}

static bool slidesToNote(const TrackerNote& n) { return n.effect == 3 || n.effect == 5 || (n.volume >> 4) == 15; }

void TrackerPlayer::trigger(Channel& c) {
    if (c.instrument < 0) return;
    const TrackerInstrument& ins = song_.instruments[size_t(c.instrument)];
    const size_t key = size_t(c.row.note - 1);
    const int sample = key < ins.sampleOf.size() ? ins.sampleOf[key] : ins.sampleOf.size() == 1 ? ins.sampleOf[0] : 255;
    c.leftTail += c.leftLast;
    c.rightTail += c.rightLast;
    c.leftLast = c.rightLast = 0;
    c.active = 0;
    if (sample >= int(song_.samples.size()) || song_.samples[size_t(sample)].pcm.empty()) return;
    const TrackerSample& smp = song_.samples[size_t(sample)];
    c.sample = sample;
    c.finetune = c.row.effect == 0xE5 ? c.row.param * 16 - 128 : smp.finetune;
    c.note = clampv(int(key) + smp.relativeNote, 0, 118);
    c.period = c.target = period(c.note, c.finetune);
    c.pos = 0;
    c.backwards = 0;
    c.active = 1;
    if (c.vibratoWave < 4) c.vibratoPos = 0;
    if (c.tremoloWave < 4) c.tremoloPos = 0;
    if (c.row.effect == 9) {
        if (c.row.param) c.offset = c.row.param;
        c.pos = c.offset * 256.0;
        if (c.pos >= double(smp.pcm.size())) c.active = 0;
    }
}

void TrackerPlayer::keyOff(Channel& c) {
    c.released = 1;
    if (c.instrument < 0 || !(song_.instruments[size_t(c.instrument)].volume.flags & TrackerEnvelope::On)) c.volume = 0;
}

void TrackerPlayer::startRow(Channel& c) {
    const TrackerNote& n = c.row;
    const bool note = n.note >= 1 && n.note <= 96;
    if (n.instrument) c.instrument = n.instrument <= song_.instruments.size() ? n.instrument - 1 : -1;
    if (n.note > 96) {
        keyOff(c);
    } else if (note) {
        if (slidesToNote(n) && c.active) {
            const TrackerSample& smp = song_.samples[size_t(c.sample)];
            c.note = clampv(n.note - 1 + smp.relativeNote, 0, 118);
            c.target = period(c.note, c.finetune);
        } else {
            trigger(c);
        }
    }
    if (n.instrument && c.sample >= 0) {
        c.volume = song_.samples[size_t(c.sample)].volume;
        c.panning = 128;
        if (n.note <= 96) {
            c.released = 0;
            c.fade = 32768;
            c.volumeFrame = c.panningFrame = 0;
            c.autoSweep = c.autoPos = 0;
        }
    }
    if (n.volume >= 0x10 && n.volume <= 0x50) c.volume = n.volume - 0x10;
    if (n.effect == 0xC) c.volume = std::min<int>(n.param, 64);
    if ((n.volume >> 4) == 0xC) c.panning = (n.volume & 15) * 17;
}

void TrackerPlayer::firstTick(Channel& c) {
    const TrackerNote n = c.row;
    const int x = n.param >> 4, y = n.param & 15, v = n.volume & 15;
    auto remember = [](int& memory, int value) { if (value) memory = value; };
    switch (n.volume >> 4) {
    case 0x8: c.volume = std::max(0, c.volume - v); break;
    case 0x9: c.volume = std::min(64, c.volume + v); break;
    case 0xA: remember(c.vibratoSpeed, v); break;
    case 0xB: remember(c.vibratoDepth, v); break;
    case 0xF: remember(c.portaTone, v * 16); break;
    }
    switch (n.effect) {
    case 0x1: remember(c.portaUp, n.param); break;
    case 0x2: remember(c.portaDown, n.param); break;
    case 0x3: remember(c.portaTone, n.param); break;
    case 0x4: remember(c.vibratoSpeed, x), remember(c.vibratoDepth, y); break;
    case 0x5: case 0x6: case 0xA: remember(c.slide, n.param); break;
    case 0x7: remember(c.tremoloSpeed, x), remember(c.tremoloDepth, y); break;
    case 0xB: s_.nextOrder = n.param; break;
    case 0xD: // the row is written in decimal
        s_.nextRow = x * 10 + y;
        if (s_.nextOrder < 0) s_.nextOrder = s_.order + 1;
        break;
    case 0xF:
        if (!n.param) s_.playing = 0;
        else if (n.param < 32) s_.speed = n.param;
        else s_.bpm = n.param;
        break;
    case 0xE1: remember(c.fineUp, y), slidePeriod(c, -4.f * c.fineUp); break;
    case 0xE2: remember(c.fineDown, y), slidePeriod(c, 4.f * c.fineDown); break;
    case 0xE4: c.vibratoWave = y; break;
    case 0xE7: c.tremoloWave = y; break;
    case 0xE6:
        if (!y) {
            c.loopRow = s_.row;
        } else if (c.loopCount == 0 || --c.loopCount > 0) {
            if (c.loopCount == 0) c.loopCount = y;
            s_.nextRow = c.loopRow;
            s_.nextOrder = s_.order;
        }
        break;
    case 0xEA: remember(c.fineVolUp, y), c.volume = std::min(64, c.volume + c.fineVolUp); break;
    case 0xEB: remember(c.fineVolDown, y), c.volume = std::max(0, c.volume - c.fineVolDown); break;
    case 0xEC: if (!y) c.volume = 0; break;
    case 0xEE: s_.delay = y; break;
    }
}

void TrackerPlayer::slideVolume(Channel& c, int param) {
    c.volume = clampv(c.volume + (param >> 4 ? param >> 4 : -(param & 15)), 0, 64);
}

void TrackerPlayer::slidePeriod(Channel& c, float by) {
    if (c.period > 0) c.period = clampv(c.period + by, 1.f, 32000.f);
}

void TrackerPlayer::tonePorta(Channel& c) {
    const float by = 4.f * c.portaTone;
    c.period = c.period < c.target ? std::min(c.target, c.period + by) : std::max(c.target, c.period - by);
}

void TrackerPlayer::vibrato(Channel& c) {
    c.periodOffset = int(waveform(c.vibratoWave, c.vibratoPos) * 255 * c.vibratoDepth / 32);
    c.vibratoPos = (c.vibratoPos + c.vibratoSpeed * 4) & 255;
}

void TrackerPlayer::laterTick(Channel& c) {
    const TrackerNote n = c.row;
    const int t = s_.tick % s_.speed, v = n.volume & 15, y = n.param & 15;
    switch (n.volume >> 4) {
    case 0x6: slideVolume(c, v); break;
    case 0x7: slideVolume(c, v << 4); break;
    case 0xB: vibrato(c); break;
    case 0xD: c.panning = std::max(0, c.panning - v); break;
    case 0xE: c.panning = std::min(255, c.panning + v); break;
    case 0xF: tonePorta(c); break;
    }
    switch (n.effect) {
    case 0x0: c.arpeggio = t % 3 == 1 ? n.param >> 4 : t % 3 == 2 ? y : 0; break;
    case 0x1: slidePeriod(c, -4.f * c.portaUp); break;
    case 0x2: slidePeriod(c, 4.f * c.portaDown); break;
    case 0x3: tonePorta(c); break;
    case 0x4: vibrato(c); break;
    case 0x5: tonePorta(c), slideVolume(c, c.slide); break;
    case 0x6: vibrato(c), slideVolume(c, c.slide); break;
    case 0x7:
        c.volumeOffset = int(waveform(c.tremoloWave, c.tremoloPos) * 255 * c.tremoloDepth / 64);
        c.tremoloPos = (c.tremoloPos + c.tremoloSpeed * 4) & 255;
        break;
    case 0xA: slideVolume(c, c.slide); break;
    case 0xE9:
        if (y && t % y == 0 && c.active) {
            c.leftTail += c.leftLast, c.rightTail += c.rightLast;
            c.leftLast = c.rightLast = 0;
            c.pos = 0, c.backwards = 0;
        }
        break;
    case 0xEC: if (t == y) c.volume = 0; break;
    case 0xED: if (y && t == y) startRow(c); break;
    }
}

// Turns the notes and effects of a tick into a speed and a volume.
void TrackerPlayer::finish(Channel& c, int sampleRate) {
    if (!c.active || c.instrument < 0) return;
    const TrackerInstrument& ins = song_.instruments[size_t(c.instrument)];
    float volume = clampv(c.volume + c.volumeOffset, 0, 64) / 64.f;
    if (ins.volume.flags & TrackerEnvelope::On) {
        volume *= ins.volume.at(c.volumeFrame) / 64;
        c.volumeFrame = ins.volume.next(c.volumeFrame, c.released != 0);
    }
    if (c.released) c.fade = std::max(0, c.fade - ins.fade);
    volume *= c.fade / 32768.f;
    float pan = float(c.panning);
    if (ins.panning.flags & TrackerEnvelope::On) {
        pan += (ins.panning.at(c.panningFrame) - 32) * (128 - std::fabs(pan - 128)) / 32;
        c.panningFrame = ins.panning.next(c.panningFrame, c.released != 0);
    }
    pan = clampv(pan / 256, 0.f, 1.f);
    c.left = volume * std::sqrt(1 - pan);
    c.right = volume * std::sqrt(pan);

    float p = c.period + float(c.periodOffset);
    if (ins.vibratoDepth) {
        const int full = ins.vibratoDepth * 256;
        if (!c.released) c.autoSweep = ins.vibratoSweep ? std::min(full, c.autoSweep + full / ins.vibratoSweep) : full;
        c.autoPos = (c.autoPos + ins.vibratoRate) & 255;
        float wave = 0; // -1 to 1
        switch (ins.vibratoType & 3) {
        case 0: wave = -std::sin(c.autoPos * 6.2831853f / 256); break;
        case 1: wave = c.autoPos > 127 ? 1.f : -1.f; break;
        case 2: wave = (((c.autoPos >> 1) + 64) & 127) / 64.f - 1; break;
        case 3: wave = ((64 - (c.autoPos >> 1)) & 127) / 64.f - 1; break;
        }
        p += wave * c.autoSweep / 256;
    }
    if (song_.linear) {
        p -= float(c.arpeggio * 64);
        c.step = 8363.0 * std::pow(2.0, (4608.0 - p) / 768) / sampleRate;
    } else {
        c.step = 8363.0 * 1712 / std::max(p, 1.f) * std::pow(2.0, c.arpeggio / 12.0) / sampleRate;
    }
    c.step = clampv(c.step, 0.0, 64.0);
}

void TrackerPlayer::tick() {
    if (++s_.tick >= s_.speed * (s_.delay + 1)) {
        s_.tick = 0;
        s_.delay = 0;
        nextRow();
    }
    for (int i = 0; i < song_.channels; i++) {
        Channel& c = s_.channels[i];
        c.periodOffset = c.volumeOffset = c.arpeggio = 0;
        if (s_.tick == 0) {
            if (c.row.effect != 0xED || !c.row.param) startRow(c);
            firstTick(c);
        } else {
            laterTick(c);
        }
    }
}

void TrackerPlayer::mix(Channel& c, float* out, int frames, float gain) {
    constexpr float kRamp = 0.02f; // smooths volume changes over about 2 ms
    const TrackerSample* smp = c.active ? &song_.samples[size_t(c.sample)] : nullptr;
    const u32 total = smp ? u32(smp->pcm.size()) : 0;
    const bool loops = smp && smp->loop != TrackerSample::Loop::None;
    const double begin = loops ? smp->loopStart : 0, end = loops ? smp->loopEnd : total;
    for (int i = 0; i < frames; i++) {
        float l = 0, r = 0;
        if (smp) {
            const u32 a = std::min(u32(c.pos), total - 1);
            u32 b = a + 1;
            if (b >= u32(end)) b = loops && smp->loop == TrackerSample::Loop::Forward ? smp->loopStart : a;
            const float f = float(c.pos - a), v = (smp->pcm[a] + (smp->pcm[b] - smp->pcm[a]) * f) / 32768;
            c.leftNow += (c.left - c.leftNow) * kRamp;
            c.rightNow += (c.right - c.rightNow) * kRamp;
            l = v * c.leftNow;
            r = v * c.rightNow;
            c.pos += c.backwards ? -c.step : c.step;
            if (loops) {
                const double span = end - begin;
                if (smp->loop == TrackerSample::Loop::Forward) {
                    if (c.pos >= end) c.pos = begin + std::fmod(c.pos - begin, span);
                } else if (c.pos >= end || (c.backwards && c.pos < begin)) {
                    double at = std::fmod(c.backwards ? 2 * span - (c.pos - begin) : c.pos - begin, 2 * span);
                    c.backwards = at >= span;
                    c.pos = begin + (c.backwards ? 2 * span - at : at);
                    if (c.pos >= end) c.pos = std::max(begin, end - 1e-6);
                }
            } else if (c.pos >= end) {
                c.leftTail += l, c.rightTail += r;
                l = r = 0;
                c.active = 0;
                smp = nullptr;
            }
        }
        c.leftLast = l;
        c.rightLast = r;
        out[i * 2] += (l + c.leftTail) * gain;
        out[i * 2 + 1] += (r + c.rightTail) * gain;
        c.leftTail *= 1 - kRamp;
        c.rightTail *= 1 - kRamp;
    }
    if (std::fabs(c.leftTail) + std::fabs(c.rightTail) < 1e-6f) c.leftTail = c.rightTail = 0;
}

void TrackerPlayer::render(float* out, int frames, float gain, int sampleRate) {
    while (frames > 0 && s_.playing) {
        if (s_.frames < 1) {
            tick();
            for (int i = 0; i < song_.channels; i++) finish(s_.channels[i], sampleRate);
            s_.frames += sampleRate * 2.5 / s_.bpm;
        }
        const int n = std::min(frames, int(s_.frames));
        for (int i = 0; i < song_.channels; i++) mix(s_.channels[i], out, n, gain);
        out += n * 2;
        frames -= n;
        s_.frames -= n;
    }
}

void TrackerPlayer::state(Archive& ar) {
    ar.io(s_);
    if (!ar.loading()) return;
    // Nothing in a damaged file may point outside the song.
    auto check = [](bool ok) { if (!ok) throw Error("Save state is damaged"); };
    auto in = [](double v, double low, double high) { return v >= low && v <= high; }; // false for NaN
    check(in(s_.order, 0, double(song_.orders.size()) - 1) && in(s_.row, -1, 65535));
    check(in(s_.speed, 1, 255) && in(s_.bpm, 32, 255) && in(s_.delay, 0, 15) && in(s_.tick, 0, 255 * 16));
    check(in(s_.nextOrder, -1, 256) && in(s_.nextRow, -1, 65535) && in(s_.frames, 0, 1e5));
    for (Channel& c : s_.channels) {
        check(in(c.instrument, -1, double(song_.instruments.size()) - 1) && in(c.sample, -1, double(song_.samples.size()) - 1));
        const double length = c.sample >= 0 ? double(song_.samples[size_t(c.sample)].pcm.size()) : 0;
        check(!c.active || (length > 0 && in(c.pos, 0, length) && in(c.step, 0, 64)));
        check(in(c.period, 0, 32000) && in(c.target, 0, 32000));
        for (float v : {c.left, c.right, c.leftNow, c.rightNow, c.leftLast, c.rightLast, c.leftTail, c.rightTail}) check(in(v, -64, 64));
        for (int v : {c.volume, c.panning, c.volumeFrame, c.panningFrame, c.fade, c.autoSweep, c.autoPos, c.portaUp, c.portaDown,
                      c.portaTone, c.fineUp, c.fineDown, c.slide, c.fineVolUp, c.fineVolDown, c.offset, c.vibratoSpeed, c.vibratoDepth,
                      c.vibratoPos, c.vibratoWave, c.tremoloSpeed, c.tremoloDepth, c.tremoloPos, c.tremoloWave, c.loopRow, c.loopCount})
            check(in(v, 0, 65536));
        check(in(c.periodOffset, -4096, 4096) && in(c.volumeOffset, -4096, 4096) && in(c.arpeggio, 0, 15));
    }
}

} // namespace mpx
