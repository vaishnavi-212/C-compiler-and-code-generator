// ============================================================================
// riscv.cpp - PHASE 8: RISC-V ASSEMBLER + RV32IMF SIMULATOR
// ----------------------------------------------------------------------------
// 1. Two-pass assembler: pass 1 lays out .text and .data and records every
//    label's address; pass 2 expands pseudo-instructions (li, la, mv, call, j,
//    ret, beqz, ...) into real RV32 instructions and ENCODES each one as a
//    32-bit machine word in its R / I / S / B / U / J format.
// 2. Simulator: fetch - decode - execute loop over the machine instructions
//    with 32 integer registers (x0 hard-wired to 0), 32 float registers,
//    a data segment and a stack.
// 3. Pipeline model: the classic 5-stage RISC pipeline IF ID EX MEM WB with
//    full forwarding; a load followed by an instruction that uses the loaded
//    register costs 1 stall cycle, a taken branch or jump flushes 2 instructions.
// Memory map (as in RARS / Venus):  .text 0x00400000   .data 0x10010000
//                                    stack grows down from 0x7ffffff0
// ============================================================================
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>
#include "ir.h"

namespace {

const uint32_t TEXT_BASE = 0x00400000, DATA_BASE = 0x10010000, STACK_TOP = 0x7ffffff0;
const uint32_t PRINTF_ADDR = 0xfffff000;
const int TRACE_CAP = 6000;

const char* XN[32] = {"zero", "ra", "sp", "gp", "tp", "t0", "t1", "t2", "s0", "s1", "a0", "a1", "a2", "a3", "a4", "a5",
                      "a6", "a7", "s2", "s3", "s4", "s5", "s6", "s7", "s8", "s9", "s10", "s11", "t3", "t4", "t5", "t6"};
const char* FN[32] = {"ft0", "ft1", "ft2", "ft3", "ft4", "ft5", "ft6", "ft7", "fs0", "fs1", "fa0", "fa1", "fa2", "fa3", "fa4", "fa5",
                      "fa6", "fa7", "fs2", "fs3", "fs4", "fs5", "fs6", "fs7", "fs8", "fs9", "fs10", "fs11", "ft8", "ft9", "ft10", "ft11"};

int xreg(std::string s) {
    if (s == "fp") return 8;
    for (int i = 0; i < 32; i++) if (s == XN[i]) return i;
    if (s.size() > 1 && s[0] == 'x') { int n = atoi(s.c_str() + 1); if (n >= 0 && n < 32 && isdigit((unsigned char)s[1])) return n; }
    throw std::runtime_error("unknown integer register '" + s + "'");
}
int freg(std::string s) {
    for (int i = 0; i < 32; i++) if (s == FN[i]) return i;
    if (s.size() > 1 && s[0] == 'f' && isdigit((unsigned char)s[1])) { int n = atoi(s.c_str() + 1); if (n < 32) return n; }
    throw std::runtime_error("unknown float register '" + s + "'");
}

// machine instruction
struct MI {
    std::string op;          // real RV32 mnemonic
    int rd = 0, rs1 = 0, rs2 = 0;
    int32_t imm = 0;
    int rm = 7;              // float rounding mode (7 = dynamic, 1 = round toward zero)
    std::string sym;         // label used (for display)
    int line = 0;            // assembly source line
    uint32_t enc = 0;
    char fmt = 'R';
    std::string text;
    // for the pipeline model: registers read / written (0-31 int, 32-63 float, -1 none)
    int w = -1, r1 = -1, r2 = -1;
    bool load = false;
};

uint32_t encR(uint32_t f7, int rs2, int rs1, uint32_t f3, int rd, uint32_t opc) { return f7 << 25 | rs2 << 20 | rs1 << 15 | f3 << 12 | rd << 7 | opc; }
uint32_t encI(int32_t imm, int rs1, uint32_t f3, int rd, uint32_t opc) { return ((uint32_t)imm & 0xfff) << 20 | rs1 << 15 | f3 << 12 | rd << 7 | opc; }
uint32_t encS(int32_t imm, int rs2, int rs1, uint32_t f3, uint32_t opc) {
    uint32_t u = (uint32_t)imm;
    return ((u >> 5) & 0x7f) << 25 | rs2 << 20 | rs1 << 15 | f3 << 12 | (u & 0x1f) << 7 | opc;
}
uint32_t encB(int32_t imm, int rs2, int rs1, uint32_t f3) {
    uint32_t u = (uint32_t)imm;
    return ((u >> 12) & 1) << 31 | ((u >> 5) & 0x3f) << 25 | rs2 << 20 | rs1 << 15 | f3 << 12 | ((u >> 1) & 0xf) << 8 | ((u >> 11) & 1) << 7 | 0x63;
}
uint32_t encU(int32_t imm20, int rd, uint32_t opc) { return ((uint32_t)imm20 & 0xfffff) << 12 | rd << 7 | opc; }
uint32_t encJ(int32_t imm, int rd) {
    uint32_t u = (uint32_t)imm;
    return ((u >> 20) & 1) << 31 | ((u >> 1) & 0x3ff) << 21 | ((u >> 11) & 1) << 20 | ((u >> 12) & 0xff) << 12 | rd << 7 | 0x6f;
}

struct OpInfo { char fmt; uint32_t opc, f3, f7; };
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

// which operands are float registers: d = rd, a = rs1, b = rs2
void fkinds(const std::string& op, bool& d, bool& a, bool& b) {
    d = a = b = false;
    if (op == "flw") { d = true; return; }
    if (op == "fsw") { b = true; return; }
    if (op == "fadd.s" || op == "fsub.s" || op == "fmul.s" || op == "fdiv.s" || op == "fsgnj.s" || op == "fsgnjn.s" || op == "fsgnjx.s") { d = a = b = true; return; }
    if (op == "fle.s" || op == "flt.s" || op == "feq.s") { a = b = true; return; }
    if (op == "fcvt.w.s" || op == "fmv.x.w") { a = true; return; }
    if (op == "fcvt.s.w" || op == "fmv.w.x") { d = true; return; }
}

struct Line { int no; std::string label, mn; std::vector<std::string> args; bool dir; };

std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r"), b = s.find_last_not_of(" \t\r");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

std::vector<std::string> splitArgs(const std::string& s) {
    std::vector<std::string> v;
    std::string cur;
    bool q = false;
    for (size_t i = 0; i < s.size(); i++) {
        char c = s[i];
        if (c == '"' && (i == 0 || s[i - 1] != '\\')) q = !q;
        if (c == ',' && !q) { v.push_back(trim(cur)); cur.clear(); } else cur += c;
    }
    if (!trim(cur).empty()) v.push_back(trim(cur));
    return v;
}

std::string unquote(const std::string& s) {
    std::string out;
    size_t a = s.find('"'), b = s.rfind('"');
    if (a == std::string::npos || b <= a) return out;
    for (size_t i = a + 1; i < b; i++) {
        if (s[i] == '\\' && i + 1 < b) {
            char c = s[++i];
            if (c == 'n') out += '\n'; else if (c == 't') out += '\t'; else if (c == 'r') out += '\r';
            else if (c == '0') out += '\0';
            else if (c == 'u' && i + 4 < b) { out += (char)strtol(s.substr(i + 1, 4).c_str(), nullptr, 16); i += 4; }
            else out += c;
        } else out += s[i];
    }
    return out;
}

bool isNum(const std::string& s) {
    if (s.empty()) return false;
    char* e; strtoll(s.c_str(), &e, 0);
    return *e == 0;
}

struct Assembler {
    std::vector<Line> lines;
    std::map<std::string, uint32_t> sym;
    std::vector<uint8_t> data;
    std::vector<MI> text;
    J dataJ = J::arr();
    std::vector<std::pair<std::string, uint32_t>> textLabels;

