// A tiny assembler for mophun executables, used for the bundled demo game and
// for the tests. Programs are written as C++ calls that emit instructions.
#pragma once
#include <map>

#include "cpu.h"
#include "vmgp.h"

namespace mpx {

class Asm {
public:
    enum Reg : u8 { ZERO, SP, RA, FP, S0, S1, S2, S3, S4, S5, S6, S7, P0, P1, P2, P3, G0, G1, G2, G3, G4, G5, G6, G7,
                    G8, G9, G10, G11, G12, G13, R0, R1 };
    enum Op : u8 { Add = 0x02, And, Mul, Div, DivU, Or, Xor, Sub, Shl, Sar, Shr };
    enum Cond : u8 { Eq = 0x5D, Ne, Ge, GeU, Gt, GtU, Le, LeU, Lt, LtU };

    void word(u8 op, u8 a = 0, u8 b = 0, u8 c = 0) { code.insert(code.end(), {op, a, b, c}); }
    void raw(u32 w) { size_t n = code.size(); code.resize(n + 4); wr32(&code[n], w); }

    // Arithmetic
    void op(Op o, Reg d, Reg a, Reg b) { word(o, r(d), r(a), r(b)); }
    void op(Op o, Reg d, Reg a, u32 v) {
        static const std::map<int, u8> withImmediate = {
            {Add, 0x4A}, {And, 0x4B}, {Mul, 0x4C}, {Div, 0x4D}, {DivU, 0x4E}, {Or, 0x4F}, {Xor, 0x50}, {Sub, 0x51}};
        if (o == Shl) word(0x1C, r(d), r(a), u8(v));
        else if (o == Sar) word(0x1D, r(d), r(a), u8(v));
        else if (o == Shr) word(0x1E, r(d), r(a), u8(v));
        else word(withImmediate.at(o), r(d), r(a)), immediate(v);
    }
    void set(Reg d, u32 v) { word(0x5A, r(d)); immediate(v); }
    void mov(Reg d, Reg s) { word(0x11, r(d), r(s)); }

    // Memory
    void load(Reg d, Reg base, u32 off = 0) { word(0x57, r(d), r(base)); immediate(off); }
    void store(Reg v, Reg base, u32 off = 0) { word(0x54, r(v), r(base)); immediate(off); }
    void loadByte(Reg d, Reg base, u32 off = 0) { word(0x58, r(d), r(base)); immediate(off); }
    void loadHalf(Reg d, Reg base, u32 off = 0) { word(0x59, r(d), r(base)); immediate(off); }

    // Data section; returns offsets for address()
    u32 bytes(const Bytes& b) {
        while (data.size() & 3) data.push_back(0);
        u32 at = u32(data.size());
        data.insert(data.end(), b.begin(), b.end());
        return at;
    }
    u32 string(const std::string& s) {
        Bytes b(s.begin(), s.end());
        b.push_back(0);
        return bytes(b);
    }
    u32 space(u32 n) { return bytes(Bytes(n, 0)); }
    void address(Reg d, u32 dataOffset) {
        word(0x5A, r(d));
        raw(poolItem(PoolType::Local, 2, 0, dataOffset));
    }

    // Control flow
    void label(const std::string& name) { labels_[name] = u32(code.size()); }
    void jump(const std::string& to) { branch(0x5B, 0, 0, to); }
    void callLabel(const std::string& to) { branch(0x5C, 0, 0, to); }
    void jumpIf(Cond c, Reg a, Reg b, const std::string& to) { branch(c, r(a), r(b), to); }
    void jumpIf(Cond c, Reg a, u32 v, const std::string& to) {
        set(G13, v);
        jumpIf(c, a, G13, to);
    }
    void enter(int saved) { // keep RA and S0.. on the stack
        word(0x43);
        if (saved) word(0x43, r(S0), u8(saved * 4));
    }
    void leave(int saved) {
        if (saved) word(0x44, u8(r(S0) + (saved - 1) * 4), u8(saved * 4));
        word(0x45);
    }
    void call(const std::string& function) {
        auto it = imports_.find(function);
        if (it == imports_.end()) it = imports_.emplace(function, poolItem(PoolType::Import, 0, symbol(function), 0)).first;
        word(0x5C);
        raw(it->second);
    }
    template <class... A> void call(const std::string& function, Reg first, A... rest) { pass(P0, first, rest...); call(function); }
    template <class... A> void call(const std::string& function, u32 first, A... rest) { pass(P0, first, rest...); call(function); }

