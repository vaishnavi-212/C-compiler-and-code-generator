// ============================================================================
// codegen.cpp - PHASE 7: REGISTER ALLOCATION + RISC-V CODE GENERATION
// ----------------------------------------------------------------------------
// Target: RV32IMF  (32-bit RISC-V, base integer ISA + M multiply/divide
//         + F single-precision floating point), standard ilp32f calling convention:
//   a0-a7 / fa0-fa7   arguments and return values (a0 / fa0)
//   s1-s11 / fs0-fs11 callee-saved: the allocator keeps program values here,
//                     so they survive calls; a function saves the ones it uses
//   t0-t2 / ft0-ft1   scratch registers for loading spilled values and constants
//   ra, sp, s0 (fp)   return address, stack pointer, frame pointer
// Register allocation (two algorithms, separately for int and float registers):
//   * GRAPH COLOURING (Chaitin-Briggs, the default): build the interference
//     graph from liveness, SIMPLIFY nodes of degree < K onto a stack, push a
//     cheapest spill candidate optimistically when stuck, then SELECT colours
//     in reverse order; a node with no free colour is SPILLED to a stack slot
//   * LINEAR SCAN over live intervals (for comparison)
// Instruction selection: a template per three-address instruction; RISC-V is a
// load/store architecture, so memory is touched only by lw/sw/flw/fsw.
// ============================================================================
#include <algorithm>
#include <cstdio>
#include <map>
#include <set>
#include <sstream>
#include "ir.h"

std::vector<std::set<std::string>> instrLiveness(const std::vector<Instr>& code);

namespace {

enum Cls { CI, CF };
const char* SREG[] = {"s1", "s2", "s3", "s4", "s5", "s6", "s7", "s8", "s9", "s10", "s11"};
const char* FSREG[] = {"fs0", "fs1", "fs2", "fs3", "fs4", "fs5", "fs6", "fs7", "fs8", "fs9", "fs10", "fs11"};

struct Interval { std::string name; int start, end; Cls cls; int reg = -1, slot = -1; };

struct Pool {                       // float constants live in .rodata (RISC-V has no float immediates)
    std::map<std::string, std::string> labels;
    std::vector<std::pair<std::string, double>> items;
    std::string get(double v) {
        char b[64]; snprintf(b, sizeof b, "%.9g", v);
        auto it = labels.find(b);
        if (it != labels.end()) return it->second;
        std::string l = ".LC" + std::to_string(items.size());
        labels[b] = l; items.push_back({l, v});
        return l;
    }
};

struct RV {
    const IRFunc& f;
    const IRProgram& p;
    int K;
    Pool& pool;
    std::vector<std::string> out;
    std::map<std::string, Cls> ty;
    std::map<std::string, Interval*> where;
    std::vector<Interval> ivs;
    std::set<int> usedS, usedF;
    int slots = 0, spills = 0, spillLoads = 0, spillStores = 0, nsaved = 0;
    std::vector<Opnd> pending;
    std::string error;

    bool graphColouring = true;
    J gc = J::obj();                    // interference graph + colouring steps for the front end
    int movesEliminated = 0;

    RV(const IRFunc& f, const IRProgram& p, int K, Pool& pool, bool gcAlloc) : f(f), p(p), K(K), pool(pool), graphColouring(gcAlloc) {}

    // ---------------- types of IR names (int or float register class) ----------------
    Cls globalCls(const std::string& n) const {
        const GlobalVar* g = p.global(n);
        return g && g->isFloat ? CF : CI;
    }
    int globalWidth(const std::string& n) const { const GlobalVar* g = p.global(n); return g && g->size == 1 ? 1 : 4; }
    Cls clsOf(const Opnd& o) {
        if (o.k == Opnd::FltC) return CF;
        if (o.k == Opnd::IntC || o.k == Opnd::Str || o.k == Opnd::None) return CI;
        if (o.global) return globalCls(o.name);
        auto it = ty.find(o.name);
        return it == ty.end() ? CI : it->second;
    }
    Ty retOf(const std::string& fn) const {
        for (auto& g : p.funcs) if (g.name == fn) return g.ret;
        auto it = p.protos.find(fn);                    // declared here, defined in another file
        return it != p.protos.end() ? it->second : Ty::Int;   // printf returns int
    }
    void inferTypes() {
        for (size_t i = 0; i < f.params.size(); i++) ty[f.params[i]] = (i < f.ptypes.size() && f.ptypes[i] == Ty::Float) ? CF : CI;
        for (int round = 0; round < 10; round++) {
            bool changed = false;
            for (auto& in : f.code) {
                if (!in.hasDef() || in.dst.global) continue;
                const std::string& op = in.op;
                Cls c;
                if (op == "add" || op == "sub" || op == "mul" || op == "div" || op == "mod" || op == "neg") c = in.isFloat ? CF : CI;
                else if (op == "load") c = in.isFloat ? CF : CI;
                else if (op == "i2f") c = CF;
                else if (op == "copy") c = clsOf(in.a);
                else if (op == "call") c = retOf(in.label) == Ty::Float ? CF : CI;
                else c = CI;                                   // comparisons, not, f2i
                auto it = ty.find(in.dst.name);
                if (it == ty.end() || it->second != c) { ty[in.dst.name] = c; changed = true; }
            }
            if (!changed) break;
        }
    }