    void parse(const std::string& src) {
        std::istringstream in(src);
        std::string raw;
        int no = 0;
        while (std::getline(in, raw)) {
            no++;
            std::string s;
            bool q = false;
            for (size_t i = 0; i < raw.size(); i++) {           // strip comment
                if (raw[i] == '"' && (i == 0 || raw[i - 1] != '\\')) q = !q;
                if (raw[i] == '#' && !q) break;
                s += raw[i];
            }
            s = trim(s);
            while (true) {
                size_t c = s.find(':');
                if (c == std::string::npos || s.find('"') < c) break;
                std::string l = trim(s.substr(0, c));
                bool ok = !l.empty();
                for (char ch : l) if (!(isalnum((unsigned char)ch) || ch == '_' || ch == '.' || ch == '$')) ok = false;
                if (!ok) break;
                lines.push_back({no, l, "", {}, false});
                s = trim(s.substr(c + 1));
            }
            if (s.empty()) continue;
            size_t sp = s.find_first_of(" \t");
            Line L{no, "", sp == std::string::npos ? s : s.substr(0, sp), {}, s[0] == '.'};
            std::string rest = sp == std::string::npos ? "" : trim(s.substr(sp));
            if (L.mn == ".string" || L.mn == ".asciz") L.args = {rest}; else L.args = splitArgs(rest);
            lines.push_back(L);
        }
    }

    int sizeOf(const Line& L) {
        if (L.mn == "la") return 2;
        if (L.mn == "li") {
            long long v = strtoll(L.args.size() > 1 ? L.args[1].c_str() : "0", nullptr, 0);
            return (v >= -2048 && v <= 2047) ? 1 : 2;
        }
        return 1;
    }

    void layout() {
        bool inText = true;
        uint32_t tpc = TEXT_BASE, dpc = DATA_BASE;
        for (auto& L : lines) {
            if (!L.label.empty()) {
                sym[L.label] = inText ? tpc : dpc;
                if (inText) textLabels.push_back({L.label, tpc});
                continue;
            }
            if (L.dir) {
                if (L.mn == ".text") inText = true;
                else if (L.mn == ".data") inText = false;
                else if (L.mn == ".word" || L.mn == ".float") { dpc = (dpc + 3) & ~3u; dpc += 4 * (uint32_t)L.args.size(); }
                else if (L.mn == ".string" || L.mn == ".asciz") dpc += (uint32_t)unquote(L.args[0]).size() + 1;
                else if (L.mn == ".align") { uint32_t a = 1u << atoi(L.args[0].c_str()); dpc = (dpc + a - 1) & ~(a - 1); }
                continue;
            }
            tpc += 4 * sizeOf(L);
        }
        // a label written just before a .word/.float must point at the aligned address
    }

