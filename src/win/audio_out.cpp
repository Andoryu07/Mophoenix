#include "audio_out.h"

#include <windows.h>

#include <audioclient.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>

namespace mpx {

using Microsoft::WRL::ComPtr;

AudioOut::AudioOut() : thread_([this] { loop(); }) {}

AudioOut::~AudioOut() {
    quit_ = true;
    thread_.join();
}

void AudioOut::setSource(Audio* source) {
    std::lock_guard<std::mutex> g(lock_);
    source_ = source;
}

void AudioOut::loop() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    // Start again whenever headphones are plugged in or the device goes away.
    while (!quit_) {
        playUntilError();
        for (int i = 0; i < 25 && !quit_; i++) Sleep(20);
    }
    CoUninitialize();
}

bool AudioOut::playUntilError() {
    ComPtr<IMMDeviceEnumerator> devices;
    ComPtr<IMMDevice> device;
    ComPtr<IAudioClient> client;
    ComPtr<IAudioRenderClient> render;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&devices)))) return false;
    if (FAILED(devices->GetDefaultAudioEndpoint(eRender, eConsole, &device))) return false;
    if (FAILED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, &client))) return false;

    WAVEFORMATEX f = {};
    f.wFormatTag = WAVE_FORMAT_PCM;
    f.nChannels = 2;
    f.nSamplesPerSec = kSampleRate;
    f.wBitsPerSample = 16;
    f.nBlockAlign = 4;
    f.nAvgBytesPerSec = kSampleRate * 4;
    const DWORD flags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
    if (FAILED(client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, 400000 /* 40 ms */, 0, &f, nullptr))) return false;
    UINT32 size = 0;
    if (FAILED(client->GetBufferSize(&size)) || FAILED(client->GetService(IID_PPV_ARGS(&render)))) return false;
    HANDLE ready = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!ready) return false;
    bool ok = SUCCEEDED(client->SetEventHandle(ready)) && SUCCEEDED(client->Start());
    int check = 0;
    while (ok && !quit_) {
        WaitForSingleObject(ready, 100);
        UINT32 queued = 0;
        BYTE* data = nullptr;
        ok = SUCCEEDED(client->GetCurrentPadding(&queued));
        if (ok && queued < size) {
            const UINT32 n = size - queued;
            ok = SUCCEEDED(render->GetBuffer(n, &data));
            if (ok) {
                {
                    std::lock_guard<std::mutex> g(lock_);
                    if (source_) source_->render(reinterpret_cast<s16*>(data), int(n));
                    else std::memset(data, 0, size_t(n) * 4);
                }
                ok = SUCCEEDED(render->ReleaseBuffer(n, 0));
            }
        }
        // Follow the user when another output becomes the default one.
        if (ok && ++check % 100 == 0) {
            ComPtr<IMMDevice> now;
            LPWSTR a = nullptr, b = nullptr;
            if (SUCCEEDED(devices->GetDefaultAudioEndpoint(eRender, eConsole, &now)) && SUCCEEDED(now->GetId(&a)) &&
                SUCCEEDED(device->GetId(&b)))
                ok = wcscmp(a, b) == 0;
            CoTaskMemFree(a);
            CoTaskMemFree(b);
        }
    }
    client->Stop();
    CloseHandle(ready);
    return ok;
}

} // namespace mpx