    // ---------------- linear-scan register allocation ----------------
    void allocate() {
        auto live = instrLiveness(f.code);
        std::map<std::string, std::pair<int, int>> range;
        auto touch = [&](const std::string& v, int i) {
            auto it = range.find(v);
            if (it == range.end()) range[v] = {i, i};
            else { it->second.first = std::min(it->second.first, i); it->second.second = std::max(it->second.second, i); }
        };
        for (auto& pa : f.params) touch(pa, -1);
        for (int i = 0; i < (int)f.code.size(); i++) {
            const Instr& in = f.code[i];
            for (auto u : in.uses()) if (!u->global) touch(u->name, i);
            if (in.hasDef() && !in.dst.global) touch(in.dst.name, i);
            for (auto& v : live[i]) touch(v, i);
        }
        for (auto& r : range) {
            auto t = ty.find(r.first);
            ivs.push_back({r.first, r.second.first, r.second.second, t == ty.end() ? CI : t->second});
        }
        std::sort(ivs.begin(), ivs.end(), [](const Interval& a, const Interval& b) { return a.start < b.start || (a.start == b.start && a.name < b.name); });
        if (graphColouring) colourGraph(live);
        else linearScan();
        for (auto& iv : ivs) {
            where[iv.name] = &iv;
            if (iv.reg >= 0) (iv.cls == CI ? usedS : usedF).insert(iv.reg);
        }
        nsaved = (int)(usedS.size() + usedF.size());
    }

    void linearScan() {
        for (int c = 0; c < 2; c++) {
            int Kc = c == CI ? std::min(K, 11) : std::min(K, 12);
            std::vector<Interval*> active;
            std::vector<bool> free(Kc, true);
            for (auto& iv : ivs) {
                if (iv.cls != c) continue;
                for (auto it = active.begin(); it != active.end();)
                    if ((*it)->end < iv.start) { free[(*it)->reg] = true; it = active.erase(it); } else ++it;
                int r = -1;
                for (int k = 0; k < Kc; k++) if (free[k]) { r = k; break; }
                if (r >= 0) { iv.reg = r; free[r] = false; active.push_back(&iv); }
                else {
                    auto far = std::max_element(active.begin(), active.end(), [](Interval* a, Interval* b) { return a->end < b->end; });
                    if (far != active.end() && (*far)->end > iv.end) {
                        iv.reg = (*far)->reg; (*far)->reg = -1; (*far)->slot = ++slots; spills++;
                        active.erase(far); active.push_back(&iv);
                    } else { iv.slot = ++slots; spills++; }
                }
            }
        }
    }