    uint32_t addr(const std::string& s, int line) {
        if (s == "printf") return PRINTF_ADDR;
        auto it = sym.find(s);
        if (it == sym.end()) throw std::runtime_error("line " + std::to_string(line) + ": undefined label '" + s + "'");
        return it->second;
    }

    void memOperand(const std::string& a, int32_t& off, int& base) {     // "-12(s0)"
        size_t p = a.find('(');
        if (p == std::string::npos) throw std::runtime_error("expected offset(register), got '" + a + "'");
        off = p == 0 ? 0 : (int32_t)strtol(a.substr(0, p).c_str(), nullptr, 0);
        base = xreg(trim(a.substr(p + 1, a.find(')') - p - 1)));
    }

    void put(MI m) {
        auto& info = ops().at(m.op);
        m.fmt = info.fmt;
        uint32_t f7 = info.f7;
        switch (info.fmt) {
            case 'R': {
                uint32_t f3 = info.f3;
                if (info.opc == 0x53 && f3 == 7) f3 = (uint32_t)m.rm;
                int rs2 = m.rs2;
                if (m.op == "fcvt.w.s" || m.op == "fcvt.s.w" || m.op == "fmv.x.w" || m.op == "fmv.w.x") rs2 = 0;
                m.enc = encR(f7, rs2, m.rs1, f3, m.rd, info.opc);
                break;
            }
            case 'I': {
                int32_t imm = m.imm;
                if (m.op == "srai") imm = (imm & 0x1f) | 0x400;
                m.enc = m.op == "ecall" ? 0x73 : encI(imm, m.rs1, info.f3, m.rd, info.opc);
                break;
            }
            case 'S': m.enc = encS(m.imm, m.rs2, m.rs1, info.f3, info.opc); break;
            case 'B': m.enc = encB(m.imm, m.rs2, m.rs1, info.f3); break;
            case 'U': m.enc = encU(m.imm, m.rd, info.opc); break;
            case 'J': m.enc = encJ(m.imm, m.rd); break;
        }
        // canonical text
        bool fd, fa, fb;
        fkinds(m.op, fd, fa, fb);
        auto RD = [&] { return std::string(fd ? FN[m.rd] : XN[m.rd]); };
        auto RS1 = [&] { return std::string(fa ? FN[m.rs1] : XN[m.rs1]); };
        auto RS2 = [&] { return std::string(fb ? FN[m.rs2] : XN[m.rs2]); };
        std::string t = m.op;
        while (t.size() < 9) t += ' ';
        char hex[16];
        if (m.op == "ecall") t = "ecall";
        else if (m.op == "lw" || m.op == "lb" || m.op == "lbu" || m.op == "flw" || m.op == "jalr") t += RD() + ", " + std::to_string(m.imm) + "(" + RS1() + ")";
        else if (info.fmt == 'S') t += RS2() + ", " + std::to_string(m.imm) + "(" + RS1() + ")";
        else if (info.fmt == 'B') t += RS1() + ", " + RS2() + ", " + (m.sym.empty() ? std::to_string(m.imm) : m.sym);
        else if (info.fmt == 'U') { snprintf(hex, sizeof hex, "0x%x", (unsigned)m.imm & 0xfffff); t += RD() + ", " + hex; }
        else if (info.fmt == 'J') t += RD() + ", " + (m.sym.empty() ? std::to_string(m.imm) : m.sym);
        else if (info.fmt == 'I') t += RD() + ", " + RS1() + ", " + std::to_string(m.imm);
        else if (m.op == "fcvt.w.s" || m.op == "fcvt.s.w" || m.op == "fmv.x.w" || m.op == "fmv.w.x")
            t += RD() + ", " + RS1() + (m.op == "fcvt.w.s" && m.rm == 1 ? ", rtz" : "");
        else t += RD() + ", " + RS1() + ", " + RS2();
        m.text = trim(t);
        // pipeline dependencies
        auto code = [](int r, bool f) { return f ? 32 + r : (r == 0 ? -1 : r); };
        bool writes = !(info.fmt == 'S' || info.fmt == 'B' || m.op == "ecall");
        m.w = writes ? code(m.rd, fd) : -1;
        bool usesRs1 = !(info.fmt == 'U' || info.fmt == 'J' || m.op == "ecall");
        bool usesRs2 = info.fmt == 'R' || info.fmt == 'S' || info.fmt == 'B';
        if (m.op == "fcvt.w.s" || m.op == "fcvt.s.w" || m.op == "fmv.x.w" || m.op == "fmv.w.x") usesRs2 = false;
        m.r1 = usesRs1 ? code(m.rs1, fa) : -1;
        m.r2 = usesRs2 ? code(m.rs2, fb) : -1;
        m.load = m.op == "lw" || m.op == "lb" || m.op == "lbu" || m.op == "flw";
        text.push_back(m);
    }

