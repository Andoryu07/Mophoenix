// Runs a game without a window: prints what it does and saves screenshots.
//   mpnrun game.mpn [--ms N] [--shot MS,...] [--press MS:KEY,...]
//          [--device N] [--out DIR] [--wav FILE] [--saves DIR] [--seconds N]
// Times are in milliseconds of game time. Keys: u d l r f(ire) s(elect) c(ancel) or a digit.
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <sstream>

#include "machine.h"
#include "png.h"

using namespace mpx;

static std::vector<std::string> split(const std::string& s) {
    std::vector<std::string> v;
    std::stringstream in(s);
    for (std::string t; std::getline(in, t, ',');) v.push_back(t);
    return v;
}

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "usage: mpnrun game.mpn [--ms N] [--shot MS,...] [--press MS:KEY,...] [--device N] [--out DIR] [--wav FILE] [--saves DIR]\n";
        return 2;
    }
    std::cout << std::unitbuf;
    u32 length = 5000;
    int seconds = 20;
    const auto started = std::chrono::steady_clock::now();
    std::string out = ".", wav;
    std::set<u32> shots;
    std::multimap<u32, char> presses;
    MachineConfig cfg;
    int device = -1;
    for (int i = 2; i + 1 < argc; i += 2) {
        std::string k = argv[i], v = argv[i + 1];
        if (k == "--ms") length = u32(std::atoi(v.c_str()));
        else if (k == "--shot") for (auto& s : split(v)) shots.insert(u32(std::atoi(s.c_str())));
        else if (k == "--press") for (auto& s : split(v)) presses.insert({u32(std::atoi(s.c_str())), s.back()});
        else if (k == "--device") device = std::atoi(v.c_str());
        else if (k == "--seconds") seconds = std::atoi(v.c_str());
        else if (k == "--out") out = v;
        else if (k == "--wav") wav = v;
        else if (k == "--saves") cfg.saveDir = v;
    }
    try {
        Bytes file;
        if (!readFile(argv[1], file)) throw Error("Cannot read the file");
        auto exe = std::make_shared<Executable>(std::move(file));
        std::cout << "Title: " << exe->info.title << "\nVendor: " << exe->info.vendor << "\nEncrypted: " << exe->info.encrypted
                  << "  3D: " << exe->info.uses3D << "  code " << exe->code.size() << "  resources " << exe->resources.size() << "\n";
        for (auto& m : exe->info.meta) std::cout << "  " << m.first << " = " << m.second << "\n";
        cfg.device = device >= 0 ? device : guessDevice(argv[1], exe->info);
        cfg.log = [](const std::string& s) { std::cout << "[log] " << s << "\n"; };
        u32 now = 0;
        cfg.clock = [&now] { return now; };
        Machine m(exe, cfg);
        Bytes sound;
        auto shot = [&](const std::string& name) {
            Bytes png = encodePng(m.frame().data(), m.screen().width, m.screen().height, 3);
            writeFile(out + "/" + name + ".png", png.data(), png.size());
        };
        while (now < length) {
            Input in;
            for (auto& p : presses)
                if (now >= p.first && now < p.first + 150) {
                    static const std::map<char, u32> keys = {{'u', BtnUp}, {'d', BtnDown}, {'l', BtnLeft}, {'r', BtnRight}, {'f', BtnFire}, {'s', BtnSelect}, {'c', BtnFire2}};
                    auto k = keys.find(p.second);
                    if (k != keys.end()) in.buttons |= k->second;
                    else in.keys.insert(u8(p.second));
                }
            m.setInput(in);
            Machine::Stop r = m.run(100000);
            if (r == Machine::Stop::Ended) {
                std::cout << "The game ended\n";
                break;
            }
            u32 step = r == Machine::Stop::Frame ? 50 : 2;
            if (!wav.empty()) {
                s16 buf[2 * kSampleRate / 20];
                m.audio().render(buf, int(kSampleRate * step / 1000));
                sound.insert(sound.end(), reinterpret_cast<u8*>(buf), reinterpret_cast<u8*>(buf + kSampleRate * step / 1000 * 2));
            }
            now += step;
            while (!shots.empty() && *shots.begin() <= now) {
                shot("t" + std::to_string(*shots.begin()));
                shots.erase(shots.begin());
            }
            if (std::chrono::steady_clock::now() - started > std::chrono::seconds(seconds)) {
                std::cout << "Time limit reached\n";
                break;
            }
        }
        char at[160];
        std::snprintf(at, sizeof at, "PC 0x%X  RA 0x%X  last call %s\n", m.cpu().reg[Cpu::PC], m.cpu().reg[Cpu::RA], m.lastCall().c_str());
        std::cout << at;
        std::cout << "Frames: " << m.frameCount() << "  instructions: " << m.instructions() << "  time " << now << " ms\n";
        if (!wav.empty()) {
            Bytes h(44);
            std::memcpy(&h[0], "RIFF", 4);
            wr32(&h[4], u32(36 + sound.size()));
            std::memcpy(&h[8], "WAVEfmt ", 8);
            wr32(&h[16], 16);
            wr16(&h[20], 1);
            wr16(&h[22], 2);
            wr32(&h[24], kSampleRate);
            wr32(&h[28], kSampleRate * 4);
            wr16(&h[32], 4);
            wr16(&h[34], 16);
            std::memcpy(&h[36], "data", 4);
            wr32(&h[40], u32(sound.size()));
            h.insert(h.end(), sound.begin(), sound.end());
            writeFile(wav, h.data(), h.size());
        }
    } catch (const std::exception& e) {
        std::cout << "Error: " << e.what() << "\n";
        return 1;
    }
    return 0;
}