    // ---------------- Chaitin-Briggs graph colouring ----------------
    void colourGraph(const std::vector<std::set<std::string>>& live) {
        std::map<std::string, Interval*> byName;
        for (auto& iv : ivs) byName[iv.name] = &iv;
        std::map<std::string, std::set<std::string>> adj;
        for (auto& iv : ivs) adj[iv.name];
        auto edge = [&](const std::string& a, const std::string& b) {
            if (a == b || !byName.count(a) || !byName.count(b)) return;
            if (byName[a]->cls != byName[b]->cls) return;           // int and float registers are separate
            adj[a].insert(b); adj[b].insert(a);
        };
        // 1. BUILD: at each definition d, d interferes with every value live after it
        //    (for a copy x = y, y is not made to interfere with x, so they may share)
        for (int i = 0; i < (int)f.code.size(); i++) {
            const Instr& in = f.code[i];
            if (!in.hasDef() || in.dst.global) continue;
            for (auto& v : live[i]) {
                if (in.op == "copy" && in.a.isVarLike() && !in.a.global && in.a.name == v) continue;
                edge(in.dst.name, v);
            }
        }
        // parameters all arrive at entry: they interfere with each other and with whatever is live there
        std::set<std::string> liveIn0;
        if (!f.code.empty()) {
            liveIn0 = live[0];
            if (f.code[0].hasDef()) liveIn0.erase(f.code[0].dst.name);
            for (auto u : f.code[0].uses()) if (!u->global) liveIn0.insert(u->name);
        }
        for (auto& a : f.params) {
            for (auto& b : f.params) edge(a, b);
            for (auto& v : liveIn0) edge(a, v);
        }
        // spill cost = uses + definitions, weighted by 10^(loop depth)
        std::vector<int> depth(f.code.size(), 0);
        std::map<std::string, int> labelAt;
        for (int i = 0; i < (int)f.code.size(); i++) if (f.code[i].op == "label") labelAt[f.code[i].label] = i;
        for (int i = 0; i < (int)f.code.size(); i++) {
            const Instr& in = f.code[i];
            if ((in.op == "goto" || in.op == "iffalse") && labelAt.count(in.label) && labelAt[in.label] < i)
                for (int j = labelAt[in.label]; j <= i; j++) depth[j]++;           // a back edge: the body is a loop
        }
        std::map<std::string, double> cost;
        auto weight = [&](int i) { double w = 1; for (int k = 0; k < depth[i]; k++) w *= 10; return w; };
        for (int i = 0; i < (int)f.code.size(); i++) {
            const Instr& in = f.code[i];
            for (auto u : in.uses()) if (!u->global) cost[u->name] += weight(i);
            if (in.hasDef() && !in.dst.global) cost[in.dst.name] += weight(i);
        }
        for (auto& pa : f.params) cost[pa] += 1;
        // copy partners, used to pick the same colour and remove the move
        std::map<std::string, std::set<std::string>> partner;
        for (auto& in : f.code)
            if (in.op == "copy" && in.a.isVarLike() && !in.a.global && !in.dst.global) { partner[in.dst.name].insert(in.a.name); partner[in.a.name].insert(in.dst.name); }

        J nodesJ = J::arr(), edgesJ = J::arr(), orderJ = J::arr();
        for (int c = 0; c < 2; c++) {
            int Kc = c == CI ? std::min(K, 11) : std::min(K, 12);
            std::set<std::string> remaining;
            for (auto& iv : ivs) if (iv.cls == c) remaining.insert(iv.name);
            std::map<std::string, int> degree;
            for (auto& n : remaining) degree[n] = (int)adj[n].size();
            std::vector<std::string> stackOrder;
            std::set<std::string> potential;
            // 2. SIMPLIFY: remove a node with degree < K (it can always be coloured later)
            // 3. SPILL: if every node has degree >= K, push the cheapest (cost / degree) optimistically (Briggs)
            while (!remaining.empty()) {
                std::string pick;
                for (auto& n : remaining) if (degree[n] < Kc && (pick.empty() || degree[n] < degree[pick])) pick = n;
                if (pick.empty()) {
                    double best = 1e300;
                    for (auto& n : remaining) {
                        double v = cost[n] / std::max(1, degree[n]);
                        if (v < best) { best = v; pick = n; }
                    }
                    potential.insert(pick);
                }
                remaining.erase(pick);
                for (auto& m : adj[pick]) if (remaining.count(m)) degree[m]--;
                stackOrder.push_back(pick);
            }
            // 4. SELECT: pop and give each node the lowest colour its coloured neighbours do not use
            std::map<std::string, int> colour;
            for (auto it = stackOrder.rbegin(); it != stackOrder.rend(); ++it) {
                const std::string& n = *it;
                std::vector<bool> used(Kc, false);
                for (auto& m : adj[n]) { auto cm = colour.find(m); if (cm != colour.end() && cm->second >= 0) used[cm->second] = true; }
                int chosen = -1;
                for (auto& q : partner[n]) {                        // biased colouring: share a register with a copy partner
                    auto cq = colour.find(q);
                    if (cq != colour.end() && cq->second >= 0 && !used[cq->second]) { chosen = cq->second; break; }
                }
                if (chosen < 0) for (int k = 0; k < Kc; k++) if (!used[k]) { chosen = k; break; }
                colour[n] = chosen;
                Interval* iv = byName[n];
                if (chosen >= 0) iv->reg = chosen;
                else { iv->slot = ++slots; spills++; }              // an actual spill
            }
            for (auto& n : stackOrder) orderJ.push(n);
            for (auto& iv : ivs) {
                if (iv.cls != c) continue;
                nodesJ.push(J::obj().set("name", iv.name).set("cls", c == CF ? "float" : "int").set("degree", (int)adj[iv.name].size())
                                .set("cost", cost[iv.name]).set("colour", iv.reg).set("potentialSpill", potential.count(iv.name) > 0)
                                .set("spilled", iv.reg < 0));
            }
        }
        for (auto& e : adj) for (auto& m : e.second) if (e.first < m) edgesJ.push(J::arr().push(e.first).push(m));
        for (auto& in : f.code)
            if (in.op == "copy" && in.a.isVarLike() && !in.a.global && !in.dst.global && byName.count(in.a.name) && byName.count(in.dst.name)
                && byName[in.a.name]->reg >= 0 && byName[in.a.name]->reg == byName[in.dst.name]->reg) movesEliminated++;
        gc = J::obj().set("nodes", nodesJ).set("edges", edgesJ).set("order", orderJ).set("movesEliminated", movesEliminated);
    }