    void instr(const Line& L) {
        uint32_t pc = TEXT_BASE + 4 * (uint32_t)text.size();
        const std::string& mn = L.mn;
        auto& A = L.args;
        auto need = [&](size_t n) { if (A.size() < n) throw std::runtime_error("line " + std::to_string(L.no) + ": '" + mn + "' needs " + std::to_string(n) + " operands"); };
        MI m; m.line = L.no;
        auto R3 = [&](const std::string& op) {
            need(3); bool fd, fa, fb; fkinds(op, fd, fa, fb);
            m.op = op; m.rd = fd ? freg(A[0]) : xreg(A[0]); m.rs1 = fa ? freg(A[1]) : xreg(A[1]); m.rs2 = fb ? freg(A[2]) : xreg(A[2]);
            put(m);
        };
        // ---- pseudo-instructions ----
        if (mn == "li") {
            need(2);
            int32_t v = (int32_t)strtoll(A[1].c_str(), nullptr, 0);
            int rd = xreg(A[0]);
            if (v >= -2048 && v <= 2047) { m.op = "addi"; m.rd = rd; m.rs1 = 0; m.imm = v; put(m); }
            else {
                int32_t hi = (int32_t)(((int64_t)v + 0x800) >> 12), lo = v - (int32_t)((uint32_t)hi << 12);
                m.op = "lui"; m.rd = rd; m.imm = hi; put(m);
                MI n; n.line = L.no; n.op = "addi"; n.rd = rd; n.rs1 = rd; n.imm = lo; put(n);
            }
            return;
        }
        if (mn == "la") {
            need(2);
            int32_t off = (int32_t)(addr(A[1], L.no) - pc);
            int32_t hi = (int32_t)(((int64_t)off + 0x800) >> 12), lo = off - (int32_t)((uint32_t)hi << 12);
            int rd = xreg(A[0]);
            m.op = "auipc"; m.rd = rd; m.imm = hi; m.sym = A[1]; put(m);
            MI n; n.line = L.no; n.op = "addi"; n.rd = rd; n.rs1 = rd; n.imm = lo; put(n);
            return;
        }
        if (mn == "mv") { need(2); m.op = "addi"; m.rd = xreg(A[0]); m.rs1 = xreg(A[1]); m.imm = 0; put(m); return; }
        if (mn == "neg") { need(2); m.op = "sub"; m.rd = xreg(A[0]); m.rs1 = 0; m.rs2 = xreg(A[1]); put(m); return; }
        if (mn == "not") { need(2); m.op = "xori"; m.rd = xreg(A[0]); m.rs1 = xreg(A[1]); m.imm = -1; put(m); return; }
        if (mn == "seqz") { need(2); m.op = "sltiu"; m.rd = xreg(A[0]); m.rs1 = xreg(A[1]); m.imm = 1; put(m); return; }
        if (mn == "snez") { need(2); m.op = "sltu"; m.rd = xreg(A[0]); m.rs1 = 0; m.rs2 = xreg(A[1]); put(m); return; }
        if (mn == "j" || mn == "call") {
            need(1); m.op = "jal"; m.rd = mn == "call" ? 1 : 0; m.sym = A[0];
            m.imm = (int32_t)(addr(A[0], L.no) - pc); put(m); return;
        }
        if (mn == "ret") { m.op = "jalr"; m.rd = 0; m.rs1 = 1; m.imm = 0; put(m); return; }
        if (mn == "jr") { need(1); m.op = "jalr"; m.rd = 0; m.rs1 = xreg(A[0]); put(m); return; }
        if (mn == "beqz" || mn == "bnez") {
            need(2); m.op = mn == "beqz" ? "beq" : "bne"; m.rs1 = xreg(A[0]); m.rs2 = 0; m.sym = A[1];
            m.imm = (int32_t)(addr(A[1], L.no) - pc); put(m); return;
        }
        if (mn == "fmv.s" || mn == "fneg.s") {
            need(2); m.op = mn == "fmv.s" ? "fsgnj.s" : "fsgnjn.s"; m.rd = freg(A[0]); m.rs1 = m.rs2 = freg(A[1]); put(m); return;
        }
        // ---- real instructions ----
        auto it = ops().find(mn);
        if (it == ops().end()) throw std::runtime_error("line " + std::to_string(L.no) + ": unknown instruction '" + mn + "'");
        const OpInfo& info = it->second;
        m.op = mn;
        if (mn == "ecall") { put(m); return; }
        if (mn == "lw" || mn == "lb" || mn == "lbu" || mn == "flw") {
            need(2); m.rd = mn == "flw" ? freg(A[0]) : xreg(A[0]); memOperand(A[1], m.imm, m.rs1); put(m); return;
        }
        if (info.fmt == 'S') { need(2); m.rs2 = mn == "fsw" ? freg(A[0]) : xreg(A[0]); memOperand(A[1], m.imm, m.rs1); put(m); return; }
        if (mn == "jalr") {
            if (A.size() == 1) { m.rd = 1; m.rs1 = xreg(A[0]); }
            else { m.rd = xreg(A[0]); if (A[1].find('(') != std::string::npos) memOperand(A[1], m.imm, m.rs1); else { m.rs1 = xreg(A[1]); m.imm = A.size() > 2 ? atoi(A[2].c_str()) : 0; } }
            put(m); return;
        }
        if (info.fmt == 'B') {
            need(3); m.rs1 = xreg(A[0]); m.rs2 = xreg(A[1]); m.sym = A[2];
            m.imm = isNum(A[2]) ? (int32_t)strtol(A[2].c_str(), nullptr, 0) : (int32_t)(addr(A[2], L.no) - pc);
            if (isNum(A[2])) m.sym = "";
            put(m); return;
        }
        if (mn == "jal") {
            if (A.size() == 1) { m.rd = 1; m.sym = A[0]; } else { m.rd = xreg(A[0]); m.sym = A[1]; }
            m.imm = (int32_t)(addr(m.sym, L.no) - pc); put(m); return;
        }
        if (info.fmt == 'U') { need(2); m.rd = xreg(A[0]); m.imm = (int32_t)strtol(A[1].c_str(), nullptr, 0); put(m); return; }
        if (info.fmt == 'I') { need(3); m.rd = xreg(A[0]); m.rs1 = xreg(A[1]); m.imm = (int32_t)strtol(A[2].c_str(), nullptr, 0); put(m); return; }
        if (mn == "fcvt.w.s" || mn == "fcvt.s.w" || mn == "fmv.x.w" || mn == "fmv.w.x") {
            need(2); bool fd, fa, fb; fkinds(mn, fd, fa, fb);
            m.rd = fd ? freg(A[0]) : xreg(A[0]); m.rs1 = fa ? freg(A[1]) : xreg(A[1]);
            if (A.size() > 2 && A[2] == "rtz") m.rm = 1;
            put(m); return;
        }
        R3(mn);
    }

