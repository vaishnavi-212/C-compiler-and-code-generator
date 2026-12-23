// ============================================================================
// isa.cpp - RV32IMF encoder and decoder (see isa.h for the six formats)
// ============================================================================
#include "isa.h"
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>

namespace isa {

const char* XN[32] = {"zero", "ra", "sp", "gp", "tp", "t0", "t1", "t2", "s0", "s1", "a0", "a1", "a2", "a3", "a4", "a5",
                      "a6", "a7", "s2", "s3", "s4", "s5", "s6", "s7", "s8", "s9", "s10", "s11", "t3", "t4", "t5", "t6"};
const char* FN[32] = {"ft0", "ft1", "ft2", "ft3", "ft4", "ft5", "ft6", "ft7", "fs0", "fs1", "fa0", "fa1", "fa2", "fa3", "fa4", "fa5",
                      "fa6", "fa7", "fs2", "fs3", "fs4", "fs5", "fs6", "fs7", "fs8", "fs9", "fs10", "fs11", "ft8", "ft9", "ft10", "ft11"};

int xreg(const std::string& s) {
    if (s == "fp") return 8;
    for (int i = 0; i < 32; i++) if (s == XN[i]) return i;
    if (s.size() > 1 && s[0] == 'x' && isdigit((unsigned char)s[1])) { int n = atoi(s.c_str() + 1); if (n >= 0 && n < 32) return n; }
    throw std::runtime_error("unknown integer register '" + s + "'");
}
int freg(const std::string& s) {
    for (int i = 0; i < 32; i++) if (s == FN[i]) return i;
    if (s.size() > 1 && s[0] == 'f' && isdigit((unsigned char)s[1])) { int n = atoi(s.c_str() + 1); if (n >= 0 && n < 32) return n; }
    throw std::runtime_error("unknown float register '" + s + "'");
}

const std::map<std::string, OpInfo>& ops() {
    static std::map<std::string, OpInfo> m = {
        {"add", {'R', 0x33, 0, 0}}, {"sub", {'R', 0x33, 0, 0x20}}, {"sll", {'R', 0x33, 1, 0}}, {"slt", {'R', 0x33, 2, 0}},
        {"sltu", {'R', 0x33, 3, 0}}, {"xor", {'R', 0x33, 4, 0}}, {"srl", {'R', 0x33, 5, 0}}, {"sra", {'R', 0x33, 5, 0x20}},
        {"or", {'R', 0x33, 6, 0}}, {"and", {'R', 0x33, 7, 0}},
        {"mul", {'R', 0x33, 0, 1}}, {"mulh", {'R', 0x33, 1, 1}}, {"div", {'R', 0x33, 4, 1}}, {"divu", {'R', 0x33, 5, 1}},
        {"rem", {'R', 0x33, 6, 1}}, {"remu", {'R', 0x33, 7, 1}},
        {"addi", {'I', 0x13, 0, 0}}, {"slti", {'I', 0x13, 2, 0}}, {"sltiu", {'I', 0x13, 3, 0}}, {"xori", {'I', 0x13, 4, 0}},
        {"ori", {'I', 0x13, 6, 0}}, {"andi", {'I', 0x13, 7, 0}}, {"slli", {'I', 0x13, 1, 0}}, {"srli", {'I', 0x13, 5, 0}},
        {"srai", {'I', 0x13, 5, 0x20}},
        {"lw", {'I', 0x03, 2, 0}}, {"lb", {'I', 0x03, 0, 0}}, {"lbu", {'I', 0x03, 4, 0}}, {"flw", {'I', 0x07, 2, 0}},
        {"jalr", {'I', 0x67, 0, 0}},
        {"sw", {'S', 0x23, 2, 0}}, {"sb", {'S', 0x23, 0, 0}}, {"fsw", {'S', 0x27, 2, 0}},
        {"beq", {'B', 0x63, 0, 0}}, {"bne", {'B', 0x63, 1, 0}}, {"blt", {'B', 0x63, 4, 0}}, {"bge", {'B', 0x63, 5, 0}},
        {"bltu", {'B', 0x63, 6, 0}}, {"bgeu", {'B', 0x63, 7, 0}},
        {"lui", {'U', 0x37, 0, 0}}, {"auipc", {'U', 0x17, 0, 0}}, {"jal", {'J', 0x6f, 0, 0}},
        {"ecall", {'I', 0x73, 0, 0}},
        {"fadd.s", {'R', 0x53, 7, 0x00}}, {"fsub.s", {'R', 0x53, 7, 0x04}}, {"fmul.s", {'R', 0x53, 7, 0x08}}, {"fdiv.s", {'R', 0x53, 7, 0x0c}},
        {"fsgnj.s", {'R', 0x53, 0, 0x10}}, {"fsgnjn.s", {'R', 0x53, 1, 0x10}}, {"fsgnjx.s", {'R', 0x53, 2, 0x10}},
        {"fle.s", {'R', 0x53, 0, 0x50}}, {"flt.s", {'R', 0x53, 1, 0x50}}, {"feq.s", {'R', 0x53, 2, 0x50}},
        {"fcvt.w.s", {'R', 0x53, 7, 0x60}}, {"fcvt.s.w", {'R', 0x53, 7, 0x68}},
        {"fmv.x.w", {'R', 0x53, 0, 0x70}}, {"fmv.w.x", {'R', 0x53, 0, 0x78}},
    };
    return m;
}

void fkinds(const std::string& op, bool& d, bool& a, bool& b) {
    d = a = b = false;
    if (op == "flw") { d = true; return; }
    if (op == "fsw") { b = true; return; }
    if (op == "fadd.s" || op == "fsub.s" || op == "fmul.s" || op == "fdiv.s" || op == "fsgnj.s" || op == "fsgnjn.s" || op == "fsgnjx.s") { d = a = b = true; return; }
    if (op == "fle.s" || op == "flt.s" || op == "feq.s") { a = b = true; return; }
    if (op == "fcvt.w.s" || op == "fmv.x.w") { a = true; return; }
    if (op == "fcvt.s.w" || op == "fmv.w.x") { d = true; return; }
}

static bool unaryF(const std::string& op) { return op == "fcvt.w.s" || op == "fcvt.s.w" || op == "fmv.x.w" || op == "fmv.w.x"; }
static bool isLoad(const std::string& op) { return op == "lw" || op == "lb" || op == "lbu" || op == "flw"; }

// ---------------------------------------------------------------- encoder
static uint32_t encR(uint32_t f7, int rs2, int rs1, uint32_t f3, int rd, uint32_t opc) { return f7 << 25 | rs2 << 20 | rs1 << 15 | f3 << 12 | rd << 7 | opc; }
static uint32_t encI(int32_t imm, int rs1, uint32_t f3, int rd, uint32_t opc) { return ((uint32_t)imm & 0xfff) << 20 | rs1 << 15 | f3 << 12 | rd << 7 | opc; }
static uint32_t encS(int32_t imm, int rs2, int rs1, uint32_t f3, uint32_t opc) {
    uint32_t u = (uint32_t)imm;
    return ((u >> 5) & 0x7f) << 25 | rs2 << 20 | rs1 << 15 | f3 << 12 | (u & 0x1f) << 7 | opc;
}
static uint32_t encB(int32_t imm, int rs2, int rs1, uint32_t f3) {
    uint32_t u = (uint32_t)imm;
    return ((u >> 12) & 1) << 31 | ((u >> 5) & 0x3f) << 25 | rs2 << 20 | rs1 << 15 | f3 << 12 | ((u >> 1) & 0xf) << 8 | ((u >> 11) & 1) << 7 | 0x63;
}
static uint32_t encU(int32_t imm20, int rd, uint32_t opc) { return ((uint32_t)imm20 & 0xfffff) << 12 | rd << 7 | opc; }
static uint32_t encJ(int32_t imm, int rd) {
    uint32_t u = (uint32_t)imm;
    return ((u >> 20) & 1) << 31 | ((u >> 1) & 0x3ff) << 21 | ((u >> 11) & 1) << 20 | ((u >> 12) & 0xff) << 12 | rd << 7 | 0x6f;
}

uint32_t encode(Inst& m) {
    auto it = ops().find(m.op);
    if (it == ops().end()) throw std::runtime_error("unknown instruction '" + m.op + "'");
    const OpInfo& info = it->second;
    m.fmt = info.fmt;
    switch (info.fmt) {
        case 'R': {
            uint32_t f3 = info.f3;
            if (info.opc == 0x53 && f3 == 7) f3 = (uint32_t)m.rm;
            m.word = encR(info.f7, unaryF(m.op) ? 0 : m.rs2, m.rs1, f3, m.rd, info.opc);
            break;
        }
        case 'I': {
            int32_t imm = m.imm;
            if (m.op == "srai") imm = (imm & 0x1f) | 0x400;
            m.word = m.op == "ecall" ? 0x73 : encI(imm, m.rs1, info.f3, m.rd, info.opc);
            break;
        }
        case 'S': m.word = encS(m.imm, m.rs2, m.rs1, info.f3, info.opc); break;
        case 'B': m.word = encB(m.imm, m.rs2, m.rs1, info.f3); break;
        case 'U': m.word = encU(m.imm, m.rd, info.opc); break;
        case 'J': m.word = encJ(m.imm, m.rd); break;
    }
    deps(m);
    return m.word;
}

// ---------------------------------------------------------------- decoder
// Exactly what the hardware does: look at the opcode, pick the format, cut the
// word into fields, re-assemble and sign-extend the immediate, then use
// funct3 / funct7 to choose the operation.
Inst decode(uint32_t w) {
    Inst m;
    m.word = w;
    uint32_t opc = w & 0x7f, f3 = (w >> 12) & 7, f7 = w >> 25;
    m.rd = (w >> 7) & 31; m.rs1 = (w >> 15) & 31; m.rs2 = (w >> 20) & 31;
    int32_t immI = (int32_t)w >> 20;
    int32_t immS = ((int32_t)w >> 25 << 5) | (int32_t)((w >> 7) & 31);
    int32_t immB = ((int32_t)w >> 31 << 12) | (int32_t)(((w >> 7) & 1) << 11) | (int32_t)(((w >> 25) & 0x3f) << 5) | (int32_t)(((w >> 8) & 0xf) << 1);
    int32_t immU = (int32_t)(w >> 12);                       // the 20-bit field (lui/auipc shift it left by 12)
    int32_t immJ = ((int32_t)w >> 31 << 20) | (int32_t)(((w >> 12) & 0xff) << 12) | (int32_t)(((w >> 20) & 1) << 11) | (int32_t)(((w >> 21) & 0x3ff) << 1);
    static const char* aluR[8] = {"add", "sll", "slt", "sltu", "xor", "srl", "or", "and"};
    static const char* mulR[8] = {"mul", "mulh", "", "", "div", "divu", "rem", "remu"};
    static const char* aluI[8] = {"addi", "slli", "slti", "sltiu", "xori", "srli", "ori", "andi"};
    static const char* br[8] = {"beq", "bne", "", "", "blt", "bge", "bltu", "bgeu"};
    switch (opc) {
        case 0x33:
            m.fmt = 'R';
            if (f7 == 0) m.op = aluR[f3];
            else if (f7 == 0x20 && (f3 == 0 || f3 == 5)) m.op = f3 == 0 ? "sub" : "sra";
            else if (f7 == 1) m.op = mulR[f3];
            break;
        case 0x13:
            m.fmt = 'I'; m.op = aluI[f3]; m.imm = immI;
            if (f3 == 1 || f3 == 5) { m.imm = (int32_t)m.rs2; if (f3 == 5 && f7 == 0x20) m.op = "srai"; else if (f7 != 0) m.op = ""; }
            break;
        case 0x03: m.fmt = 'I'; m.imm = immI; m.op = f3 == 2 ? "lw" : f3 == 0 ? "lb" : f3 == 4 ? "lbu" : ""; break;
        case 0x07: m.fmt = 'I'; m.imm = immI; m.op = f3 == 2 ? "flw" : ""; break;
        case 0x67: m.fmt = 'I'; m.imm = immI; m.op = f3 == 0 ? "jalr" : ""; break;
        case 0x23: m.fmt = 'S'; m.imm = immS; m.op = f3 == 2 ? "sw" : f3 == 0 ? "sb" : ""; break;
        case 0x27: m.fmt = 'S'; m.imm = immS; m.op = f3 == 2 ? "fsw" : ""; break;
        case 0x63: m.fmt = 'B'; m.imm = immB; m.op = br[f3]; break;
        case 0x37: m.fmt = 'U'; m.imm = immU; m.op = "lui"; break;
        case 0x17: m.fmt = 'U'; m.imm = immU; m.op = "auipc"; break;
        case 0x6f: m.fmt = 'J'; m.imm = immJ; m.op = "jal"; break;
        case 0x73: m.fmt = 'I'; m.op = w == 0x73 ? "ecall" : ""; break;
        case 0x53:
            m.fmt = 'R'; m.rm = (int)f3;
            switch (f7) {
                case 0x00: m.op = "fadd.s"; break;
                case 0x04: m.op = "fsub.s"; break;
                case 0x08: m.op = "fmul.s"; break;
                case 0x0c: m.op = "fdiv.s"; break;
                case 0x10: m.op = f3 == 0 ? "fsgnj.s" : f3 == 1 ? "fsgnjn.s" : f3 == 2 ? "fsgnjx.s" : ""; break;
                case 0x50: m.op = f3 == 0 ? "fle.s" : f3 == 1 ? "flt.s" : f3 == 2 ? "feq.s" : ""; break;
                case 0x60: m.op = m.rs2 == 0 ? "fcvt.w.s" : ""; break;
                case 0x68: m.op = m.rs2 == 0 ? "fcvt.s.w" : ""; break;
                case 0x70: m.op = f3 == 0 && m.rs2 == 0 ? "fmv.x.w" : ""; break;
                case 0x78: m.op = f3 == 0 && m.rs2 == 0 ? "fmv.w.x" : ""; break;
            }
            break;
        default: break;
    }
    if (!m.op.empty()) deps(m);
    return m;
}

std::string text(const Inst& m, const std::string& target) {
    if (m.op.empty()) { char b[32]; snprintf(b, sizeof b, ".word    0x%08x", m.word); return b; }
    bool fd, fa, fb;
    fkinds(m.op, fd, fa, fb);
    std::string RD = fd ? FN[m.rd] : XN[m.rd], RS1 = fa ? FN[m.rs1] : XN[m.rs1], RS2 = fb ? FN[m.rs2] : XN[m.rs2];
    std::string t = m.op;
    while (t.size() < 9) t += ' ';
    char hex[16];
    if (m.op == "ecall") return "ecall";
    if (isLoad(m.op) || m.op == "jalr") t += RD + ", " + std::to_string(m.imm) + "(" + RS1 + ")";
    else if (m.fmt == 'S') t += RS2 + ", " + std::to_string(m.imm) + "(" + RS1 + ")";
    else if (m.fmt == 'B') t += RS1 + ", " + RS2 + ", " + (target.empty() ? std::to_string(m.imm) : target);
    else if (m.fmt == 'U') { snprintf(hex, sizeof hex, "0x%x", (unsigned)m.imm & 0xfffff); t += RD + ", " + hex; }
    else if (m.fmt == 'J') t += RD + ", " + (target.empty() ? std::to_string(m.imm) : target);
    else if (m.fmt == 'I') t += RD + ", " + RS1 + ", " + std::to_string(m.imm);
    else if (unaryF(m.op)) t += RD + ", " + RS1 + (m.op == "fcvt.w.s" && m.rm == 1 ? ", rtz" : "");
    else t += RD + ", " + RS1 + ", " + RS2;
    while (!t.empty() && t.back() == ' ') t.pop_back();
    return t;
}

void deps(Inst& m) {
    bool fd, fa, fb;
    fkinds(m.op, fd, fa, fb);
    auto code = [](int r, bool f) { return f ? 32 + r : (r == 0 ? -1 : r); };
    bool writes = !(m.fmt == 'S' || m.fmt == 'B' || m.op == "ecall");
    m.w = writes ? code(m.rd, fd) : -1;
    bool usesRs1 = !(m.fmt == 'U' || m.fmt == 'J' || m.op == "ecall");
    bool usesRs2 = (m.fmt == 'R' && !unaryF(m.op)) || m.fmt == 'S' || m.fmt == 'B';
    m.r1 = usesRs1 ? code(m.rs1, fa) : -1;
    m.r2 = usesRs2 ? code(m.rs2, fb) : -1;
    m.load = isLoad(m.op);
}

std::string fieldsJson(uint32_t w, char fmt) {
    struct F { const char* n; int hi, lo; };
    static const F R[] = {{"funct7", 31, 25}, {"rs2", 24, 20}, {"rs1", 19, 15}, {"funct3", 14, 12}, {"rd", 11, 7}, {"opcode", 6, 0}};
    static const F I[] = {{"imm[11:0]", 31, 20}, {"rs1", 19, 15}, {"funct3", 14, 12}, {"rd", 11, 7}, {"opcode", 6, 0}};
    static const F S[] = {{"imm[11:5]", 31, 25}, {"rs2", 24, 20}, {"rs1", 19, 15}, {"funct3", 14, 12}, {"imm[4:0]", 11, 7}, {"opcode", 6, 0}};
    static const F B[] = {{"imm[12|10:5]", 31, 25}, {"rs2", 24, 20}, {"rs1", 19, 15}, {"funct3", 14, 12}, {"imm[4:1|11]", 11, 7}, {"opcode", 6, 0}};
    static const F U[] = {{"imm[31:12]", 31, 12}, {"rd", 11, 7}, {"opcode", 6, 0}};
    static const F Jf[] = {{"imm[20|10:1|11|19:12]", 31, 12}, {"rd", 11, 7}, {"opcode", 6, 0}};
    const F* f = R; int n = 6;
    if (fmt == 'I') { f = I; n = 5; } else if (fmt == 'S') { f = S; n = 6; } else if (fmt == 'B') { f = B; n = 6; }
    else if (fmt == 'U') { f = U; n = 3; } else if (fmt == 'J') { f = Jf; n = 3; }
    std::string out = "[";
    for (int i = 0; i < n; i++) {
        std::string bits;
        for (int b = f[i].hi; b >= f[i].lo; b--) bits += ((w >> b) & 1) ? '1' : '0';
        uint32_t v = (w >> f[i].lo) & ((f[i].hi - f[i].lo == 31) ? 0xffffffffu : ((1u << (f[i].hi - f[i].lo + 1)) - 1));
        char b[160];
        snprintf(b, sizeof b, "%s{\"n\":\"%s\",\"b\":\"%s\",\"v\":%u}", i ? "," : "", f[i].n, bits.c_str(), v);
        out += b;
    }
    return out + "]";
}

}  // namespace isa
