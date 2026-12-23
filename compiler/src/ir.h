// ============================================================================
// ir.h - Three-address code (quadruples) + declarations of the back-end phases
// ----------------------------------------------------------------------------
// Values that live in REGISTERS are IR variables and temporaries (x, t1 ...).
// Values that live in MEMORY (arrays, structs, variables whose address is
// taken, and every global) are reached with three memory instructions:
//     t1 = &a            addr   dst, Mem(a)        address of a memory object
//     t2 = *t1           load   dst, a             (width 1 = char, 4 = int/float/pointer)
//     *t1 = t2           store  a, b               (b is stored at address a)
// ============================================================================
#pragma once
#include <map>
#include <set>
#include <string>
#include <vector>
#include "ast.h"
#include "json.h"
#include "objfile.h"
#include "symtab.h"

struct Opnd {
    enum K { None, Var, Temp, IntC, FltC, Str, Mem } k = None;
    std::string name;      // Var / Temp / Mem (memory object)
    long long iv = 0;      // IntC, or string-table index for Str
    double fv = 0;
    bool global = false;
    static Opnd var(const std::string& n, bool g = false) { Opnd o; o.k = Var; o.name = n; o.global = g; return o; }
    static Opnd tmp(const std::string& n) { Opnd o; o.k = Temp; o.name = n; return o; }
    static Opnd ic(long long v) { Opnd o; o.k = IntC; o.iv = (long long)(int32_t)v; return o; }
    static Opnd fc(double v) { Opnd o; o.k = FltC; o.fv = v; return o; }
    static Opnd str(long long i) { Opnd o; o.k = Str; o.iv = i; return o; }
    static Opnd mem(const std::string& n, bool g) { Opnd o; o.k = Mem; o.name = n; o.global = g; return o; }
    bool none() const { return k == None; }
    bool isConst() const { return k == IntC || k == FltC; }
    bool isVarLike() const { return k == Var || k == Temp; }
    std::string key() const { return (global ? "@" : "") + name; }
    std::string s() const;
    bool operator==(const Opnd& o) const {
        if (k != o.k) return false;
        if (k == IntC || k == Str) return iv == o.iv;
        if (k == FltC) return fv == o.fv;
        if (k == Var || k == Temp || k == Mem) return name == o.name && global == o.global;
        return true;
    }
};

// op: copy add sub mul div mod lt gt le ge eq ne and or xor shl shr neg not bnot i2f f2i
//     addr load store  label goto iffalse param call ret
struct Instr {
    std::string op;
    Opnd dst, a, b;
    std::string label;             // label / goto / iffalse target, or callee for call
    int nargs = 0;                 // call
    bool isFloat = false;
    int width = 4;                 // load / store: 1 (char) or 4
    int line = 0;
    bool hasDef() const { return !dst.none(); }
    std::vector<const Opnd*> uses() const {
        std::vector<const Opnd*> u;
        if (a.isVarLike()) u.push_back(&a);
        if (b.isVarLike()) u.push_back(&b);
        return u;
    }
    bool sideEffect() const { return op == "call" || op == "param" || op == "ret" || op == "label" || op == "goto" || op == "iffalse" || op == "store"; }
    std::string s() const;
};

struct IRFunc {
    std::string name;
    Ty ret = Ty::Void;
    std::vector<std::string> params;   // irNames in order
    std::vector<Ty> ptypes;            // parameter classes (for the calling convention)
    struct Obj { std::string name; int size = 4, align = 4; };
    std::vector<Obj> objs;             // memory objects in the stack frame (arrays, structs, address-taken variables)
    std::vector<Instr> code;
    int temps = 0, labels = 0;
};

// one item of initialised data
struct InitItem {
    int off = 0, width = 4;
    char kind = 'i';                   // 'i' int constant, 'f' float constant, 's' address of a symbol (+symOff),
                                       // 'S' address of a string literal (text in sym), 'e' run-time expression (locals),
                                       // 'm' copy a whole struct from expr (locals)
    long long iv = 0;
    double fv = 0;
    std::string sym;
    long long symOff = 0;
    bool isFloat = false;
    Node* expr = nullptr;
    int size = 0;                      // 'm'
};

struct GlobalVar {
    std::string name;
    int size = 4, align = 4;
    bool scalar = true;                // accessed as an IR variable @name (int / float / char / pointer)
    bool isFloat = false;
    bool isStatic = false;             // static: not visible to other files (.globl omitted)
    std::vector<InitItem> items;
    std::string type;                  // C type, for the listing
};

struct IRProgram {
    std::vector<GlobalVar> globals;
    std::vector<std::string> strings;
    std::vector<IRFunc> funcs;
    std::map<std::string, Ty> protos;                     // return classes of every declared function (also external ones)
    IRFunc* find(const std::string& n) { for (auto& f : funcs) if (f.name == n) return &f; return nullptr; }
    const GlobalVar* global(const std::string& n) const { for (auto& g : globals) if (g.name == n) return &g; return nullptr; }
};

// ---- produced by semantic analysis for the IR generator ------------------------
struct GlobalDef { std::string irName; CType ct; Node* var = nullptr; bool isStatic = false; };
extern thread_local std::vector<GlobalDef> g_globalDefs;                     // globals and static locals to allocate
extern thread_local std::map<const Node*, std::vector<InitItem>> g_inits;    // flattened initialisers (Var node -> items)

// ---- phase entry points -------------------------------------------------------
struct SemResult { ScopedTable table; int resolved = 0, checks = 0, casts = 0, records = 0; J recordsJson = J::arr(); };
void semanticAnalyze(Node* root, SemResult& r);

IRProgram generateIR(Node* root);
J irToJson(const IRProgram& p);

J cfgToJson(const IRProgram& p);                       // basic blocks, edges, liveness
J optimize(IRProgram& p);                               // runs passes, returns pass log
J generateRiscv(const IRProgram& p, int K, std::string& asmText, bool graphColouring = true);   // RISC-V assembly + allocation

struct RunResult { std::string out; int exitCode = 0; long long steps = 0; std::string error; double ms = 0; };
RunResult runProgram(const IRProgram& p, long long stepLimit, long long timeMs = 5000, const std::string& input = "");

// the library functions every program can call (declared by semantic analysis, implemented in libc.a and in the VM)
struct Builtin { const char* name; const char* ret; std::vector<const char*> params; bool variadic; const char* header; };
const std::vector<Builtin>& builtins();
