// Interpreter for PIP2, the virtual processor that mophun games are compiled for.
//
// 32 general registers of 32 bits, addressed in instructions by byte offset so
// that 8 and 16-bit operations can name a part of a register. Instructions are
// one word [opcode, d, s, t], some followed by an immediate word that is either
// a literal (top bit set) or a 1-based index into the constant pool.
#pragma once
#include "util.h"

namespace mpx {

// Little-endian guest memory. Reads outside of it give 0, writes are dropped.
class Memory {
public:
    Bytes b;

    bool valid(u32 a, u32 n) const { return a >= kGuard && n <= b.size() && a <= b.size() - n; }
    u32 r8(u32 a) const { return valid(a, 1) ? b[a] : 0; }
    u32 r16(u32 a) const { return valid(a, 2) ? rd16(&b[a]) : 0; }
    u32 r32(u32 a) const { return valid(a, 4) ? rd32(&b[a]) : 0; }
    void w8(u32 a, u32 v) { if (valid(a, 1)) b[a] = u8(v); }
    void w16(u32 a, u32 v) { if (valid(a, 2)) wr16(&b[a], v); }
    void w32(u32 a, u32 v) { if (valid(a, 4)) wr32(&b[a], v); }
    u8* ptr(u32 a, u32 n) { return valid(a, n) ? b.data() + a : nullptr; }

    static constexpr u32 kGuard = 0x1000; // null page
};

class Cpu {
public:
    enum Reg { ZERO = 0, SP = 1, RA = 2, FP = 3, P0 = 12, P1 = 13, P2 = 14, P3 = 15, R0 = 30, R1 = 31, PC = 32 };

    struct Host {
        virtual ~Host() = default;
        virtual void systemCall(int function) = 0;
        virtual void yieldTask() = 0;
        virtual void endTask() = 0;
        // Execution reached one of the addresses inside the null page.
        virtual void trap(u32 pc) = 0;
    };

    struct PoolValue {
        u32 value = 0;
        int function = -1; // >= 0 for imported functions
    };

    Cpu(Memory& mem, Host& host) : mem(mem), host(host) {}

    // Executes until `budget` instructions ran or stop() is called.
    void run(u32 budget);
    void stop() { stopped_ = true; }

    u32 reg[64] = {}; // only 0..32 exist; the rest absorbs malformed operands
    std::vector<PoolValue> pool;
    u32 codeStart = 0, codeEnd = 0;
    u64 executed = 0;

private:
    u32 immediate();
    void call(u32 next, bool link);
    Memory& mem;
    Host& host;
    bool stopped_ = false;
};

} // namespace mpx