    // ---------------- emission helpers ----------------
    void ins(const std::string& mn, const std::string& args = "") {
        std::string m = mn;
        if (!args.empty()) { m += ' '; while (m.size() < 8) m += ' '; }
        out.push_back("    " + m + args);
    }
    void note(const std::string& s) { out.push_back("    # " + s); }
    std::string R(const Interval* iv) const { return iv->cls == CI ? SREG[iv->reg] : FSREG[iv->reg]; }
    std::string slotAddr(const Interval* iv) const { return std::to_string(-(8 + 4 * nsaved + 4 * iv->slot)) + "(s0)"; }
    std::map<std::string, int> objAt;   // memory object -> its distance below s0
    int objBytes = 0;
    void layoutObjects() {
        int o = 8 + 4 * nsaved + 4 * slots;
        for (auto& ob : f.objs) { o += (ob.size + 3) / 4 * 4; objAt[ob.name] = o; }
        objBytes = o - (8 + 4 * nsaved + 4 * slots);
    }
    std::string ld(int width, bool fl) const { return width == 1 ? "lb" : fl ? "flw" : "lw"; }
    std::string st(int width, bool fl) const { return width == 1 ? "sb" : fl ? "fsw" : "sw"; }
    std::string lab(const std::string& l) const { return ".L" + f.name + "_" + l; }

    void loadFloatConst(double v, const std::string& reg) {
        ins("la", "t2, " + pool.get(v));
        ins("flw", reg + ", 0(t2)");
    }
    // put operand o in a register; `scratch` (of o's class) is used when o is not already in one
    std::string src(const Opnd& o, const std::string& scratch) {
        if (o.k == Opnd::IntC) {
            if (o.iv == 0) return "zero";
            ins("li", scratch + ", " + std::to_string((int)o.iv)); return scratch;
        }
        if (o.k == Opnd::FltC) { loadFloatConst(o.fv, scratch); return scratch; }
        if (o.k == Opnd::Str) { ins("la", scratch + ", .str" + std::to_string(o.iv)); return scratch; }
        Cls c = clsOf(o);
        if (o.global) { ins("la", "t2, " + o.name); ins(ld(globalWidth(o.name), c == CF), scratch + ", 0(t2)"); return scratch; }
        auto it = where.find(o.name);
        if (it != where.end() && it->second->reg >= 0) return R(it->second);
        if (it != where.end()) { ins(c == CF ? "flw" : "lw", scratch + ", " + slotAddr(it->second)); spillLoads++; return scratch; }
        if (c == CF) ins("fmv.w.x", scratch + ", zero"); else ins("li", scratch + ", 0");
        return scratch;
    }
    std::string dstReg(const Opnd& d) {
        Cls c = clsOf(d);
        if (!d.global) {
            auto it = where.find(d.name);
            if (it != where.end() && it->second->reg >= 0) return R(it->second);
        }
        return c == CF ? "ft0" : "t0";
    }
    void store(const Opnd& d, const std::string& reg) {
        Cls c = clsOf(d);
        if (d.global) { ins("la", "t2, " + d.name); ins(st(globalWidth(d.name), c == CF), reg + ", 0(t2)"); return; }
        auto it = where.find(d.name);
        if (it != where.end() && it->second->reg < 0) { ins(c == CF ? "fsw" : "sw", reg + ", " + slotAddr(it->second)); spillStores++; }
    }
    void moveTo(const std::string& d, const std::string& s, Cls c) {
        if (d == s) return;
        if (c == CF) ins("fmv.s", d + ", " + s);
        else if (s == "zero") ins("li", d + ", 0");
        else ins("mv", d + ", " + s);
    }
    static bool small(long long v) { return v >= -2048 && v <= 2047; }