    std::vector<Bytes> resources;
    u32 heap = 0x10000, stack = 0x4000;

    Bytes build() {
        for (auto& f : fixups_) wr32(&code[f.at + 4], 0x80000000u | (labels_.at(f.label) - f.at));
        fixups_.clear();
        while (data.size() & 3) data.push_back(0);
        Bytes table;
        u32 at = u32(resources.size() + 1) * 4;
        for (auto& b : resources) push32(table, at), at += u32(b.size());
        push32(table, 0);
        for (auto& b : resources) table.insert(table.end(), b.begin(), b.end());
        while (table.size() & 3) table.push_back(0);

        Bytes out = {'V', 'M', 'G', 'P'};
        push32(out, heap / 4);
        push32(out, stack / 4);
        for (u32 v : {u32(code.size()), u32(data.size()), 0u, u32(table.size()), 0u, u32(pool_.size()), u32(strings_.size())}) push32(out, v);
        for (const Bytes* b : {&code, &data, &table}) out.insert(out.end(), b->begin(), b->end());
        for (auto& p : pool_) {
            push32(out, u32(p.type) | (u32(p.section) << 4) | (p.meta << 8));
            push32(out, p.value);
        }
        out.insert(out.end(), strings_.begin(), strings_.end());
        return out;
    }

    // META resource with the game's details.
    static Bytes meta(const std::map<std::string, std::string>& values) {
        Bytes b = {'M', 'E', 'T', 'A'};
        b.resize(266);
        for (auto& e : values) {
            for (auto* s : {&e.first, &e.second}) b.push_back(u8(s->size() * 2 + 2)), b.push_back(0);
            for (auto* s : {&e.first, &e.second}) {
                for (char c : *s) b.push_back(u8(c)), b.push_back(0);
                b.push_back(0), b.push_back(0);
            }
            b.push_back(0);
        }
        return b;
    }

    Bytes code, data;

private:
    static u8 r(Reg x) { return u8(x * 4); }
    static void push32(Bytes& b, u32 v) { size_t n = b.size(); b.resize(n + 4); wr32(&b[n], v); }
    void immediate(u32 v) {
        if ((v >> 31) == ((v >> 30) & 1)) raw(v | 0x80000000u);
        else raw(poolItem(PoolType::Const32, 0, 0, v));
    }
    void pass(Reg) {}
    template <class... A> void pass(Reg to, Reg v, A... rest) { if (to != v) mov(to, v); pass(Reg(to + 1), rest...); }
    template <class... A> void pass(Reg to, u32 v, A... rest) { set(to, v); pass(Reg(to + 1), rest...); }
    template <class... A> void pass(Reg to, int v, A... rest) { set(to, u32(v)); pass(Reg(to + 1), rest...); }
    void branch(u8 op, u8 a, u8 b, const std::string& to) {
        fixups_.push_back({u32(code.size()), to});
        word(op, a, b);
        raw(0);
    }
    u32 symbol(const std::string& s) {
        u32 at = u32(strings_.size());
        strings_.insert(strings_.end(), s.begin(), s.end());
        strings_.push_back(0);
        return at;
    }
    u32 poolItem(PoolType t, u8 section, u32 meta, u32 value) {
        pool_.push_back({t, section, meta, value});
        return u32(pool_.size());
    }
    struct Fixup { u32 at; std::string label; };
    std::vector<Fixup> fixups_;
    std::map<std::string, u32> labels_, imports_;
    std::vector<PoolItem> pool_;
    Bytes strings_;
};

} // namespace mpx