    void assemble() {
        layout();
        bool inText = true;
        std::string pending;
        for (auto& L : lines) {
            if (!L.label.empty()) { if (!inText) pending = L.label; continue; }
            if (L.dir) {
                if (L.mn == ".text") { inText = true; continue; }
                if (L.mn == ".data") { inText = false; continue; }
                if (L.mn == ".word" || L.mn == ".float") {
                    while (data.size() % 4) data.push_back(0);
                    if (!pending.empty()) sym[pending] = DATA_BASE + (uint32_t)data.size();
                    for (auto& a : L.args) {
                        uint32_t u;
                        if (L.mn == ".word") u = (uint32_t)strtoll(a.c_str(), nullptr, 0);
                        else { float fv = strtof(a.c_str(), nullptr); memcpy(&u, &fv, 4); }
                        dataJ.push(J::obj().set("a", (long long)(DATA_BASE + data.size())).set("label", pending).set("kind", L.mn.substr(1)).set("v", a));
                        for (int k = 0; k < 4; k++) data.push_back((u >> (8 * k)) & 0xff);
                        pending.clear();
                    }
                } else if (L.mn == ".string" || L.mn == ".asciz") {
                    std::string s = unquote(L.args[0]);
                    dataJ.push(J::obj().set("a", (long long)(DATA_BASE + data.size())).set("label", pending).set("kind", "string").set("v", L.args[0]));
                    for (char c : s) data.push_back((uint8_t)c);
                    data.push_back(0);
                    pending.clear();
                } else if (L.mn == ".align") {
                    uint32_t a = 1u << atoi(L.args[0].c_str());
                    while (data.size() % a) data.push_back(0);
                }
                continue;
            }
            if (!inText) throw std::runtime_error("line " + std::to_string(L.no) + ": instruction in .data section");
            instr(L);
        }
    }
};

// ---------------------------------------------------------------- simulator
struct CPU {
    const Assembler& as;
    uint32_t x[32] = {0};
    float f[32] = {0};
    std::vector<uint8_t> data, stack;
    std::string out;
    long long steps = 0;
    uint32_t STACK_SIZE;
    uint32_t minSp = STACK_TOP;

