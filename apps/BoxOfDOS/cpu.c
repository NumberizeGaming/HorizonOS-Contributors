/* A Box of DOS - the CPU: an Intel 8086, with the 80186's extra instructions
   (PUSHA, POPA, PUSH imm, IMUL imm, shifts by imm, ENTER, LEAVE, INS, OUTS).
   The made-up opcode F1 nn hands interrupt nn to hle() in dos.c. */
#include "box.h"

#define R (B->c.r)
#define S (B->c.sr)
#define IP (B->c.ip)
#define FL (B->c.flags)

/* ---------------------------------------------------------------- memory */
static inline u8 rb(u32 a) { return B->mem[a & 0xFFFFF]; }
static inline u16 rw(u32 a) { return (u16)(rb(a) | rb(a + 1) << 8); }
static inline void wb(u32 a, u8 v) {
    a &= 0xFFFFF;
    if (a >= 0xA0000) {
        if (a >= 0xF0000) return;                               /* the ROM */
        if (a < 0xAFA00 || (a >= 0xB8000 && a < 0xB8FA0)) B->dirty = 1;
    }
    B->mem[a] = v;
}
static inline void ww(u32 a, u16 v) { wb(a, (u8)v); wb(a + 1, (u8)(v >> 8)); }

static int seg_over;                                            /* -1, or the segment register a prefix chose */
static int rep;                                                 /* 0, 0xF2 or 0xF3 */
static inline u16 dseg(void) { return S[seg_over >= 0 ? seg_over : DS]; }

static inline u8 fetch8(void) { u8 v = rb(lin(S[CS], IP)); IP++; return v; }
static inline u16 fetch16(void) { u16 v = rw(lin(S[CS], IP)); IP += 2; return v; }

void push16(u16 v) { R[SP] -= 2; ww(lin(S[SS], R[SP]), v); }
u16 pop16(void) { u16 v = rw(lin(S[SS], R[SP])); R[SP] += 2; return v; }

/* ---------------------------------------------------------------- registers */
static inline u8 get8(int i) { return i < 4 ? (u8)R[i] : (u8)(R[i - 4] >> 8); }
static inline void set8(int i, u8 v) { if (i < 4) R[i] = (u16)((R[i] & 0xFF00) | v); else R[i - 4] = (u16)((R[i - 4] & 0x00FF) | v << 8); }

/* ---------------------------------------------------------------- ModR/M */
static int m_mod, m_reg, m_rm; static u32 m_ea;
static void modrm(void) {
    u8 b = fetch8();
    m_mod = b >> 6; m_reg = (b >> 3) & 7; m_rm = b & 7;
    if (m_mod == 3) return;
    u16 off = 0; int seg = DS;
    switch (m_rm) {
    case 0: off = R[BX] + R[SI]; break;
    case 1: off = R[BX] + R[DI]; break;
    case 2: off = R[BP] + R[SI]; seg = SS; break;
    case 3: off = R[BP] + R[DI]; seg = SS; break;
    case 4: off = R[SI]; break;
    case 5: off = R[DI]; break;
    case 6: if (m_mod == 0) off = fetch16(); else { off = R[BP]; seg = SS; } break;
    case 7: off = R[BX]; break;
    }
    if (m_mod == 1) off += (u16)(s16)(s8)fetch8();
    else if (m_mod == 2) off += fetch16();
    if (seg_over >= 0) seg = seg_over;
    m_ea = lin(S[seg], off);
}
static u16 ea_offset;                                           /* for LEA: the offset alone */
static inline u8 rm8(void) { return m_mod == 3 ? get8(m_rm) : rb(m_ea); }
static inline u16 rm16(void) { return m_mod == 3 ? R[m_rm] : rw(m_ea); }
static inline void setrm8(u8 v) { if (m_mod == 3) set8(m_rm, v); else wb(m_ea, v); }
static inline void setrm16(u16 v) { if (m_mod == 3) R[m_rm] = v; else ww(m_ea, v); }

/* ---------------------------------------------------------------- flags */
static inline void setf(int f, int on) { if (on) FL |= (u16)f; else FL &= (u16)~f; }
static inline int parity(u8 v) { v ^= v >> 4; v ^= v >> 2; v ^= v >> 1; return !(v & 1); }
static void szp(u32 v, int w) {
    u32 m = w ? 0xFFFF : 0xFF;
    v &= m;
    setf(ZF, v == 0); setf(SF, v & (w ? 0x8000 : 0x80)); setf(PF, parity((u8)v));
}