    // ---------------- one function ----------------
    void gen() {
        inferTypes();
        allocate();
        std::vector<int> sS(usedS.begin(), usedS.end()), sF(usedF.begin(), usedF.end());
        layoutObjects();
        int frame = 8 + 4 * nsaved + 4 * slots + objBytes;
        frame = (frame + 15) / 16 * 16;
        bigFrame = frame > 2032;
        std::string fs = std::to_string(frame);
        out.push_back(f.name + ":");
        note("prologue: frame of " + fs + " bytes (ra, s0, " + std::to_string(nsaved) + " saved registers, " + std::to_string(slots) + " spill slots" +
             (objBytes ? ", " + std::to_string(objBytes) + " bytes of arrays / structs / addressed variables" : "") + ")");
        if (!bigFrame) {
            ins("addi", "sp, sp, -" + fs);
            ins("sw", "ra, " + std::to_string(frame - 4) + "(sp)");
            ins("sw", "s0, " + std::to_string(frame - 8) + "(sp)");
            ins("addi", "s0, sp, " + fs);
        } else {                                   // too big for a 12-bit immediate
            ins("li", "t0, " + fs);
            ins("sub", "sp, sp, t0");
            ins("add", "t0, sp, t0");
            ins("sw", "ra, -4(t0)");
            ins("sw", "s0, -8(t0)");
            ins("mv", "s0, t0");
        }
        int k = 0;
        for (int r : sS) ins("sw", std::string(SREG[r]) + ", " + std::to_string(-(12 + 4 * k++)) + "(s0)");
        for (int r : sF) ins("fsw", std::string(FSREG[r]) + ", " + std::to_string(-(12 + 4 * k++)) + "(s0)");
        int ni = 0, nf = 0, ns = 0;
        for (size_t i = 0; i < f.params.size(); i++) {
            bool fl = i < f.ptypes.size() && f.ptypes[i] == Ty::Float;
            std::string a;
            if (fl && nf < 8) a = "fa" + std::to_string(nf++);
            else if (!fl && ni < 8) a = "a" + std::to_string(ni++);
            auto it = where.find(f.params[i]);
            if (a.empty()) {                       // passed on the caller's stack, just above our frame
                std::string addr = std::to_string(4 * ns++) + "(s0)";
                if (it == where.end()) continue;
                note("parameter " + f.params[i] + " (passed on the stack)");
                std::string r = it->second->reg >= 0 ? R(it->second) : (fl ? "ft0" : "t0");
                ins(fl ? "flw" : "lw", r + ", " + addr);
                if (it->second->reg < 0) { ins(fl ? "fsw" : "sw", r + ", " + slotAddr(it->second)); spillStores++; }
                continue;
            }
            if (it == where.end()) continue;
            if (it->second->reg >= 0) { note("parameter " + f.params[i]); moveTo(R(it->second), a, fl ? CF : CI); }
            else { note("parameter " + f.params[i] + " (spilled)"); ins(fl ? "fsw" : "sw", a + ", " + slotAddr(it->second)); spillStores++; }
        }
        for (auto& in : f.code) {
            if (in.op == "label") { out.push_back(lab(in.label) + ":"); continue; }
            if (in.op != "param") note(in.s());
            emit(in);
        }
        out.push_back(lab("ret") + ":");
        note("epilogue");
        k = 0;
        for (int r : sS) ins("lw", std::string(SREG[r]) + ", " + std::to_string(-(12 + 4 * k++)) + "(s0)");
        for (int r : sF) ins("flw", std::string(FSREG[r]) + ", " + std::to_string(-(12 + 4 * k++)) + "(s0)");
        if (!bigFrame) {
            ins("lw", "ra, " + std::to_string(frame - 4) + "(sp)");
            ins("lw", "s0, " + std::to_string(frame - 8) + "(sp)");
            ins("addi", "sp, sp, " + fs);
        } else {
            ins("lw", "ra, -4(s0)");
            ins("mv", "t0, s0");
            ins("lw", "s0, -8(t0)");
            ins("mv", "sp, t0");
        }
        ins("ret");
    }

