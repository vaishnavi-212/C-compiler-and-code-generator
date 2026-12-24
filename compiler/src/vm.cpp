// ============================================================================
// vm.cpp - CONTROLLED EXECUTION of the three-address code (the reference run)
// ----------------------------------------------------------------------------
// A small virtual machine runs the IR directly, with the same memory model as
// the real program: a read-only string area, the global data, a heap for
// malloc, and a stack of frames holding each call's memory objects (arrays,
// structs, variables whose address is taken). Register values (IR variables
// and temporaries) live in a per-call slot array.
// The RISC-V run must produce the same output and exit code - that is how the
// back end (register allocation, instruction selection, assembler, linker,
// loader, CPU) is checked on every compilation.
// Safety limits: a step limit stops runaway loops, a time limit, a call-depth
// limit, the stack size, an output cap; division by zero, null-pointer and
// out-of-range memory accesses stop the program with a clear message.
// ============================================================================
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <map>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include "clib.h"
#include "ir.h"
#ifndef _WIN32
#include <pthread.h>
#endif

namespace {
struct ExitCall { int code; };       // exit() ends the program at once

struct Val { bool f = false; long long i = 0; double d = 0; double num() const { return f ? d : (double)i; } };
Val I(long long v) { Val r; r.i = (int32_t)v; return r; }
Val Fv(double v) { Val r; r.f = true; r.d = (float)v; return r; }
uint32_t word(const Val& v) { return v.f ? clib::asBits((float)v.d) : (uint32_t)(int32_t)v.i; }

const uint32_t RO_BASE = 0x00500000, DATA_BASE_VM = 0x10010000, HEAP_BASE = 0x10400000, HEAP_SIZE = 1u << 20, STACK_TOP_VM = 0x7ffffff0;

struct Region { uint32_t base; std::vector<uint8_t> b; bool w; const char* name; };

struct VM {
    const IRProgram& p;
    long long limit, steps = 0;
    long long timeMs = 5000;
    std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
    int depth = 0;
    std::string out, input;
    size_t inPos = 0;
    uint32_t seed = 1, heapNext = HEAP_BASE, sp = STACK_TOP_VM, stackLo;
    std::vector<Region> mem;
    Region* lastR = nullptr;
    std::unordered_map<std::string, uint32_t> gaddr;      // global name -> address
    std::unordered_map<std::string, const GlobalVar*> ginfo;
    std::vector<uint32_t> straddr;
    std::map<std::string, const IRFunc*> fns;

    // per function: label positions, slot numbers of the operands, offsets of the memory objects
    struct FnInfo { std::unordered_map<std::string, int> labels; std::vector<std::array<int, 3>> slot; int nslots = 0; std::vector<int> paramSlot;
                    std::unordered_map<std::string, uint32_t> objOff; uint32_t frame = 0; };
    std::map<const IRFunc*, FnInfo> info;

    VM(const IRProgram& p, long long limit, long long stackKB) : p(p), limit(limit) {
        // read-only strings
        Region ro{RO_BASE, {}, false, "rodata"};
        for (auto& s : p.strings) { straddr.push_back(RO_BASE + (uint32_t)ro.b.size()); ro.b.insert(ro.b.end(), s.begin(), s.end()); ro.b.push_back(0); }
        ro.b.push_back(0);
        // globals
        Region data{DATA_BASE_VM, {}, true, "data"};
        for (auto& g : p.globals) {
            while (data.b.size() % std::max(1, g.align)) data.b.push_back(0);
            uint32_t a = DATA_BASE_VM + (uint32_t)data.b.size();
            gaddr[g.name] = a; ginfo[g.name] = &g;
            data.b.resize(data.b.size() + g.size, 0);
        }
        data.b.push_back(0);
        mem.push_back(ro);
        mem.push_back(data);
        mem.push_back(Region{HEAP_BASE, std::vector<uint8_t>(HEAP_SIZE, 0), true, "heap"});
        uint32_t ss = (uint32_t)std::max(16LL, std::min(stackKB, 65536LL)) * 1024u;
        stackLo = STACK_TOP_VM - ss;
        mem.push_back(Region{stackLo, std::vector<uint8_t>(ss + 16, 0), true, "stack"});
        for (auto& g : p.globals) {                      // initial values
            uint32_t base = gaddr[g.name];
            for (auto& it : g.items) {
                uint32_t a = base + (uint32_t)it.off;
                if (it.kind == 'f') st4(a, clib::asBits((float)it.fv));
                else if (it.kind == 's') {
                    uint32_t v = 0;
                    if (it.sym.rfind(".str", 0) == 0) v = straddr.at((size_t)std::stoi(it.sym.substr(4)));
                    else if (gaddr.count(it.sym)) v = gaddr[it.sym];
                    st4(a, v + (uint32_t)it.symOff);
                } else if (it.width == 1) st1(a, (uint8_t)it.iv);
                else st4(a, (uint32_t)it.iv);
            }
        }
        for (auto& f : p.funcs) { fns[f.name] = &f; prepare(f); }
    }

