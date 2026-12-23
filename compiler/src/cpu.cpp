// ============================================================================
// cpu.cpp - STAGE 3: EXECUTION   (an RV32IMF processor running the process)
// ----------------------------------------------------------------------------
// The CPU only sees memory and registers. Every cycle of the loop:
//   FETCH    read the 32-bit word at pc from memory (the segment must be executable)
//   DECODE   split the word into opcode / rd / funct3 / rs1 / rs2 / funct7 /
//            immediate (isa::decode) - exactly the fields the assembler packed
//   EXECUTE  do the operation, access memory for loads and stores,
//            write the result register, and compute the next pc
// Memory is the set of segments the loader created; every access is checked
// against their permissions, so a wild pointer, a write into the code or a
// stack overflow stops the program with a clear message.
// Environment calls (ecall, a7 = service number) are the program's only way to
// talk to the outside world:  93 exit(a0)   11 putchar(a0)   4 print string(a0)
//   1024 printf(a0 = format, a1 = va_list)   1025 scanf(a0 = format, a1 = va_list of addresses)
//   1026 getchar() -> a0                      1027 math(a0 = function, fa0, fa1) -> fa0
// A 5-stage pipeline model (IF ID EX MEM WB, full forwarding) counts cycles:
// a load followed by a use of the loaded register costs 1 stall, a taken
// branch or jump flushes the 2 instructions fetched after it.
// ============================================================================
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <stdexcept>
#include "clib.h"
#include "isa.h"
#include "objfile.h"

namespace {

const int TRACE_CAP = 6000;

struct Memory {
    Process& p;
    Segment* last = nullptr;
    uint32_t stackLo = 0, stackSize = 0;
    explicit Memory(Process& pr) : p(pr) {
        for (auto& s : p.segs) if (s.name == "stack") { stackLo = s.base; stackSize = (uint32_t)s.bytes.size() - 16; }
    }
    Segment* seg(uint32_t a, int n) {
        if (last && a >= last->base && (uint64_t)a + n <= (uint64_t)last->base + last->bytes.size()) return last;
        for (auto& s : p.segs) if (a >= s.base && (uint64_t)a + n <= (uint64_t)s.base + s.bytes.size()) return last = &s;
        return nullptr;
    }
    [[noreturn]] void fault(uint32_t a, uint32_t pc) {
        char b[200];
        if (stackLo && a < stackLo && a >= stackLo - (64u << 20))
            snprintf(b, sizeof b, "memory limit exceeded: the stack needs more than %u KB (address 0x%08x, pc 0x%08x) - recursion too deep", stackSize / 1024, a, pc);
        else if (a < 0x1000) snprintf(b, sizeof b, "null pointer dereference: invalid memory access at address 0x%08x (pc 0x%08x)", a, pc);
        else snprintf(b, sizeof b, "invalid memory access at address 0x%08x (pc 0x%08x): no segment is mapped there", a, pc);
        throw std::runtime_error(b);
    }
    uint8_t* at(uint32_t a, int n, uint32_t pc, bool write) {
        Segment* s = seg(a, n);
        if (!s) fault(a, pc);
        if (write && !s->w) {
            char b[240]; snprintf(b, sizeof b, "write to read-only memory at 0x%08x (pc 0x%08x): the %s segment is %s%s%s%s", a, pc, s->name.c_str(),
                                  s->r ? "R" : "-", s->w ? "W" : "-", s->x ? "X" : "-", s->x ? " (string literals live there and cannot be modified; copy into a char array)" : "");
            throw std::runtime_error(b);
        }
        return &s->bytes[a - s->base];
    }
    uint32_t ld(uint32_t a, uint32_t pc) {
        if (a & 3) { char b[96]; snprintf(b, sizeof b, "misaligned load at 0x%08x (pc 0x%08x)", a, pc); throw std::runtime_error(b); }
        uint8_t* q = at(a, 4, pc, false); return q[0] | q[1] << 8 | q[2] << 16 | (uint32_t)q[3] << 24;
    }
    void st(uint32_t a, uint32_t v, uint32_t pc) {
        if (a & 3) { char b[96]; snprintf(b, sizeof b, "misaligned store at 0x%08x (pc 0x%08x)", a, pc); throw std::runtime_error(b); }
        uint8_t* q = at(a, 4, pc, true); for (int k = 0; k < 4; k++) q[k] = (v >> (8 * k)) & 0xff;
    }
    std::string cstr(uint32_t a, uint32_t pc) {
        std::string s;
        while (s.size() < 100000) { uint8_t c = *at(a++, 1, pc, false); if (!c) break; s += (char)c; }
        return s;
    }
};

float bitsF(uint32_t u) { float v; memcpy(&v, &u, 4); return v; }
uint32_t fBits(float v) { uint32_t u; memcpy(&u, &v, 4); return u; }

std::string symbolize(const Process& p, uint32_t a, bool exact) {
    const std::pair<uint32_t, std::string>* best = nullptr;
    for (auto& s : p.symbols) if (s.first <= a && (!best || s.first >= best->first)) best = &s;
    if (!best) return "";
    if (best->first == a) return best->second;
    if (exact) return "";
    char b[32]; snprintf(b, sizeof b, "+0x%x", a - best->first);
    return best->second + b;
}

}  // namespace

