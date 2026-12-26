// Tracker music: mophun's compact variant of FastTracker 2's XM format.
#pragma once
#include "util.h"

namespace mpx {

struct TrackerNote {
    u8 note = 0;       // 1-96, 97 = key off, 0 = none
    u8 instrument = 0; // from 1, 0 = none
    u8 effect = 0xFF;  // numbered as in XM files (0xE1 = E1x), 0xFF = none
    u8 param = 0;
    u8 volume = 0;     // XM volume column
};

struct TrackerEnvelope {
    enum : u8 { On = 1, Sustain = 2, Loop = 4 };
    struct Point { int x, y; };
    std::vector<Point> points;
    u8 flags = 0;
    int sustain = 0, loopStart = 0, loopEnd = 0;
    float at(int frame) const;
    // The frame after this one.
    int next(int frame, bool released) const;
};

struct TrackerSample {
    std::vector<s16> pcm;
    u32 loopStart = 0, loopEnd = 0;
    enum class Loop : u8 { None, Forward, PingPong } loop = Loop::None;
    int volume = 64, finetune = 0, relativeNote = 0;
};

struct TrackerInstrument {
    std::vector<u8> sampleOf; // for each note
    int fade = 0;
    u8 vibratoType = 0, vibratoSweep = 0, vibratoDepth = 0, vibratoRate = 0;
    TrackerEnvelope volume, panning;
};

struct TrackerPattern {
    int rows = 0;
    std::vector<TrackerNote> notes; // rows * channels
};

struct TrackerSong {
    bool linear = false; // how pitch slides work
    int channels = 0, speed = 6, bpm = 125;
    std::vector<u8> orders;
    std::vector<TrackerPattern> patterns;
    std::vector<TrackerSample> samples;
    std::vector<TrackerInstrument> instruments;
    size_t size = 0; // bytes the song takes up in the data
};

// False when the data is not a complete song.
bool parseTracker(const u8* data, size_t size, TrackerSong& song);

class TrackerPlayer {
public:
    explicit TrackerPlayer(TrackerSong song) : song_(std::move(song)) { rewind(); }
    void rewind();
    void play() { s_.playing = true; }
    void pause() { s_.playing = false; }
    bool playing() const { return s_.playing; }
    void render(float* stereo, int frames, float gain, int sampleRate); // adds to the buffer
    void state(Archive& ar);

    // Where the song is, for the tests.
    int order() const { return s_.order; }
    int row() const { return s_.row; }

private:
    // Plain data, so that a save state can simply copy it.
    struct Channel {
        int instrument = -1, sample = -1;
        int note = 0, finetune = 0;
        float period = 0, target = 0;
        int volume = 0, panning = 128;
        double pos = 0;
        s32 backwards = 0, active = 0, released = 0;
        int volumeFrame = 0, panningFrame = 0, fade = 32768;
        int autoSweep = 0, autoPos = 0;
        // Of the current row
        TrackerNote row;
        int periodOffset = 0, volumeOffset = 0, arpeggio = 0;
        // Effects remember their last parameter
        int portaUp = 0, portaDown = 0, portaTone = 0, fineUp = 0, fineDown = 0, slide = 0, fineVolUp = 0, fineVolDown = 0, offset = 0;
        int vibratoSpeed = 0, vibratoDepth = 0, vibratoPos = 0, vibratoWave = 0;
        int tremoloSpeed = 0, tremoloDepth = 0, tremoloPos = 0, tremoloWave = 0;
        int loopRow = 0, loopCount = 0;
        // Mixing
        double step = 0;
        float left = 0, right = 0;           // where the volume is going
        float leftNow = 0, rightNow = 0;     // and where it is
        float leftLast = 0, rightLast = 0;   // last output
        float leftTail = 0, rightTail = 0;   // fades out what a new note cut off
    };
    struct State {
        s32 playing = 0;
        int order = 0, row = 0, tick = 0, speed = 6, bpm = 125, delay = 0;
        int nextOrder = -1, nextRow = -1; // jump at the end of the row
        double frames = 0;                // until the next tick
        Channel channels[32];
    };

    void tick();
    void nextRow();
    void startRow(Channel& c);
    void firstTick(Channel& c);
    void laterTick(Channel& c);
    void trigger(Channel& c);
    void keyOff(Channel& c);
    void finish(Channel& c, int sampleRate);
    void slideVolume(Channel& c, int param);
    void slidePeriod(Channel& c, float by);
    void tonePorta(Channel& c);
    void vibrato(Channel& c);
    float period(int note, int finetune) const;
    void mix(Channel& c, float* out, int frames, float gain);

    TrackerSong song_;
    State s_;
};

} // namespace mpx