    void prepare(const IRFunc& f) {
        FnInfo& fi = info[&f];
        std::unordered_map<std::string, int> slots;
        auto slotOf = [&](const Opnd& o) -> int {
            if (!o.isVarLike() || o.global) return -1;
            auto it = slots.find(o.name);
            if (it != slots.end()) return it->second;
            int s = (int)slots.size(); slots[o.name] = s; return s;
        };
        for (auto& pa : f.params) fi.paramSlot.push_back(slotOf(Opnd::var(pa)));
        for (int i = 0; i < (int)f.code.size(); i++) {
            const Instr& in = f.code[i];
            if (in.op == "label") fi.labels[in.label] = i;
            fi.slot.push_back({slotOf(in.dst), slotOf(in.a), slotOf(in.b)});
        }
        fi.nslots = (int)slots.size();
        uint32_t off = 0;
        for (auto& o : f.objs) { off = (off + 3) & ~3u; fi.objOff[o.name] = off; off += (uint32_t)o.size; }
        fi.frame = (off + 15) & ~15u;
    }

    // ---------------- memory ----------------
    [[noreturn]] void fault(uint32_t a, bool write) {
        char b[200];
        if (a < 0x1000) snprintf(b, sizeof b, "null pointer dereference: %s address 0x%08x", write ? "writing to" : "reading from", a);
        else if (a < stackLo && a >= stackLo - (64u << 20)) snprintf(b, sizeof b, "memory limit exceeded: the stack needs more than %u KB - recursion too deep or local arrays too large", (STACK_TOP_VM - stackLo) / 1024);
        else snprintf(b, sizeof b, "invalid memory access at address 0x%08x (outside every array, variable and the heap)", a);
        throw std::runtime_error(b);
    }
    uint8_t* at(uint32_t a, int n, bool write) {
        Region* r = lastR;
        if (!(r && a >= r->base && (uint64_t)a + n <= (uint64_t)r->base + r->b.size())) {
            r = nullptr;
            for (auto& x : mem) if (a >= x.base && (uint64_t)a + n <= (uint64_t)x.base + x.b.size()) { r = &x; break; }
            if (!r) fault(a, write);
            lastR = r;
        }
        if (write && !r->w) { char b[160]; snprintf(b, sizeof b, "write to read-only memory at 0x%08x (a string literal cannot be modified; copy it into a char array first)", a); throw std::runtime_error(b); }
        return &r->b[a - r->base];
    }
    uint32_t ld4(uint32_t a) {
        if (a & 3) { if (a < 0x1000) fault(a, false); char b[96]; snprintf(b, sizeof b, "misaligned load at 0x%08x", a); throw std::runtime_error(b); }
        uint8_t* q = at(a, 4, false); return q[0] | q[1] << 8 | q[2] << 16 | (uint32_t)q[3] << 24;
    }
    void st4(uint32_t a, uint32_t v) {
        if (a & 3) { if (a < 0x1000) fault(a, true); char b[96]; snprintf(b, sizeof b, "misaligned store at 0x%08x", a); throw std::runtime_error(b); }
        uint8_t* q = at(a, 4, true); for (int k = 0; k < 4; k++) q[k] = (v >> (8 * k)) & 0xff;
    }
    void st1(uint32_t a, uint8_t v) { *at(a, 1, true) = v; }
    std::string cstr(uint32_t a) {
        std::string s;
        while (s.size() < 100000) { uint8_t c = *at(a++, 1, false); if (!c) break; s += (char)c; }
        return s;
    }