/* ADD OR ADC SBB AND SUB XOR CMP */
static u32 alu(int op, u32 a, u32 b, int w) {
    u32 m = w ? 0xFFFF : 0xFF, sign = w ? 0x8000 : 0x80, r = 0, c = FL & CF;
    switch (op) {
    case 0: case 2:
        if (op == 0) c = 0;
        r = a + b + c;
        setf(CF, r > m); setf(OF, (a ^ r) & (b ^ r) & sign); setf(AF, (a ^ b ^ r) & 0x10);
        break;
    case 5: case 7: case 3:
        if (op != 3) c = 0;
        r = a - b - c;
        setf(CF, a < b + c); setf(OF, (a ^ b) & (a ^ r) & sign); setf(AF, (a ^ b ^ r) & 0x10);
        break;
    case 1: r = a | b; setf(CF, 0); setf(OF, 0); setf(AF, 0); break;
    case 4: r = a & b; setf(CF, 0); setf(OF, 0); setf(AF, 0); break;
    case 6: r = a ^ b; setf(CF, 0); setf(OF, 0); setf(AF, 0); break;
    }
    szp(r, w);
    return r & m;
}
static u32 incdec(u32 a, int dec, int w) {
    u32 m = w ? 0xFFFF : 0xFF, sign = w ? 0x8000 : 0x80;
    u32 r = (dec ? a - 1 : a + 1) & m;
    setf(OF, dec ? a == sign : r == sign);
    setf(AF, (a ^ r) & 0x10);
    szp(r, w);
    return r;
}

/* ROL ROR RCL RCR SHL SHR SAL SAR */
static u32 shift(int op, u32 v, int count, int w) {
    int bits = w ? 16 : 8;
    u32 m = w ? 0xFFFF : 0xFF, msb = w ? 0x8000 : 0x80;
    count &= 0x1F;                                              /* as the 80186 does */
    if (!count) return v;
    switch (op) {
    case 0: for (int i = 0; i < count; i++) v = ((v << 1) | (v >> (bits - 1))) & m;
            setf(CF, v & 1); setf(OF, ((v & msb) != 0) ^ (v & 1)); break;
    case 1: for (int i = 0; i < count; i++) v = ((v >> 1) | ((v & 1) << (bits - 1))) & m;
            setf(CF, v & msb); setf(OF, ((v ^ (v << 1)) & msb) != 0); break;
    case 2: for (int i = 0; i < count; i++) { u32 c = FL & CF; setf(CF, v & msb); v = ((v << 1) | c) & m; }
            setf(OF, ((v & msb) != 0) ^ (FL & CF)); break;
    case 3: for (int i = 0; i < count; i++) { u32 c = FL & CF; setf(CF, v & 1); v = (v >> 1) | (c ? msb : 0); }
            setf(OF, ((v ^ (v << 1)) & msb) != 0); break;
    case 4: case 6:
        setf(CF, count <= bits ? (v >> (bits - count)) & 1 : 0);
        v = count < 32 ? (v << count) & m : 0;
        setf(OF, ((v & msb) != 0) ^ (FL & CF)); szp(v, w); break;
    case 5:
        setf(OF, v & msb);
        setf(CF, count <= bits ? (v >> (count - 1)) & 1 : 0);
        v = count < 32 ? v >> count : 0; szp(v, w); break;
    case 7: {
        s32 sv = w ? (s16)v : (s8)v;
        if (count >= bits) count = bits;
        setf(CF, (sv >> (count - 1)) & 1);
        v = (u32)(sv >> count) & m; setf(OF, 0); szp(v, w); break; }
    }
    return v;
}

/* ---------------------------------------------------------------- interrupts */
void cpu_interrupt(int n) {
    push16(FL | 0xF000);
    push16(S[CS]);
    push16(IP);
    setf(IF, 0); setf(TF, 0);
    IP = rw((u32)n * 4);
    S[CS] = rw((u32)n * 4 + 2);
}
static void div_error(void) { cpu_interrupt(0); }

