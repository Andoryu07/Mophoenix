#include "cpu.h"

namespace mpx {

// Literals are 31 bits wide with the sign kept in bit 30.
static u32 literal(u32 w) { return (w & 0x7FFFFFFF) | ((w << 1) & 0x80000000); }

u32 Cpu::immediate() {
    u32 w = mem.r32(reg[PC]);
    reg[PC] += 4;
    if (w & 0x80000000) return literal(w);
    return w - 1 < pool.size() ? pool[w - 1].value : 0;
}

// JPl and CALLl: a literal is relative to the instruction, a pool entry absolute.
void Cpu::call(u32 at, bool link) {
    u32 w = mem.r32(at + 4), next = at + 8;
    if (w & 0x80000000) {
        if (link) reg[RA] = next;
        reg[PC] = at + literal(w);
        return;
    }
    const PoolValue p = w - 1 < pool.size() ? pool[w - 1] : PoolValue{};
    if (p.function >= 0) {
        reg[PC] = link ? next : reg[RA];
        host.systemCall(p.function);
        return;
    }
    if (link) reg[RA] = next;
    reg[PC] = p.value;
}

void Cpu::run(u32 budget) {
    // Register operands are byte offsets into this little-endian register file.
    u8* const bytes = reinterpret_cast<u8*>(reg);
    auto R = [&](u32 o) -> u32& { return reg[o >> 2]; };
    auto S = [&](u32 o) { return s32(reg[o >> 2]); };
    auto H = [&](u32 o) -> u16 { u16 v; std::memcpy(&v, bytes + (o & 0xFE), 2); return v; };
    auto setH = [&](u32 o, u32 v) { u16 h = u16(v); std::memcpy(bytes + (o & 0xFE), &h, 2); };
    auto B = [&](u32 o) -> u8& { return bytes[o]; };

    stopped_ = false;
    const u64 end = executed + budget;
    while (!stopped_ && executed < end) {
        const u32 pc = reg[PC];
        if (pc < codeStart || pc > codeEnd - 4) {
            host.trap(pc);
            continue;
        }
        const u8* w = mem.b.data() + pc;
        const u32 op = w[0], d = w[1], s = w[2], t = w[3];
        const s32 st = s8(t), ss = s8(s);
        reg[PC] = pc + 4;
        executed++;

        // Conditional branches with a small operand: target in t, in words.
        auto branchShort = [&](bool c) { if (c) reg[PC] = pc + u32(st * 4); };
        // Conditional branches between registers: target in the next word.
        auto branchLong = [&](bool c) {
            if (c) {
                u32 off = immediate();
                reg[PC] = pc + off;
            } else {
                reg[PC] = pc + 8;
            }
        };

        switch (op) {
        case 0x00: break; // breakpoint
        case 0x01: break; // nop
        case 0x02: R(d) = R(s) + R(t); break;
        case 0x03: R(d) = R(s) & R(t); break;
        case 0x04: R(d) = R(s) * R(t); break;
        case 0x05: R(d) = R(t) == 0 ? 0 : R(t) == ~0u ? 0u - R(s) : u32(S(s) / S(t)); break;
        case 0x06: R(d) = R(t) == 0 ? 0 : R(s) / R(t); break;
        case 0x07: R(d) = R(s) | R(t); break;
        case 0x08: R(d) = R(s) ^ R(t); break;
        case 0x09: R(d) = R(s) - R(t); break;
        case 0x0A: R(d) = R(s) << (R(t) & 31); break;
        case 0x0B: R(d) = u32(S(s) >> (R(t) & 31)); break;
        case 0x0C: R(d) = R(s) >> (R(t) & 31); break;
        case 0x0D: R(d) = ~R(s); break;
        case 0x0E: R(d) = 0u - R(s); break;
        case 0x0F: R(d) = u32(s32(s8(B(s)))); break;
        case 0x10: R(d) = u32(s32(s16(H(s)))); break;
        case 0x11: R(d) = R(s); break;
        case 0x12: B(d) = u8(B(s) + B(t)); break;
        case 0x13: B(d) = u8(B(s) - B(t)); break;
        case 0x14: B(d) = u8(B(s) & B(t)); break;
        case 0x15: B(d) = u8(B(s) | B(t)); break;
        case 0x16: B(d) = B(s); break;
        case 0x17: setH(d, H(s) + H(t)); break;
        case 0x18: setH(d, H(s) - H(t)); break;
        case 0x19: setH(d, H(s) & H(t)); break;
        case 0x1A: setH(d, H(s) | H(t)); break;
        case 0x1B: setH(d, H(s)); break;
        case 0x1C: R(d) = R(s) << (t & 31); break;
        case 0x1D: R(d) = u32(S(s) >> (t & 31)); break;
        case 0x1E: R(d) = R(s) >> (t & 31); break;
        case 0x1F: R(d) = R(s) + u32(st); break;
        case 0x20: R(d) = R(s) * t; break;
        case 0x21: B(d) = u8(B(s) + t); break;
        case 0x22: B(d) = u8(B(s) & t); break;
        case 0x23: B(d) = u8(B(s) | t); break;
        case 0x24: B(d) = u8(B(s) << (t & 31)); break;
        case 0x25: B(d) = u8(B(s) >> (t & 31)); break;
        case 0x26: B(d) = u8(s8(B(s)) >> (t & 31)); break;
        case 0x27: setH(d, u32(H(s) + st)); break;
        case 0x28: setH(d, H(s) & t); break;
        case 0x29: setH(d, u32(H(s)) << (t & 31)); break;
        case 0x2A: setH(d, u32(H(s)) >> (t & 31)); break;
        case 0x2B: setH(d, u32(s16(H(s)) >> (t & 31))); break;

        case 0x2C: branchShort(S(d) == ss); break;
        case 0x2D: branchShort(S(d) != ss); break;
        case 0x2E: branchShort(S(d) >= ss); break;
        case 0x2F: branchShort(R(d) >= s); break;
        case 0x30: branchShort(S(d) > ss); break;
        case 0x31: branchShort(R(d) > s); break;
        case 0x32: branchShort(S(d) <= ss); break;
        case 0x33: branchShort(R(d) <= s); break;
        case 0x34: branchShort(S(d) < ss); break;
        case 0x35: branchShort(R(d) < s); break;
        case 0x36: branchShort(B(d) == s); break;
        case 0x37: branchShort(B(d) != s); break;
        case 0x38: branchShort(s8(B(d)) >= ss); break;
        case 0x39: branchShort(B(d) >= s); break;
        case 0x3A: branchShort(s8(B(d)) > ss); break;
        case 0x3B: branchShort(B(d) > s); break;
        case 0x3C: branchShort(s8(B(d)) <= ss); break;
        case 0x3D: branchShort(B(d) <= s); break;
        case 0x3E: branchShort(s8(B(d)) < ss); break;
        case 0x3F: branchShort(B(d) < s); break;

        case 0x40: R(d) = u32(s32(s16(s | (t << 8)))); break;
        case 0x41: reg[PC] = R(d); break;
        case 0x42: {
            u32 target = R(d);
            reg[RA] = pc + 4;
            reg[PC] = target;
            break;
        }
        case 0x43: // push registers d .. d+s
            if (d == 0) {
                reg[SP] -= 4;
                mem.w32(reg[SP], reg[RA]);
            } else {
                for (u32 r = d; r < d + s && r < 256; r += 4) {
                    reg[SP] -= 4;
                    mem.w32(reg[SP], R(r));
                }
            }
            break;
        case 0x44: // pop registers d down to d-s
        case 0x45: // same, then return
            if (d == 0) {
                reg[RA] = mem.r32(reg[SP]);
                reg[SP] += 4;
            } else {
                for (s32 r = s32(d), stop = s32(d) - s32(s); r > stop && r >= 0; r -= 4) {
                    R(u32(r)) = mem.r32(reg[SP]);
                    reg[SP] += 4;
                }
            }
            if (op == 0x45) reg[PC] = reg[RA];
            break;
        case 0x46: host.endTask(); break;
        case 0x47: host.yieldTask(); break;
        case 0x48: { // block copy
            u32 n = R(t);
            u8* to = mem.ptr(R(d), n);
            const u8* from = mem.ptr(R(s), n);
            if (to && from && n) std::memmove(to, from, n);
            break;
        }
        case 0x49: { // block fill
            u32 n = R(t);
            if (u8* to = mem.ptr(R(d), n)) std::memset(to, B(s), n);
            break;
        }
        case 0x4A: { u32 i = immediate(); R(d) = R(s) + i; break; }
        case 0x4B: { u32 i = immediate(); R(d) = R(s) & i; break; }
        case 0x4C: { u32 i = immediate(); R(d) = R(s) * i; break; }
        case 0x4D: { u32 i = immediate(); R(d) = i == 0 ? 0 : i == ~0u ? 0u - R(s) : u32(S(s) / s32(i)); break; }
        case 0x4E: { u32 i = immediate(); R(d) = i == 0 ? 0 : R(s) / i; break; }
        case 0x4F: { u32 i = immediate(); R(d) = R(s) | i; break; }
        case 0x50: { u32 i = immediate(); R(d) = R(s) ^ i; break; }
        case 0x51: { u32 i = immediate(); R(d) = R(s) - i; break; }
        case 0x52: { u32 i = immediate(); mem.w8(R(s) + i, B(d)); break; }
        case 0x53: { u32 i = immediate(); mem.w16(R(s) + i, H(d)); break; }
        case 0x54: { u32 i = immediate(); mem.w32(R(s) + i, R(d)); break; }
        case 0x55: { u32 i = immediate(); R(d) = u32(s32(s8(mem.r8(R(s) + i)))); break; }
        case 0x56: { u32 i = immediate(); R(d) = u32(s32(s16(mem.r16(R(s) + i)))); break; }
        case 0x57: { u32 i = immediate(); R(d) = mem.r32(R(s) + i); break; }
        case 0x58: { u32 i = immediate(); R(d) = mem.r8(R(s) + i); break; }
        case 0x59: { u32 i = immediate(); R(d) = mem.r16(R(s) + i); break; }
        case 0x5A: { u32 i = immediate(); R(d) = i; break; }
        case 0x5B: call(pc, false); break;
        case 0x5C: call(pc, true); break;
        case 0x5D: branchLong(R(d) == R(s)); break;
        case 0x5E: branchLong(R(d) != R(s)); break;
        case 0x5F: branchLong(S(d) >= S(s)); break;
        case 0x60: branchLong(R(d) >= R(s)); break;
        case 0x61: branchLong(S(d) > S(s)); break;
        case 0x62: branchLong(R(d) > R(s)); break;
        case 0x63: branchLong(S(d) <= S(s)); break;
        case 0x64: branchLong(R(d) <= R(s)); break;
        case 0x65: branchLong(S(d) < S(s)); break;
        case 0x66: branchLong(R(d) < R(s)); break;
        default: {
            char msg[96];
            std::snprintf(msg, sizeof msg, "Unknown instruction 0x%02X at 0x%X", op, pc);
            throw Error(msg);
        }
        }
        reg[ZERO] = 0;
    }
}

} // namespace mpx