    // ---------------- operands ----------------
    Val gget(const std::string& n) {
        auto it = gaddr.find(n);
        if (it == gaddr.end()) throw std::runtime_error("undefined global variable '" + n + "'");
        const GlobalVar* g = ginfo[n];
        if (g->size == 1) return I((int8_t)*at(it->second, 1, false));
        uint32_t w = ld4(it->second);
        return g->isFloat ? Fv(clib::asFloat(w)) : I((int32_t)w);
    }
    void gput(const std::string& n, const Val& v) {
        auto it = gaddr.find(n);
        if (it == gaddr.end()) throw std::runtime_error("undefined global variable '" + n + "'");
        const GlobalVar* g = ginfo[n];
        if (g->size == 1) st1(it->second, (uint8_t)(long long)v.num());
        else if (g->isFloat) st4(it->second, clib::asBits((float)v.num()));
        else st4(it->second, (uint32_t)(int32_t)(long long)v.num());
    }
    Val get(const Opnd& o, int slot, std::vector<Val>& fr) {
        switch (o.k) {
            case Opnd::IntC: return I(o.iv);
            case Opnd::FltC: return Fv(o.fv);
            case Opnd::Str: return I((int32_t)straddr.at((size_t)o.iv));
            case Opnd::Var: case Opnd::Temp: return o.global ? gget(o.name) : fr[slot];
            default: return Val();
        }
    }
    void put(const Opnd& d, int slot, const Val& v, std::vector<Val>& fr) { if (d.global) gput(d.name, v); else fr[slot] = v; }

    // ---------------- the library (libc.a) ----------------
    bool builtin(const std::string& n, std::vector<Val>& a, Val& r) {
        auto need = [&](size_t k) { if (a.size() < k) throw std::runtime_error("too few arguments in a call to " + n); };
        if (n == "printf") {
            need(1);
            size_t ai = 1;
            std::string s = clib::format(cstr((uint32_t)a[0].i), [&]() -> uint32_t { return ai < a.size() ? word(a[ai++]) : 0; }, [&](uint32_t x) { return cstr(x); });
            out += s; r = I((long long)s.size());
        } else if (n == "scanf") {
            need(1);
            size_t ai = 1;
            clib::ScanTarget t;
            t.nextAddr = [&]() -> uint32_t { if (ai >= a.size()) throw std::runtime_error("scanf: more conversions in the format than arguments"); return (uint32_t)a[ai++].i; };
            t.storeInt = [&](uint32_t x, int32_t v) { st4(x, (uint32_t)v); };
            t.storeFloat = [&](uint32_t x, float v) { st4(x, clib::asBits(v)); };
            t.storeByte = [&](uint32_t x, uint8_t v) { st1(x, v); };
            r = I(clib::scan(cstr((uint32_t)a[0].i), input, inPos, t));
        } else if (n == "putchar") { need(1); out += (char)(long long)a[0].num(); r = I((uint8_t)(long long)a[0].num()); }
        else if (n == "getchar") r = I(inPos < input.size() ? (unsigned char)input[inPos++] : -1);
        else if (n == "puts") { need(1); out += cstr((uint32_t)a[0].i) + "\n"; r = I(0); }
        else if (n == "strlen") { need(1); r = I((long long)cstr((uint32_t)a[0].i).size()); }
        else if (n == "strcpy" || n == "strcat") {
            need(2);
            std::string s = cstr((uint32_t)a[1].i);
            uint32_t d = (uint32_t)a[0].i;
            if (n == "strcat") d += (uint32_t)cstr(d).size();
            for (size_t i = 0; i <= s.size(); i++) st1(d + (uint32_t)i, i < s.size() ? (uint8_t)s[i] : 0);
            r = a[0];
        } else if (n == "strcmp") {
            need(2);
            uint32_t x = (uint32_t)a[0].i, y = (uint32_t)a[1].i;
            int c = 0;
            while (true) { int u = *at(x++, 1, false), v = *at(y++, 1, false); if (u != v || !u) { c = u - v; break; } }
            r = I(c);
        } else if (n == "memset") { need(3); for (long long i = 0; i < a[2].i; i++) st1((uint32_t)a[0].i + (uint32_t)i, (uint8_t)a[1].i); r = a[0]; }
        else if (n == "abs") { need(1); long long v = (long long)a[0].num(); r = I(v < 0 ? -v : v); }
        else if (n == "exit") { need(1); throw ExitCall{(int)(long long)a[0].num()}; }
        else if (n == "rand") r = I(clib::lcgNext(seed));
        else if (n == "srand") { need(1); seed = (uint32_t)(int32_t)a[0].i; }
        else if (n == "malloc" || n == "calloc") {
            need(n == "malloc" ? 1 : 2);
            long long size = n == "malloc" ? a[0].i : a[0].i * a[1].i;
            uint32_t at8 = (heapNext + 7) & ~7u;
            if (size < 0 || at8 + (uint64_t)size > HEAP_BASE + HEAP_SIZE) r = I(0);
            else { r = I((int32_t)at8); heapNext = at8 + (uint32_t)size; }
        } else if (n == "free") {}
        else if (clib::mathId(n) >= 0) { need(n == "pow" ? 2 : 1); r = Fv(clib::math(clib::mathId(n), (float)a[0].num(), a.size() > 1 ? (float)a[1].num() : 0.f)); }
        else if (n == "toupper") { need(1); r = I(toupper((int)a[0].i)); }
        else if (n == "tolower") { need(1); r = I(tolower((int)a[0].i)); }
        else if (n == "isdigit" || n == "isalpha" || n == "isalnum" || n == "isspace" || n == "isupper" || n == "islower") {
            need(1);
            int c = (int)a[0].i;
            bool v = c >= 0 && c < 256 && (n == "isdigit" ? isdigit(c) : n == "isalpha" ? isalpha(c) : n == "isalnum" ? isalnum(c) : n == "isspace" ? isspace(c) : n == "isupper" ? isupper(c) : islower(c));
            r = I(v);
        } else return false;
        if (out.size() > 65536) throw std::runtime_error("output limit exceeded (64 KB)");
        return true;
    }