/* ---------------------------------------------------------------- string instructions */
static int string_op(u8 op) {
    int w = op & 1, d = (FL & DF) ? -(1 << w) : (1 << w);
    u32 src = lin(dseg(), R[SI]), dst = lin(S[ES], R[DI]);
    switch (op) {
    case 0xA4: wb(dst, rb(src)); R[SI] += d; R[DI] += d; return 0;
    case 0xA5: ww(dst, rw(src)); R[SI] += d; R[DI] += d; return 0;
    case 0xA6: alu(7, rb(src), rb(dst), 0); R[SI] += d; R[DI] += d; return 1;
    case 0xA7: alu(7, rw(src), rw(dst), 1); R[SI] += d; R[DI] += d; return 1;
    case 0xAA: wb(dst, (u8)R[AX]); R[DI] += d; return 0;
    case 0xAB: ww(dst, R[AX]); R[DI] += d; return 0;
    case 0xAC: set8(0, rb(src)); R[SI] += d; return 0;
    case 0xAD: R[AX] = rw(src); R[SI] += d; return 0;
    case 0xAE: alu(7, (u8)R[AX], rb(dst), 0); R[DI] += d; return 1;
    case 0xAF: alu(7, R[AX], rw(dst), 1); R[DI] += d; return 1;
    case 0x6C: wb(dst, port_in(R[DX])); R[DI] += d; return 0;
    case 0x6D: wb(dst, port_in(R[DX])); wb(dst + 1, port_in((u16)(R[DX] + 1))); R[DI] += d; return 0;
    case 0x6E: port_out(R[DX], rb(src)); R[SI] += d; return 0;
    case 0x6F: port_out(R[DX], rb(src)); port_out((u16)(R[DX] + 1), rb(src + 1)); R[SI] += d; return 0;
    }
    return 0;
}
static void do_string(u8 op) {
    if (!rep) { string_op(op); return; }
    while (R[CX]) {
        int compares = string_op(op);
        R[CX]--;
        if (compares && ((rep == 0xF3) != !!(FL & ZF))) break;    /* REPE stops on a difference, REPNE on a match */
    }
}

static int cond(int c) {
    switch (c) {
    case 0: return FL & OF;            case 1: return !(FL & OF);
    case 2: return FL & CF;            case 3: return !(FL & CF);
    case 4: return FL & ZF;            case 5: return !(FL & ZF);
    case 6: return FL & (CF | ZF);     case 7: return !(FL & (CF | ZF));
    case 8: return FL & SF;            case 9: return !(FL & SF);
    case 10: return FL & PF;           case 11: return !(FL & PF);
    case 12: return !(FL & SF) != !(FL & OF);
    case 13: return !(FL & SF) == !(FL & OF);
    case 14: return (FL & ZF) || (!(FL & SF) != !(FL & OF));
    default: return !(FL & ZF) && (!(FL & SF) == !(FL & OF));
    }
}