    bool bigFrame = false;
    void emit(const Instr& in) {
        const std::string& op = in.op;
        if (op == "addr") {
            std::string d = dstReg(in.dst);
            if (in.a.global) ins("la", d + ", " + in.a.name);
            else {
                int o = objAt.count(in.a.name) ? objAt[in.a.name] : 0;
                if (small(-o)) ins("addi", d + ", s0, " + std::to_string(-o));
                else { ins("li", "t2, " + std::to_string(-o)); ins("add", d + ", s0, t2"); }
            }
            store(in.dst, d);
            return;
        }
        if (op == "load") {
            std::string a = src(in.a, "t1");
            std::string d = dstReg(in.dst);
            ins(ld(in.width, in.isFloat), d + ", 0(" + a + ")");
            store(in.dst, d);
            return;
        }
        if (op == "store") {
            std::string a = src(in.a, "t1");
            Opnd v = in.b;
            if (in.isFloat && v.k == Opnd::IntC) v = Opnd::fc((double)v.iv);
            if (!in.isFloat && v.k == Opnd::FltC) v = Opnd::ic((long long)v.fv);
            std::string r = src(v, in.isFloat ? "ft1" : "t0");
            ins(st(in.width, in.isFloat), r + ", 0(" + a + ")");
            return;
        }
        if (op == "copy") {
            Cls c = clsOf(in.dst);
            std::string d = dstReg(in.dst);
            if (in.a.isConst()) {
                if (c == CI) ins("li", d + ", " + std::to_string(in.a.k == Opnd::IntC ? (int)in.a.iv : (int)in.a.fv));
                else loadFloatConst(in.a.k == Opnd::FltC ? in.a.fv : (double)in.a.iv, d);
            } else if (in.a.k == Opnd::Str) ins("la", d + ", .str" + std::to_string(in.a.iv));
            else moveTo(d, src(in.a, c == CF ? "ft1" : "t1"), c);
            store(in.dst, d);
        } else if (op == "neg" || op == "not" || op == "bnot" || op == "i2f" || op == "f2i") {
            Cls ca = clsOf(in.a);
            std::string s = src(in.a, ca == CF ? "ft1" : "t1"), d = dstReg(in.dst);
            if (op == "neg") ins(ca == CF ? "fneg.s" : "neg", d + ", " + s);
            else if (op == "bnot") ins("not", d + ", " + s);
            else if (op == "not") {
                if (ca == CF) { ins("fmv.w.x", "ft0, zero"); ins("feq.s", d + ", " + s + ", ft0"); }
                else ins("seqz", d + ", " + s);
            } else if (op == "i2f") ins("fcvt.s.w", d + ", " + s);
            else ins("fcvt.w.s", d + ", " + s + ", rtz");
            store(in.dst, d);
        } else if (op == "goto") ins("j", lab(in.label));
        else if (op == "iffalse") {
            Cls ca = clsOf(in.a);
            std::string s = src(in.a, ca == CF ? "ft1" : "t0");
            if (ca == CF) { ins("fmv.w.x", "ft0, zero"); ins("feq.s", "t0, " + s + ", ft0"); ins("bnez", "t0, " + lab(in.label)); }
            else ins("beqz", s + ", " + lab(in.label));
        } else if (op == "param") pending.push_back(in.a);
        else if (op == "call") {
            // ilp32f: integer args in a0-a7, float args in fa0-fa7 (printf: all in a0-a7),
            // anything beyond that goes on the stack at 0(sp), 4(sp), ...
            bool variadic = in.label == "printf" || in.label == "scanf";
            int ni = 0, nf = 0;
            std::vector<std::pair<Opnd, std::string>> regArgs;
            std::vector<Opnd> stackArgs;
            for (auto& o : pending) {
                Cls c = clsOf(o);
                if (variadic || c == CI) { if (ni < 8) regArgs.push_back({o, "a" + std::to_string(ni++)}); else stackArgs.push_back(o); }
                else { if (nf < 8) regArgs.push_back({o, "fa" + std::to_string(nf++)}); else stackArgs.push_back(o); }
            }
            int bytes = ((int)stackArgs.size() * 4 + 15) / 16 * 16;
            if (bytes) {
                ins("addi", "sp, sp, -" + std::to_string(bytes));
                for (size_t j = 0; j < stackArgs.size(); j++) {
                    const Opnd& o = stackArgs[j];
                    if (clsOf(o) == CF) {
                        std::string s2 = src(o, "ft0");
                        if (variadic) { ins("fmv.x.w", "t0, " + s2); ins("sw", "t0, " + std::to_string(4 * j) + "(sp)"); }
                        else ins("fsw", s2 + ", " + std::to_string(4 * j) + "(sp)");
                    } else ins("sw", src(o, "t0") + ", " + std::to_string(4 * j) + "(sp)");
                }
            }
            for (auto& ra : regArgs) {
                const Opnd& o = ra.first;
                const std::string& a = ra.second;
                if (a[0] == 'f') moveTo(a, src(o, a), CF);
                else if (clsOf(o) == CF) ins("fmv.x.w", a + ", " + src(o, "ft0"));
                else moveTo(a, src(o, a), CI);
            }
            pending.clear();
            ins("call", in.label);
            if (bytes) ins("addi", "sp, sp, " + std::to_string(bytes));
            if (in.hasDef()) {
                Cls c = clsOf(in.dst);
                std::string d = dstReg(in.dst);
                moveTo(d, c == CF ? "fa0" : "a0", c);
                store(in.dst, d);
            }
        } else if (op == "ret") {
            if (!in.a.none()) {
                Cls c = f.ret == Ty::Float ? CF : CI;
                Opnd a = in.a;
                if (a.k == Opnd::IntC && c == CF) a = Opnd::fc((double)a.iv);
                if (a.k == Opnd::FltC && c == CI) a = Opnd::ic((long long)a.fv);
                std::string r = c == CF ? "fa0" : "a0";
                moveTo(r, src(a, r), c);
            }
            ins("j", lab("ret"));
        } else binary(in);
    }

