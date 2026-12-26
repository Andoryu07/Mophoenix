// Plays the sound of the running game through WASAPI.
#pragma once
#include <atomic>
#include <mutex>
#include <thread>

#include "audio.h"

namespace mpx {

class AudioOut {
public:
    AudioOut();
    ~AudioOut();
    // Null for silence. After this returns, the previous source is not used any more.
    void setSource(Audio* source);

private:
    void loop();
    bool playUntilError();
    std::mutex lock_;
    Audio* source_ = nullptr;
    std::atomic<bool> quit_{false};
    std::thread thread_;
};

} // namespace mpx