J executeProcess(Process& proc, const SimLimits& lim) {
    J o = J::obj();
    Memory mem(proc);
    Segment* text = nullptr;
    for (auto& s : proc.segs) if (s.x) text = &s;
    if (!text) return o.set("error", "no executable segment").set("output", "").set("exit", -1).set("steps", 0);
    const uint32_t textBase = text->base, textEnd = std::min(proc.textEnd, text->base + (uint32_t)text->bytes.size());
    const size_t nWords = (textEnd - textBase) / 4;

    // ---- the program as the CPU sees it: words in memory, decoded ----
    std::map<uint32_t, std::string> labAt;
    for (auto& s : proc.symbols) if (s.first >= textBase && s.first < textEnd && !labAt.count(s.first)) labAt[s.first] = s.second;
    J prog = J::arr();
    std::vector<isa::Inst> dec(nWords);
    for (size_t i = 0; i < nWords; i++) {
        uint32_t a = textBase + 4 * (uint32_t)i;
        uint32_t w = mem.ld(a, a);
        isa::Inst m = isa::decode(w);
        dec[i] = m;
        std::string target;
        if (m.fmt == 'B' || m.fmt == 'J') target = symbolize(proc, a + (uint32_t)m.imm, false);
        char h[16]; snprintf(h, sizeof h, "%08x", w);
        J e = J::obj();
        e.set("a", (long long)a).set("h", h).set("f", std::string(1, m.op.empty() ? '?' : m.fmt)).set("t", isa::text(m, target));
        if (labAt.count(a)) e.set("lab", labAt[a]);
        // auipc + addi: show the absolute address they build, as objdump does
        if (m.op == "addi" && i > 0 && dec[i - 1].op == "auipc" && dec[i - 1].rd == m.rd && m.rs1 == m.rd) {
            uint32_t target2 = (a - 4) + ((uint32_t)dec[i - 1].imm << 12) + (uint32_t)m.imm;
            char nb[80]; snprintf(nb, sizeof nb, "0x%08x", target2);
            std::string s = symbolize(proc, target2, true);
            e.set("note", std::string(nb) + (s.empty() ? "" : " <" + s + ">"));
        }
        prog.push(e);
    }
    o.set("program", prog);

    // ---- run ----
    uint32_t x[32] = {0};
    float F[32] = {0};
    x[2] = proc.sp;
    uint32_t pc = proc.pc;
    std::string out, error, limitHit;
    int exitCode = 0;
    bool exited = false;
    long long steps = 0, cycles = 0, stalls = 0, flushes = 0, nextIF = 0, lastEnd = 0;
    uint32_t minSp = proc.sp;
    int prevW = -1; bool prevLoad = false;
    J trace = J::arr(), pipe = J::arr();
    std::map<std::string, long long> mix;
    const char* cats[] = {"alu", "mul/div", "load", "store", "branch", "jump", "float", "system"};
    for (auto c : cats) mix[c] = 0;
    auto t0 = std::chrono::steady_clock::now();

    auto printfCall = [&](uint32_t at) {
        uint32_t ap = x[11];                 // va_list: the arguments lie one after another in memory
        std::string s = clib::format(mem.cstr(x[10], at), [&]() { uint32_t v = mem.ld(ap, at); ap += 4; return v; },
                                     [&](uint32_t a) { return mem.cstr(a, at); });
        out += s;
        x[10] = (uint32_t)s.size();
    };
    size_t inPos = 0;
    auto scanfCall = [&](uint32_t at) {
        uint32_t ap = x[11];
        clib::ScanTarget t;
        t.nextAddr = [&]() { uint32_t v = mem.ld(ap, at); ap += 4; return v; };
        t.storeInt = [&](uint32_t a, int32_t v) { mem.st(a, (uint32_t)v, at); };
        t.storeFloat = [&](uint32_t a, float v) { mem.st(a, fBits(v), at); };
        t.storeByte = [&](uint32_t a, uint8_t v) { *mem.at(a, 1, at, true) = v; };
        x[10] = (uint32_t)clib::scan(mem.cstr(x[10], at), lim.input, inPos, t);
    };

    try {
        while (!exited) {
            // ---------------- FETCH ----------------
            if (pc < textBase || pc >= textEnd || (pc & 3)) {
                char b[120]; snprintf(b, sizeof b, "jump to 0x%08x, which is outside the program code (0x%08x - 0x%08x)", pc, textBase, textEnd);
                throw std::runtime_error(b);
            }
            if (++steps > lim.steps) { limitHit = "instructions"; throw std::runtime_error("instruction limit exceeded (" + std::to_string(lim.steps) + " instructions) - possible infinite loop"); }
            if ((steps & 4095) == 0 && std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() > lim.timeMs) {
                limitHit = "time"; throw std::runtime_error("time limit exceeded (" + std::to_string(lim.timeMs) + " ms) - possible infinite loop");
            }
            size_t idx = (pc - textBase) / 4;
            // ---------------- DECODE ----------------
            const isa::Inst& m = dec[idx];      // decoded from the word fetched above (code is read-only, so it cannot change)
            if (m.op.empty()) { char b[96]; snprintf(b, sizeof b, "illegal instruction 0x%08x at pc 0x%08x", m.word, pc); throw std::runtime_error(b); }
            // ---------------- EXECUTE ----------------
            const std::string& op = m.op;
            uint32_t next = pc + 4;
            bool taken = false;
            int wcode = -1; double wval = 0; long long memA = -1;
            uint32_t a = x[m.rs1], b = x[m.rs2];
            int32_t sa = (int32_t)a, sb = (int32_t)b;
            auto W = [&](uint32_t v) { if (m.rd) { x[m.rd] = v; wcode = m.rd; wval = (int32_t)v; } };
            auto WF = [&](float v) { F[m.rd] = v; wcode = 32 + m.rd; wval = v; };
            const char* cat = "alu";
            switch (m.fmt) {
                case 'U':
                    if (op == "lui") W((uint32_t)m.imm << 12); else W(pc + ((uint32_t)m.imm << 12));
                    break;
                case 'J':
                    cat = "jump"; taken = true; W(pc + 4); next = pc + (uint32_t)m.imm;
                    break;
                case 'B': {
                    cat = "branch";
                    bool c = op == "beq" ? a == b : op == "bne" ? a != b : op == "blt" ? sa < sb : op == "bge" ? sa >= sb : op == "bltu" ? a < b : a >= b;
                    if (c) { next = pc + (uint32_t)m.imm; taken = true; }
                    break;
                }
                case 'S': {
                    uint32_t ad = a + (uint32_t)m.imm;
                    cat = "store"; memA = ad;
                    if (op == "sw") { mem.st(ad, b, pc); wval = sb; }
                    else if (op == "sb") { *mem.at(ad, 1, pc, true) = b & 0xff; wval = b & 0xff; }
                    else { mem.st(ad, fBits(F[m.rs2]), pc); wval = F[m.rs2]; }
                    break;
                }
                default:
                    if (op == "add") W(a + b); else if (op == "sub") W(a - b);
                    else if (op == "addi") W(a + (uint32_t)m.imm);
                    else if (op == "lw") { cat = "load"; W(mem.ld(a + (uint32_t)m.imm, pc)); }
                    else if (op == "flw") { cat = "load"; WF(bitsF(mem.ld(a + (uint32_t)m.imm, pc))); }
                    else if (op == "lb" || op == "lbu") { cat = "load"; uint8_t v = *mem.at(a + (uint32_t)m.imm, 1, pc, false); W(op == "lb" ? (uint32_t)(int32_t)(int8_t)v : v); }
                    else if (op == "jalr") { cat = "jump"; taken = true; uint32_t t = (a + (uint32_t)m.imm) & ~1u; W(pc + 4); next = t; }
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
                    else if (op == "slti") W(sa < m.imm); else if (op == "sltiu") W(a < (uint32_t)m.imm);
                    else if (op == "xori") W(a ^ (uint32_t)m.imm); else if (op == "ori") W(a | (uint32_t)m.imm); else if (op == "andi") W(a & (uint32_t)m.imm);
                    else if (op == "slli") W(a << (m.imm & 31)); else if (op == "srli") W(a >> (m.imm & 31)); else if (op == "srai") W((uint32_t)(sa >> (m.imm & 31)));
                    else if (op == "ecall") {
                        cat = "system";
                        uint32_t svc = x[17];
                        if (svc == 93 || svc == 10) { exitCode = (int32_t)(svc == 93 ? x[10] : 0); exited = true; }
                        else if (svc == 1024) { printfCall(pc); wcode = 10; wval = (int32_t)x[10]; }
                        else if (svc == 1025) { scanfCall(pc); wcode = 10; wval = (int32_t)x[10]; }
                        else if (svc == 1026) { x[10] = inPos < lim.input.size() ? (uint8_t)lim.input[inPos++] : (uint32_t)-1; wcode = 10; wval = (int32_t)x[10]; }
                        else if (svc == 1027) { F[10] = clib::math((int)x[10], F[10], F[11]); wcode = 42; wval = F[10]; }
                        else if (svc == 11) out += (char)x[10];
                        else if (svc == 1) out += std::to_string((int32_t)x[10]);
                        else if (svc == 4) out += mem.cstr(x[10], pc);
                        else throw std::runtime_error("unsupported environment call a7 = " + std::to_string(svc));
                        if (out.size() > 65536) throw std::runtime_error("output limit exceeded (64 KB)");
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
                        else if (op == "fmv.x.w") W(fBits(fa));
                        else if (op == "fmv.w.x") WF(bitsF(a));
                    }
            }
            x[0] = 0;
            if (x[2] < minSp) minSp = x[2];
            mix[cat]++;
            // ---------------- pipeline timing ----------------
            int stall = (prevLoad && prevW >= 0 && (m.r1 == prevW || m.r2 == prevW)) ? 1 : 0;
            long long ifc = nextIF;
            stalls += stall;
            if (taken) flushes += 2;
            nextIF = ifc + 1 + stall + (taken ? 2 : 0);
            lastEnd = ifc + 4 + stall;
            prevW = m.w; prevLoad = m.load;
            if (steps <= TRACE_CAP) {
                J t = J::arr();
                t.push((long long)idx).push(wcode);
                bool fv = wcode >= 32 || (memA >= 0 && op == "fsw");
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
    long long retired = std::min(steps, lim.steps);
    cycles = steps ? lastEnd + 1 : 0;
    double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    J rx = J::arr(), rf = J::arr();
    for (int i = 0; i < 32; i++) { rx.push((long long)(int32_t)x[i]); rf.push((double)F[i]); }
    J mj = J::obj();
    for (auto c : cats) mj.set(c, mix[c]);
    uint32_t dataBytes = 0, stackKB = 0;
    for (auto& s : proc.segs) { if (s.name == "data") dataBytes += (uint32_t)s.bytes.size(); if (s.name == "stack") stackKB = ((uint32_t)s.bytes.size() - 16) / 1024; }
    o.set("output", out).set("exit", exitCode).set("error", error).set("steps", retired).set("ms", ms)
     .set("cycles", cycles).set("cpi", retired ? (double)cycles / (double)retired : 0.0).set("stalls", stalls).set("flushes", flushes)
     .set("mix", mj).set("trace", trace).set("pipe", pipe).set("truncated", steps > TRACE_CAP)
     .set("regsX", rx).set("regsF", rf).set("textBase", (long long)textBase).set("dataBase", (long long)DATA_BASE)
     .set("stackTop", (long long)proc.sp).set("entry", (long long)proc.pc).set("limit", lim.steps)
     .set("memory", J::obj().set("dataBytes", (long long)dataBytes).set("codeBytes", (long long)(4 * nWords))
                     .set("stackPeakBytes", (long long)(proc.sp - minSp)).set("stackLimitKB", (long long)stackKB))
     .set("limits", J::obj().set("instructions", lim.steps).set("timeMs", lim.timeMs).set("stackKB", (long long)stackKB))
     .set("limitHit", limitHit);
    return o;
}