    void binary(const Instr& in) {
        const std::string& op = in.op;
        bool cmp = op == "lt" || op == "gt" || op == "le" || op == "ge" || op == "eq" || op == "ne";
        std::string d = dstReg(in.dst);
        if (in.isFloat) {
            std::string a = src(in.a, "ft0"), b = src(in.b, "ft1");
            if (op == "add") ins("fadd.s", d + ", " + a + ", " + b);
            else if (op == "sub") ins("fsub.s", d + ", " + a + ", " + b);
            else if (op == "mul") ins("fmul.s", d + ", " + a + ", " + b);
            else if (op == "div") ins("fdiv.s", d + ", " + a + ", " + b);
            else if (op == "lt") ins("flt.s", d + ", " + a + ", " + b);
            else if (op == "gt") ins("flt.s", d + ", " + b + ", " + a);
            else if (op == "le") ins("fle.s", d + ", " + a + ", " + b);
            else if (op == "ge") ins("fle.s", d + ", " + b + ", " + a);
            else if (op == "eq") ins("feq.s", d + ", " + a + ", " + b);
            else if (op == "ne") { ins("feq.s", d + ", " + a + ", " + b); ins("xori", d + ", " + d + ", 1"); }
            store(in.dst, d);
            return;
        }
        (void)cmp;
        std::string a = src(in.a, "t0");
        // immediate forms (I-type) when the second operand is a small constant
        if (in.b.k == Opnd::IntC) {
            long long v = in.b.iv;
            if (op == "add" && small(v)) { ins("addi", d + ", " + a + ", " + std::to_string(v)); store(in.dst, d); return; }
            if (op == "sub" && small(-v)) { ins("addi", d + ", " + a + ", " + std::to_string(-v)); store(in.dst, d); return; }
            if (op == "lt" && small(v)) { ins("slti", d + ", " + a + ", " + std::to_string(v)); store(in.dst, d); return; }
            if ((op == "and" || op == "or" || op == "xor") && small(v)) { ins(op + "i", d + ", " + a + ", " + std::to_string(v)); store(in.dst, d); return; }
            if ((op == "shl" || op == "shr") && v >= 0 && v < 32) { ins(op == "shl" ? "slli" : "srai", d + ", " + a + ", " + std::to_string(v)); store(in.dst, d); return; }
        }
        std::string b = src(in.b, "t1");
        if (op == "add") ins("add", d + ", " + a + ", " + b);
        else if (op == "sub") ins("sub", d + ", " + a + ", " + b);
        else if (op == "mul") ins("mul", d + ", " + a + ", " + b);
        else if (op == "div") ins("div", d + ", " + a + ", " + b);
        else if (op == "mod") ins("rem", d + ", " + a + ", " + b);
        else if (op == "and") ins("and", d + ", " + a + ", " + b);
        else if (op == "or") ins("or", d + ", " + a + ", " + b);
        else if (op == "xor") ins("xor", d + ", " + a + ", " + b);
        else if (op == "shl") ins("sll", d + ", " + a + ", " + b);
        else if (op == "shr") ins("sra", d + ", " + a + ", " + b);
        else if (op == "lt") ins("slt", d + ", " + a + ", " + b);
        else if (op == "gt") ins("slt", d + ", " + b + ", " + a);
        else if (op == "le") { ins("slt", d + ", " + b + ", " + a); ins("xori", d + ", " + d + ", 1"); }
        else if (op == "ge") { ins("slt", d + ", " + a + ", " + b); ins("xori", d + ", " + d + ", 1"); }
        else if (op == "eq") { ins("xor", d + ", " + a + ", " + b); ins("seqz", d + ", " + d); }
        else if (op == "ne") { ins("xor", d + ", " + a + ", " + b); ins("snez", d + ", " + d); }
        store(in.dst, d);
    }
};

std::string quote(const std::string& s) { J t(s); return t.str(); }

} // namespace