    static long long f2i(double v) {
        double t = std::trunc(v);
        if (std::isnan(t) || t >= 2147483647.0) return 2147483647;
        if (t <= -2147483648.0) return INT32_MIN;
        return (long long)t;
    }

    Val call(const IRFunc& f, const std::vector<Val>& args) {
        if (++depth > 100000) throw std::runtime_error("call depth limit exceeded (runaway recursion in '" + f.name + "')");
        FnInfo& fi = info[&f];
        std::vector<Val> fr(fi.nslots);
        for (size_t i = 0; i < fi.paramSlot.size() && i < args.size(); i++) fr[fi.paramSlot[i]] = args[i];
        uint32_t oldSp = sp;
        sp -= fi.frame + 16;                            // + ra / fp, like the real frame
        if (sp < stackLo) fault(sp, true);
        uint32_t base = sp;
        for (auto& o : f.objs) { uint32_t a = base + fi.objOff[o.name]; for (int k = 0; k < o.size; k++) *at(a + k, 1, true) = 0; }
        std::vector<Val> params;
        int pc = 0, n = (int)f.code.size();
        while (pc < n) {
            if (++steps > limit) throw std::runtime_error("step limit exceeded (" + std::to_string(limit) + " instructions) - possible infinite loop");
            if ((steps & 4095) == 0 && std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() > timeMs)
                throw std::runtime_error("time limit exceeded (" + std::to_string(timeMs) + " ms)");
            int at0 = pc;
            const Instr& in = f.code[pc++];
            const auto& sl = fi.slot[at0];
            const std::string& op = in.op;
            if (op == "label") continue;
            if (op == "copy") { put(in.dst, sl[0], get(in.a, sl[1], fr), fr); continue; }
            if (op == "goto") { pc = fi.labels[in.label]; continue; }
            if (op == "iffalse") { if (get(in.a, sl[1], fr).num() == 0) pc = fi.labels[in.label]; continue; }
            if (op == "param") { params.push_back(get(in.a, sl[1], fr)); continue; }
            if (op == "addr") {
                uint32_t a;
                if (in.a.global) { auto it = gaddr.find(in.a.name); if (it == gaddr.end()) throw std::runtime_error("undefined global '" + in.a.name + "'"); a = it->second; }
                else a = base + fi.objOff[in.a.name];
                put(in.dst, sl[0], I((int32_t)a), fr);
                continue;
            }
            if (op == "load") {
                uint32_t a = (uint32_t)get(in.a, sl[1], fr).i;
                Val v = in.width == 1 ? I((int8_t)*at(a, 1, false)) : in.isFloat ? Fv(clib::asFloat(ld4(a))) : I((int32_t)ld4(a));
                put(in.dst, sl[0], v, fr);
                continue;
            }
            if (op == "store") {
                uint32_t a = (uint32_t)get(in.a, sl[1], fr).i;
                Val v = get(in.b, sl[2], fr);
                if (in.width == 1) st1(a, (uint8_t)(long long)v.num());
                else if (in.isFloat) st4(a, clib::asBits((float)v.num()));
                else st4(a, (uint32_t)(int32_t)(long long)v.num());
                continue;
            }
            if (op == "call") {
                Val r;
                auto it = fns.find(in.label);
                if (it != fns.end()) r = call(*it->second, params);
                else if (!builtin(in.label, params, r)) throw std::runtime_error("call to undefined function '" + in.label + "'");
                params.clear();
                if (in.hasDef()) put(in.dst, sl[0], r, fr);
                continue;
            }
            if (op == "ret") {
                depth--; sp = oldSp;
                Val v = in.a.none() ? Val() : get(in.a, sl[1], fr);
                if (f.ret == Ty::Float) v = Fv(v.num());
                else if (f.ret != Ty::Void) v = I(v.f ? f2i(v.d) : v.i);
                return v;
            }
            Val a = get(in.a, sl[1], fr), b = get(in.b, sl[2], fr), r;
            if (op == "neg") r = a.f ? Fv(-a.d) : I(-a.i);
            else if (op == "not") r = I(a.num() == 0);
            else if (op == "bnot") r = I(~(int32_t)a.i);
            else if (op == "i2f") r = Fv((float)(int32_t)a.i);
            else if (op == "f2i") r = I(f2i(a.num()));
            else if (in.isFloat) {
                float x = (float)a.num(), y = (float)b.num();
                if (op == "add") r = Fv(x + y); else if (op == "sub") r = Fv(x - y);
                else if (op == "mul") r = Fv(x * y); else if (op == "div") r = Fv(x / y);
                else if (op == "lt") r = I(x < y); else if (op == "gt") r = I(x > y); else if (op == "le") r = I(x <= y);
                else if (op == "ge") r = I(x >= y); else if (op == "eq") r = I(x == y); else if (op == "ne") r = I(x != y);
            } else {
                int32_t x = (int32_t)(long long)a.num(), y = (int32_t)(long long)b.num();
                if (op == "add") r = I((int32_t)((uint32_t)x + (uint32_t)y)); else if (op == "sub") r = I((int32_t)((uint32_t)x - (uint32_t)y));
                else if (op == "mul") r = I((int32_t)((int64_t)x * y));
                else if (op == "div" || op == "mod") {
                    if (y == 0) throw std::runtime_error("integer division by zero");
                    if (x == INT32_MIN && y == -1) r = I(op == "div" ? x : 0);
                    else r = I(op == "div" ? x / y : x % y);
                }
                else if (op == "and") r = I(x & y); else if (op == "or") r = I(x | y); else if (op == "xor") r = I(x ^ y);
                else if (op == "shl") r = I((int32_t)((uint32_t)x << (y & 31))); else if (op == "shr") r = I(x >> (y & 31));
                else if (op == "lt") r = I(x < y); else if (op == "gt") r = I(x > y); else if (op == "le") r = I(x <= y);
                else if (op == "ge") r = I(x >= y); else if (op == "eq") r = I(x == y); else if (op == "ne") r = I(x != y);
            }
            put(in.dst, sl[0], r, fr);
        }
        depth--; sp = oldSp;
        return Val();
    }
};

struct Job { const IRProgram* p; long long steps, timeMs, stackKB; const std::string* input; RunResult res; };

void runJob(Job& j) {
    RunResult& res = j.res;
    auto t0 = std::chrono::steady_clock::now();
    VM* vm = nullptr;
    try {
        vm = new VM(*j.p, j.steps, j.stackKB);
        vm->timeMs = j.timeMs;
        vm->input = *j.input;
        auto it = vm->fns.find("main");
        if (it == vm->fns.end()) throw std::runtime_error("no 'main' function to run");
        Val r = vm->call(*it->second, {});
        res.exitCode = (int)(int32_t)(long long)r.num();
    } catch (const ExitCall& e) {
        res.exitCode = e.code;
    } catch (const std::exception& e) {
        res.error = e.what();
        res.exitCode = -1;
    }
    if (vm) { res.out = vm->out; res.steps = vm->steps; delete vm; }
    res.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

#ifndef _WIN32
void* runThread(void* p) { runJob(*(Job*)p); return nullptr; }
#endif

} // namespace

RunResult runProgram(const IRProgram& p, long long stepLimit, long long timeMs, const std::string& input) {
    Job j{&p, stepLimit, timeMs, 1024, &input, RunResult()};
#ifndef _WIN32
    // deep recursion in the program = deep recursion in the interpreter: run it on a thread with a big stack
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 512u << 20);
    pthread_t th;
    if (pthread_create(&th, &attr, runThread, &j) == 0) { pthread_join(th, nullptr); pthread_attr_destroy(&attr); return j.res; }
    pthread_attr_destroy(&attr);
#endif
    runJob(j);
    return j.res;
}