    CPU(const Assembler& a, uint32_t stackBytes) : as(a), data(a.data), stack(stackBytes + 64, 0), STACK_SIZE(stackBytes) {
        data.resize(data.size() + 1024, 0);
        x[2] = STACK_TOP;
        x[3] = DATA_BASE + 0x8000;    // gp, as the toolchain sets it
    }
    uint8_t* at(uint32_t a, int n, uint32_t pc) {
        if (a >= DATA_BASE && a + n <= DATA_BASE + data.size()) return &data[a - DATA_BASE];
        uint32_t lo = STACK_TOP - STACK_SIZE;
        if (a >= lo && a + n <= STACK_TOP + 64) return &stack[a - lo];
        char b[160];
        if (a < lo && a >= lo - (64u << 20))
            snprintf(b, sizeof b, "memory limit exceeded: the stack needs more than %u KB (address 0x%08x, pc 0x%08x) - recursion too deep", STACK_SIZE / 1024, a, pc);
        else snprintf(b, sizeof b, "invalid memory access at address 0x%08x (pc 0x%08x)", a, pc);
        throw std::runtime_error(b);
    }
    uint32_t ld(uint32_t a, uint32_t pc) {
        if (a & 3) { char b[96]; snprintf(b, sizeof b, "misaligned load at 0x%08x (pc 0x%08x)", a, pc); throw std::runtime_error(b); }
        uint8_t* p = at(a, 4, pc); return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24;
    }
    void st(uint32_t a, uint32_t v, uint32_t pc) {
        if (a & 3) { char b[96]; snprintf(b, sizeof b, "misaligned store at 0x%08x (pc 0x%08x)", a, pc); throw std::runtime_error(b); }
        uint8_t* p = at(a, 4, pc); for (int k = 0; k < 4; k++) p[k] = (v >> (8 * k)) & 0xff;
    }
    std::string cstr(uint32_t a, uint32_t pc) {
        std::string s;
        while (s.size() < 100000) { uint8_t c = *at(a++, 1, pc); if (!c) break; s += (char)c; }
        return s;
    }
    static float bitsF(uint32_t u) { float v; memcpy(&v, &u, 4); return v; }
    static uint32_t fBits(float v) { uint32_t u; memcpy(&u, &v, 4); return u; }

    void printfCall(uint32_t pc) {
        std::string fmt = cstr(x[10], pc);
        int ai = 11;
        size_t before = out.size();
        for (size_t k = 0; k < fmt.size(); k++) {
            if (fmt[k] != '%') { out += fmt[k]; continue; }
            size_t j = k + 1;
            while (j < fmt.size() && strchr("-+ 0#.123456789", fmt[j])) j++;
            if (j >= fmt.size()) break;
            char conv = fmt[j];
            std::string spec = fmt.substr(k, j - k + 1);
            char buf[512];
            if (conv == '%') out += '%';
            else {
                uint32_t v = ai <= 17 ? x[ai] : ld(x[2] + 4 * (uint32_t)(ai - 18), pc);   // a1-a7, then the stack
                ai++;
                if (conv == 'd' || conv == 'i') snprintf(buf, sizeof buf, spec.c_str(), (int)v);
                else if (conv == 'u' || conv == 'x') snprintf(buf, sizeof buf, spec.c_str(), (unsigned)v);
                else if (conv == 'c') snprintf(buf, sizeof buf, spec.c_str(), (int)v);
                else if (conv == 'f' || conv == 'g' || conv == 'e') snprintf(buf, sizeof buf, spec.c_str(), (double)bitsF(v));
                else if (conv == 's') snprintf(buf, sizeof buf, spec.c_str(), cstr(v, pc).c_str());
                else snprintf(buf, sizeof buf, "%s", spec.c_str());
                out += buf;
            }
            k = j;
        }
        x[10] = (uint32_t)(out.size() - before);
        if (out.size() > 65536) throw std::runtime_error("output limit exceeded (64 KB)");
    }
};

} // namespace