J generateRiscv(const IRProgram& p, int K, std::string& text, bool graphColouring) {
    Pool pool;
    J fs = J::arr();
    std::vector<std::string> body;
    int totalSpills = 0;
    std::string error;
    for (auto& f : p.funcs) {
        RV g(f, p, K, pool, graphColouring);
        g.gen();
        if (!g.error.empty() && error.empty()) error = g.error;
        J alloc = J::arr();
        for (auto& iv : g.ivs)
            alloc.push(J::obj().set("name", iv.name).set("where", iv.reg >= 0 ? g.R(&iv) : g.slotAddr(&iv))
                           .set("cls", iv.cls == CF ? "float" : "int").set("start", iv.start).set("end", iv.end).set("spilled", iv.reg < 0));
        J lines = J::arr();
        int count = 0;
        for (auto& l : g.out) {
            lines.push(l);
            body.push_back(l);
            size_t q = l.find_first_not_of(' ');
            if (q != std::string::npos && l[q] != '#' && l.back() != ':') count++;
        }
        body.push_back("");
        totalSpills += g.spills;
        J saved = J::arr();
        for (int r : g.usedS) saved.push(SREG[r]);
        for (int r : g.usedF) saved.push(FSREG[r]);
        fs.push(J::obj().set("name", f.name).set("asm", lines).set("alloc", alloc).set("registersUsed", (int)(g.usedS.size() + g.usedF.size()))
                    .set("saved", saved).set("spills", g.spills).set("spillLoads", g.spillLoads).set("spillStores", g.spillStores)
                    .set("instructions", count).set("graph", g.gc).set("movesEliminated", g.movesEliminated));
    }
    std::ostringstream all;
    all << "# RISC-V assembly (RV32IMF, ilp32f calling convention) generated by minic\n";
    all << "# K = " << K << " allocatable registers per class (s1-s" << std::min(K, 11) << ", fs0-fs" << std::min(K, 12) - 1 << ")\n";
    all << "# .globl makes a name visible to the linker; calls to functions of other files\n";
    all << "# (and printf, which is in libc.a) are left for the linker to resolve\n";
    if (!p.globals.empty()) {
        all << "\n    .data\n";
        for (auto& g : p.globals) {
            if (!g.isStatic) all << "    .globl  " << g.name << "\n";
            if (g.align >= 4) all << "    .align  2\n";
            all << g.name << ":" << (g.type.empty() ? "" : "                    # " + g.type) << "\n";
            if (g.items.empty() && g.scalar) { all << (g.size == 1 ? "    .byte 0\n" : g.isFloat ? "    .float 0\n" : "    .word 0\n"); continue; }
            std::vector<InitItem> items = g.items;
            std::sort(items.begin(), items.end(), [](const InitItem& a, const InitItem& b) { return a.off < b.off; });
            int at = 0;
            for (auto& it : items) {
                if (it.off < at) continue;
                if (it.off > at) all << "    .zero " << (it.off - at) << "\n";
                if (it.width == 1) all << "    .byte " << (int)(signed char)it.iv << "\n";
                else if (it.kind == 'f') { char b[64]; snprintf(b, sizeof b, "%.9g", it.fv); all << "    .float " << b << "\n"; }
                else if (it.kind == 's') all << "    .word " << it.sym << "\n";
                else all << "    .word " << (int)it.iv << "\n";
                at = it.off + it.width;
            }
            if (g.size > at) all << "    .zero " << (g.size - at) << "\n";
        }
    }
    if (!p.strings.empty() || !pool.items.empty()) {
        all << "\n    .section .rodata\n";
        for (size_t i = 0; i < p.strings.size(); i++) all << ".str" << i << ":\n    .string " << quote(p.strings[i]) << "\n";
        for (auto& c : pool.items) { char b[64]; snprintf(b, sizeof b, "%.9g", c.second); all << c.first << ":\n    .float " << b << "\n"; }
    }
    all << "\n    .text\n";
    for (auto& f : p.funcs) all << "    .globl  " << f.name << "\n";
    all << "\n";
    for (auto& l : body) all << l << "\n";
    text = all.str();
    J o = J::obj();
    o.set("K", K).set("allocator", graphColouring ? "graph colouring (Chaitin-Briggs)" : "linear scan").set("functions", fs).set("text", text).set("spills", totalSpills).set("error", error);
    return o;
}
