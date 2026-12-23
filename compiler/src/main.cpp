// ============================================================================
// main.cpp - the command-line driver
// ----------------------------------------------------------------------------
//   minic [options] file.c
//   front end   --mode rd        hand-written lexer + recursive-descent parser (default)
//               --mode yacc      Lex/Flex scanner + Yacc/Bison LALR(1) parser
//   minic [options] a.c b.c ...      several files: each is compiled and assembled
//                                    on its own, then linked into one program
//   STAGE 1  compilation   --lexer --parser --derive --semantic --symbols --ir
//                          --cfg --opt --regalloc --codegen (= --asm)
//   STAGE 2  assemble/link --object  (x.o: machine code, symbols, relocations)
//            and load      --link    (symbol resolution, relocations, link map)
//                          --load    (segments placed in memory)
//   STAGE 3  execution     --machine (decoded words in memory)  --run
//            --all         everything (the default)
//   separate steps, like gcc:
//               -S x.c           write x.s (assembly)
//               -c x.c y.c       write x.o y.o (ELF object files)
//               x.o y.o -o prog  link them with crt0.o and libc.a into prog (ELF executable)
//               --exec prog      load prog and run it
//               --json           everything as JSON (used by the web front end)
//               --grammar        print the BNF grammar of the chosen front end
//   back end    -K n  registers   --alloc gc|ls   -O0
//   limits      --steps n  --time ms  --stack KB
//   input       --input "5 7\n"  or  --input-file data.txt   (what scanf / getchar read;
//               without them, x.in next to x.c is used if it exists)
//   batch       --batch <files or folders> --jobs 1,2,4      (thread pool)
//   KPIs        --kpi <examples folder>                       (benchmark report)
//   no file     interactive menu
// "Implement everything, display only what I choose": every phase up to the
// one requested runs; only the requested output is printed.
// Exit codes: 0 ok, 1 compile errors, 2 usage error.
// ============================================================================
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <queue>
#include <sstream>
#include <vector>
#include "compile.h"
#include "objfile.h"
#include "hand_front.h"
#include "threads.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <dirent.h>
#include <sys/stat.h>
#endif

