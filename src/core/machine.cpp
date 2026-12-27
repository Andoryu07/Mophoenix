#include "machine.h"

#include <algorithm>
#include <unordered_map>

namespace mpx {

// Addresses in the null page that return control to the emulator.
static constexpr u32 kTaskReturn = 0xF0, kConstructorReturn = 0xE0;

const std::vector<DeviceProfile> kDevices = {
    {"Sony Ericsson T300", 101, 80, 0, 3},     {"Sony Ericsson T310", 101, 80, 1, 3},
    {"Sony Ericsson T610", 128, 160, 2, 3},    {"Nokia 7650", 176, 208, 3, 4},
    {"Sony Ericsson P800", 208, 320, 4, 3, true},    {"Sony Ericsson T226", 101, 80, 5, 3},
    {"Motorola A920", 208, 320, 6, 5, true},         {"Nokia N-Gage", 176, 208, 7, 4},
    {"Nokia 3650", 176, 208, 8, 4},            {"Tiger Telematics Gametrac", 176, 220, 9, 7},
    {"Sony Ericsson P900", 208, 320, 10, 3, true},   {"Nokia 6600", 176, 208, 11, 4},
    {"Motorola A925", 208, 320, 12, 5, true},        {"Siemens SX1", 176, 220, 13, 8},
    {"Archos AV500", 176, 220, 14, 0},         {"Sendo X", 176, 220, 15, 10},
};

int guessDevice(const std::string& fileName, const GameInfo& info) {
    std::string n;
    for (char c : fileName) n += char(c >= 'A' && c <= 'Z' ? c + 32 : c);
    auto has = [&](const char* s) { return n.find(s) != std::string::npos; };
    if (has("multiscreen")) return 2;
    static const struct { const char* tag; int device; } tags[] = {
        {"t300", 0}, {"t310", 1}, {"t226", 5}, {"t230", 5}, {"t610", 2}, {"t630", 2}, {"z600", 2},
        {"7650", 3}, {"p800", 4}, {"p900", 10}, {"3650", 8}, {"6600", 11}, {"n-gage", 7}, {"ngage", 7},
        {"sx1", 13}, {"101x80", 1}, {"128x160", 2}, {"128x128", 2}, {"176x208", 3}, {"208x320", 4}, {"176x220", 13},
    };
    for (const auto& t : tags)
        if (has(t.tag)) return t.device;
    return info.uses3D ? 7 : 2;
}

Machine::Machine(std::shared_ptr<const Executable> exe, MachineConfig config)
    : exe_(std::move(exe)), cfg_(std::move(config)), cpu_(mem_, *this),
      screen_(kDevices.at(size_t(cfg_.device)).width, kDevices.at(size_t(cfg_.device)).height),
      gl_(screen_, mem_) {
    shown_ = screen_.pixels;
    clockBase_ = cfg_.clock ? cfg_.clock() : 0;
    // Honey Cave 2 draws its sprites in opaque mode and still relies on black
    // being see-through.
    std::string title = exe_->info.title;
    keyedRgb332_ = title.find("Honey Cave 2") != std::string::npos || title.find("HoneyCave2") != std::string::npos ||
                   title.find("Honey Cave II") != std::string::npos;
    load();
}

Machine::~Machine() {
    flushSaves();
    for (auto& s : streams_)
        if (s.second.link) s.second.link->close();
}

void Machine::load() {
    auto align = [](u32 v) { return (v + 0xFFF) & ~0xFFFu; };
    const u32 codeAt = Memory::kGuard;
    const u32 dataAt = codeAt + align(u32(exe_->code.size()));
    const u32 bssAt = dataAt + align(u32(exe_->data.size()));
    // Games do not always declare the heap they need; phones had some to spare.
    const u32 heapSize = clampv(align(exe_->heapSize / 3 * 4), 4u << 20, 64u << 20);
    const u32 stackSize = std::max(align(exe_->stackSize), 0x40000u);
    heapStart_ = bssAt + align(exe_->bssSize) + 0x1000;
    heapEnd_ = heapStart_ + heapSize;
    stackTop_ = heapEnd_ + stackSize;

    mem_.b.assign(stackTop_ + 0x1000, 0);
    std::copy(exe_->code.begin(), exe_->code.end(), mem_.b.begin() + codeAt);
    std::copy(exe_->data.begin(), exe_->data.end(), mem_.b.begin() + dataAt);
    cpu_.codeStart = codeAt;
    cpu_.codeEnd = codeAt + u32(exe_->code.size());
    if (exe_->code.size() < 4) throw Error("The game contains no code.");
    free_[heapStart_] = heapSize;
    link();

    tasks_.emplace_back();
    cpu_.reg[Cpu::SP] = cpu_.reg[Cpu::FP] = stackTop_ - 16;
    if (constructors_) {
        cpu_.reg[Cpu::PC] = kConstructorReturn;
    } else {
        cpu_.reg[Cpu::RA] = kTaskReturn;
        cpu_.reg[Cpu::PC] = codeAt;
    }
}

void Machine::link() {
    const u32 codeAt = Memory::kGuard;
    const u32 dataAt = codeAt + ((u32(exe_->code.size()) + 0xFFF) & ~0xFFFu);
    const u32 bssAt = dataAt + ((u32(exe_->data.size()) + 0xFFF) & ~0xFFFu);
    auto base = [&](u32 section) { return section == 1 ? codeAt : section == 2 ? dataAt : bssAt; };

    std::unordered_map<std::string, Fn> known;
    for (const auto* list : {&graphicsApi(), &graphics3dApi(), &systemApi(), &soundApi()})
        for (const Api& a : *list) known[a.name] = a.fn;

    cpu_.pool.resize(exe_->pool.size());
    for (size_t i = 0; i < exe_->pool.size(); i++) {
        const PoolItem& it = exe_->pool[i];
        Cpu::PoolValue& v = cpu_.pool[i];
        switch (it.type) {
        case PoolType::Import: {
            std::string name = exe_->symbol(it.meta);
            auto f = known.find(name);
            v.function = int(functions_.size());
            functions_.push_back(f == known.end() ? nullptr : f->second);
            functionNames_.push_back(name);
            break;
        }
        case PoolType::Global:
            if (exe_->symbol(it.meta) == "~C") constructors_ = base(it.section) + it.value;
            // fall through
        case PoolType::Local: v.value = base(it.section) + it.value; break;
        case PoolType::SectionReloc: {
            u32 at = base(it.section) + it.value;
            v.value = mem_.r32(at) + base(it.meta);
            mem_.w32(at, v.value);
            break;
        }
        case PoolType::Const32: v.value = it.value; break;
        case PoolType::SymbolAdd:
            v.value = (it.meta - 1 < i ? cpu_.pool[it.meta - 1].value : 0) + it.value;
            break;
        default: break;
        }
    }
}

void Machine::systemCall(int f) {
    lastCall_ = f;
    if (Fn fn = functions_[size_t(f)]) {
        (this->*fn)();
        return;
    }
    const std::string& name = functionNames_[size_t(f)];
    if (missing_.insert(name).second) log("Function not implemented: " + name);
    ret(0);
}

std::vector<std::string> Machine::unknownFunctions() const {
    std::set<std::string> names;
    for (size_t i = 0; i < functions_.size(); i++)
        if (!functions_[i]) names.insert(functionNames_[i]);
    return {names.begin(), names.end()};
}

void Machine::trap(u32 pc) {
    if (pc == kConstructorReturn) {
        // C++ games list their static constructors at "~C", ending with 0.
        u32 fn = constructors_ ? mem_.r32(constructors_) : 0;
        if (fn) {
            constructors_ += 4;
            cpu_.reg[Cpu::RA] = kConstructorReturn;
            cpu_.reg[Cpu::PC] = fn;
        } else {
            constructors_ = 0;
            cpu_.reg[Cpu::RA] = kTaskReturn;
            cpu_.reg[Cpu::PC] = cpu_.codeStart;
        }
        return;
    }
    if (pc == kTaskReturn || pc == 0) {
        endTask();
        return;
    }
    char msg[96];
    std::snprintf(msg, sizeof msg, "The game jumped to an invalid address (0x%X, from 0x%X).", pc, cpu_.reg[Cpu::RA]);
    throw Error(msg);
}

Machine::Stop Machine::run(u32 budget) {
    if (ended_) return Stop::Ended;
    frameDone_ = false;
    polls_ = 0;
    if (dialog_.active) {
        runDialog();
        return Stop::Frame;
    }
    if (wait_.what != Wait::Nothing && !finishWait()) return Stop::Slice;
    cpu_.run(budget);
    return ended_ ? Stop::Ended : frameDone_ ? Stop::Frame : Stop::Slice;
}

u32 Machine::ticks() { return cfg_.clock ? cfg_.clock() - clockBase_ : u32(cpu_.executed / 5000); }

// ------------------------------------------------------------------- heap

u32 Machine::alloc(u32 size) {
    if (size > heapEnd_ - heapStart_) return 0;
    size = std::max(8u, (size + 7) & ~7u);
    for (auto it = free_.begin(); it != free_.end(); ++it) {
        if (it->second < size) continue;
        u32 at = it->first, left = it->second - size;
        free_.erase(it);
        if (left) free_[at + size] = left;
        used_[at] = size;
        std::memset(&mem_.b[at], 0, size);
        return at;
    }
    log("Out of memory allocating " + std::to_string(size) + " bytes");
    return 0;
}

void Machine::release(u32 at) {
    auto it = used_.find(at);
    if (it == used_.end()) return;
    u32 size = it->second;
    used_.erase(it);
    auto next = free_.lower_bound(at);
    if (next != free_.end() && next->first == at + size) {
        size += next->second;
        next = free_.erase(next);
    }
    if (next != free_.begin()) {
        auto prev = std::prev(next);
        if (prev->first + prev->second == at) {
            prev->second += size;
            return;
        }
    }
    free_[at] = size;
}

u32 Machine::heapFree() const {
    u32 n = 0;
    for (auto& f : free_) n += f.second;
    return n;
}

// ------------------------------------------------------------------ tasks

Machine::Task* Machine::findTask(s32 id) {
    for (Task& t : tasks_)
        if (t.id == id) return &t;
    return nullptr;
}

void Machine::saveTask() {
    if (Task* t = findTask(current_)) std::memcpy(t->regs, cpu_.reg, sizeof t->regs);
}

bool Machine::resumeNext() {
    while (!ready_.empty()) {
        Task* t = findTask(ready_.front());
        ready_.erase(ready_.begin());
        if (!t) continue;
        current_ = t->id;
        std::memcpy(cpu_.reg, t->regs, sizeof t->regs);
        return true;
    }
    return false;
}

void Machine::yieldTask() {
    if (ready_.empty()) return;
    saveTask();
    ready_.push_back(current_);
    resumeNext();
}

void Machine::endTask() {
    for (size_t i = 0; i < tasks_.size(); i++)
        if (tasks_[i].id == current_) {
            release(tasks_[i].stack);
            tasks_.erase(tasks_.begin() + ptrdiff_t(i));
            break;
        }
    if (!resumeNext()) {
        ended_ = true;
        cpu_.stop();
    }
}

// ------------------------------------------------------------ save states

static constexpr u32 kStateMagic = 0x3153584D, kStateVersion = 4; // "MXS1"

static u32 checksum(const Bytes& b) {
    u32 h = 2166136261u;
    for (u8 v : b) h = (h ^ v) * 16777619u;
    return h;
}

template <class K, class V> static void ioMap(Archive& ar, std::map<K, V>& m) {
    u32 n = u32(m.size());
    ar.io(n);
    if (ar.loading()) {
        m.clear();
        for (u32 i = 0; i < n; i++) {
            K k;
            V v;
            ar.io(k);
            ar.io(v);
            m[k] = v;
        }
    } else {
        for (auto& e : m) {
            K k = e.first;
            ar.io(k);
            ar.io(e.second);
        }
    }
}

void Machine::state(Archive& ar) {
    u32 magic = kStateMagic, version = kStateVersion, id = checksum(exe_->code), device = u32(cfg_.device);
    u32 memSize = u32(mem_.b.size());
    ar.io(magic);
    ar.io(version);
    ar.io(id);
    ar.io(device);
    ar.io(memSize);
    if (magic != kStateMagic || version < 1 || version > kStateVersion) throw Error("This save state was made by another version.");
    if (id != checksum(exe_->code)) throw Error("This save state belongs to another game.");
    if (device != u32(cfg_.device)) throw Error("This save state was made with another phone model.");
    if (memSize != mem_.b.size()) throw Error("Save state is damaged");

    // Most of the memory is untouched, so store only the pages in use.
    for (u32 p = 0; p < memSize; p += 4096) {
        u32 n = std::min(4096u, memSize - p);
        u8 used = 0;
        if (!ar.loading()) used = std::any_of(&mem_.b[p], &mem_.b[p] + n, [](u8 b) { return b != 0; });
        ar.io(used);
        if (used) ar.raw(&mem_.b[p], n);
        else if (ar.loading()) std::memset(&mem_.b[p], 0, n);
    }
    ar.raw(cpu_.reg, sizeof cpu_.reg);
    ar.io(cpu_.executed);
    screen_.state(ar);
    ar.raw(shown_.data(), shown_.size() * sizeof(Color));
    ioMap(ar, used_);
    ioMap(ar, free_);
    for (auto* m : {&used_, &free_})
        for (auto& e : *m)
            if (e.first < heapStart_ || e.first > heapEnd_ || e.second > heapEnd_ - e.first)
                throw Error("Save state is damaged");
    ar.io(constructors_);
    ar.vec(tasks_);
    ar.vec(ready_);
    ar.io(current_);
    ar.io(nextTask_);
    ar.io(taskStack_);

    u32 count = u32(streams_.size());
    ar.io(count);
    if (ar.loading()) {
        for (auto& s : streams_)
            if (s.second.link) s.second.link->close();
        streams_.clear();
    }
    auto it = streams_.begin();
    for (u32 i = 0; i < count; i++) {
        s32 h = ar.loading() ? 0 : it->first;
        ar.io(h);
        Stream& s = ar.loading() ? streams_[h] : (it++)->second;
        ar.vec(s.data);
        ar.io(s.pos);
        ar.str(s.file);
        ar.io(s.writable);
        if (version >= 4) ar.io(s.mode), ar.io(s.remote);
        s.dirty = false;
        if (!s.file.empty()) s.file = safeFileName(s.file);
        s.pos = std::min(s.pos, u32(s.data.size()));
    }
    ar.io(nextStream_);

    u32 now = ticks();
    ar.io(now);
    if (ar.loading()) clockBase_ = (cfg_.clock ? cfg_.clock() : 0) - now;
    ar.io(ended_);
    ar.io(frames_);
    ar.io(random_);
    ar.io(fore_);
    ar.io(back_);
    ar.io(transfer_);
    ar.io(printFont_);
    ar.io(font_);
    checkFlags(font_.bold, font_.italic, font_.underline, font_.mono);
    font_.pixels = clampv(font_.pixels, 6, 48);
    ar.vec(sprites_);
    ar.io(map_);
    checkFlags(map_.valid);
    ar.io(dialog_.active);
    ar.io(dialog_.question);
    ar.io(dialog_.armed);
    ar.vec(dialog_.under);
    ar.str(dialog_.title);
    ar.str(dialog_.text);
    if (dialog_.active && dialog_.under.size() != screen_.pixels.size()) throw Error("Save state is damaged");
    audio_.state(ar);
    // Version 1 had no 3D support.
    if (version >= 2) gl_.state(ar);
    // Before version 3, tracker music was silent and all songs had handle 1.
    if (version >= 3) audio_.trackerState(ar);
    else audio_.unloadAllTrackers();
    // Version 4 brought connections to other phones.
    if (version >= 4) ar.io(wait_);
    else wait_ = Wait();
    if (wait_.what > Wait::News) throw Error("Save state is damaged");
}

Bytes Machine::saveState() {
    flushSaves();
    Archive ar(false);
    state(ar);
    return ar.take();
}

void Machine::loadState(const Bytes& data) {
    Bytes backup = saveState();
    try {
        Archive ar(true, data);
        state(ar);
    } catch (const Error&) {
        Archive ar(true, backup);
        state(ar);
        throw;
    }
}

} // namespace mpx