/* ---------------------------------------------------------------- one instruction */
static void step(void) {
    seg_over = -1; rep = 0;
    u8 op;
    for (;;) {                                                  /* prefixes */
        op = fetch8();
        if (op == 0x26 || op == 0x2E || op == 0x36 || op == 0x3E) seg_over = (op >> 3) & 3;
        else if (op == 0xF2 || op == 0xF3) rep = op;
        else if (op != 0xF0) break;
    }
    if (op < 0x40 && (op & 7) < 6) {                            /* the eight ALU operations */
        int a = op >> 3, w = op & 1;
        switch (op & 7) {
        case 0: modrm(); { u8 r = (u8)alu(a, rm8(), get8(m_reg), 0); if (a != 7) setrm8(r); } break;
        case 1: modrm(); { u16 r = (u16)alu(a, rm16(), R[m_reg], 1); if (a != 7) setrm16(r); } break;
        case 2: modrm(); { u8 r = (u8)alu(a, get8(m_reg), rm8(), 0); if (a != 7) set8(m_reg, r); } break;
        case 3: modrm(); { u16 r = (u16)alu(a, R[m_reg], rm16(), 1); if (a != 7) R[m_reg] = r; } break;
        case 4: { u8 r = (u8)alu(a, (u8)R[AX], fetch8(), 0); if (a != 7) set8(0, r); } break;
        case 5: { u16 r = (u16)alu(a, R[AX], fetch16(), 1); if (a != 7) R[AX] = r; } break;
        }
        (void)w;
        return;
    }
    switch (op) {
    case 0x06: case 0x0E: case 0x16: case 0x1E: push16(S[op >> 3]); break;
    case 0x07: case 0x17: case 0x1F: S[op >> 3] = pop16(); break;
    case 0x27: case 0x2F: {                                     /* DAA, DAS */
        u8 al = (u8)R[AX], old = al; int cf = FL & CF;
        if ((al & 0x0F) > 9 || (FL & AF)) { al = op == 0x27 ? al + 6 : al - 6; setf(AF, 1); } else setf(AF, 0);
        if (old > 0x99 || cf) { al = op == 0x27 ? al + 0x60 : al - 0x60; setf(CF, 1); } else setf(CF, 0);
        set8(0, al); szp(al, 0); break; }
    case 0x37: case 0x3F: {                                     /* AAA, AAS */
        if ((R[AX] & 0x0F) > 9 || (FL & AF)) {
            if (op == 0x37) { R[AX] += 0x106; } else { R[AX] -= 6; set8(4, (u8)(get8(4) - 1)); }
            setf(AF, 1); setf(CF, 1);
        } else { setf(AF, 0); setf(CF, 0); }
        set8(0, (u8)(R[AX] & 0x0F)); break; }
    case 0x40: case 0x41: case 0x42: case 0x43: case 0x44: case 0x45: case 0x46: case 0x47:
        R[op & 7] = (u16)incdec(R[op & 7], 0, 1); break;
    case 0x48: case 0x49: case 0x4A: case 0x4B: case 0x4C: case 0x4D: case 0x4E: case 0x4F:
        R[op & 7] = (u16)incdec(R[op & 7], 1, 1); break;
    case 0x50: case 0x51: case 0x52: case 0x53: case 0x54: case 0x55: case 0x56: case 0x57:
        if (op == 0x54) { u16 v = (u16)(R[SP] - 2); push16(v); }  /* the 8086 pushes SP after it went down */
        else push16(R[op & 7]);
        break;
    case 0x58: case 0x59: case 0x5A: case 0x5B: case 0x5C: case 0x5D: case 0x5E: case 0x5F:
        R[op & 7] = pop16(); break;
    case 0x60: { u16 t = R[SP]; push16(R[AX]); push16(R[CX]); push16(R[DX]); push16(R[BX]); push16(t); push16(R[BP]); push16(R[SI]); push16(R[DI]); break; }
    case 0x61: R[DI] = pop16(); R[SI] = pop16(); R[BP] = pop16(); pop16(); R[BX] = pop16(); R[DX] = pop16(); R[CX] = pop16(); R[AX] = pop16(); break;
    case 0x62: modrm(); break;                                  /* BOUND: never out of range here */
    case 0x68: push16(fetch16()); break;
    case 0x6A: push16((u16)(s16)(s8)fetch8()); break;
    case 0x69: case 0x6B: {
        modrm();
        s32 a = (s16)rm16(), b = op == 0x69 ? (s16)fetch16() : (s8)fetch8(), r = a * b;
        R[m_reg] = (u16)r; setf(CF, r != (s16)r); setf(OF, r != (s16)r); break; }
    case 0x6C: case 0x6D: case 0x6E: case 0x6F: do_string(op); break;
    case 0x70: case 0x71: case 0x72: case 0x73: case 0x74: case 0x75: case 0x76: case 0x77:
    case 0x78: case 0x79: case 0x7A: case 0x7B: case 0x7C: case 0x7D: case 0x7E: case 0x7F: {
        s8 d = (s8)fetch8(); if (cond(op & 15)) IP = (u16)(IP + d); break; }
    case 0x80: case 0x82: { modrm(); u8 r = (u8)alu(m_reg, rm8(), fetch8(), 0); if (m_reg != 7) setrm8(r); break; }
    case 0x81: { modrm(); u16 r = (u16)alu(m_reg, rm16(), fetch16(), 1); if (m_reg != 7) setrm16(r); break; }
    case 0x83: { modrm(); u16 r = (u16)alu(m_reg, rm16(), (u16)(s16)(s8)fetch8(), 1); if (m_reg != 7) setrm16(r); break; }
    case 0x84: modrm(); alu(4, rm8(), get8(m_reg), 0); break;
    case 0x85: modrm(); alu(4, rm16(), R[m_reg], 1); break;
    case 0x86: { modrm(); u8 t = rm8(); setrm8(get8(m_reg)); set8(m_reg, t); break; }
    case 0x87: { modrm(); u16 t = rm16(); setrm16(R[m_reg]); R[m_reg] = t; break; }
    case 0x88: modrm(); setrm8(get8(m_reg)); break;
    case 0x89: modrm(); setrm16(R[m_reg]); break;
    case 0x8A: modrm(); set8(m_reg, rm8()); break;
    case 0x8B: modrm(); R[m_reg] = rm16(); break;
    case 0x8C: modrm(); setrm16(S[m_reg & 3]); break;
    case 0x8D: {                                                 /* LEA: the offset, without the segment */
        int so = seg_over; seg_over = -1;
        u8 b = rb(lin(S[CS], IP));
        if ((b >> 6) == 3) { modrm(); break; }
        /* work the offset out like modrm() does */
        IP++;
        int mod = b >> 6, rm = b & 7; u16 off = 0;
        switch (rm) {
        case 0: off = R[BX] + R[SI]; break; case 1: off = R[BX] + R[DI]; break;
        case 2: off = R[BP] + R[SI]; break; case 3: off = R[BP] + R[DI]; break;
        case 4: off = R[SI]; break; case 5: off = R[DI]; break;
        case 6: off = mod == 0 ? fetch16() : R[BP]; break; case 7: off = R[BX]; break;
        }
        if (mod == 1) off += (u16)(s16)(s8)fetch8(); else if (mod == 2) off += fetch16();
        R[(b >> 3) & 7] = off; ea_offset = off; seg_over = so;
        break; }
    case 0x8E: modrm(); S[m_reg & 3] = rm16(); break;
    case 0x8F: modrm(); setrm16(pop16()); break;
    case 0x90: break;
    case 0x91: case 0x92: case 0x93: case 0x94: case 0x95: case 0x96: case 0x97: { u16 t = R[op & 7]; R[op & 7] = R[AX]; R[AX] = t; break; }
    case 0x98: R[AX] = (u16)(s16)(s8)R[AX]; break;
    case 0x99: R[DX] = (R[AX] & 0x8000) ? 0xFFFF : 0; break;
    case 0x9A: { u16 off = fetch16(), seg = fetch16(); push16(S[CS]); push16(IP); S[CS] = seg; IP = off; break; }
    case 0x9B: break;
    case 0x9C: push16(FL | 0xF000); break;
    case 0x9D: FL = (u16)((pop16() & 0x0FD5) | 2); break;
    case 0x9E: FL = (u16)((FL & 0xFF00) | (get8(4) & 0xD5) | 2); break;
    case 0x9F: set8(4, (u8)FL); break;
    case 0xA0: set8(0, rb(lin(dseg(), fetch16()))); break;
    case 0xA1: R[AX] = rw(lin(dseg(), fetch16())); break;
    case 0xA2: wb(lin(dseg(), fetch16()), (u8)R[AX]); break;
    case 0xA3: ww(lin(dseg(), fetch16()), R[AX]); break;
    case 0xA4: case 0xA5: case 0xA6: case 0xA7: case 0xAA: case 0xAB: case 0xAC: case 0xAD: case 0xAE: case 0xAF: do_string(op); break;
    case 0xA8: alu(4, (u8)R[AX], fetch8(), 0); break;
    case 0xA9: alu(4, R[AX], fetch16(), 1); break;
    case 0xB0: case 0xB1: case 0xB2: case 0xB3: case 0xB4: case 0xB5: case 0xB6: case 0xB7: set8(op & 7, fetch8()); break;
    case 0xB8: case 0xB9: case 0xBA: case 0xBB: case 0xBC: case 0xBD: case 0xBE: case 0xBF: R[op & 7] = fetch16(); break;
    case 0xC0: { modrm(); u8 n = fetch8(); setrm8((u8)shift(m_reg, rm8(), n, 0)); break; }
    case 0xC1: { modrm(); u8 n = fetch8(); setrm16((u16)shift(m_reg, rm16(), n, 1)); break; }
    case 0xC2: { u16 n = fetch16(); IP = pop16(); R[SP] += n; break; }
    case 0xC3: IP = pop16(); break;
    case 0xC4: case 0xC5: modrm(); R[m_reg] = rw(m_ea); S[op == 0xC4 ? ES : DS] = rw(m_ea + 2); break;
    case 0xC6: modrm(); setrm8(fetch8()); break;
    case 0xC7: modrm(); setrm16(fetch16()); break;
    case 0xC8: {                                                  /* ENTER */
        u16 size = fetch16(); u8 level = fetch8() & 31;
        push16(R[BP]); u16 frame = R[SP];
        for (int i = 1; i < level; i++) { R[BP] -= 2; push16(rw(lin(S[SS], R[BP]))); }
        if (level) push16(frame);
        R[BP] = frame; R[SP] -= size; break; }
    case 0xC9: R[SP] = R[BP]; R[BP] = pop16(); break;            /* LEAVE */
    case 0xCA: { u16 n = fetch16(); IP = pop16(); S[CS] = pop16(); R[SP] += n; break; }
    case 0xCB: IP = pop16(); S[CS] = pop16(); break;
    case 0xCC: cpu_interrupt(3); break;
    case 0xCD: { u8 n = fetch8(); cpu_interrupt(n); break; }
    case 0xCE: if (FL & OF) cpu_interrupt(4); break;
    case 0xCF: IP = pop16(); S[CS] = pop16(); FL = (u16)((pop16() & 0x0FD5) | 2); break;
    case 0xD0: modrm(); setrm8((u8)shift(m_reg, rm8(), 1, 0)); break;
    case 0xD1: modrm(); setrm16((u16)shift(m_reg, rm16(), 1, 1)); break;
    case 0xD2: modrm(); setrm8((u8)shift(m_reg, rm8(), (u8)R[CX], 0)); break;
    case 0xD3: modrm(); setrm16((u16)shift(m_reg, rm16(), (u8)R[CX], 1)); break;
    case 0xD4: { u8 b = fetch8(); if (!b) { div_error(); break; } u8 al = (u8)R[AX]; set8(4, al / b); set8(0, al % b); szp(R[AX] & 0xFF, 0); break; }
    case 0xD5: { u8 b = fetch8(); u8 al = (u8)(get8(0) + get8(4) * b); R[AX] = al; szp(al, 0); break; }
    case 0xD6: set8(0, (FL & CF) ? 0xFF : 0); break;            /* SALC */
    case 0xD7: set8(0, rb(lin(dseg(), (u16)(R[BX] + (u8)R[AX])))); break;
    case 0xD8: case 0xD9: case 0xDA: case 0xDB: case 0xDC: case 0xDD: case 0xDE: case 0xDF: modrm(); break;   /* no maths chip */
    case 0xE0: case 0xE1: case 0xE2: case 0xE3: {
        s8 d = (s8)fetch8(); int go;
        if (op == 0xE3) go = R[CX] == 0;
        else { R[CX]--; go = R[CX] != 0 && (op == 0xE2 || (op == 0xE1 ? (FL & ZF) != 0 : !(FL & ZF))); }
        if (go) IP = (u16)(IP + d);
        break; }
    case 0xE4: set8(0, port_in(fetch8())); break;
    case 0xE5: { u8 p = fetch8(); R[AX] = (u16)(port_in(p) | port_in((u16)(p + 1)) << 8); break; }
    case 0xE6: port_out(fetch8(), (u8)R[AX]); break;
    case 0xE7: { u8 p = fetch8(); port_out(p, (u8)R[AX]); port_out((u16)(p + 1), (u8)(R[AX] >> 8)); break; }
    case 0xE8: { u16 d = fetch16(); push16(IP); IP = (u16)(IP + d); break; }
    case 0xE9: { u16 d = fetch16(); IP = (u16)(IP + d); break; }
    case 0xEA: { u16 off = fetch16(), seg = fetch16(); IP = off; S[CS] = seg; break; }
    case 0xEB: { s8 d = (s8)fetch8(); IP = (u16)(IP + d); break; }
    case 0xEC: set8(0, port_in(R[DX])); break;
    case 0xED: R[AX] = (u16)(port_in(R[DX]) | port_in((u16)(R[DX] + 1)) << 8); break;
    case 0xEE: port_out(R[DX], (u8)R[AX]); break;
    case 0xEF: port_out(R[DX], (u8)R[AX]); port_out((u16)(R[DX] + 1), (u8)(R[AX] >> 8)); break;
    case 0xF1: { u8 n = fetch8(); hle(n); break; }              /* the BIOS and DOS, in C */
    case 0xF4: B->yield = 1; break;                             /* HLT: wait for the next interrupt */
    case 0xF5: FL ^= CF; break;
    case 0xF6: {
        modrm(); u8 v = rm8();
        switch (m_reg) {
        case 0: case 1: alu(4, v, fetch8(), 0); break;
        case 2: setrm8((u8)~v); break;
        case 3: { u8 r = (u8)alu(5, 0, v, 0); setrm8(r); setf(CF, v != 0); break; }
        case 4: R[AX] = (u16)((u8)R[AX] * v); setf(CF, R[AX] >> 8); setf(OF, R[AX] >> 8); break;
        case 5: { s16 r = (s16)((s8)R[AX] * (s8)v); R[AX] = (u16)r; setf(CF, r != (s8)r); setf(OF, r != (s8)r); break; }
        case 6: { if (!v) { div_error(); break; } u16 q = R[AX] / v; if (q > 0xFF) { div_error(); break; } u8 rem = (u8)(R[AX] % v); set8(0, (u8)q); set8(4, rem); break; }
        case 7: { if (!v) { div_error(); break; } s16 a = (s16)R[AX]; s32 q = a / (s8)v; if (q > 127 || q < -128) { div_error(); break; }
                  s8 rem = (s8)(a % (s8)v); set8(0, (u8)q); set8(4, (u8)rem); break; }
        }
        break; }
    case 0xF7: {
        modrm(); u16 v = rm16();
        switch (m_reg) {
        case 0: case 1: alu(4, v, fetch16(), 1); break;
        case 2: setrm16((u16)~v); break;
        case 3: { u16 r = (u16)alu(5, 0, v, 1); setrm16(r); setf(CF, v != 0); break; }
        case 4: { u32 r = (u32)R[AX] * v; R[AX] = (u16)r; R[DX] = (u16)(r >> 16); setf(CF, R[DX]); setf(OF, R[DX]); break; }
        case 5: { s32 r = (s32)(s16)R[AX] * (s16)v; R[AX] = (u16)r; R[DX] = (u16)((u32)r >> 16); setf(CF, r != (s16)r); setf(OF, r != (s16)r); break; }
        case 6: { if (!v) { div_error(); break; } u32 a = (u32)R[DX] << 16 | R[AX]; u32 q = a / v; if (q > 0xFFFF) { div_error(); break; }
                  R[DX] = (u16)(a % v); R[AX] = (u16)q; break; }
        case 7: { if (!v) { div_error(); break; } s32 a = (s32)((u32)R[DX] << 16 | R[AX]); s16 d = (s16)v;
                  if (a == (s32)0x80000000u && d == -1) { div_error(); break; }
                  s32 q = a / d; if (q > 32767 || q < -32768) { div_error(); break; }
                  R[DX] = (u16)(s16)(a % d); R[AX] = (u16)q; break; }
        }
        break; }
    case 0xF8: setf(CF, 0); break;
    case 0xF9: setf(CF, 1); break;
    case 0xFA: setf(IF, 0); break;
    case 0xFB: setf(IF, 1); break;
    case 0xFC: setf(DF, 0); break;
    case 0xFD: setf(DF, 1); break;
    case 0xFE: modrm(); if (m_reg < 2) setrm8((u8)incdec(rm8(), m_reg, 0)); else cpu_interrupt(6); break;
    case 0xFF: {
        modrm();
        switch (m_reg) {
        case 0: case 1: setrm16((u16)incdec(rm16(), m_reg, 1)); break;
        case 2: { u16 t = rm16(); push16(IP); IP = t; break; }
        case 3: { u16 off = rw(m_ea), seg = rw(m_ea + 2); push16(S[CS]); push16(IP); S[CS] = seg; IP = off; break; }
        case 4: IP = rm16(); break;
        case 5: IP = rw(m_ea); S[CS] = rw(m_ea + 2); break;
        case 6: push16(rm16()); break;
        default: cpu_interrupt(6); break;
        }
        break; }
    default: cpu_interrupt(6); break;                           /* not an 8086/80186 instruction */
    }
}

void cpu_run(u32 count) {
    B->yield = 0;
    for (u32 i = 0; i < count && B->running && !B->yield; i++) {
        step();
        if ((i & 255) == 0) timer_check();
    }
}