using Clock = std::chrono::steady_clock;
static double msSince(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

static bool readFile(const std::string& path, std::string& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::stringstream ss; ss << f.rdbuf(); out = ss.str();
    return true;
}

static std::vector<std::string> listC(const std::string& path) {
    std::vector<std::string> v;
#ifdef _WIN32
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA((path + "\\*.c").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do v.push_back(path + "\\" + fd.cFileName); while (FindNextFileA(h, &fd));
        FindClose(h);
    } else v.push_back(path);
#else
    struct stat st;
    if (stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) {
        if (DIR* d = opendir(path.c_str())) {
            while (dirent* e = readdir(d)) {
                std::string n = e->d_name;
                if (n.size() > 2 && n.substr(n.size() - 2) == ".c") v.push_back(path + "/" + n);
            }
            closedir(d);
        }
    } else v.push_back(path);
#endif
    std::sort(v.begin(), v.end());
    return v;
}

// =====================================================================  text output
static const char* RULE = "------------------------------------------------------------------";
static void title(const std::string& t) { printf("\n%s\n  %s\n%s\n", RULE, t.c_str(), RULE); }

static void printAst(const J& n, const std::string& prefix, bool last, bool root) {
    std::string label = n.get("k").sv();
    std::string t = n.get("t").sv();
    if (!t.empty()) label += " '" + t + "'";
    if (!n.get("ty").isNull()) label += " : " + n.get("ty").sv();
    printf("%s%s%s\n", prefix.c_str(), root ? "" : (last ? "`-- " : "|-- "), label.c_str());
    const auto& kids = n.get("c").items();
    for (size_t i = 0; i < kids.size(); i++)
        printAst(kids[i], root ? "" : prefix + (last ? "    " : "|   "), i + 1 == kids.size(), false);
}

static void printDiagnostics(const J& out) {
    const auto& ds = out.get("diagnostics").items();
    int e = 0, w = 0;
    for (auto& d : ds) {
        if (d.get("severity").sv() == "error") e++;
        if (d.get("severity").sv() == "warning") w++;
        std::string file = out.get("files").size() > 1 ? d.get("file").sv() : "";
        printf("%s%s\n", file.empty() ? "" : (file + ": ").c_str(), diagLine(d).c_str());
    }
    printf("Errors: %d   Warnings: %d\n", e, w);
}

static void printTokens(const J& out) {
    title("LEXER OUTPUT  (" + std::string(out.get("mode").sv() == "yacc" ? "Flex scanner" : "hand-written DFA") + ")");
    printf("%-6s %-5s %-16s %s\n", "Line", "Col", "Token Type", "Value");
    for (auto& t : out.get("tokens").items())
        printf("%-6d %-5d %-16s %s\n", (int)t.get("line").num(), (int)t.get("col").num(), t.get("name").sv().c_str(), t.get("lex").sv().c_str());
    printf("Total tokens: %d\n", (int)out.get("tokens").size());
    J a = out.get("lexStore").get("array"), k = out.get("lexStore").get("keywords");
    std::string hist;
    for (auto& h : a.get("history").items()) hist += (hist.empty() ? "" : " -> ") + std::to_string((long long)h.num());
    printf("DynamicArray<Token>: size %d, capacity %s, %d resizes, %d element copies (%.2f per push, amortised O(1))\n",
           (int)a.get("size").num(), hist.c_str(), (int)a.get("resizes").num(), (int)a.get("copies").num(), a.get("copiesPerPush").num());
    printf("Reserved-word hash table: %d lookups, %d keywords found, %.2f probes per lookup\n",
           (int)k.get("lookups").num(), (int)k.get("hits").num(), k.get("avgProbes").num());
}

static void printSymbols(const J& out) {
    title("SYMBOL TABLE  (stack of hash tables: djb2, 31 buckets, chaining)");
    printf("%-12s %-10s %-10s %-14s %-6s %-5s %-5s %s\n", "Name", "Kind", "Type", "Scope", "Level", "Line", "Uses", "Bucket");
    for (auto& s : out.get("symbols").get("list").items()) {
        if (s.get("builtin").boolean()) continue;
        printf("%-12s %-10s %-10s %-14s %-6d %-5d %-5d %d\n", s.get("name").sv().c_str(), s.get("kind").sv().c_str(), s.get("type").sv().c_str(),
               s.get("scope").sv().c_str(), (int)s.get("level").num(), (int)s.get("line").num(), (int)s.get("uses").num(), (int)s.get("bucket").num());
    }
    J sy = out.get("symbols");
    printf("Lookups: %d   probes per lookup: %.2f   type checks: %d   implicit casts: %d\n",
           (int)sy.get("lookups").num(), sy.get("avgProbes").num(), (int)sy.get("checks").num(), (int)sy.get("casts").num());
}

static void printIR(const J& ir, const std::string& heading) {
    title(heading);
    for (auto& f : ir.get("functions").items()) {
        printf("function %s()\n", f.get("name").sv().c_str());
        int i = 0;
        for (auto& c : f.get("code").items()) {
            if (c.get("op").sv() == "label") printf("  %s\n", c.get("text").sv().c_str());
            else printf("  %3d   %s\n", ++i, c.get("text").sv().c_str());
        }
    }
    printf("IR instructions: %d\n", (int)ir.get("count").num());
}

static void printRun(const J& out) {
    J r = out.get("run");
    title("RISC-V SIMULATOR");
    printf("%s", r.get("output").sv().c_str());
    if (!r.get("error").sv().empty()) printf("\n[RUNTIME ERROR] %s\n", r.get("error").sv().c_str());
    else printf("\nexit code: %d\n", (int)r.get("exit").num());
    J m = r.get("memory"), l = r.get("limits");
    printf("instructions retired: %lld   cycles: %lld   CPI: %.2f\n", (long long)r.get("steps").num(), (long long)r.get("cycles").num(), r.get("cpi").num());
    printf("memory: code %lld B, data %lld B, peak stack %lld B (limit %lld KB)\n", (long long)m.get("codeBytes").num(),
           (long long)m.get("dataBytes").num(), (long long)m.get("stackPeakBytes").num(), (long long)m.get("stackLimitKB").num());
    printf("limits: %lld instructions, %lld ms, %lld KB stack%s\n", (long long)l.get("instructions").num(), (long long)l.get("timeMs").num(),
           (long long)l.get("stackKB").num(), r.get("limitHit").sv().empty() ? "" : ("   -> stopped by the " + r.get("limitHit").sv() + " limit").c_str());
    printf("check against the three-address code: %s\n", r.get("outputMatches").boolean() ? "same output and exit code" : "DIFFERENT");
}

static bool wants(const std::vector<std::string>& show, const char* p) {
    return std::find(show.begin(), show.end(), p) != show.end() || std::find(show.begin(), show.end(), "all") != show.end();
}

// ---- STAGE 1: the compiler phases of one C file ----
static void printModule(const J& out, const std::vector<std::string>& show) {
    auto want = [&](const char* p) { return wants(show, p); };
    if (want("lexer")) printTokens(out);
    if (want("parser") && !out.get("ast").isNull()) {
        title("SYNTAX TREE (AST)  - " + out.get("parse").get("kind").sv());
        printAst(out.get("ast"), "", true, true);
        printf("AST nodes: %d   height: %d\n", (int)out.get("astStats").get("nodes").num(), (int)out.get("astStats").get("depth").num());
    }
    if (want("derive") && !out.get("derivations").isNull()) {
        bool lm = out.get("mode").sv() != "yacc";
        title(std::string(lm ? "LEFTMOST derivation (what recursive descent builds)" : "RIGHTMOST derivation (an LR parser builds it in reverse)"));
        for (auto& d : out.get("derivations").items()) {
            printf("statement on line %d:\n", (int)d.get("line").num());
            for (auto& l : d.get(lm ? "leftmost" : "rightmost").items()) printf("  %s\n", l.sv().c_str());
        }
    }
    if (want("semantic") && !out.get("symbols").isNull()) {
        title("ANNOTATED AST");
        printAst(out.get("ast"), "", true, true);
    }
    if ((want("semantic") || want("symbols")) && !out.get("symbols").isNull()) printSymbols(out);
    if (want("ir") && !out.get("ir").isNull()) printIR(out.get("ir"), "THREE-ADDRESS CODE");
    if (want("cfg") && !out.get("cfg").isNull()) {
        title("CONTROL-FLOW GRAPH + LIVENESS");
        for (auto& f : out.get("cfg").items()) {
            printf("function %s: %d blocks, %d edges, liveness converged in %d iterations\n", f.get("name").sv().c_str(),
                   (int)f.get("blocks").size(), (int)f.get("edges").num(), (int)f.get("iterations").num());
            for (auto& b : f.get("blocks").items()) {
                std::string succ, in, outs;
                for (auto& s : b.get("succ").items()) succ += " B" + std::to_string((int)s.num());
                for (auto& s : b.get("in").items()) in += " " + s.sv();
                for (auto& s : b.get("out").items()) outs += " " + s.sv();
                printf("  B%d  ->%s   live in {%s }  live out {%s }\n", (int)b.get("id").num(), succ.c_str(), in.c_str(), outs.c_str());
            }
        }
    }
    if (want("opt") && !out.get("opt").isNull()) {
        title("OPTIMISATION");
        for (auto& p : out.get("opt").get("passes").items())
            printf("[round %d] %-24s %-10s %d change(s)\n", (int)p.get("round").num(), p.get("pass").sv().c_str(), p.get("function").sv().c_str(), (int)p.get("changes").num());
        printIR(out.get("irOpt"), "OPTIMISED THREE-ADDRESS CODE");
    }
    if (want("regalloc") && !out.get("asm").isNull()) {
        title("REGISTER ALLOCATION  - " + out.get("asm").get("allocator").sv() + ", K = " + std::to_string((int)out.get("K").num()));
        for (auto& f : out.get("asm").get("functions").items()) {
            printf("function %s:\n", f.get("name").sv().c_str());
            J g = f.get("graph");
            if (!g.get("edges").isNull()) {
                std::string order;
                for (auto& o : g.get("order").items()) order += " " + o.sv();
                printf("  interference edges: %d   simplify order:%s\n", (int)g.get("edges").size(), order.c_str());
            }
            for (auto& a : f.get("alloc").items())
                printf("  %-8s -> %-10s %s\n", a.get("name").sv().c_str(), a.get("where").sv().c_str(), a.get("spilled").boolean() ? "(spilled)" : "");
            printf("  registers used: %d   spills: %d   moves eliminated: %d\n", (int)f.get("registersUsed").num(), (int)f.get("spills").num(), (int)f.get("movesEliminated").num());
        }
    }
    if (want("codegen") && !out.get("asm").isNull()) { title("RISC-V ASSEMBLY (RV32IMF)"); printf("%s", out.get("asm").get("text").sv().c_str()); }
}

static std::string hx(double v) { char b[16]; snprintf(b, sizeof b, "0x%08llx", (unsigned long long)v); return b; }

// ---- STAGE 2: assembler, linker, loader ----
static void printObject(const J& o) {
    title("ASSEMBLER  " + o.get("source").sv() + " -> " + o.get("name").sv() + "  (ELF relocatable, " + std::to_string((long long)o.get("elfBytes").num()) + " bytes)");
    if (!o.get("error").sv().empty()) { printf("%s\n", o.get("error").sv().c_str()); return; }
    J sz = o.get("sizes");
    printf("sections: .text %lld B   .rodata %lld B   .data %lld B\n\n", (long long)sz.get(".text").num(), (long long)sz.get(".rodata").num(), (long long)sz.get(".data").num());
    printf("Disassembly of section .text (offsets inside this file):\n");
    for (auto& e : o.get("text").items()) {
        printf("  %04llx:  %s   %-30s", (unsigned long long)e.get("off").num(), e.get("h").sv().c_str(), e.get("t").sv().c_str());
        if (!e.get("rel").sv().empty()) printf("  <- %s", e.get("rel").sv().c_str());
        printf("\n");
    }
    printf("\nSymbol table (.symtab):\n  %-4s %-8s %-6s %-7s %-8s %s\n", "Num", "Value", "Size", "Bind", "Section", "Name");
    for (auto& y : o.get("symbols").items())
        printf("  %-4lld %08llx %-6lld %-7s %-8s %s\n", (long long)y.get("i").num(), (unsigned long long)y.get("value").num(), (long long)y.get("size").num(),
               y.get("bind").sv().c_str(), y.get("sec").sv().c_str(), y.get("name").sv().c_str());
    printf("\nRelocation table (.rela.text): %d entries\n", (int)o.get("relocs").size());
    for (auto& r : o.get("relocs").items())
        printf("  offset %04llx  %-22s %s%s\n", (unsigned long long)r.get("off").num(), r.get("type").sv().c_str(), r.get("sym").sv().c_str(),
               r.get("external").boolean() ? "   (undefined here: another file must define it)" : "");
}

static void printLink(const J& l) {
    title("LINKER  -> a.out");
    for (auto& in : l.get("inputs").items())
        printf("  input  %-22s %s%s\n", in.get("name").sv().c_str(), in.get("kind").sv().c_str(), in.get("reason").sv().empty() ? "" : ("  (" + in.get("reason").sv() + ")").c_str());
    for (auto& m : l.get("archive").get("members").items())
        if (!m.get("taken").boolean()) printf("  skip   libc.a(%s)  %s\n", m.get("name").sv().c_str(), m.get("reason").sv().c_str());
    for (auto& e : l.get("errors").items()) printf("  ERROR  %s\n", e.get("msg").sv().c_str());
    if (!l.get("ok").boolean()) return;
    printf("\nRelocations applied:\n");
    for (auto& r : l.get("relocs").items())
        printf("  %s %-20s %-10s %s -> %s   %s\n", hx(r.get("P").num()).c_str(), r.get("type").sv().c_str(), r.get("sym").sv().c_str(),
               r.get("before").sv().c_str(), r.get("after").sv().c_str(), r.get("formula").sv().c_str());
    printf("\n%s", l.get("map").sv().c_str());
}

static void printLoad(const J& d) {
    title("LOADER  a.out -> memory");
    for (auto& s : d.get("steps").items()) printf("  %s %s\n", s.get("ok").boolean() ? "ok " : "ERR", s.get("msg").sv().c_str());
    printf("\n  %-6s %-12s %-10s %s\n", "Seg", "Address", "Size", "Perm");
    for (auto& s : d.get("segments").items())
        printf("  %-6s %s  %-10lld %s\n", s.get("name").sv().c_str(), hx(s.get("vaddr").num()).c_str(), (long long)s.get("size").num(), s.get("perm").sv().c_str());
}

static void printProgram(const J& out, const std::vector<std::string>& show) {
    auto want = [&](const char* p) { return wants(show, p); };
    if (want("object")) {
        for (auto& o : out.get("objects").items()) printObject(o);
    }
    if (want("link") && !out.get("link").isNull()) printLink(out.get("link"));
    if (want("load") && !out.get("load").isNull()) printLoad(out.get("load"));
    if (want("machine") && !out.get("riscv").isNull()) {
        title("MACHINE CODE IN MEMORY  (fetched and decoded by the CPU)");
        printf("%-12s %-10s %-4s %-34s %s\n", "Address", "Word", "Fmt", "Instruction", "From");
        for (auto& m : out.get("riscv").get("program").items()) {
            if (!m.get("lab").sv().empty()) printf("%s:\n", m.get("lab").sv().c_str());
            printf("%s  %s   %s    %-34s %s\n", hx(m.get("a").num()).c_str(), m.get("h").sv().c_str(), m.get("f").sv().c_str(), m.get("t").sv().c_str(), m.get("obj").sv().c_str());
        }
    }
    if (want("run") && !out.get("run").isNull()) printRun(out);
    title("DIAGNOSTICS");
    printDiagnostics(out);
    std::string st = out.get("stoppedAt").sv();
    printf("%s\n", st.empty() ? "BUILD SUCCESSFUL" : ("Stopped after the " + st + " stage.").c_str());
}

static void printPhases(const J& out, const std::vector<std::string>& show) {
    printModule(out, show);
    printProgram(out, show);
}

static void printGrammar(const std::string& mode, const std::string& exe) {
    if (mode == "yacc") {
        printf("The Yacc grammar is in src/parser.y; Bison's full report with every LALR(1) state is build/parser.output.\n");
        (void)exe;
        return;
    }
    J g = grammarJson(rdGrammar(), false);
    printf("%s\n\n", g.get("name").sv().c_str());
    std::string last;
    for (auto& r : g.get("rules").items()) {
        std::string lhs = r.get("lhs").sv(), rhs;
        for (auto& s : r.get("rhs").items()) rhs += " " + s.sv();
        if (rhs.empty()) rhs = " ε";
        printf("%3d  %-11s %s%s\n", (int)r.get("n").num(), lhs == last ? "" : lhs.c_str(), lhs == last ? "  |" : "->", rhs.c_str());
        last = lhs;
    }
}

// =====================================================================  batch: thread pool
// A fixed set of worker threads takes file indices from a shared queue. The
// queue is protected by a mutex; a condition variable wakes idle workers.
// Each compilation has its own (thread_local) state, so files are compiled
// independently; only the Lex/Yacc front end is serialised (see compile.cpp).
static J runBatch(const std::vector<std::string>& files, int jobs, const Options& opt) {
    std::vector<std::string> sources(files.size());
    for (size_t i = 0; i < files.size(); i++) readFile(files[i], sources[i]);
    std::vector<J> results(files.size());
    std::queue<size_t> work;
    cs::mutex m;
    cs::condition_variable cv;
    bool closed = false;
    auto t0 = Clock::now();
    auto worker = [&]() {
        while (true) {
            size_t i;
            {
                cs::unique_lock<cs::mutex> lock(m);
                cv.wait(lock, [&] { return !work.empty() || closed; });
                if (work.empty()) return;
                i = work.front(); work.pop();
            }
            auto t = Clock::now();
            J r = compileSource(sources[i], opt);
            int errors = 0;
            for (auto& d : r.get("diagnostics").items()) if (d.get("severity").sv() == "error") errors++;
            results[i] = J::obj().set("file", files[i]).set("ok", r.get("stoppedAt").sv().empty() && r.get("run").get("error").sv().empty())
                             .set("stoppedAt", r.get("stoppedAt")).set("errors", errors).set("ms", msSince(t))
                             .set("output", r.get("run").get("output")).set("ast", std::to_string(std::hash<std::string>()(r.get("ast").str())));
        }
    };
    std::vector<cs::thread> pool;
    for (int j = 0; j < jobs; j++) pool.emplace_back(worker);
    {
        cs::lock_guard<cs::mutex> lock(m);
        for (size_t i = 0; i < files.size(); i++) work.push(i);
        closed = true;
    }
    cv.notify_all();
    for (auto& t : pool) t.join();
    double wall = msSince(t0);
    J arr = J::arr();
    int ok = 0;
    for (auto& r : results) { arr.push(r); if (r.get("ok").boolean()) ok++; }
    return J::obj().set("jobs", jobs).set("files", (int)files.size()).set("ok", ok).set("wallMs", wall)
                   .set("throughput", wall > 0 ? 1000.0 * (double)files.size() / wall : 0.0).set("results", arr);
}

// =====================================================================  KPI benchmark
static std::string generateProgram(int functions) {
    std::ostringstream s;
    for (int i = 0; i < functions; i++) {
        s << "int f" << i << "(int n) {\n"
          << "    int s = 0;\n    int i;\n"
          << "    for (i = 0; i < n; i++) {\n"
          << "        if (i % 3 == 0) s = s + i * " << (i % 7 + 1) << ";\n"
          << "        else s = s - 1;\n"
          << "    }\n"
          << "    return s + " << i << ";\n}\n";
    }
    s << "int main() {\n    int total = 0;\n";
    for (int i = 0; i < functions; i++) s << "    total = total + f" << i << "(" << (i % 5 + 3) << ");\n";
    s << "    printf(\"%d\\n\", total);\n    return 0;\n}\n";
    return s.str();
}
static int countLines(const std::string& s) { return (int)std::count(s.begin(), s.end(), '\n'); }
static double frontEndMs(const J& r) { J t = r.get("timing"); return t.get("lex").num() + t.get("parse").num() + t.get("semantic").num(); }

static J kpiReport(const std::string& dir, Options base) {
    J rows = J::arr();
    auto row = [&](const std::string& id, const std::string& what, const std::string& target, const std::string& measured, bool pass) {
        rows.push(J::obj().set("id", id).set("what", what).set("target", target).set("measured", measured).set("pass", pass));
    };
    char buf[256];
    Options fe = base; fe.run = false; fe.trace = false;
    // ---- NFR-01: front end grows linearly ----
    std::string smallProgram = generateProgram(10), largeProgram = generateProgram(100);
    auto median = [&](const std::string& src, Options o) {
        std::vector<double> v;
        for (int i = 0; i < 5; i++) v.push_back(frontEndMs(compileSource(src, o)));
        std::sort(v.begin(), v.end());
        return v[2];
    };
    for (const char* mode : {"rd", "yacc"}) {
        Options o = fe; o.mode = mode;
        double a = median(smallProgram, o), b = median(largeProgram, o);
        double ratio = a > 0 ? b / a : 0;
        snprintf(buf, sizeof buf, "%d lines: %.2f ms, %d lines: %.2f ms, ratio %.1fx", countLines(smallProgram), a, countLines(largeProgram), b, ratio);
        row("NFR-01", std::string("Front end scales linearly (") + (std::string(mode) == "rd" ? "hand-written" : "Lex/Yacc") + ")", "10x input <= 12x time", buf, ratio <= 12.0);
    }
    // ---- NFR-02: a 1,000-line program through all stages ----
    {
        std::string big = generateProgram(110);
        Options o = base; o.run = false; o.trace = false;
        double sum = 0;
        for (int i = 0; i < 3; i++) { auto t = Clock::now(); compileSource(big, o); sum += msSince(t); }
        snprintf(buf, sizeof buf, "%d lines: %.1f ms (average of 3)", countLines(big), sum / 3);
        row("NFR-02", "1,000-line program compiles through all stages", "<= 1000 ms", buf, sum / 3 <= 1000);
    }
    // ---- NFR-03: optimisation preserves behaviour and gives a gain ----
    std::vector<std::string> valid, broken;
    for (auto& f : listC(dir)) {
        std::string name = f.substr(f.find_last_of("/\\") + 1);
        int num = atoi(name.c_str());
        bool isBroken = (num >= 10 && num <= 15) || name.find("_errors") != std::string::npos;   // the error examples
        (isBroken ? broken : valid).push_back(f);
    }
    {
        long long before = 0, after = 0; int same = 0, total = 0, rvSame = 0;
        for (auto& f : valid) {
            std::string src; readFile(f, src);
            J r = compileSource(src, base);
            if (r.get("run").isNull()) continue;
            total++;
            before += (long long)r.get("kpi").get("irBefore").num();
            after += (long long)r.get("kpi").get("irAfter").num();
            if (r.get("run").get("optimiserPreserved").boolean()) same++;
            if (r.get("run").get("outputMatches").boolean()) rvSame++;
        }
        double red = before ? 100.0 * (double)(before - after) / (double)before : 0;
        snprintf(buf, sizeof buf, "%d/%d identical; IR %lld -> %lld (%.1f%% fewer)", same, total, before, after, red);
        row("NFR-03", "Optimisation preserves behaviour and gives a gain", "100% identical, >= 20% fewer IR instructions", buf, same == total && red >= 20);
        snprintf(buf, sizeof buf, "%d/%d programs: RISC-V output = TAC output", rvSame, total);
        row("FR-09", "RISC-V code behaves like the program", "100% identical", buf, rvSame == total);
    }
    // ---- NFR-04: controlled execution stops runaway programs ----
    {
        struct Case { const char* name; const char* src; long long steps, timeMs, stackKB; const char* expect; };
        Case cases[] = {
            {"infinite loop (time limit)", "int main() { int i = 0; while (1) { i = i + 1; } return i; }", 1000000000000LL, 300, 1024, "time"},
            {"infinite loop (instruction limit)", "int main() { int i = 0; while (1) { i = i + 1; } return i; }", 200000, 5000, 1024, "instructions"},
            {"runaway recursion (memory limit)", "int r(int n) { return r(n + 1) + 1; } int main() { return r(0); }", 100000000, 5000, 64, "memory"},
        };
        int stopped = 0;
        std::string detail;
        for (auto& c : cases) {
            Options o = base; o.steps = c.steps; o.timeMs = c.timeMs; o.stackKB = c.stackKB;
            J r = compileSource(c.src, o);
            double ms = r.get("run").get("ms").num();
            bool ok = r.get("run").get("limitHit").sv() == c.expect;
            if (ok) stopped++;
            snprintf(buf, sizeof buf, "%s%s: stopped by %s limit in %.0f ms", detail.empty() ? "" : "; ", c.name, r.get("run").get("limitHit").sv().c_str(), ms);
            detail += buf;
        }
        row("NFR-04", "Runaway programs are stopped safely", "100% stopped, by the right limit", detail, stopped == 3);
    }
    // ---- NFR-05: parallel batch compilation ----
    {
        std::vector<std::string> files;
        while (files.size() < 48) for (auto& f : valid) if (files.size() < 48) files.push_back(f);
        unsigned hw = cs::hardwareThreads();
        J one = runBatch(files, 1, base), four = runBatch(files, 4, base);
        double sp = four.get("wallMs").num() > 0 ? one.get("wallMs").num() / four.get("wallMs").num() : 0;
        bool sameResults = true;
        for (size_t i = 0; i < files.size(); i++)
            if (one.get("results").items()[i].get("output").sv() != four.get("results").items()[i].get("output").sv()) sameResults = false;
        bool enoughCores = hw >= 4;
        snprintf(buf, sizeof buf, "%d programs: 1 worker %.0f ms, 4 workers %.0f ms, speed-up %.2fx; this machine has %u hardware threads%s%s",
                 (int)files.size(), one.get("wallMs").num(), four.get("wallMs").num(), sp, hw,
                 enoughCores ? "" : " (so at most ~" , enoughCores ? "" : (std::to_string(hw) + "x is possible here)").c_str());
        std::string m = buf;
        m += sameResults ? "; identical results" : "; RESULTS DIFFER";
        bool pass = sameResults && (sp >= 2.5 || (!enoughCores && sp >= 0.7 * hw));
        row("NFR-05", "Parallel batch compilation scales", ">= 2.5x with 4 workers on a machine with >= 4 cores", m, pass);
    }
    // ---- NFR-06: diagnostics are located and uniform ----
    {
        int total = 0, good = 0;
        for (const char* mode : {"rd", "yacc"})
            for (auto& f : broken) {
                std::string src; readFile(f, src);
                Options o = base; o.mode = mode;
                J r = compileSource(src, o);
                for (auto& d : r.get("diagnostics").items()) {
                    if (d.get("severity").sv() == "note") continue;
                    total++;
                    bool programLevel = d.get("phase").sv() == "runtime" || d.get("msg").sv().find("never defined") != std::string::npos
                                        || d.get("msg").sv().find("no 'main'") != std::string::npos;
                    if (!d.get("phase").sv().empty() && !d.get("severity").sv().empty() && (d.get("line").num() > 0 || programLevel)) good++;
                }
            }
        snprintf(buf, sizeof buf, "%d/%d diagnostics carry phase, severity and line", good, total);
        row("NFR-06", "Diagnostics are clear and located", "100%", buf, good == total);
    }
    // ---- both front ends build the same tree ----
    {
        int same = 0;
        for (auto& f : valid) {
            std::string src; readFile(f, src);
            Options a = fe, b = fe; a.mode = "rd"; b.mode = "yacc";
            if (compileSource(src, a).get("ast").str() == compileSource(src, b).get("ast").str()) same++;
        }
        snprintf(buf, sizeof buf, "%d/%d programs give identical ASTs", same, (int)valid.size());
        row("NFR-08", "Hand-written and Lex/Yacc front ends agree", "100% identical ASTs", buf, same == (int)valid.size());
    }
    // ---- separate compilation, linking and loading ----
    {
        Options o = fe; o.run = true;
        int pass = 0;
        std::string detail;
        // 1. two files: main.c calls add() and reads the global 'base' of lib.c
        std::vector<uint8_t> exe;
        J a = buildProgram({{"main.c", "int add(int a, int b);\nint main() { printf(\"%d\\n\", add(3, 4)); return add(1, 1); }\n"},
                            {"lib.c", "int base = 100;\nint add(int a, int b) { return a + b + base - 100; }\n"}}, o, &exe);
        bool ok1 = a.get("link").get("ok").boolean() && a.get("run").get("output").sv() == "7\n" && (int)a.get("run").get("exit").num() == 2
                   && exe.size() > 4 && exe[0] == 0x7f && exe[1] == 'E' && exe[2] == 'L' && exe[3] == 'F' && a.get("load").get("ok").boolean();
        pass += ok1;
        detail += std::string("2-file program ") + (ok1 ? "linked, loaded, ran correctly" : "FAILED");
        // 2. undefined reference
        J b = buildProgram({{"main.c", "int missing(int x);\nint main() { return missing(1); }\n"}}, o);
        bool ok2 = b.get("stoppedAt").sv() == "linker" && b.str().find("undefined reference to `missing`") != std::string::npos;
        pass += ok2;
        detail += std::string("; undefined reference ") + (ok2 ? "reported" : "NOT reported");
        // 3. multiple definition
        J c = buildProgram({{"main.c", "int g = 1;\nint main() { return g; }\n"}, {"b.c", "int g = 2;\n"}}, o);
        bool ok3 = c.get("stoppedAt").sv() == "linker" && c.str().find("multiple definition of `g`") != std::string::npos;
        pass += ok3;
        detail += std::string("; multiple definition ") + (ok3 ? "reported" : "NOT reported");
        row("FR-15", "Separate compilation: object files link, load and run; link errors are caught", "3/3 cases", detail, pass == 3);
    }
    // ---- FR-16: the test programs give exactly the output gcc gives (tests/*.expected) ----
    std::string tdir = dir + "/../tests";
    std::vector<std::string> tests;
    for (auto& f : listC(tdir)) { std::string e; if (readFile(f.substr(0, f.size() - 2) + ".expected", e)) tests.push_back(f); }
    if (!tests.empty()) {
        int ok = 0, total = 0, astSame = 0;
        std::string failed;
        for (auto& f : tests) {
            std::string src, expect, input;
            readFile(f, src);
            readFile(f.substr(0, f.size() - 2) + ".expected", expect);
            readFile(f.substr(0, f.size() - 2) + ".in", input);
            for (const char* mode : {"rd", "yacc"}) {
                Options o = base; o.mode = mode; o.input = input; o.trace = false;
                J r = compileSource(src, o);
                total++;
                bool good = r.get("run").get("error").sv().empty() && r.get("run").get("output").sv() == expect && r.get("run").get("outputMatches").boolean();
                if (good) ok++; else failed += " " + f.substr(f.find_last_of("/\\") + 1) + "(" + mode + ")";
            }
            Options a = fe, b = fe; a.mode = "rd"; b.mode = "yacc";
            if (compileSource(src, a).get("ast").str() == compileSource(src, b).get("ast").str()) astSame++;
        }
        snprintf(buf, sizeof buf, "%d/%d runs (%d programs x 2 front ends) print exactly what gcc's program prints; ASTs identical for %d/%d", ok, total, (int)tests.size(), astSame, (int)tests.size());
        row("FR-16", "Real C programs (arrays, pointers, structs, strings, malloc, switch, scanf ...) behave as with gcc", "100% identical output", buf + (failed.empty() ? std::string("") : "; failed:" + failed), ok == total && astSame == (int)tests.size());
    }
    // ---- FR-17: malformed input never crashes the compiler ----
    {
        std::vector<std::string> pool;
        for (auto& f : tests) { std::string s; readFile(f, s); pool.push_back(s); }
        for (auto& f : valid) { std::string s; readFile(f, s); pool.push_back(s); }
        uint32_t seed = 2026;
        auto rnd = [&](uint32_t n) { seed = seed * 1103515245u + 12345u; return (seed >> 8) % (n ? n : 1); };
        const char* noise[] = {"{", "}", "(", ")", "[", "]", ";", ",", "+", "*", "&", "->", "'", "\"", "#", "@", "int ", "struct ", "if", "0x", "/*"};
        int crashes = 0, reported = 0, n = 120;
        for (int i = 0; i < n && !pool.empty(); i++) {
            std::string m = pool[rnd((uint32_t)pool.size())];
            for (int k = (int)rnd(5) + 1; k > 0 && !m.empty(); k--) {
                size_t at = rnd((uint32_t)m.size());
                switch (rnd(3)) { case 0: m.erase(at, 1); break; case 1: m.insert(at, noise[rnd(21)]); break; default: m.resize(at); }
            }
            Options o = base; o.mode = i % 2 ? "yacc" : "rd"; o.steps = 100000; o.trace = false;
            try {
                J r = compileSource(m, o);
                for (auto& d : r.get("diagnostics").items()) if (d.get("severity").sv() == "error") { reported++; break; }
            } catch (...) { crashes++; }
        }
        snprintf(buf, sizeof buf, "%d mutated programs: %d crashes, %d had their errors listed, the rest compiled", n, crashes, reported);
        row("FR-17", "Malformed programs never crash the compiler: every error is listed", "0 crashes", buf, crashes == 0);
    }
    return J::obj().set("rows", rows).set("hardwareThreads", (int)cs::hardwareThreads());
}

// =====================================================================  interactive menu
static void menu(Options opt) {
    std::string code;
    while (true) {
        printf("\n==== C COMPILER (%s front end) ====\n", opt.mode == "yacc" ? "Lex/Yacc" : "hand-written");
        printf(" 1 Write C code   2 Load a file   3 Show code\n 4 Lexer   5 Parser (+ derivation)   6 Semantic   7 Symbol table\n"
               " 8 IR + optimiser   9 RISC-V + run   10 All phases   11 Switch front end   0 Exit\nChoice: ");
        std::string line;
        if (!std::getline(std::cin, line)) return;
        int c = atoi(line.c_str());
        if (c == 0) return;
        if (c == 1) {
            printf("Type the program, then a line with only END:\n");
            code.clear();
            while (std::getline(std::cin, line) && line != "END") code += line + "\n";
            continue;
        }
        if (c == 2) {
            printf("File: ");
            std::getline(std::cin, line);
            if (!readFile(line, code)) printf("Cannot open file '%s'\n", line.c_str());
            continue;
        }
        if (c == 11) { opt.mode = opt.mode == "yacc" ? "rd" : "yacc"; continue; }
        if (code.empty()) { printf("Please enter C code first.\n"); continue; }
        if (c == 3) { printf("%s\n", code.c_str()); continue; }
        if (c < 4 || c > 10) { printf("Invalid choice.\n"); continue; }
        Options o = opt; o.derivation = true;
        J out = compileSource(code, o);
        static const std::vector<std::vector<std::string>> views = {
            {"lexer"}, {"parser", "derive"}, {"semantic"}, {"symbols"}, {"ir", "opt"}, {"regalloc", "codegen", "run"}, {"all"}};
        printPhases(out, views[c - 4]);
    }
}

// =====================================================================  main
int main(int argc, char** argv) {
    Options opt;
    std::vector<std::string> show, inputs;
    std::string jobsList = "1,2,4", kpiDir;
    bool json = false, batch = false, grammar = false, compileOnly = false, asmOnly = false, inputGiven = false;
    std::string outFile, execFile;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        auto next = [&]() -> std::string { if (i + 1 >= argc) { fprintf(stderr, "Missing value after '%s'\n", a.c_str()); exit(2); } return argv[++i]; };
        if (a == "--mode") { opt.mode = next(); if (opt.mode != "rd" && opt.mode != "yacc") { fprintf(stderr, "--mode must be rd or yacc\n"); return 2; } }
        else if (a == "-K") opt.K = std::max(2, std::min(11, atoi(next().c_str())));
        else if (a == "--alloc") opt.graphColouring = next() != "ls";
        else if (a == "-O0") opt.optimise = false;
        else if (a == "--steps") opt.steps = atoll(next().c_str());
        else if (a == "--time") opt.timeMs = atoll(next().c_str());
        else if (a == "--stack") opt.stackKB = atoll(next().c_str());
        else if (a == "--json") json = true;
        else if (a == "--input") { opt.input = next(); for (size_t k = 0; k + 1 < opt.input.size(); k++) if (opt.input[k] == '\\' && opt.input[k + 1] == 'n') opt.input.replace(k, 2, "\n"); inputGiven = true; }
        else if (a == "--input-file") { std::ifstream in(next(), std::ios::binary); std::stringstream b; b << in.rdbuf(); opt.input = b.str(); inputGiven = true; }
        else if (a == "-c") compileOnly = true;
        else if (a == "-S") asmOnly = true;
        else if (a == "-o") outFile = next();
        else if (a == "--exec") execFile = next();
        else if (a == "--grammar") grammar = true;
        else if (a == "--batch") batch = true;
        else if (a == "--jobs") jobsList = next();
        else if (a == "--kpi") kpiDir = next();
        else if (a == "--derive") { show.push_back("derive"); opt.derivation = true; }
        else if (a.rfind("--", 0) == 0) {
            static const std::vector<std::string> phases = {"lexer", "parser", "semantic", "symbols", "ir", "cfg", "opt", "regalloc", "codegen",
                                                            "object", "link", "load", "machine", "run", "all"};
            std::string p = a.substr(2);
            if (p == "asm") p = "codegen";
            if (p == "assemble") p = "object";
            if (std::find(phases.begin(), phases.end(), p) == phases.end()) {
                fprintf(stderr, "Unknown option '%s'. Use --lexer, --parser, --derive, --semantic, --symbols, --ir, --cfg, --opt, --regalloc, --codegen, --object, --link, --load, --machine, --run or --all.\n", a.c_str());
                return 2;
            }
            show.push_back(p);
            if (p == "all") opt.derivation = true;
        } else inputs.push_back(a);
    }
    if (grammar) {
        if (json) printf("%s\n", grammarJson(rdGrammar(), true).str().c_str());
        else printGrammar(opt.mode, argv[0]);
        return 0;
    }
    if (!kpiDir.empty()) {
        J k = kpiReport(kpiDir, opt);
        if (json) { printf("%s\n", k.str().c_str()); return 0; }
        title("KPI REPORT");
        for (auto& r : k.get("rows").items())
            printf("%-7s %-4s %s\n        target: %s\n        measured: %s\n", r.get("id").sv().c_str(), r.get("pass").boolean() ? "PASS" : "FAIL",
                   r.get("what").sv().c_str(), r.get("target").sv().c_str(), r.get("measured").sv().c_str());
        return 0;
    }
    if (batch) {
        std::vector<std::string> files;
        for (auto& in : inputs) for (auto& f : listC(in)) files.push_back(f);
        if (files.empty()) { fprintf(stderr, "No .c files given to --batch\n"); return 2; }
        J all = J::arr();
        std::stringstream ss(jobsList);
        std::string tok;
        double base = 0;
        while (std::getline(ss, tok, ',')) {
            int jobs = std::max(1, atoi(tok.c_str()));
            J r = runBatch(files, jobs, opt);
            if (base == 0) base = r.get("wallMs").num();
            r.set("speedup", r.get("wallMs").num() > 0 ? base / r.get("wallMs").num() : 0.0);
            all.push(r);
            if (!json) printf("%d worker(s): %d files in %.1f ms  (%.1f files/s, speed-up %.2fx)  %d compiled and ran cleanly\n", jobs, (int)files.size(),
                              r.get("wallMs").num(), r.get("throughput").num(), r.get("speedup").num(), (int)r.get("ok").num());
        }
        if (json) printf("%s\n", J::obj().set("runs", all).set("hardwareThreads", (int)cs::hardwareThreads()).str().c_str());
        return 0;
    }
    // ---------------- run an executable that was linked earlier ----------------
    if (!execFile.empty()) {
        std::string bytes;
        if (!readFile(execFile, bytes)) { fprintf(stderr, "Cannot open file '%s'\n", execFile.c_str()); return 2; }
        std::vector<uint8_t> elf(bytes.begin(), bytes.end());
        SimLimits lim; lim.steps = opt.steps; lim.timeMs = opt.timeMs; lim.stackKB = opt.stackKB;
        Process proc;
        J load = loadExecutable(elf, lim, proc);
        if (!proc.ok) { fprintf(stderr, "%s\n", load.get("error").sv().c_str()); return 1; }
        J run = executeProcess(proc, lim);
        if (json) { J::obj().set("load", load).set("riscv", run).write(std::cout); std::cout << "\n"; return 0; }
        if (wants(show, "load")) printLoad(load);
        printf("%s", run.get("output").sv().c_str());
        if (!run.get("error").sv().empty()) { fprintf(stderr, "\n[RUNTIME ERROR] %s\n", run.get("error").sv().c_str()); return 1; }
        fprintf(stderr, "[exit code %d, %lld instructions, %lld cycles]\n", (int)run.get("exit").num(), (long long)run.get("steps").num(), (long long)run.get("cycles").num());
        return (int)run.get("exit").num() & 255;
    }
    if (inputs.empty() && !json) { menu(opt); return 0; }
    auto ends = [](const std::string& f, const char* e) { size_t n = strlen(e); return f.size() >= n && f.compare(f.size() - n, n, e) == 0; };
    auto base = [](std::string f) { size_t sl = f.find_last_of("/\\"); if (sl != std::string::npos) f = f.substr(sl + 1); size_t d = f.rfind('.'); return d == std::string::npos ? f : f.substr(0, d); };
    auto writeBytes = [](const std::string& path, const std::vector<uint8_t>& b) {
        std::ofstream f(path, std::ios::binary);
        f.write((const char*)b.data(), (std::streamsize)b.size());
        return (bool)f;
    };

    std::vector<SourceFile> sources;
    std::vector<std::string> objectPaths;
    if (inputs.empty()) { std::stringstream ss; ss << std::cin.rdbuf(); sources.push_back({"main.c", ss.str()}); }
    for (auto& in : inputs) {
        if (ends(in, ".o")) { objectPaths.push_back(in); continue; }
        std::string src;
        if (!readFile(in, src)) { fprintf(stderr, "Cannot open file '%s'\n", in.c_str()); return 2; }
        std::string name = in;
        size_t sl = name.find_last_of("/\\");
        if (sl != std::string::npos) name = name.substr(sl + 1);
        sources.push_back({name, src});
        if (!inputGiven && ends(in, ".c")) {            // x.in next to x.c: the program's standard input
            std::string data;
            if (readFile(in.substr(0, in.size() - 2) + ".in", data)) opt.input = data;
        }
    }

    // ---------------- link object files:  minic a.o b.o -o prog ----------------
    if (!objectPaths.empty()) {
        std::vector<ObjectFile> objs;
        for (auto& sf : sources) {                      // .c files given together with .o files are compiled first
            std::vector<std::vector<uint8_t>> ob;
            Options o = opt; o.run = false;
            J r = buildProgram({sf}, o, nullptr, &ob);
            if (ob.empty()) { printDiagnostics(r); return 1; }
            ObjectFile of; std::string err; readElfObject(ob[0], of, err); of.name = base(sf.name) + ".o"; of.source = sf.name;
            objs.push_back(of);
        }
        for (auto& p : objectPaths) {
            std::string bytes;
            if (!readFile(p, bytes)) { fprintf(stderr, "Cannot open file '%s'\n", p.c_str()); return 2; }
            ObjectFile of; std::string err;
            if (!readElfObject(std::vector<uint8_t>(bytes.begin(), bytes.end()), of, err)) { fprintf(stderr, "%s: %s\n", p.c_str(), err.c_str()); return 1; }
            of.name = base(p) + ".o"; of.source = p;
            objs.push_back(of);
        }
        Executable exe;
        J l = linkWithRuntime(objs, exe);
        if (json) { l.write(std::cout); std::cout << "\n"; }
        else printLink(l);
        if (!exe.ok) return 1;
        std::string outPath = outFile.empty() ? "a.out" : outFile;
        if (!writeBytes(outPath, exe.elf)) { fprintf(stderr, "Cannot write '%s'\n", outPath.c_str()); return 2; }
        if (!json) printf("\nwrote %s (%d bytes). Run it with:  minic --exec %s\n", outPath.c_str(), (int)exe.elf.size(), outPath.c_str());
        return 0;
    }

    // ---------------- compile (and assemble) only:  minic -S / -c x.c ----------------
    if (compileOnly || asmOnly) {
        int rc = 0;
        for (auto& sf : sources) {
            std::vector<std::vector<uint8_t>> ob;
            Options o = opt; o.run = false;
            J r = buildProgram({sf}, o, nullptr, &ob);
            const J& m = r.get("modules").size() ? r.get("modules").items()[0] : r;
            if (!m.get("stoppedAt").sv().empty()) { printDiagnostics(r); rc = 1; continue; }
            const std::string asmText = m.get("asm").get("text").sv();
            std::string path = base(sf.name) + (asmOnly ? ".s" : ".o");
            if (!outFile.empty() && sources.size() == 1) path = outFile;
            bool ok = asmOnly ? writeBytes(path, std::vector<uint8_t>(asmText.begin(), asmText.end()))
                              : (!ob.empty() && writeBytes(path, ob[0]));
            if (!ok) { fprintf(stderr, "Cannot write '%s'\n", path.c_str()); rc = 2; continue; }
            if (!asmOnly && wants(show, "object")) printObject(r.get("objects").items()[0]);
            printf("%s -> %s\n", sf.name.c_str(), path.c_str());
        }
        return rc;
    }

    // ---------------- the whole tool chain ----------------
    std::vector<uint8_t> exeBytes;
    if (sources.size() == 1 && outFile.empty()) {
        J out = compileSource(sources[0].source, opt);
        if (json) { out.write(std::cout); std::cout << "\n"; return 0; }
        if (show.empty()) show.push_back("all");
        printPhases(out, show);
        return out.get("stoppedAt").sv().empty() ? 0 : 1;
    }
    J out = buildProgram(sources, opt, &exeBytes);
    if (json) { out.write(std::cout); std::cout << "\n"; return 0; }
    if (show.empty()) show.push_back("all");
    const auto& mods = out.get("modules").items();
    for (size_t i = 0; i < mods.size(); i++) {
        printf("\n================================  %s  ================================\n", sources[i].name.c_str());
        printModule(mods[i], show);
    }
    printProgram(out, show);
    if (!outFile.empty() && !exeBytes.empty()) {
        if (writeBytes(outFile, exeBytes)) printf("wrote %s (%d bytes)\n", outFile.c_str(), (int)exeBytes.size());
    }
    return out.get("stoppedAt").sv().empty() ? 0 : 1;
}
