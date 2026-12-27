#include "report.h"

#include <algorithm>
#include <chrono>

#include "png.h"

namespace mpx {

using Clock = std::chrono::steady_clock;

// Games and their details may hold anything; a report is one line for each.
static std::string line(const std::string& s, size_t most = 200) {
    std::string out;
    for (u32 c : decodeUtf8(s)) {
        if (out.size() >= most) return out + "...";
        appendUtf8(out, c < 32 || c == 127 ? ' ' : c);
    }
    return out;
}

template <class List> static std::string joined(const List& names) {
    std::string s;
    for (const std::string& n : names) s += (s.empty() ? "" : ", ") + line(n, 60);
    return s.empty() ? "none" : s;
}

std::string describe(const Game& game, const Machine& m) {
    const Executable& exe = m.executable();
    const DeviceProfile& phone = m.device();
    std::string s;
    auto add = [&](const char* what, const std::string& value) { s += std::string(what) + ": " + line(value, 2000) + "\n"; };
    auto hex = [](u32 v) {
        char b[16];
        std::snprintf(b, sizeof b, "0x%X", v);
        return std::string(b);
    };
    add("Game", game.title);
    add("Maker", exe.info.vendor);
    add("Game version", exe.info.version);
    add("Fingerprint", game.id); // tells versions of a game apart
    add("Kind", std::string(exe.info.uses3D ? "3D" : "2D") + (exe.info.encrypted ? ", encrypted" : "") + ", code " + std::to_string(exe.code.size()) +
                    ", data " + std::to_string(exe.data.size()) + ", resources " + std::to_string(exe.resources.size()));
    add("Phone", std::string(phone.name) + ", " + std::to_string(phone.width) + "x" + std::to_string(phone.height));
    add("Pictures shown", std::to_string(m.frameCount()));
    add("Instructions", std::to_string(m.instructions()));
    add("Place", hex(m.cpu().reg[Cpu::PC]) + ", called from " + hex(m.cpu().reg[Cpu::RA]) + ", last function " + m.lastCall());
    add("Functions missing and used", joined(m.missingFunctions()));
    add("Functions missing", joined(m.unknownFunctions()));
    return s;
}

// ------------------------------------------------------------------ check

namespace {
struct Player { // presses keys like somebody who does not know the game
    u32 random = 12345, until = 0, next = 4000;
    Input in;
    u32 roll(u32 n) { return random = random * 1103515245 + 12345, (random >> 16) % n; }
    const Input& at(u32 now, const DeviceProfile& phone) {
        if (now >= until) in.buttons = 0, in.keys.clear();
        if (now < next) return in;
        static const u32 buttons[] = {BtnFire, BtnFire, BtnFire, BtnFire, BtnUp, BtnDown, BtnDown, BtnLeft, BtnRight, BtnRight, BtnSelect, BtnFire2};
        const u32 r = roll(phone.pen ? 20 : 15);
        if (r < 12) in.buttons = buttons[r];
        else if (r < 15) in.keys = {'0' + roll(10)};
        else in.buttons = BtnPen, in.penX = int(roll(u32(phone.width))), in.penY = int(roll(u32(phone.height)));
        until = now + 100 + roll(4) * 100;
        next = until + 200 + roll(5) * 100;
        return in;
    }
};

struct Nobody : Link { // a connection that does not come about
    State state() override { return State::Closed; }
    size_t available() override { return 0; }
    size_t receive(u8*, size_t) override { return 0; }
    bool send(const u8*, size_t) override { return true; }
    void close() override {}
};
} // namespace

Check checkGame(const Library& library, const Game& game, const CheckOptions& options) {
    Check c;
    c.title = line(game.title, 80), c.file = game.file;
    auto remark = [&](Check::Verdict v, const std::string& s) {
        c.verdict = std::max(c.verdict, v);
        if (std::find(c.remarks.begin(), c.remarks.end(), s) == c.remarks.end() && c.remarks.size() < 20) c.remarks.push_back(line(s, 300));
    };
    MachineConfig cfg;
    cfg.device = clampv(options.device < 0 ? game.device : options.device, 0, int(kDevices.size()) - 1);
    cfg.gameDir = library.gamesDir();
    u32 now = 0;
    cfg.clock = [&] { return now; };
    cfg.log = [&](const std::string& s) { remark(Check::Unsure, s); };
    cfg.link = [&](bool, Link*) { return c.together = true, std::make_shared<Nobody>(); };
    cfg.online = [&](const OnlineRequest&) { return c.online = true, std::make_shared<Nobody>(); };
    cfg.texts = [&](const std::string&, const std::string&, bool) { return c.texts = true, std::make_shared<Nobody>(); };
    const DeviceProfile& phone = kDevices[size_t(cfg.device)];
    c.phone = phone.name;

    std::unique_ptr<Machine> m;
    std::vector<Color> last;
    u32 changed = 0, ends = 0, colorful = 0;
    size_t shots = 0;
    const u32 times[] = {std::min(3900u, options.length / 4), options.length / 3, options.length * 2 / 3, options.length - 1};
    double busy = 0;
    const auto started = Clock::now();
    try {
        Bytes file;
        if (!readFile(game.path, file)) throw Error("The file cannot be read.");
        const auto exe = std::make_shared<Executable>(std::move(file));
        m = std::make_unique<Machine>(exe, cfg);
        Player player;
        s16 sound[2 * kSampleRate / 20];
        while (now < options.length) {
            m->setInput(player.at(now, phone));
            const auto before = Clock::now();
            const Machine::Stop stop = m->run(100000);
            busy += std::chrono::duration<double, std::milli>(Clock::now() - before).count();
            const u32 step = stop == Machine::Stop::Frame ? 33 : 2;
            const int samples = int(kSampleRate * step / 1000);
            m->audio().render(sound, samples);
            if (!c.sound) c.sound = std::any_of(sound, sound + samples * 2, [](s16 v) { return v > 200 || v < -200; });
            now += step;
            if (stop == Machine::Stop::Frame) {
                c.frames++;
                const std::vector<Color>& f = m->frame();
                if (f != last) {
                    changed = now, last = f;
                    colorful += std::any_of(f.begin(), f.end(), [&](Color p) { return p != f[0]; });
                }
            }
            while (shots < std::size(times) && now >= times[shots]) c.pictures.push_back({m->screen().width, m->screen().height, m->frame()}), shots++;
            if (stop == Machine::Stop::Ended) {
                if (now < 4000) remark(Check::Bad, "Ends by itself after " + std::to_string(now) + " ms");
                if (now < 4000 || ++ends > 20) break;
                m = nullptr; // one key too many: start it again
                m = std::make_unique<Machine>(exe, cfg);
            }
            if (Clock::now() - started > std::chrono::seconds(options.patience)) {
                remark(Check::Unsure, "Slow: stopped after " + std::to_string(options.patience) + " seconds");
                break;
            }
        }
        if (!colorful) remark(Check::Bad, c.frames ? "The picture stays empty" : "Shows no picture");
        else if (now > changed + 20000) remark(Check::Unsure, "The picture has not changed for the last " + std::to_string((now - changed) / 1000) + " seconds, whatever was pressed");
    } catch (const std::exception& e) {
        remark(Check::Bad, (m ? "Stopped after " + std::to_string(now / 1000) + " s: " : "Does not start: ") + std::string(e.what()));
        if (m) c.pictures.push_back({m->screen().width, m->screen().height, m->frame()});
    }
    if (m) {
        auto unknown = m->unknownFunctions();
        unknown.erase(std::remove_if(unknown.begin(), unknown.end(), [&](const std::string& n) { return m->missingFunctions().count(n) != 0; }), unknown.end());
        if (!unknown.empty()) remark(Check::Unsure, "May need functions that are missing: " + joined(unknown));
        c.details = describe(game, *m);
    }
    c.played = now;
    c.speed = busy > 0 ? now / busy : 0;
    if (c.speed < 1.5 && now > 5000) remark(Check::Unsure, "Too slow for this computer");
    return c;
}

// ------------------------------------------------------------------- page

static std::string html(const std::string& s) {
    std::string out;
    for (char c : s) {
        if (c == '&') out += "&amp;";
        else if (c == '<') out += "&lt;";
        else if (c == '>') out += "&gt;";
        else if (c == '"') out += "&quot;";
        else out += c;
    }
    return out;
}

bool writeChecks(const std::string& folder, std::vector<Check> checks, const std::string& version) {
    if (!makeDirs(folder + "/pictures")) return false;
    std::stable_sort(checks.begin(), checks.end(), [](const Check& a, const Check& b) { return a.verdict > b.verdict; });
    static const char* const names[] = {"plays", "unsure", "broken"};
    size_t count[3] = {};
    for (const Check& c : checks) count[c.verdict]++;
    std::string page = "<!DOCTYPE html>\n<html lang=\"en\"><head><meta charset=\"utf-8\"><meta name=\"viewport\" content=\"width=device-width\">\n"
                       "<title>Checked games</title>\n<style>\n"
                       "body { font: 15px/1.5 system-ui, sans-serif; margin: 2em auto; max-width: 62em; padding: 0 1em; background: #f4f6ee; color: #1f2a1f }\n"
                       "section { border-top: 2px solid #1f2a1f; padding: 1em 0 } h2 { margin: 0; font-size: 1.15em } p { margin: .2em 0 }\n"
                       "img { image-rendering: pixelated; height: 200px; margin: .6em .6em 0 0; background: #000 }\n"
                       "b { padding: 0 .5em; border-radius: 3px; color: #fff } .plays { background: #2e7d32 } .unsure { background: #8a5a00 } .broken { background: #b3261e }\n"
                       "pre { white-space: pre-wrap; background: #e6ebd8; padding: .7em }\n</style></head><body>\n<h1>Checked games</h1>\n<p>";
    for (int v = 2; v >= 0; v--) page += "<b class=\"" + std::string(names[v]) + "\">" + std::to_string(count[v]) + " " + names[v] + "</b> ";
    page += "</p>\n<p>Mophoenix " + html(version) + " played every game by itself and pressed keys at random. That finds crashes, not games that look or sound wrong, so look at the pictures.</p>\n";
    bool written = true;
    for (size_t i = 0; i < checks.size(); i++) {
        const Check& c = checks[i];
        page += "<section>\n<h2><b class=\"" + std::string(names[c.verdict]) + "\">" + names[c.verdict] + "</b> " + html(c.title) + "</h2>\n<p>" + html(c.file);
        if (!c.phone.empty()) page += " &middot; " + html(c.phone);
        if (c.frames) {
            char b[80];
            std::snprintf(b, sizeof b, " &middot; %u pictures in %u s &middot; %.0f times as fast as needed", c.frames, c.played / 1000, c.speed);
            page += std::string(b) + (c.sound ? "" : " &middot; no sound") + (c.together ? " &middot; tried to play together" : "") + (c.online ? " &middot; tried to go online" : "") + (c.texts ? " &middot; tried to use text messages" : "");
        }
        page += "</p>\n";
        if (!c.remarks.empty()) {
            page += "<ul>";
            for (const std::string& r : c.remarks) page += "<li>" + html(r) + "</li>";
            page += "</ul>\n";
        }
        for (size_t k = 0; k < c.pictures.size(); k++) {
            const Picture& p = c.pictures[k];
            const std::string name = "pictures/" + std::to_string(i + 1) + "-" + std::to_string(k + 1) + ".png";
            const Bytes png = encodePng(p.pixels.data(), p.width, p.height, 1);
            written &= writeFile(folder + "/" + name, png.data(), png.size());
            page += "<img src=\"" + name + "\" alt=\"Picture " + std::to_string(k + 1) + "\">";
        }
        if (!c.details.empty()) page += "\n<details><summary>Details</summary><pre>" + html(c.details) + "</pre></details>";
        page += "\n</section>\n";
    }
    page += "</body></html>\n";
    return writeFile(folder + "/index.html", reinterpret_cast<const u8*>(page.data()), page.size()) && written;
}

} // namespace mpx
