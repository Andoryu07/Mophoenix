// Sound: PCM/ADPCM voices, simple tones, MIDI and tracker music, mixed to
// 16-bit stereo.
#pragma once
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>

#include "tracker.h"
#include "util.h"

namespace mpx {

constexpr int kSampleRate = 44100;

struct MidiEvent {
    u32 tick;
    u32 message; // status | data1 << 8 | data2 << 16; status 0xFF = tempo in `tempo`
    u32 tempo;
};

struct MidiSong {
    std::vector<MidiEvent> events;
    u32 division = 96;
    u32 endTick = 0;
};

bool parseMidi(const Bytes& data, MidiSong& song);
std::vector<s16> decodeAdpcm(const u8* data, size_t size);
std::vector<s16> decodeTrackerAdpcm(const u8* data, size_t size); // of samples in tracker songs

// Two-operator FM synthesizer, in the spirit of the sound chips in early
// 2000s phones.
class FmSynth {
public:
    FmSynth() { reset(); }
    void reset();
    void message(u32 msg);
    void render(float* stereo, int frames); // adds to the buffer

private:
    struct Voice {
        bool active = false, released = false, held = false, drum = false;
        u8 channel = 0, note = 0;
        u32 age = 0;
        float phase = 0, modPhase = 0, feedback = 0;
        float step = 0, modRatio = 1, modIndex = 0, modDecay = 0, feedbackAmount = 0;
        float level = 0, gain = 0, attack = 0, decay = 0, sustain = 0, release = 0;
        bool attacking = false;
        float noise = 0, pitchDrop = 1;
    };
    struct Channel {
        u8 program = 0;
        float volume = 100 / 127.f, expression = 1, pan = 0.5f, bend = 1;
        bool pedal = false;
    };
    void noteOn(int ch, int note, int velocity);
    void noteOff(int ch, int note);
    Voice voices_[32];
    Channel channels_[16];
    u32 clock_ = 0, noiseSeed_ = 1;
};

class Audio {
public:
    // Called from the audio thread.
    void render(s16* stereo, int frames);

    // When set, music goes to this receiver (e.g. a system synthesizer)
    // instead of the built-in one.
    void setMidiOut(std::function<void(u32)> out);
    std::atomic<bool> musicEnabled{true}, effectsEnabled{true};
    std::atomic<int> volume{100}; // percent

    // Freeze everything, e.g. while the emulator is paused.
    void setPaused(bool paused);

    // Sound effects
    int load(std::vector<s16> pcm, int channels, int rate, u32 loopStart, u32 loopEnd);
    void unload(int handle);
    void unloadAll();
    int control(int handle, int command, int param);
    void beep(int frequency, int milliseconds);

    // Music
    bool playMidi(Bytes data, bool loop);
    void stopMidi();

    // Tracker music. A song starts at `data`, which may go on after it. When
    // it cannot be read the handle is still valid, but stays silent.
    int loadTracker(const u8* data, size_t size, bool& understood);
    void unloadTracker(int handle);
    void unloadAllTrackers();
    int controlTracker(int handle, int command, int param);

    void state(Archive& ar);
    void trackerState(Archive& ar);

private:
    struct Sound {
        std::vector<s16> pcm;
        int channels = 1, rate = 8000;
        u32 loopStart = 0, loopEnd = 0; // frames
        double pos = 0, step = 0;
        int loops = 0; // remaining, -1 = forever
        float volume = 1, pan = 0;
        bool playing = false;
    };
    void send(u32 msg);
    void silence();
    void runMidi(float* mix, int frames);
    void rewindSong();

    std::mutex lock_;
    std::map<int, Sound> sounds_;
    int nextSound_ = 1;
    float master_ = 1;
    bool paused_ = false;

    double beepPhase_ = 0, beepStep_ = 0;
    int beepLeft_ = 0;

    FmSynth synth_;
    std::function<void(u32)> midiOut_;
    Bytes songData_;
    MidiSong song_;
    bool songPlaying_ = false, songLoop_ = false;
    size_t songEvent_ = 0;
    double songTick_ = 0;
    u32 songTempo_ = 500000;
    std::vector<float> mix_;

    struct Tracker {
        Bytes data;
        std::unique_ptr<TrackerPlayer> player; // none if the song could not be read
        float volume = 1;
    };
    std::map<int, Tracker> trackers_;
    int nextTracker_ = 1;
};

} // namespace mpx
