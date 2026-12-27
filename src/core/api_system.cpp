// mophun API: memory, tasks, time, strings, files, input and device info.
#include <algorithm>
#include <cmath>
#include <ctime>
#include <functional>

#include "compress.h"
#include "machine.h"

namespace mpx {

// ----------------------------------------------------------------- memory

void Machine::vNewPtr() { ret(alloc(arg(0))); }
void Machine::vDisposePtr() {
    release(arg(0));
    ret(0);
}
void Machine::vMemFree() { ret(heapFree()); }

// ------------------------------------------------------------------ tasks

void Machine::vSetStackSize() {
    taskStack_ = clampv((arg(0) + 3) & ~3u, 0x1000u, 0x100000u);
    ret(taskStack_);
}

void Machine::vCreateTask() {
    Task t;
    t.stack = alloc(taskStack_);
    if (!t.stack || tasks_.size() >= 256) {
        release(t.stack);
        return ret(~0u);
    }
    t.id = nextTask_++;
    t.regs[Cpu::PC] = arg(0);
    t.regs[Cpu::P0] = arg(1);
    t.regs[Cpu::P1] = arg(2);
    t.regs[Cpu::P2] = arg(3);
    t.regs[Cpu::SP] = t.regs[Cpu::FP] = t.stack + taskStack_ - 16;
    t.regs[Cpu::RA] = 0xF0;
    tasks_.push_back(t);
    ready_.push_back(t.id);
    ret(u32(t.id));
}

void Machine::vDisposeTask() {
    s32 id = s32(arg(0));
    if (id == current_) return endTask();
    if (Task* t = findTask(id)) {
        release(t->stack);
        tasks_.erase(tasks_.begin() + (t - tasks_.data()));
        ready_.erase(std::remove(ready_.begin(), ready_.end(), id), ready_.end());
    }
    ret(0);
}

void Machine::vTaskAlive() { ret(findTask(s32(arg(0))) != nullptr); }
void Machine::vThisTask() { ret(u32(current_)); }
void Machine::vSend() {
    if (Task* t = findTask(s32(arg(0)))) t->mail = arg(1);
    ret(0);
}
void Machine::vReceive() {
    Task* t = findTask(current_);
    ret(t ? t->mail : 0);
}
void Machine::vReceiveAny() {
    Task* t = findTask(s32(arg(0)));
    ret(t ? t->mail : 0);
}

// ------------------------------------------------------- time and numbers

void Machine::vGetTickCount() {
    polled();
    ret(ticks());
}
void Machine::vGetTime() { ret(u32(std::time(nullptr))); }

static void writeDate(Memory& mem, u32 a, bool utc) {
    std::time_t now = std::time(nullptr);
    std::tm t = {};
#ifdef _WIN32
    utc ? gmtime_s(&t, &now) : localtime_s(&t, &now);
#else
    utc ? gmtime_r(&now, &t) : localtime_r(&now, &t);
#endif
    mem.w16(a, u32(t.tm_year + 1900));
    mem.w16(a + 2, u32(t.tm_mday));
    mem.w8(a + 4, u32(t.tm_mon + 1));
    mem.w8(a + 5, u32(t.tm_hour));
    mem.w8(a + 6, u32(t.tm_min));
    mem.w8(a + 7, u32(t.tm_sec));
}
void Machine::vGetTimeDate() { writeDate(mem_, arg(0), false); }
void Machine::vGetTimeDateUTC() { writeDate(mem_, arg(0), true); }

void Machine::vSetRandom() { random_ = u64(arg(0)) * 0x9E3779B97F4A7C15ULL + 1; }
void Machine::vGetRandom() {
    random_ = random_ * 6364136223846793005ULL + 1442695040888963407ULL;
    ret(u32(random_ >> 33) & 0xFFFF);
}

void Machine::vAbs() { ret(arg(0) & 0x80000000u ? 0u - arg(0) : arg(0)); }
void Machine::vLimit() {
    s32 v = s32(arg(0)), lo = s32(arg(1)), hi = s32(arg(2));
    ret(u32(v < lo ? lo : v > hi ? hi : v));
}
void Machine::htons() { ret(((arg(0) & 255) << 8) | ((arg(0) >> 8) & 255)); }
void Machine::htonl() {
    u32 v = arg(0);
    ret((v << 24) | ((v & 0xFF00) << 8) | ((v >> 8) & 0xFF00) | (v >> 24));
}
void Machine::vMul16() { ret(u32((s64(s32(arg(0))) * s32(arg(1))) >> 16)); }
void Machine::vDiv16() { ret(arg(1) ? u32(s64(s32(arg(0))) * 65536 / s32(arg(1))) : 0); }
static double angle(u32 v) { return (v & 0xFFF) * 6.283185307179586 / 4096; }
void Machine::vSinF16() { ret(u32(s32(std::lround(std::sin(angle(arg(0))) * 65536)))); }
void Machine::vCosF16() { ret(u32(s32(std::lround(std::cos(angle(arg(0))) * 65536)))); }

// ---------------------------------------------------------------- strings

void Machine::vStrLen() {
    u32 n = 0;
    while (mem_.r8(arg(0) + n)) n++;
    ret(n);
}

void Machine::vStrCpy() {
    u32 to = arg(0), from = arg(1);
    while (u32 c = mem_.r8(from)) {
        if (!mem_.valid(to, 2)) break;
        mem_.w8(to++, c);
        from++;
    }
    mem_.w8(to, 0);
    ret(to);
}

void Machine::vStrCat() {
    u32 to = arg(0), from = arg(1);
    while (mem_.r8(to)) to++;
    while (u32 c = mem_.r8(from)) {
        if (!mem_.valid(to, 2)) break;
        mem_.w8(to++, c);
        from++;
    }
    mem_.w8(to, 0);
    ret(to);
}

void Machine::vStrCmp() {
    u32 a = arg(0), b = arg(1);
    while (mem_.r8(a) && mem_.r8(a) == mem_.r8(b)) a++, b++;
    ret(mem_.r8(a) - mem_.r8(b));
}

void Machine::vStrLenU() {
    u32 n = 0;
    while (mem_.r16(arg(0) + n * 2)) n++;
    ret(n);
}

void Machine::vStrCpyU() {
    u32 to = arg(0), from = arg(1);
    while (u32 c = mem_.r16(from)) {
        if (!mem_.valid(to, 4)) break;
        mem_.w16(to, c);
        to += 2;
        from += 2;
    }
    mem_.w16(to, 0);
    ret(to);
}

void Machine::vStrCatU() {
    u32 to = arg(0), from = arg(1);
    while (mem_.r16(to)) to += 2;
    while (u32 c = mem_.r16(from)) {
        if (!mem_.valid(to, 4)) break;
        mem_.w16(to, c);
        to += 2;
        from += 2;
    }
    mem_.w16(to, 0);
    ret(to);
}

void Machine::vStrCmpU() {
    u32 a = arg(0), b = arg(1);
    while (mem_.r16(a) && mem_.r16(a) == mem_.r16(b)) a += 2, b += 2;
    ret(mem_.r16(a) - mem_.r16(b));
}

void Machine::vStrToU() {
    u32 to = arg(0), from = arg(1);
    while (u32 c = mem_.r8(from)) {
        if (!mem_.valid(to, 4)) break;
        mem_.w16(to, c);
        to += 2;
        from++;
    }
    mem_.w16(to, 0);
    ret(to);
}

static u32 writeNumber(Memory& mem, const std::string& digits, u32 to, u32 length, u32 pad) {
    // The padding goes after the number, up to `length` characters.
    for (char c : digits) mem.w8(to++, u8(c));
    for (u32 i = u32(digits.size()); i < length; i++) mem.w8(to++, pad);
    mem.w8(to, 0);
    return to;
}
void Machine::vitoa() { ret(writeNumber(mem_, std::to_string(s32(arg(0))), arg(1), arg(2) & 255, arg(3) & 255)); }
void Machine::vutoa() { ret(writeNumber(mem_, std::to_string(arg(0)), arg(1), arg(2) & 255, arg(3) & 255)); }

void Machine::vatoi() {
    u32 p = arg(0), v = 0;
    auto c = [&] { return mem_.r8(p); };
    while (c() == ' ' || (c() >= 9 && c() <= 13)) p++;
    bool neg = c() == '-';
    if (neg || c() == '+') p++;
    while (c() >= '0' && c() <= '9') v = v * 10 + (mem_.r8(p++) - '0');
    if (arg(1)) mem_.w32(arg(1), p);
    ret(neg ? 0u - v : v);
}

void Machine::format(u32 to, u32 fmt, u32 args) {
    std::string f = cstr(fmt), out;
    auto next = [&] {
        u32 v = mem_.r32(args);
        args += 4;
        return v;
    };
    for (size_t i = 0; i < f.size() && out.size() < 65536; i++) {
        if (f[i] != '%') {
            out += f[i];
            continue;
        }
        std::string spec = "%";
        int width = 0, precision = -1;
        size_t j = i + 1;
        while (j < f.size() && std::strchr("-+ #0", f[j])) spec += f[j++];
        while (j < f.size() && f[j] >= '0' && f[j] <= '9') width = std::min(width * 10 + f[j++] - '0', 256);
        if (j < f.size() && f[j] == '.') {
            precision = 0;
            for (j++; j < f.size() && f[j] >= '0' && f[j] <= '9'; j++) precision = std::min(precision * 10 + f[j] - '0', 256);
        }
        while (j < f.size() && (f[j] == 'l' || f[j] == 'h')) j++;
        if (j >= f.size()) break;
        if (width) spec += std::to_string(width);
        if (precision >= 0) spec += "." + std::to_string(precision);
        char conv = f[j], buf[600];
        i = j;
        switch (conv) {
        case '%': out += '%'; break;
        case 'd': case 'i': case 'u': case 'x': case 'X': case 'o': case 'c': {
            spec += conv;
            // `spec` only holds validated flags, bounded widths and `conv`.
            std::snprintf(buf, sizeof buf, spec.c_str(), next());
            out += buf;
            break;
        }
        case 'p': std::snprintf(buf, sizeof buf, "0x%x", next()); out += buf; break;
        case 's': {
            std::string s = cstr(next());
            if (precision >= 0) s.resize(std::min(s.size(), size_t(precision)));
            size_t fill = size_t(width) > s.size() ? size_t(width) - s.size() : 0;
            bool left = spec.find('-') != std::string::npos;
            out += left ? s + std::string(fill, ' ') : std::string(fill, ' ') + s;
            break;
        }
        default: out += '%'; out += conv;
        }
    }
    if (u8* p = mem_.ptr(to, u32(out.size() + 1))) std::memcpy(p, out.c_str(), out.size() + 1);
}

void Machine::vSprintf() {
    format(arg(0), arg(1), cpu_.reg[Cpu::SP]);
    ret(arg(0));
}
void Machine::vSprintfVa() {
    format(arg(0), arg(1), arg(2));
    ret(arg(0));
}
void Machine::DbgPrintf() { log("Game: " + cstr(arg(0))); }

// ----------------------------------------------------------- compression

void Machine::vDecompHdr() {
    u32 info = arg(0), src = arg(1);
    LzHeader h;
    const u8* p = mem_.ptr(src, u32(kLzHeaderSize));
    if (!p || !lzReadHeader(p, kLzHeaderSize, h)) return ret(~0u);
    if (info) {
        mem_.w16(info, 0);
        mem_.w16(info + 2, 0);
        mem_.w16(info + 4, 0);
        mem_.w32(info + 8, h.packedSize);
        mem_.w32(info + 12, h.unpackedSize);
        mem_.w32(info + 16, 0);
    }
    ret(h.unpackedSize);
}

void Machine::vDecompress() {
    u32 src = arg(0), to = arg(1);
    const u8* body = nullptr;
    size_t size = 0;
    LzHeader h;
    ret(~0u);
    if (src) {
        const u8* head = mem_.ptr(src, u32(kLzHeaderSize));
        if (!head || !lzReadHeader(head, kLzHeaderSize, h)) return;
        size = std::min<size_t>(h.packedSize, mem_.b.size() - src - kLzHeaderSize);
        body = head + kLzHeaderSize;
    } else {
        Stream* s = stream(s32(arg(2)));
        if (!s || !lzReadHeader(s->data.data() + s->pos, s->data.size() - s->pos, h)) return;
        body = s->data.data() + s->pos + kLzHeaderSize;
        size = std::min<size_t>(h.packedSize, s->data.size() - s->pos - kLzHeaderSize);
        s->pos += u32(kLzHeaderSize + size);
    }
    try {
        Bytes out = lzDecompress(h, body, size);
        u8* p = mem_.ptr(to, u32(out.size()));
        if (!p) return;
        std::copy(out.begin(), out.end(), p);
        ret(u32(out.size()));
    } catch (const Error& e) {
        log(e.what());
    }
}

// ---------------------------------------------------------------- streams

Machine::Stream* Machine::stream(s32 h) {
    auto it = streams_.find(h);
    return it == streams_.end() ? nullptr : &it->second;
}

bool Machine::loadSave(const std::string& file, Bytes& out) {
    if (cfg_.saveDir.empty()) {
        auto it = memorySaves_.find(file);
        if (it == memorySaves_.end()) return false;
        out = it->second;
        return true;
    }
    return readFile(savePath(file), out);
}

void Machine::flush(Stream& s) {
    if (!s.writable || !s.dirty) return;
    s.dirty = false;
    if (cfg_.saveDir.empty()) {
        memorySaves_[s.file] = s.data;
        return;
    }
    makeDirs(cfg_.saveDir);
    if (!writeFile(savePath(s.file), s.data.data(), s.data.size())) log("Could not write the save file " + s.file);
}

void Machine::flushSaves() {
    for (auto& s : streams_) flush(s.second);
}

s32 Machine::openStream(const std::string& name, u32 mode) {
    const u32 type = mode & 0xFF;
    const bool write = mode & ModeWrite, fresh = write && (mode & (ModeCreate | ModeTruncate));
    Stream s;
    s.writable = write;
    if (type == TypeResource) {
        // Games also save into their own resources; changes are kept aside.
        u32 index = mode >> 16;
        s.file = "resource-" + std::to_string(index) + ".sav";
        if (!fresh && !loadSave(s.file, s.data)) {
            if (index < exe_->resources.size()) s.data = exe_->resources[index];
            else if (!write) return -1;
        }
    } else if (type == TypeFile) {
        s.file = safeFileName(name) + ".sav";
        bool exists = loadSave(s.file, s.data);
        if (exists && (mode & ModeNew)) return -1;
        if (!exists) {
            const Bytes* packed = exe_->archiveFile(name);
            if (packed) {
                s.data = *packed;
            } else if (name.size() > 4 && name.compare(name.size() - 4, 4, ".mpc") == 0 && !exe_->archive().empty()) {
                s.data = exe_->archive();
            } else if (!cfg_.gameDir.empty() && !name.empty() && name.find_first_of("/\\:") == std::string::npos &&
                       readFile(cfg_.gameDir + "/" + name, s.data)) {
                // data file next to the game
            } else if (!write) {
                return -1;
            }
        }
        if (fresh) s.data.clear();
    } else {
        log("Stream type " + std::to_string(type) + " is not supported");
        return -1;
    }
    s.dirty = fresh;
    s.mode = mode;
    s32 h = nextStream_++;
    streams_[h] = std::move(s);
    return h;
}

void Machine::wait(const Wait& w) {
    wait_ = w;
    if (!finishWait()) cpu_.stop();
}

bool Machine::finishWait() {
    const Wait w = wait_;
    Stream* s = stream(w.handle);
    Link* link = s ? s->link.get() : nullptr;
    const Link::State state = link ? link->state() : Link::State::Closed;
    u32 result = ~0u;
    if (w.what == Wait::Open) {
        if (state == Link::State::Waiting) return false;
        if (state == Link::State::Open) result = u32(w.handle);
        else streams_.erase(w.handle);
    } else if (w.what == Wait::Answer || w.what == Wait::Headers) {
        u32 code = 0, length = 0;
        if (link) link->finish();
        if (link && link->answer(code, length)) {
            result = 0;
            if (w.what == Wait::Answer) {
                mem_.w32(arg(3) + 8, code);
                mem_.w32(arg(3) + 12, length);
                if (w.size) { // the game wants the first part right away
                    wait_.what = Wait::Read;
                    return finishWait();
                }
            } else if (u8* p = w.size ? mem_.ptr(w.address, w.size) : nullptr) {
                const std::string lines = link->headers();
                result = std::min(u32(lines.size()), w.size - 1);
                std::memcpy(p, lines.data(), result);
                p[result] = 0;
            }
        } else if (state != Link::State::Closed) {
            return false;
        }
    } else if (w.what == Wait::News) {
        // Who comes and goes, and what the others send, in one call
        Crowd* crowd = s ? s->crowd.get() : nullptr;
        u8* p = mem_.ptr(w.address, w.size);
        s32 id = Crowd::kEverybody;
        u32 sign = 0;
        result = 0;
        if (crowd && !crowd->news(id, sign)) {
            result = p && w.size ? u32(crowd->receive(p, w.size)) : 0;
            if (w.size && !p) result = ~0u;
            else if (result) id = crowd->from();
            else if (state != Link::State::Closed && !(w.size == 0 && crowd->available())) return false;
        }
        mem_.w32(arg(3) + 4, u32(id));
        mem_.w32(arg(3) + 8, sign);
    } else if (u8* p = mem_.ptr(w.address, w.size)) {
        if (w.what != Wait::Write) {
            if (link) link->finish();
            result = link ? u32(link->receive(p, w.size)) : 0;
            if (!result && state != Link::State::Closed) return false;
            if (result && w.what == Wait::ReadFrom && s->crowd) {
                mem_.w32(arg(3) + 4, u32(s->crowd->from()));
            } else if (result && w.what == Wait::ReadFrom) {
                u32 address = 0, port = 0;
                link->sender(address, port);
                mem_.w32(arg(3) + 4, address);
                mem_.w32(arg(3) + 8, port);
            }
        } else if (state != Link::State::Closed) {
            if (!link->send(p, w.size)) return false;
            result = link->refused() ? ~0u : w.size;
        }
    }
    wait_ = Wait();
    ret(result);
    return true;
}

void Machine::vStreamOpen() {
    const u32 mode = arg(1), type = mode & 0xFF;
    const bool waits = mode & ModeAccept;
    if (type == TypeBluetooth || type == TypeInfrared) return openLink(mode, cfg_.link ? cfg_.link(waits, nullptr) : nullptr);
    if (type == TypeSeveral) return openLink(mode, cfg_.link ? std::make_shared<Crowd>(waits, cfg_.link) : nullptr);
    if (type == TypeText) {
        // NUMBER:NAME or NUMBER::MARK
        const std::string name = arg(0) ? cstr(arg(0)) : "";
        const size_t colon = name.find(':');
        const std::string number = name.substr(0, colon);
        std::string mark = colon == std::string::npos ? "" : name.substr(colon + 1);
        if (!mark.empty()) mark = mark[0] == ':' ? mark.substr(1) + ":" : "BEGIN:EGAMEmvm/" + mark + ":";
        if (mark == ":") mark.clear();
        const bool reads = mode & ModeRead;
        return openLink(mode, cfg_.texts && (reads || !number.empty()) ? cfg_.texts(number, mark, reads) : nullptr);
    }
    if (type != TypeTcp && type != TypeUdp && type != TypeWeb) return ret(u32(openStream(type == TypeResource ? "" : cstr(arg(0)), mode)));
    OnlineRequest r;
    r.kind = type == TypeTcp ? OnlineRequest::Tcp : type == TypeUdp ? OnlineRequest::Udp : OnlineRequest::Web;
    r.name = arg(0) ? cstr(arg(0)) : "";
    if (type == TypeWeb) {
        const u32 method = mode >> 16 & 7;
        if (method > OnlineRequest::Options) return ret(~0u);
        r.method = OnlineRequest::Method(method);
        r.noData = mode & 0x80000;
    } else {
        r.waits = waits;
        r.port = u16(mode >> 16);
    }
    openLink(mode, cfg_.online ? cfg_.online(r) : nullptr);
}

void Machine::openLink(u32 mode, std::shared_ptr<Link> link) {
    if (!link) return ret(~0u);
    Stream s;
    s.mode = mode;
    s.remote = true;
    s.crowd = std::dynamic_pointer_cast<Crowd>(link);
    s.link = std::move(link);
    const s32 h = nextStream_++;
    streams_[h] = std::move(s);
    wait({Wait::Open, h, 0, 0});
}

void Machine::vStreamRead() {
    Stream* s = stream(s32(arg(0)));
    if (!s || s32(arg(2)) < 0) return ret(~0u);
    if ((s->mode & 0xFF) == TypeText && !(s->mode & ModeRead)) return ret(~0u); // nothing would ever come
    if (s->remote) return arg(2) ? wait({Wait::Read, s32(arg(0)), arg(1), arg(2)}) : ret(0);
    u32 n = std::min(arg(2), u32(s->data.size()) - s->pos);
    u8* to = mem_.ptr(arg(1), n);
    if (!to) return ret(~0u);
    if (n) std::memcpy(to, s->data.data() + s->pos, n);
    s->pos += n;
    ret(n);
}

void Machine::vStreamWrite() {
    Stream* s = stream(s32(arg(0)));
    u32 n = arg(2);
    if (s && s->crowd) s->crowd->aim(Crowd::kEverybody);
    if (s && s->remote) return n ? wait({Wait::Write, s32(arg(0)), arg(1), n}) : ret(0);
    const u8* from = mem_.ptr(arg(1), n);
    if (!s || !s->writable || !from || s->pos + u64(n) > 16u << 20) return ret(~0u);
    if (s->pos + n > s->data.size()) s->data.resize(s->pos + n);
    if (n) std::memcpy(s->data.data() + s->pos, from, n);
    s->pos += n;
    s->dirty = true;
    ret(n);
}

// Both take a structure that starts with its own size. Without it, they are
// like the calls above.
void Machine::vStreamFrom() {
    Stream* s = stream(s32(arg(0)));
    const u32 extra = arg(3), type = s ? s->mode & 0xFF : 0;
    if (!s || !s->remote || !extra || (type != TypeUdp && type != TypeWeb && type != TypeSeveral)) return vStreamRead();
    if (s32(arg(2)) < 0) return ret(~0u);
    if (type == TypeSeveral && mem_.r32(extra) >= 12) return wait({Wait::News, s32(arg(0)), arg(1), arg(2)});
    const Wait w = {Wait::ReadFrom, s32(arg(0)), arg(1), arg(2)};
    if (type != TypeWeb) return w.size ? wait(w) : ret(0);
    const u32 what = mem_.r32(extra + 4);
    if (what > 1) return ret(~0u);
    wait({what ? Wait::Answer : Wait::Headers, w.handle, w.address, w.size});
}

void Machine::vStreamTo() {
    Stream* s = stream(s32(arg(0)));
    const u32 extra = arg(3), type = s ? s->mode & 0xFF : 0;
    if (s && s->crowd && extra) {
        const s32 id = s32(mem_.r32(extra + 4));
        if (mem_.r32(extra) >= 12 && mem_.r32(extra + 8) == Crowd::Left) return s->crowd->dismiss(id), ret(0);
        if (s32(arg(2)) < 0 || !s->crowd->aim(id)) return ret(~0u);
        return arg(2) ? wait({Wait::Write, s32(arg(0)), arg(1), arg(2)}) : ret(0);
    }
    if (s && s->link && extra) {
        if (type == TypeUdp) s->link->aim(mem_.r32(extra + 4), mem_.r32(extra + 8));
        if (type == TypeWeb && mem_.r32(extra + 4) == 0) s->link->setHeaders(mem_.r32(extra + 8) ? cstr(mem_.r32(extra + 8)) : "");
    }
    vStreamWrite();
}

void Machine::vStreamSeek() {
    Stream* s = stream(s32(arg(0)));
    if (!s || s->remote) return ret(~0u);
    s64 base = arg(2) == 1 ? s->pos : arg(2) == 2 ? s64(s->data.size()) : 0;
    s->pos = u32(clampv<s64>(base + s32(arg(1)), 0, s64(s->data.size())));
    ret(s->pos);
}

void Machine::vStreamClose() {
    if (Stream* s = stream(s32(arg(0)))) {
        flush(*s);
        if (s->link) s->link->close();
        streams_.erase(s32(arg(0)));
    }
    ret(0);
}

void Machine::vStreamReady() {
    Stream* s = stream(s32(arg(0)));
    if (!s || !s->remote) return ret(s ? arg(1) : 0);
    polled();
    // A closed connection counts as readable; reading then returns 0.
    const bool open = s->link && s->link->state() == Link::State::Open;
    if (open && (arg(1) & (ModeRead | ModeWrite)) == ModeRead) s->link->finish();
    u32 ready = 0;
    if (arg(1) & ModeRead && (!open || s->link->available())) ready |= ModeRead;
    if (arg(1) & ModeWrite && open && s->link->writable()) ready |= ModeWrite;
    if (open && s->crowd) ready |= s->crowd->signs();
    ret(ready);
}

void Machine::vStreamMode() {
    Stream* s = stream(s32(arg(0)));
    ret(s ? s->mode : ~0u);
}

// ------------------------------------------------------------------ input

static const struct { u32 key, button; } kJoystickKeys[] = {
    {'2', BtnUp}, {'8', BtnDown}, {'4', BtnLeft}, {'6', BtnRight}, {'5', BtnFire},
};

void Machine::vGetButtonData() {
    u32 b = input_.buttons;
    for (auto& k : kJoystickKeys)
        if (input_.keys.count(k.key)) b |= k.button;
    if (!kDevices[size_t(cfg_.device)].pen) b &= ~u32(BtnPen);
    polled();
    ret(b);
}

void Machine::vGetPointerPos() {
    polled();
    if (!kDevices[size_t(cfg_.device)].pen) return ret(0);
    ret(u32(clampv(input_.penY, 0, screen_.height - 1)) << 16 | u32(clampv(input_.penX, 0, screen_.width - 1)));
}

void Machine::vTestKey() {
    // Joystick movements also count as the matching keypad keys, and as the
    // Sony Ericsson key codes 202-217.
    static const struct { u32 key, buttons; } map[] = {
        {'1', BtnUp | BtnLeft}, {'2', BtnUp}, {'3', BtnUp | BtnRight}, {'4', BtnLeft}, {'5', BtnFire}, {'6', BtnRight},
        {'7', BtnDown | BtnLeft}, {'8', BtnDown}, {'9', BtnDown | BtnRight}, {'0', BtnSelect}, {'*', BtnFire},
        {'#', BtnFire2}, {202, BtnFire}, {203, BtnFire2}, {204, BtnFire2}, {205, BtnLeft}, {206, BtnRight},
        {210, BtnUp}, {211, BtnDown}, {214, BtnFire}, {216, BtnFire}, {217, BtnSelect}, {27, BtnFire2},
    };
    u32 key = arg(0);
    if (input_.keys.count(key)) return ret(1);
    for (auto& m : map)
        if (m.key == key && (input_.buttons & m.buttons) == m.buttons) return ret(1);
    ret(0);
}

void Machine::vScanKeys() {
    if (!input_.keys.empty()) return ret(*input_.keys.begin());
    const u32 b = input_.buttons;
    static const struct { u32 buttons, key; } order[] = {
        {BtnUp | BtnLeft, '1'}, {BtnUp | BtnRight, '3'}, {BtnDown | BtnLeft, '7'}, {BtnDown | BtnRight, '9'},
        {BtnUp, '2'}, {BtnDown, '8'}, {BtnLeft, '4'}, {BtnRight, '6'}, {BtnFire, '5'}, {BtnFire2, '*'}, {BtnSelect, 217},
    };
    for (auto& o : order)
        if ((b & o.buttons) == o.buttons) return ret(o.key);
    ret(0);
}

// ----------------------------------------------------------------- device

void Machine::vGetCaps() {
    const DeviceProfile& dev = kDevices[size_t(cfg_.device)];
    u32 p = arg(1);
    switch (arg(0)) {
    case 0: // video
        mem_.w16(p, 8);
        // The format of the screen (RGB332). 3D games also look for the 3D flag,
        // while some 2D games refuse to run when they see it.
        mem_.w16(p + 2, exe_->info.uses3D ? 0x1007 : 7);
        mem_.w16(p + 4, u32(dev.width));
        mem_.w16(p + 6, u32(dev.height));
        break;
    case 1: { // input: the keypad, and maybe a pen
        const bool counts = mem_.r16(p) >= 6; // games made for older versions leave no room for the number of keys
        mem_.w16(p, counts ? 6 : 4);
        mem_.w16(p + 2, 8 | (dev.pen ? 1 : 0));
        if (counts) mem_.w8(p + 4, 12);
        break;
    }
    case 2: // sound: tones, waves, MIDI, stereo, 8/16 bit, all controls
        mem_.w16(p, exe_->info.uses3D ? 12 : 4);
        mem_.w16(p + 2, 0x7FF);
        if (exe_->info.uses3D) {
            mem_.w16(p + 4, 22050);
            mem_.w16(p + 6, 2);
            mem_.w16(p + 8, 16);
            mem_.w16(p + 10, 8);
        }
        break;
    case 3: // communication: files, and maybe TCP, UDP and the web, or Bluetooth and infrared, which Sony Ericsson phones use through OBEX
        mem_.w16(p, 4);
        mem_.w16(p + 2, 1 | (cfg_.link ? 0x18 | (dev.vendor == kDevices[0].vendor ? 0x8000 : 0) : 0) | (cfg_.online ? 0x86 : 0) | (cfg_.texts ? 0x20 : 0));
        break;
    case 4: // system: Unicode, vibration
        mem_.w16(p, 12);
        mem_.w16(p + 2, 5);
        mem_.w32(p + 4, (dev.model << 16) | dev.vendor);
        mem_.w32(p + 8, 0);
        break;
    default:
        mem_.w16(p, 4);
        mem_.w16(p + 2, 0);
    }
    ret(1);
}

void Machine::vSysCtl() {
    if (arg(0) == 1 && cfg_.vibrate) cfg_.vibrate(arg(1) & 1 ? int(arg(1) >> 16) : 0);
    ret(arg(0) == 1);
}

void Machine::vTerminateVMGP() {
    ended_ = true;
    cpu_.stop();
}

void Machine::vGetVMGPInfo() { ret(2u << 16 | (exe_->info.uses3D ? 50 : 30)); }
void Machine::vUID() { ret(0x4D504F58); }
void Machine::returnOne() { ret(1); }
void Machine::returnZero() { ret(0); }

const std::vector<Machine::Api>& Machine::systemApi() {
#define API(n) {#n, &Machine::n}
    static const std::vector<Api> list = {
        API(vNewPtr), {"vMalloc", &Machine::vNewPtr}, {"vNewPtrDbg", &Machine::vNewPtr},
        {"vNewPtrClear", &Machine::vNewPtr}, API(vDisposePtr), {"vFreePtr", &Machine::vDisposePtr}, API(vMemFree),
        {"vMaxFreeBlock", &Machine::vMemFree}, {"vMemAvail", &Machine::vMemFree}, API(vGetTickCount), API(vGetTime),
        API(vGetTimeDate), API(vGetTimeDateUTC), API(vGetRandom), API(vSetRandom), API(vGetCaps), API(vSysCtl),
        API(vTerminateVMGP), API(vSetStackSize), API(vCreateTask), API(vDisposeTask), API(vTaskAlive), API(vThisTask),
        API(vSend), API(vReceive), API(vReceiveAny), API(vAbs), API(vLimit), API(htons), {"ntohs", &Machine::htons},
        API(htonl), {"ntohl", &Machine::htonl}, API(vStrLen), API(vStrCpy), API(vStrCat), API(vStrCmp), API(vStrLenU),
        API(vStrCpyU), API(vStrCatU), API(vStrCmpU), API(vStrToU), API(vitoa), API(vutoa), API(vatoi), API(vSprintf), API(vSprintfVa), API(DbgPrintf),
        API(vDecompHdr), API(vDecompress), API(vStreamOpen), API(vStreamRead), API(vStreamWrite), API(vStreamSeek),
        API(vStreamClose), API(vStreamReady), API(vStreamMode), API(vStreamFrom), API(vStreamTo), API(vGetButtonData),
        API(vGetPointerPos), API(vTestKey), API(vScanKeys), API(vGetVMGPInfo),
        API(vUID), API(vMul16), API(vDiv16), API(vSinF16), API(vCosF16), {"vCheckDataCert", &Machine::returnOne},
        {"vCheckDataCertFile", &Machine::returnOne}, {"vCheckNetwork", &Machine::returnOne},
        {"vCheckIMEI", &Machine::returnOne}, // the number of this phone is whatever the game expects
        {"vYieldToSystem", &Machine::returnZero},
    };
#undef API
    return list;
}

} // namespace mpx