J simulateRiscv(const std::string& asmText, const SimLimits& lim) {
    long long stepLimit = lim.steps;
    J o = J::obj();
    Assembler as;
    try {
        as.parse(asmText);
        as.assemble();
    } catch (const std::exception& e) {
        o.set("error", std::string("assembler: ") + e.what()).set("output", "").set("exit", -1).set("steps", 0);
        return o;
    }
    // ---- program listing (machine code) ----
    J txt = J::arr();
    std::map<uint32_t, std::string> labAt;
    for (auto& l : as.textLabels) if (!labAt.count(l.second)) labAt[l.second] = l.first;
    for (size_t i = 0; i < as.text.size(); i++) {
        const MI& m = as.text[i];
        char h[16]; snprintf(h, sizeof h, "%08x", m.enc);
        uint32_t a = TEXT_BASE + 4 * (uint32_t)i;
        J e = J::obj();
        e.set("a", (long long)a).set("h", h).set("f", std::string(1, m.fmt)).set("t", m.text).set("l", m.line);
        if (labAt.count(a)) e.set("lab", labAt[a]);
        txt.push(e);
    }
    o.set("program", txt).set("data", as.dataJ);
    J labs = J::arr();
    for (auto& l : as.textLabels) labs.push(J::obj().set("name", l.first).set("a", (long long)l.second));
    o.set("labels", labs);

    // ---- run ----
    CPU cpu(as, (uint32_t)std::max(16LL, std::min(lim.stackKB, 65536LL)) * 1024u);
    std::string limitHit;
    auto t0 = std::chrono::steady_clock::now();
    uint32_t pc = as.sym.count("_start") ? as.sym.at("_start") : (as.sym.count("main") ? as.sym.at("main") : TEXT_BASE);
    std::string error;
    int exitCode = 0;
    bool exited = false;
    J trace = J::arr(), pipe = J::arr();
    long long cycles = 0, stalls = 0, flushes = 0, nextIF = 0, lastEnd = 0;
    int prevW = -1; bool prevLoad = false;
    std::map<std::string, long long> mix;
    const char* cats[] = {"alu", "mul/div", "load", "store", "branch", "jump", "float", "system"};
    for (auto c : cats) mix[c] = 0;
    uint32_t* x = cpu.x;
    float* F = cpu.f;
    try {
        while (!exited) {
            if (pc < TEXT_BASE || pc >= TEXT_BASE + 4 * as.text.size() || (pc & 3)) {
                char b[96]; snprintf(b, sizeof b, "jump to an address outside the program: 0x%08x", pc); throw std::runtime_error(b);
            }
            if (++cpu.steps > stepLimit) { limitHit = "instructions"; throw std::runtime_error("instruction limit exceeded (" + std::to_string(stepLimit) + " instructions) - possible infinite loop"); }
            if ((cpu.steps & 4095) == 0 && std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() > lim.timeMs) {
                limitHit = "time"; throw std::runtime_error("time limit exceeded (" + std::to_string(lim.timeMs) + " ms) - possible infinite loop");
            }
            size_t idx = (pc - TEXT_BASE) / 4;
            const MI& m = as.text[idx];
            const std::string& op = m.op;
            uint32_t next = pc + 4;
            bool taken = false;
            int wcode = -1; double wval = 0; long long memA = -1;
            uint32_t a = x[m.rs1], b = x[m.rs2];
            int32_t sa = (int32_t)a, sb = (int32_t)b;
            auto W = [&](uint32_t v) { if (m.rd) { x[m.rd] = v; wcode = m.rd; wval = (int32_t)v; } };
            auto WF = [&](float v) { F[m.rd] = v; wcode = 32 + m.rd; wval = v; };
            const char* cat = "alu";
            if (op == "add") W(a + b); else if (op == "sub") W(a - b);
            else if (op == "sll") W(a << (b & 31)); else if (op == "srl") W(a >> (b & 31)); else if (op == "sra") W((uint32_t)(sa >> (b & 31)));
            else if (op == "slt") W(sa < sb); else if (op == "sltu") W(a < b);
            else if (op == "xor") W(a ^ b); else if (op == "or") W(a | b); else if (op == "and") W(a & b);
            else if (op == "mul") { W((uint32_t)((int64_t)sa * sb)); cat = "mul/div"; }
            else if (op == "mulh") { W((uint32_t)(((int64_t)sa * sb) >> 32)); cat = "mul/div"; }
            else if (op == "div" || op == "rem" || op == "divu" || op == "remu") {
                cat = "mul/div";
                if (b == 0) { char e[96]; snprintf(e, sizeof e, "integer division by zero (pc 0x%08x)", pc); throw std::runtime_error(e); }
                if (op == "div") W(sa == INT32_MIN && sb == -1 ? (uint32_t)sa : (uint32_t)(sa / sb));
                else if (op == "rem") W(sa == INT32_MIN && sb == -1 ? 0 : (uint32_t)(sa % sb));
                else if (op == "divu") W(a / b); else W(a % b);
            }
            else if (op == "addi") W(a + m.imm); else if (op == "slti") W(sa < m.imm); else if (op == "sltiu") W(a < (uint32_t)m.imm);
            else if (op == "xori") W(a ^ m.imm); else if (op == "ori") W(a | m.imm); else if (op == "andi") W(a & m.imm);
            else if (op == "slli") W(a << (m.imm & 31)); else if (op == "srli") W(a >> (m.imm & 31)); else if (op == "srai") W((uint32_t)(sa >> (m.imm & 31)));
            else if (op == "lui") W((uint32_t)m.imm << 12);
            else if (op == "auipc") W(pc + ((uint32_t)m.imm << 12));
            else if (op == "lw") { uint32_t ad = a + m.imm; W(cpu.ld(ad, pc)); cat = "load"; }
            else if (op == "lb" || op == "lbu") { uint32_t ad = a + m.imm; uint8_t v = *cpu.at(ad, 1, pc); W(op == "lb" ? (uint32_t)(int32_t)(int8_t)v : v); cat = "load"; }
            else if (op == "flw") { uint32_t ad = a + m.imm; WF(CPU::bitsF(cpu.ld(ad, pc))); cat = "load"; }
            else if (op == "sw") { uint32_t ad = a + m.imm; cpu.st(ad, b, pc); memA = ad; wval = sb; cat = "store"; }
            else if (op == "sb") { uint32_t ad = a + m.imm; *cpu.at(ad, 1, pc) = b & 0xff; memA = ad; wval = b & 0xff; cat = "store"; }
            else if (op == "fsw") { uint32_t ad = a + m.imm; cpu.st(ad, CPU::fBits(F[m.rs2]), pc); memA = ad; wval = F[m.rs2]; cat = "store"; }
            else if (op == "beq" || op == "bne" || op == "blt" || op == "bge" || op == "bltu" || op == "bgeu") {
                cat = "branch";
                bool c = op == "beq" ? a == b : op == "bne" ? a != b : op == "blt" ? sa < sb : op == "bge" ? sa >= sb : op == "bltu" ? a < b : a >= b;
                if (c) { next = pc + m.imm; taken = true; }
            }
            else if (op == "jal") {
                cat = "jump"; taken = true;
                uint32_t target = pc + m.imm;
                if (m.sym == "printf") { W(pc + 4); cpu.printfCall(pc); wcode = 10; wval = (int32_t)x[10]; next = pc + 4; }
                else { W(pc + 4); next = target; }
            }
            else if (op == "jalr") { cat = "jump"; taken = true; uint32_t t = (a + m.imm) & ~1u; W(pc + 4); next = t; }
            else if (op == "ecall") {
                cat = "system";
                if (x[17] == 93 || x[17] == 10) { exitCode = (int32_t)(x[17] == 93 ? x[10] : 0); exited = true; }
                else if (x[17] == 1) { cpu.out += std::to_string((int32_t)x[10]); }
                else if (x[17] == 4) { cpu.out += cpu.cstr(x[10], pc); }
                else if (x[17] == 11) { cpu.out += (char)x[10]; }
                else throw std::runtime_error("unsupported environment call a7 = " + std::to_string(x[17]));
            }
            else {
                cat = "float";
                float fa = F[m.rs1], fb = F[m.rs2];
                if (op == "fadd.s") WF(fa + fb); else if (op == "fsub.s") WF(fa - fb);
                else if (op == "fmul.s") WF(fa * fb); else if (op == "fdiv.s") WF(fa / fb);
                else if (op == "fsgnj.s") WF(std::copysign(fa, fb)); else if (op == "fsgnjn.s") WF(std::copysign(fa, -fb));
                else if (op == "fsgnjx.s") WF(std::signbit(fb) ? -fa : fa);
                else if (op == "flt.s") W(fa < fb); else if (op == "fle.s") W(fa <= fb); else if (op == "feq.s") W(fa == fb);
                else if (op == "fcvt.w.s") {
                    double v = m.rm == 1 ? std::trunc(fa) : std::nearbyint(fa);
                    W(std::isnan(v) || v >= 2147483647.0 ? 0x7fffffffu : v <= -2147483648.0 ? 0x80000000u : (uint32_t)(int32_t)v);
                }
                else if (op == "fcvt.s.w") WF((float)sa);
                else if (op == "fmv.x.w") W(CPU::fBits(fa));
                else if (op == "fmv.w.x") WF(CPU::bitsF(a));
            }
            x[0] = 0;
            if (x[2] < cpu.minSp) cpu.minSp = x[2];
            mix[cat]++;
            // ---- 5-stage pipeline timing ----
            int stall = (prevLoad && prevW >= 0 && (m.r1 == prevW || m.r2 == prevW)) ? 1 : 0;
            long long ifc = nextIF;
            stalls += stall;
            if (taken) flushes += 2;
            nextIF = ifc + 1 + stall + (taken ? 2 : 0);
            lastEnd = ifc + 4 + stall;
            prevW = m.w; prevLoad = m.load;
            if (cpu.steps <= TRACE_CAP) {
                J t = J::arr();
                t.push((long long)idx).push(wcode);
                bool fv = wcode >= 32 || (memA >= 0 && m.op == "fsw");
                if (fv) t.push(wval); else t.push((long long)wval);
                t.push(memA);
                trace.push(t);
                pipe.push(J::arr().push(ifc).push(stall).push(taken ? 1 : 0));
            }
            pc = next;
        }
    } catch (const std::exception& e) {
        error = e.what();
        exitCode = -1;
        if (limitHit.empty() && error.find("memory limit") != std::string::npos) limitHit = "memory";
    }
    cycles = cpu.steps ? lastEnd + 1 : 0;
    double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    J rx = J::arr(), rf = J::arr();
    for (int i = 0; i < 32; i++) { rx.push((long long)(int32_t)cpu.x[i]); rf.push((double)cpu.f[i]); }
    J mj = J::obj();
    for (auto c : cats) mj.set(c, mix[c]);
    long long retired = std::min(cpu.steps, stepLimit);
    o.set("output", cpu.out).set("exit", exitCode).set("error", error).set("steps", retired).set("ms", ms)
     .set("cycles", cycles).set("cpi", retired ? (double)cycles / (double)retired : 0.0).set("stalls", stalls).set("flushes", flushes)
     .set("mix", mj).set("trace", trace).set("pipe", pipe).set("truncated", cpu.steps > TRACE_CAP)
     .set("regsX", rx).set("regsF", rf).set("textBase", (long long)TEXT_BASE).set("dataBase", (long long)DATA_BASE)
     .set("stackTop", (long long)STACK_TOP).set("limit", stepLimit)
     .set("memory", J::obj().set("dataBytes", (long long)as.data.size()).set("codeBytes", (long long)(4 * as.text.size()))
                     .set("stackPeakBytes", (long long)(STACK_TOP - cpu.minSp)).set("stackLimitKB", (long long)(cpu.STACK_SIZE / 1024)))
     .set("limits", J::obj().set("instructions", stepLimit).set("timeMs", lim.timeMs).set("stackKB", (long long)(cpu.STACK_SIZE / 1024)))
     .set("limitHit", limitHit);
    return o;
}
