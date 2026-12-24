// ============================================================================
// semantic.cpp - FRONT END, PHASE 3: SEMANTIC ANALYSIS
// ----------------------------------------------------------------------------
// One depth-first walk over the AST:
//   * scopes and name resolution (stack of djb2 hash tables, symtab.h);
//     struct / union / enum tags have their own scoped table, as in C
//   * the C TYPE SYSTEM (CType): int, char, float (double = float), void,
//     pointers, arrays, structs / unions (layout: offsets, size, alignment),
//     enums, typedefs; arrays DECAY to pointers in expressions
//   * type checking with the usual arithmetic conversions; implicit
//     conversions made explicit as inserted Cast nodes; pointer arithmetic
//     scaled by the element size; lvalue checks for = ++ -- &
//   * function calls (declared? argument count / types, printf/scanf format
//     strings checked against the arguments), returns, main's signature
//   * context rules: break / continue / case / default placement, duplicate
//     case values, goto labels, constant array sizes and global initialisers
//   * warnings: unused variables, narrowing, division by zero, missing return,
//     constant array index out of bounds, pointer/integer mix-ups
// Errors are collected (not fatal); a failed expression gets Ty::Error so one
// mistake produces exactly one message (no cascades).
// It also hands the IR generator: memory flags of every variable, flattened
// initialisers (g_inits) and the list of global objects (g_globalDefs).
// ============================================================================
#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <set>
#include "front.h"
#include "ir.h"

thread_local std::vector<GlobalDef> g_globalDefs;
thread_local std::map<const Node*, std::vector<InitItem>> g_inits;

// ---------------------------------------------------------------- C types
int ctAlign(const CType& t) {
    for (int l : t.layers) if (l < 0) return 4; else continue;
    if (t.base == Ty::Char) return 1;
    if (t.base == Ty::Struct) return t.rec ? t.rec->align : 4;
    return 4;
}
int ctSize(const CType& t) {
    long long n = 1;
    for (int l : t.layers) {
        if (l < 0) return (int)(n * 4);
        n *= l;
    }
    long long b = t.base == Ty::Char ? 1 : t.base == Ty::Struct ? (t.rec ? t.rec->size : 0) : t.base == Ty::Void ? 1 : 4;
    long long s = n * b;
    return s > 0x7fffffff ? 0x7fffffff : (int)s;
}
std::string ctStr(const CType& t) {
    std::string s;
    switch (t.base) {
        case Ty::Struct: s = t.rec ? (t.rec->isUnion ? "union " : "struct ") + t.rec->name : "struct ?"; break;
        case Ty::Unknown: s = "?"; break;
        default: s = tyName(t.base);
    }
    std::string suf;
    for (int i = (int)t.layers.size() - 1; i >= 0; i--) {
        int l = t.layers[i];
        if (l >= 0) suf = "[" + std::to_string(l) + "]" + suf;
        else if (suf.empty()) s += "*";
        else { s += "(*)" + suf; suf.clear(); }
    }
    return s + suf;
}

const std::vector<Builtin>& builtins() {
    static const std::vector<Builtin> b = {
        {"printf", "int", {"char*"}, true, "stdio.h"}, {"scanf", "int", {"char*"}, true, "stdio.h"},
        {"putchar", "int", {"int"}, false, "stdio.h"}, {"getchar", "int", {}, false, "stdio.h"}, {"puts", "int", {"char*"}, false, "stdio.h"},
        {"strlen", "int", {"char*"}, false, "string.h"}, {"strcpy", "char*", {"char*", "char*"}, false, "string.h"},
        {"strcat", "char*", {"char*", "char*"}, false, "string.h"}, {"strcmp", "int", {"char*", "char*"}, false, "string.h"},
        {"memset", "void*", {"void*", "int", "int"}, false, "string.h"},
        {"abs", "int", {"int"}, false, "stdlib.h"}, {"exit", "void", {"int"}, false, "stdlib.h"},
        {"rand", "int", {}, false, "stdlib.h"}, {"srand", "void", {"int"}, false, "stdlib.h"},
        {"malloc", "void*", {"int"}, false, "stdlib.h"}, {"calloc", "void*", {"int", "int"}, false, "stdlib.h"}, {"free", "void", {"void*"}, false, "stdlib.h"},
        {"sqrt", "float", {"float"}, false, "math.h"}, {"pow", "float", {"float", "float"}, false, "math.h"}, {"fabs", "float", {"float"}, false, "math.h"},
        {"floor", "float", {"float"}, false, "math.h"}, {"ceil", "float", {"float"}, false, "math.h"}, {"sin", "float", {"float"}, false, "math.h"},
        {"cos", "float", {"float"}, false, "math.h"}, {"exp", "float", {"float"}, false, "math.h"}, {"log", "float", {"float"}, false, "math.h"},
        {"toupper", "int", {"int"}, false, "ctype.h"}, {"tolower", "int", {"int"}, false, "ctype.h"}, {"isdigit", "int", {"int"}, false, "ctype.h"},
        {"isalpha", "int", {"int"}, false, "ctype.h"}, {"isalnum", "int", {"int"}, false, "ctype.h"}, {"isspace", "int", {"int"}, false, "ctype.h"},
        {"isupper", "int", {"int"}, false, "ctype.h"}, {"islower", "int", {"int"}, false, "ctype.h"}};
    return b;
}

namespace {

CType parseSimple(const std::string& s) {
    CType c;
    std::string b = s;
    while (!b.empty() && b.back() == '*') { c.layers.push_back(-1); b.pop_back(); }
    c.base = b == "float" ? Ty::Float : b == "char" ? Ty::Char : b == "void" ? Ty::Void : Ty::Int;
    return c;
}
CType INT() { return CType::of(Ty::Int); }
CType FLT() { return CType::of(Ty::Float); }
CType ERR() { return CType::of(Ty::Error); }
bool isErr(const CType& t) { return t.base == Ty::Error; }

struct CVal { bool ok = false, isF = false; long long i = 0; double f = 0; double num() const { return isF ? f : (double)i; } };

struct Sem {
    ScopedTable& T;
    SemResult& R;
    Symbol* curFn = nullptr;
    CType curRet;
    int loopDepth = 0, switchDepth = 0, blockCounter = 0, staticCounter = 0;
    bool fnBody = false;
    std::set<std::string> reported;
    std::map<std::string, int> nameCount;
    std::vector<std::map<std::string, Record*>> tags{1};
    std::vector<std::pair<Node*, Symbol*>> refs;      // every node that names a variable: flags are set at the end
    struct SwitchCtx { std::map<long long, int> cases; int defaultLine = 0; };
    std::vector<SwitchCtx> switches;
    std::map<std::string, int> labelsDefined;
    std::vector<std::pair<std::string, Node*>> gotos;
    std::set<std::string> warnedOnce;

    Sem(SemResult& r) : T(r.table), R(r) {}

    void err(Node* n, const std::string& m) { g_diags.push_back({"semantic", "error", n ? n->line : 0, n ? n->col : 0, m}); }
    void warn(Node* n, const std::string& m) { g_diags.push_back({"semantic", "warning", n ? n->line : 0, n ? n->col : 0, m}); }
    void warnAt(int line, int col, const std::string& m) { g_diags.push_back({"semantic", "warning", line, col, m}); }
    void note(int line, int col, const std::string& m) { g_diags.push_back({"semantic", "note", line, col, m}); }
    void once(Node* n, const std::string& key, const std::string& m) { if (warnedOnce.insert(key).second) warn(n, m); }

    std::string uniqueName(const std::string& n) {
        int c = nameCount[n]++;
        Symbol* g = curFn ? T.lookupGlobal(n) : nullptr;
        int idx = c + ((g && g->kind == "variable") ? 1 : 0);   // a local must not reuse a global's IR name
        return idx == 0 ? n : n + "_" + std::to_string(idx);
    }
    std::string q(const CType& t) { return "'" + ctStr(t) + "'"; }

    // ================================================================ types from declarations
    Record* findTag(const std::string& name) {
        for (int i = (int)tags.size() - 1; i >= 0; i--) { auto it = tags[i].find(name); if (it != tags[i].end()) return it->second; }
        return nullptr;
    }
    void defineRecord(Record* r, Node* members) {
        int off = 0, align = 1, size = 0;
        std::set<std::string> seen;
        for (Node* d : members->kids) {
            Node* tn = d->kids.back();
            CType base = baseType(tn);
            for (size_t i = 0; i + 1 < d->kids.size(); i++) {
                Node* v = d->kids[i];
                CType ft = declType(base, v, false, nullptr);
                if (isErr(ft)) continue;
                if (ft.isVoid()) { err(v, "member '" + v->text + "' declared void"); continue; }
                if (ft.base == Ty::Struct && !ft.isAddr() && ft.rec == r) { err(v, "member '" + v->text + "' has the type of the struct being defined (use a pointer: struct " + r->name + " *" + v->text + ")"); continue; }
                if (ft.base == Ty::Struct && !ft.layers.empty() && ft.layers.back() >= 0 && ft.rec && !ft.rec->complete) { err(v, "member '" + v->text + "' has incomplete type"); continue; }
                if (ft.isStruct() && ft.rec && !ft.rec->complete) { err(v, "member '" + v->text + "' has incomplete type " + q(ft)); continue; }
                if (!seen.insert(v->text).second) { err(v, "duplicate member '" + v->text + "'"); continue; }
                int a = ctAlign(ft), sz = ctSize(ft);
                Field f; f.name = v->text; f.type = ft; f.line = v->line;
                if (r->isUnion) { f.offset = 0; size = std::max(size, sz); }
                else { off = (off + a - 1) / a * a; f.offset = off; off += sz; size = off; }
                align = std::max(align, a);
                v->ct = ft; v->type = ft.cls(); v->ival = f.offset;
                v->note = "member at offset " + std::to_string(f.offset) + ", " + std::to_string(sz) + " bytes";
                r->fields.push_back(f);
            }
        }
        r->align = align;
        r->size = (size + align - 1) / align * align;
        if (r->size == 0) { r->size = 0; warnAt(members->line, members->col, "struct '" + r->name + "' has no members"); }
        r->complete = true;
        R.records++;
        J fs = J::arr();
        for (auto& f : r->fields) fs.push(J::obj().set("name", f.name).set("type", ctStr(f.type)).set("offset", f.offset).set("size", ctSize(f.type)));
        R.recordsJson.push(J::obj().set("name", (r->isUnion ? "union " : "struct ") + r->name).set("size", r->size).set("align", r->align)
                              .set("line", r->line).set("fields", fs));
    }
    // the base type named by a Type node (defines structs / enums written in it)
    CType baseType(Node* tn) {
        const std::string& s = tn->text;
        if (s == "int" || s == "unsigned int") {
            if (s == "unsigned int") once(tn, "unsigned", "'unsigned' is treated as signed 32-bit 'int' by this compiler (values above 2147483647 wrap)");
            if (tn->attr.find("long long") != std::string::npos) once(tn, "longlong", "'long long' is 32-bit here (RV32): values are limited to the 'int' range");
            return INT();
        }
        if (s == "char" || s == "unsigned char") return CType::of(Ty::Char);
        if (s == "float") return FLT();
        if (s == "double") { once(tn, "double", "'double' is computed in single precision ('float', 32-bit) by this compiler"); return FLT(); }
        if (s == "void") return CType::of(Ty::Void);
        if (s.rfind("struct", 0) == 0 || s.rfind("union", 0) == 0) {
            bool isUnion = s[0] == 'u';
            std::string tag = s.find(' ') == std::string::npos ? "" : s.substr(s.find(' ') + 1);
            Node* body = tn->kids.empty() ? nullptr : tn->kids[0];
            Record* r = nullptr;
            if (!tag.empty()) {
                if (body) { auto it = tags.back().find(tag); r = it != tags.back().end() ? it->second : nullptr; }
                else r = findTag(tag);
                if (r && r->isUnion != isUnion) { err(tn, "'" + tag + "' defined as the wrong kind of tag"); return ERR(); }
                if (r && body && r->complete) { err(tn, "redefinition of '" + s + "' (previous definition at line " + std::to_string(r->line) + ")"); return ERR(); }
            }
            if (!r) {
                r = g_arena.record();
                r->name = tag.empty() ? "<anonymous>" : tag; r->isUnion = isUnion; r->line = tn->line;
                if (!tag.empty()) tags.back()[tag] = r;
            }
            if (body) { r->line = tn->line; defineRecord(r, body); }
            CType c; c.base = Ty::Struct; c.rec = r;
            tn->note = r->complete ? (isUnion ? "union of " : "struct of ") + std::to_string(r->size) + " bytes" : "incomplete type";
            return c;
        }
        if (s.rfind("enum", 0) == 0) {
            if (!tn->kids.empty()) {
                long long next = 0;
                for (Node* e : tn->kids[0]->kids) {
                    if (!e->kids.empty()) {
                        val(e->kids[0]);
                        CVal v = constEval(e->kids[0]);
                        if (!v.ok || v.isF) err(e, "enumerator value for '" + e->text + "' is not an integer constant");
                        else next = v.i;
                    }
                    Symbol p; p.name = e->text; p.kind = "enum constant"; p.ct = INT(); p.type = Ty::Int; p.cval = next;
                    p.line = e->line; p.col = e->col; p.defined = true; p.irName = e->text;
                    Symbol* sy = T.declare(p);
                    if (!sy) err(e, "redeclaration of '" + e->text + "'");
                    e->ival = next; e->note = "= " + std::to_string(next);
                    next++;
                }
            }
            return INT();
        }
        Symbol* td = T.lookup(s);                       // a typedef name
        if (td && td->kind == "typedef") { td->uses++; return td->ct; }
        err(tn, "unknown type name '" + s + "'");
        return ERR();
    }
    // the full type of one declarator: pointers, then array dimensions (outermost first)
    CType declType(CType base, Node* v, bool isParam, Node* init) {
        if (isErr(base)) return base;
        CType t = base;
        for (int i = 0; i < v->ptr; i++) t.layers.insert(t.layers.begin(), -1);
        std::vector<int> dims;
        bool first = true;
        for (Node* k : v->kids) {
            if (k->kind != "Dim") continue;
            int n = -2;                                  // -2: unsized
            if (!k->kids.empty()) {
                val(k->kids[0]);
                CVal c = constEval(k->kids[0]);
                if (!c.ok || c.isF) { err(k, "the size of array '" + v->text + "' must be an integer constant (variable-length arrays are not supported)"); return ERR(); }
                if (c.i <= 0) { err(k, "the size of array '" + v->text + "' must be positive (got " + std::to_string(c.i) + ")"); return ERR(); }
                if (c.i > 16 * 1024 * 1024) { err(k, "array '" + v->text + "' is too large"); return ERR(); }
                n = (int)c.i;
            } else if (!first || (!isParam && !init)) {
                err(k, first ? "array size missing in '" + v->text + "' (give a size or an initialiser)" : "only the first dimension of '" + v->text + "' may be left empty");
                return ERR();
            }
            dims.push_back(n);
            first = false;
        }
        if (!dims.empty() && t.isVoid()) { err(v, "declaration of '" + v->text + "' as array of voids"); return ERR(); }
        if (!dims.empty() && dims[0] == -2 && init && !isParam) {           // size from the initialiser
            Node* e = init->kids[0];
            if (e->kind == "InitList") dims[0] = std::max<int>(1, (int)e->kids.size());
            else if (e->kind == "StrLit") dims[0] = (int)e->text.size() + 1;
            else { err(init, "array '" + v->text + "' needs '{ ... }' or a string to initialise it"); return ERR(); }
        }
        if (isParam && !dims.empty()) dims[0] = -1;     // int a[] / int a[10] as a parameter is a pointer
        for (int i = (int)dims.size() - 1; i >= 0; i--) t.layers.insert(t.layers.begin(), dims[i] == -2 ? 0 : dims[i]);
        if (t.isArray() && ctSize(t) > 64 * 1024 * 1024) { err(v, "array '" + v->text + "' is too large"); return ERR(); }
        return t;
    }

    // ================================================================ constants
    CVal constEval(Node* n) {
        CVal r;
        if (!n) return r;
        const std::string& k = n->kind;
        if (k == "IntLit") { r.ok = true; r.i = (int32_t)std::stoll(n->text); return r; }
        if (k == "CharLit") { r.ok = true; r.i = n->text.empty() ? 0 : (signed char)n->text[0]; return r; }
        if (k == "FloatLit") { r.ok = true; r.isF = true; r.f = (float)std::stod(n->text); return r; }
        if (k == "SizeofType" || k == "SizeofExpr") { r.ok = n->ival > 0; r.i = n->ival; return r; }
        if (k == "Cast" || k == "CastExpr") {
            CVal v = constEval(n->kids.back());
            if (!v.ok) return v;
            const CType& t = n->ct;
            if (t.isFloat()) { r.ok = true; r.isF = true; r.f = (float)v.num(); }
            else if (t.isIntegral() || t.isPtr()) { r.ok = true; r.i = v.isF ? (long long)v.f : v.i; if (t.isIntegral() && t.base == Ty::Char) r.i = (signed char)r.i; r.i = (int32_t)r.i; }
            return r;
        }
        if (k == "Unary") {
            CVal v = constEval(n->kids[0]);
            if (!v.ok) return v;
            r.ok = true; r.isF = v.isF;
            if (n->text == "-") { r.i = (int32_t)-v.i; r.f = -v.f; }
            else if (n->text == "+") { r.i = v.i; r.f = v.f; }
            else if (n->text == "!") { r.isF = false; r.i = v.num() == 0; }
            else if (n->text == "~") { if (v.isF) { r.ok = false; return r; } r.i = ~v.i; }
            return r;
        }
        if (k == "Binary") {
            CVal a = constEval(n->kids[0]), b = constEval(n->kids[1]);
            if (!a.ok || !b.ok) return r;
            const std::string& op = n->text;
            r.ok = true;
            if (a.isF || b.isF) {
                double x = a.num(), y = b.num();
                if (op == "+") { r.isF = true; r.f = (float)(x + y); } else if (op == "-") { r.isF = true; r.f = (float)(x - y); }
                else if (op == "*") { r.isF = true; r.f = (float)(x * y); } else if (op == "/") { if (y == 0) { r.ok = false; return r; } r.isF = true; r.f = (float)(x / y); }
                else if (op == "<") r.i = x < y; else if (op == ">") r.i = x > y; else if (op == "<=") r.i = x <= y; else if (op == ">=") r.i = x >= y;
                else if (op == "==") r.i = x == y; else if (op == "!=") r.i = x != y; else if (op == "&&") r.i = x && y; else if (op == "||") r.i = x || y;
                else r.ok = false;
                return r;
            }
            int32_t x = (int32_t)a.i, y = (int32_t)b.i;
            long long v = 0;
            if (op == "+") v = (int32_t)((uint32_t)x + (uint32_t)y); else if (op == "-") v = (int32_t)((uint32_t)x - (uint32_t)y);
            else if (op == "*") v = (int32_t)((int64_t)x * y);
            else if (op == "/" || op == "%") { if (y == 0) { r.ok = false; return r; } v = (x == INT32_MIN && y == -1) ? (op == "/" ? x : 0) : op == "/" ? x / y : x % y; }
            else if (op == "<<") v = (int32_t)((uint32_t)x << (y & 31)); else if (op == ">>") v = x >> (y & 31);
            else if (op == "&") v = x & y; else if (op == "|") v = x | y; else if (op == "^") v = x ^ y;
            else if (op == "<") v = x < y; else if (op == ">") v = x > y; else if (op == "<=") v = x <= y; else if (op == ">=") v = x >= y;
            else if (op == "==") v = x == y; else if (op == "!=") v = x != y; else if (op == "&&") v = x && y; else if (op == "||") v = x || y;
            else { r.ok = false; return r; }
            r.i = v;
            return r;
        }
        if (k == "Cond") {
            CVal c = constEval(n->kids[0]);
            if (!c.ok) return r;
            return constEval(n->kids[c.num() != 0 ? 1 : 2]);
        }
        return r;
    }
    bool isNullConst(Node* n) {
        CVal c = constEval(n);
        return c.ok && !c.isF && c.i == 0 && (n->ct.isIntegral() || n->ct.isPtr());
    }

    // ================================================================ coercion
    Node* castNode(Node* slot, const CType& target, const std::string& note) {
        Node* c = g_arena.make("Cast", ctStr(target), slot->line, slot->col);
        c->kids.push_back(slot);
        c->ct = target; c->type = target.cls();
        c->note = note;
        R.casts++;
        return c;
    }
    // assignment conversions (also used for arguments, returns and initialisers)
    void coerce(Node*& slot, const CType& target, const std::string& ctx) {
        if (!slot) return;
        R.checks++;
        CType from = slot->ct.decay();
        if (isErr(from) || isErr(target)) return;
        if (from.isVoid()) { err(slot, "void value not ignored as it ought to be (" + ctx + ")"); return; }
        if (target.isStruct() || from.isStruct()) {
            if (target != from) err(slot, "incompatible types: cannot convert " + q(from) + " to " + q(target) + " (" + ctx + ")");
            return;
        }
        if (target.isPtr()) {
            if (from.isPtr()) {
                if (from != target && !from.isVoidPtr() && !target.isVoidPtr())
                    warn(slot, "incompatible pointer types: " + q(from) + " used as " + q(target) + " (" + ctx + ")");
                return;
            }
            if (from.isIntegral()) {
                if (!isNullConst(slot)) warn(slot, "makes a pointer " + q(target) + " from the integer without a cast (" + ctx + ")");
                return;
            }
            err(slot, "incompatible types: cannot convert " + q(from) + " to " + q(target) + " (" + ctx + ")");
            return;
        }
        if (target.isArith()) {
            if (from.isPtr()) {
                if (target.isFloat()) { err(slot, "incompatible types: cannot convert " + q(from) + " to 'float' (" + ctx + ")"); return; }
                warn(slot, "makes an integer from the pointer " + q(from) + " without a cast (" + ctx + ")");
                return;
            }
            if (!from.isArith()) { err(slot, "incompatible types: cannot convert " + q(from) + " to " + q(target) + " (" + ctx + ")"); return; }
            if (from.isFloat() && !target.isFloat())
                warn(slot, "implicit conversion from 'float' to " + q(target) + " may lose data (" + ctx + ")");
            bool needs = (from.isFloat() != target.isFloat()) || (target.base == Ty::Char && from.base != Ty::Char);
            if (!needs) return;
            CVal c = constEval(slot);
            if (c.ok && target.base == Ty::Char && !c.isF && c.i >= -128 && c.i <= 127) return;     // char c = 'a' + 1: fits
            slot = castNode(slot, target, "implicit conversion inserted by semantic analysis");
            return;
        }
        err(slot, "incompatible types: cannot convert " + q(from) + " to " + q(target) + " (" + ctx + ")");
    }
    // usual arithmetic conversions: both operands to int or both to float
    CType arith(Node*& a, Node*& b, const std::string& op) {
        CType common = (a->ct.isFloat() || b->ct.isFloat()) ? FLT() : INT();
        coerce(a, common, "operand of '" + op + "'");
        coerce(b, common, "operand of '" + op + "'");
        return common;
    }

    // ================================================================ expressions
    Symbol* resolve(Node* n) {
        Symbol* s = T.lookup(n->text);
        if (!s) {
            if (reported.insert(n->text).second) {
                std::string hint;
                for (auto& b : builtins()) if (n->text == b.name) hint = " (it is a function: call it with '()')";
                err(n, "'" + n->text + "' undeclared" + (curFn ? " (first use in function '" + curFn->name + "')" : std::string("")) + hint);
            }
            return nullptr;
        }
        s->uses++;
        R.resolved++;
        n->irName = s->irName;
        n->note = s->kind + " declared at line " + std::to_string(s->line) + " (scope " + s->scope + ")";
        return s;
    }
    CType set(Node* n, const CType& t) { n->ct = t; n->type = t.isAddr() ? Ty::Int : t.base == Ty::Unknown ? Ty::Error : t.base; return t; }
    // an expression used for its VALUE: arrays decay to pointers
    CType val(Node*& n) { CType t = expr(n); return t.decay(); }

    bool lvalue(Node* n) {
        const std::string& k = n->kind;
        return k == "Ident" || k == "Index" || k == "Deref" || k == "Arrow" || (k == "Member" && lvalue(n->kids[0]));
    }
    bool requireModifiable(Node* n, const std::string& what) {
        if (isErr(n->ct)) return false;
        if (!lvalue(n)) { err(n, "lvalue required: the left side of " + what + " must be a variable, an array element, *pointer or a member"); return false; }
        if (n->ct.isArray()) { err(n, "assignment to an expression with array type " + q(n->ct) + " (copy the elements one by one)"); return false; }
        return true;
    }
    void markAddr(Node* n) {
        if (n->kind == "Ident") { Symbol* s = T.lookup(n->text); if (s && (s->kind == "variable" || s->kind == "parameter")) s->addrTaken = true; }
        else if (n->kind == "Member") markAddr(n->kids[0]);
    }

    CType expr(Node*& n) {
        if (!n) return ERR();
        const std::string k = n->kind;
        if (k == "IntLit") return set(n, INT());
        if (k == "FloatLit") return set(n, FLT());
        if (k == "CharLit") return set(n, INT());
        if (k == "StrLit") { CType t = CType::of(Ty::Char); t.layers.push_back((int)n->text.size() + 1); return set(n, t); }
        if (k == "Cast") { expr(n->kids[0]); return n->ct; }
        if (k == "Ident") {
            Symbol* s = resolve(n);
            if (!s) return set(n, ERR());
            if (s->kind == "enum constant") { n->kind = "IntLit"; n->text = std::to_string(s->cval); n->note = "enum constant " + s->name; return set(n, INT()); }
            if (s->kind == "function") { err(n, "function '" + n->text + "' used as a value (call it with '()'; function pointers are not supported)"); return set(n, ERR()); }
            if (s->kind == "typedef") { err(n, "'" + n->text + "' is a type name, not a value"); return set(n, ERR()); }
            refs.push_back({n, s});
            return set(n, s->ct);
        }
        if (k == "Comma") { val(n->kids[0]); CType t = val(n->kids[1]); return set(n, t); }
        if (k == "Assign") {
            CType l = expr(n->kids[0]);
            CType r = val(n->kids[1]);
            if (isErr(l) || isErr(r)) return set(n, ERR());
            if (!requireModifiable(n->kids[0], "'" + n->text + "'")) return set(n, ERR());
            R.checks++;
            const std::string& op = n->text;
            std::string target = n->kids[0]->kind == "Ident" ? "'" + n->kids[0]->text + "'" : "the left side";
            if (op == "=") { coerce(n->kids[1], l, "assignment to " + target); return set(n, l); }
            std::string bop = op.substr(0, op.size() - 1);
            if (l.isPtr() && (bop == "+" || bop == "-")) {
                if (!r.isIntegral()) { err(n, "invalid operands to '" + op + "' (have " + q(l) + " and " + q(r) + ")"); return set(n, ERR()); }
                n->ival = std::max(1, ctSize(l.elem()));
                return set(n, l);
            }
            if (!l.isArith() || !r.isArith()) { err(n, "invalid operands to '" + op + "' (have " + q(l) + " and " + q(r) + ")"); return set(n, ERR()); }
            bool intOnly = bop == "%" || bop == "&" || bop == "|" || bop == "^" || bop == "<<" || bop == ">>";
            if (intOnly && (!l.isIntegral() || !r.isIntegral())) { err(n, "invalid operands to '" + op + "': it needs integer operands (have " + q(l) + " and " + q(r) + ")"); return set(n, ERR()); }
            CType common = intOnly ? INT() : (l.isFloat() || r.isFloat()) ? FLT() : INT();
            coerce(n->kids[1], common, "operand of '" + op + "'");
            if ((bop == "/" || bop == "%") && isZeroConst(n->kids[1])) warn(n, "division by zero");
            n->note = "computed in " + ctStr(common);
            return set(n, l);
        }
        if (k == "Cond") {
            CType c = val(n->kids[0]);
            CType a = val(n->kids[1]), b = val(n->kids[2]);
            if (isErr(c) || isErr(a) || isErr(b)) return set(n, ERR());
            R.checks++;
            if (!c.isScalar()) { err(n->kids[0], "the condition of '?:' must be a number or a pointer, not " + q(c)); return set(n, ERR()); }
            if (a.isArith() && b.isArith()) { CType t = (a.isFloat() || b.isFloat()) ? FLT() : INT(); coerce(n->kids[1], t, "'?:'"); coerce(n->kids[2], t, "'?:'"); return set(n, t); }
            if (a.isPtr() && b.isPtr()) { if (a != b && !a.isVoidPtr() && !b.isVoidPtr()) warn(n, "pointer type mismatch in '?:' (" + q(a) + " and " + q(b) + ")"); return set(n, a.isVoidPtr() ? b : a); }
            if (a.isPtr() && isNullConst(n->kids[2])) return set(n, a);
            if (b.isPtr() && isNullConst(n->kids[1])) return set(n, b);
            if (a == b) return set(n, a);
            err(n, "type mismatch in '?:' (" + q(a) + " and " + q(b) + ")");
            return set(n, ERR());
        }
        if (k == "IncDec") {
            CType t = expr(n->kids[0]);
            if (isErr(t)) return set(n, ERR());
            R.checks++;
            std::string op = n->text.find("++") != std::string::npos ? "++" : "--";
            if (!requireModifiable(n->kids[0], "'" + op + "'")) return set(n, ERR());
            if (!t.isScalar()) { err(n, "cannot apply '" + op + "' to a value of type " + q(t)); return set(n, ERR()); }
            if (t.isPtr()) n->ival = std::max(1, ctSize(t.elem()));
            return set(n, t);
        }
        if (k == "Unary") {
            CType t = val(n->kids[0]);
            if (isErr(t)) return set(n, ERR());
            R.checks++;
            const std::string& op = n->text;
            if (op == "!") { if (!t.isScalar()) { err(n, "invalid operand to '!' (have " + q(t) + ")"); return set(n, ERR()); } return set(n, INT()); }
            if (!t.isArith()) { err(n, "invalid operand to unary '" + op + "' (have " + q(t) + ")"); return set(n, ERR()); }
            if (op == "~") { if (!t.isIntegral()) { err(n, "invalid operand to '~': it needs an integer (have " + q(t) + ")"); return set(n, ERR()); } return set(n, INT()); }
            return set(n, t.isFloat() ? FLT() : INT());
        }
        if (k == "Deref") {
            CType t = val(n->kids[0]);
            if (isErr(t)) return set(n, ERR());
            R.checks++;
            if (!t.isPtr()) { err(n, "invalid type argument of unary '*' (have " + q(t) + "): only a pointer can be dereferenced"); return set(n, ERR()); }
            if (t.isVoidPtr()) { err(n, "dereferencing a 'void *' pointer (cast it to a typed pointer first)"); return set(n, ERR()); }
            CType e = t.elem();
            if (e.isStruct() && e.rec && !e.rec->complete) { err(n, "dereferencing a pointer to incomplete type " + q(e)); return set(n, ERR()); }
            return set(n, e);
        }
        if (k == "AddrOf") {
            CType t = expr(n->kids[0]);
            if (isErr(t)) return set(n, ERR());
            R.checks++;
            if (!lvalue(n->kids[0])) { err(n, "lvalue required as the operand of unary '&' (only variables, array elements and members have an address)"); return set(n, ERR()); }
            markAddr(n->kids[0]);
            return set(n, t.addrOf());
        }
        if (k == "SizeofType") {
            Node* tn = n->kids[0];
            CType t = baseType(tn);
            for (int i = 0; i < tn->ptr; i++) t.layers.insert(t.layers.begin(), -1);
            tn->ct = t;
            if (isErr(t)) return set(n, ERR());
            if (t.isStruct() && t.rec && !t.rec->complete) { err(n, "invalid application of 'sizeof' to incomplete type " + q(t)); return set(n, ERR()); }
            n->ival = ctSize(t);
            n->note = "sizeof(" + ctStr(t) + ") = " + std::to_string(n->ival);
            return set(n, INT());
        }
        if (k == "SizeofExpr") {
            CType t = expr(n->kids[0]);                  // no decay: sizeof an array is the whole array
            if (isErr(t)) return set(n, ERR());
            n->ival = ctSize(t);
            n->note = "sizeof(" + ctStr(t) + ") = " + std::to_string(n->ival) + " (the operand is not evaluated)";
            return set(n, INT());
        }
        if (k == "CastExpr") {
            Node* tn = n->kids[0];
            CType t = baseType(tn);
            for (int i = 0; i < tn->ptr; i++) t.layers.insert(t.layers.begin(), -1);
            tn->ct = t;
            CType from = val(n->kids[1]);
            if (isErr(t) || isErr(from)) return set(n, ERR());
            R.checks++;
            n->text = ctStr(t);
            if (t.isVoid()) return set(n, t);
            if (t.isStruct() || from.isStruct()) { err(n, "cannot cast " + q(from) + " to " + q(t) + " (structs cannot be cast)"); return set(n, ERR()); }
            if (from.isVoid()) { err(n, "cannot cast a void value"); return set(n, ERR()); }
            if ((t.isPtr() && from.isFloat()) || (t.isFloat() && from.isPtr())) { err(n, "cannot cast " + q(from) + " to " + q(t)); return set(n, ERR()); }
            return set(n, t);
        }
        if (k == "Binary") return binary(n);
        if (k == "Index") {
            CType a = val(n->kids[0]), i = val(n->kids[1]);
            if (isErr(a) || isErr(i)) return set(n, ERR());
            R.checks++;
            if (i.isPtr() && a.isIntegral()) { std::swap(n->kids[0], n->kids[1]); std::swap(a, i); }       // 3[a] == a[3]
            if (!a.isPtr()) { err(n, "subscripted value is neither an array nor a pointer (have " + q(a) + ")"); return set(n, ERR()); }
            if (!i.isIntegral()) { err(n->kids[1], "array subscript is not an integer (have " + q(i) + ")"); return set(n, ERR()); }
            if (a.isVoidPtr()) { err(n, "cannot index a 'void *' pointer"); return set(n, ERR()); }
            CType e = a.elem();
            n->ival = ctSize(e);
            // constant index into a real array: check the bounds (as gcc -Warray-bounds)
            CType raw = n->kids[0]->ct;
            CVal c = constEval(n->kids[1]);
            if (c.ok && !c.isF && raw.isArray() && raw.layers[0] > 0 && (c.i < 0 || c.i >= raw.layers[0]))
                warn(n, "array index " + std::to_string(c.i) + " is out of bounds (the array has " + std::to_string(raw.layers[0]) + " elements, valid indexes 0.." + std::to_string(raw.layers[0] - 1) + ")");
            return set(n, e);
        }
        if (k == "Member" || k == "Arrow") {
            CType b = k == "Member" ? expr(n->kids[0]) : val(n->kids[0]);
            if (isErr(b)) return set(n, ERR());
            R.checks++;
            CType s = b;
            if (k == "Arrow") {
                if (!b.isPtr() || b.elem().base != Ty::Struct || b.elem().isAddr()) {
                    err(n, b.isStruct() ? "'->' used on a struct value: use '.' (s." + n->text + ")" : "'->' needs a pointer to a struct (have " + q(b) + ")");
                    return set(n, ERR());
                }
                s = b.elem();
            } else if (!b.isStruct()) {
                err(n, b.isPtr() && b.elem().isStruct() ? "'.' used on a pointer: use '->' (p->" + n->text + ")" : "request for member '" + n->text + "' in something that is not a struct (have " + q(b) + ")");
                return set(n, ERR());
            }
            if (!s.rec || !s.rec->complete) { err(n, "use of incomplete type " + q(s)); return set(n, ERR()); }
            const Field* f = s.rec->find(n->text);
            if (!f) { err(n, q(s) + " has no member named '" + n->text + "'"); return set(n, ERR()); }
            n->ival = f->offset;
            n->note = "member '" + f->name + "' at offset " + std::to_string(f->offset);
            return set(n, f->type);
        }
        if (k == "Call") return call(n);
        return set(n, ERR());
    }
    bool isZeroConst(Node* n) { CVal c = constEval(n); return c.ok && c.num() == 0; }

    CType binary(Node*& n) {
        CType a = val(n->kids[0]), b = val(n->kids[1]);
        if (isErr(a) || isErr(b)) return set(n, ERR());
        R.checks++;
        const std::string& op = n->text;
        std::string have = "(have " + q(a) + " and " + q(b) + ")";
        if (a.isStruct() || b.isStruct() || a.isVoid() || b.isVoid()) { err(n, "invalid operands to binary '" + op + "' " + have); return set(n, ERR()); }
        if (op == "&&" || op == "||") {
            if (!a.isScalar() || !b.isScalar()) { err(n, "invalid operands to '" + op + "' " + have); return set(n, ERR()); }
            return set(n, INT());
        }
        bool cmp = op == "<" || op == ">" || op == "<=" || op == ">=" || op == "==" || op == "!=";
        if (op == "+" || op == "-") {
            if (a.isPtr() && b.isIntegral()) { n->ival = std::max(1, ctSize(a.elem())); n->note = "pointer arithmetic: the integer is scaled by " + std::to_string(n->ival); return set(n, a); }
            if (op == "+" && a.isIntegral() && b.isPtr()) { std::swap(n->kids[0], n->kids[1]); n->ival = std::max(1, ctSize(b.elem())); n->note = "pointer arithmetic: the integer is scaled by " + std::to_string(n->ival); return set(n, b); }
            if (op == "-" && a.isPtr() && b.isPtr()) {
                if (a != b) { err(n, "invalid operands to binary '-': pointers to different types " + have); return set(n, ERR()); }
                n->ival = -std::max(1, ctSize(a.elem()));      // negative: divide the difference
                n->note = "pointer difference: divided by the element size " + std::to_string(-n->ival);
                return set(n, INT());
            }
        }
        if (cmp && (a.isPtr() || b.isPtr())) {
            if (a.isPtr() && b.isPtr()) { if (a != b && !a.isVoidPtr() && !b.isVoidPtr()) warn(n, "comparison of distinct pointer types " + have); }
            else if ((a.isPtr() && isNullConst(n->kids[1])) || (b.isPtr() && isNullConst(n->kids[0]))) {}
            else if (a.isFloat() || b.isFloat()) { err(n, "invalid operands to binary '" + op + "' " + have); return set(n, ERR()); }
            else warn(n, "comparison between a pointer and an integer " + have);
            return set(n, INT());
        }
        if (!a.isArith() || !b.isArith()) { err(n, "invalid operands to binary '" + op + "' " + have); return set(n, ERR()); }
        bool intOnly = op == "%" || op == "&" || op == "|" || op == "^" || op == "<<" || op == ">>";
        if (intOnly && (!a.isIntegral() || !b.isIntegral())) { err(n, "invalid operands to binary '" + op + "' " + have + ": '" + op + "' needs integer operands"); return set(n, ERR()); }
        CType common = arith(n->kids[0], n->kids[1], op);
        if ((op == "/" || op == "%") && isZeroConst(n->kids[1]) && common.isIntegral()) warn(n, "division by zero");
        if ((op == "<<" || op == ">>")) { CVal c = constEval(n->kids[1]); if (c.ok && (c.i < 0 || c.i > 31)) warn(n, "shift count " + std::to_string(c.i) + " is out of range for a 32-bit int"); }
        if (op == "==" && a.isFloat()) once(n, "floateq", "comparing floating-point values with '==' is unreliable (rounding)");
        return set(n, cmp ? INT() : common);
    }

    // printf / scanf: check the format string against the arguments (like gcc -Wformat)
    void checkFormat(Node* n, bool isScanf) {
        Node* args = n->kids[0];
        if (args->kids.empty()) return;
        Node* f = args->kids[0];
        while (f->kind == "Cast") f = f->kids[0];
        if (f->kind != "StrLit") return;
        const std::string& s = f->text;
        size_t ai = 1;
        for (size_t i = 0; i < s.size(); i++) {
            if (s[i] != '%') continue;
            size_t j = i + 1;
            if (j < s.size() && s[j] == '%') { i = j; continue; }
            if (isScanf && j < s.size() && s[j] == '*') j++;
            while (j < s.size() && strchr("-+ #0123456789.", s[j])) j++;
            std::string len;
            while (j < s.size() && strchr("hlLzjt", s[j])) len += s[j++];
            if (j >= s.size()) { warn(f, "incomplete conversion at the end of the format string"); return; }
            char c = s[j];
            i = j;
            if (!strchr("diucsfFeEgGxXop", c)) { warn(f, std::string("unknown conversion type character '") + c + "' in the format"); continue; }
            if (isScanf && s[i - 1] == '*') continue;
            if (ai >= args->kids.size()) { warn(n, std::string("too few arguments for the format: '%") + len + c + "' has no matching argument"); return; }
            Node* a = args->kids[ai++];
            CType t = a->ct.decay();
            std::string conv = std::string("'%") + len + c + "'";
            std::string arg = "argument " + std::to_string(ai) + " has type " + q(t);
            if (isScanf) {
                bool ok = t.isPtr();
                if (ok) { CType e = t.elem(); if (strchr("diuxo", c)) ok = e.isIntegral() && e.base == Ty::Int; else if (strchr("fFeEgG", c)) ok = e.isFloat(); else if (c == 'c' || c == 's') ok = e.base == Ty::Char && !e.isAddr(); }
                if (!ok) warn(a, "format " + conv + " expects a pointer argument (" + (strchr("fFeEgG", c) ? "float *" : (c == 'c' || c == 's') ? "char *" : "int *") +
                                 "), but " + arg + (t.isPtr() ? "" : " - did you forget the '&'?"));
            } else {
                if (strchr("diucxXo", c) && !t.isIntegral()) warn(a, "format " + conv + " expects an integer argument, but " + arg + (t.isFloat() ? " (use %f)" : ""));
                else if (strchr("fFeEgG", c) && !t.isFloat()) warn(a, "format " + conv + " expects a floating-point argument, but " + arg + (t.isIntegral() ? " (use %d, or cast: (float)x)" : ""));
                else if (c == 's' && !(t.isPtr() && t.elem().base == Ty::Char)) warn(a, "format " + conv + " expects a string (char *), but " + arg);
                else if (c == 'p' && !t.isPtr()) warn(a, "format " + conv + " expects a pointer, but " + arg);
            }
        }
        if (ai < args->kids.size()) warn(n, "too many arguments for the format (" + std::to_string(args->kids.size() - ai) + " not used)");
    }

    CType call(Node*& n) {
        Node* args = n->kids[0];
        for (auto& a : args->kids) val(a);
        if (n->text.empty()) {
            if (n->kids.size() > 1) expr(n->kids[1]);
            err(n, "called object is not a function (calls through function pointers are not supported)");
            return set(n, ERR());
        }
        Symbol* f = T.lookup(n->text);
        if (!f) {
            err(n, "implicit declaration of function '" + n->text + "' (declare or define it before calling it)");
            return set(n, ERR());
        }
        f->uses++; R.resolved++;
        n->note = f->builtin ? "library function (libc.a)" : "function declared at line " + std::to_string(f->line);
        if (f->kind != "function") { err(n, "called object '" + n->text + "' is not a function (it is a " + f->kind + ")"); return set(n, ERR()); }
        R.checks++;
        for (auto& a : args->kids) if (isErr(a->ct)) return set(n, f->ct);
        size_t np = f->pct.size(), na = args->kids.size();
        if (na < np || (na > np && !f->variadic)) {
            err(n, std::string(na < np ? "too few" : "too many") + " arguments to function '" + n->text + "' (expected " + std::to_string(np) +
                   (f->variadic ? " or more" : "") + ", got " + std::to_string(na) + (f->builtin ? "" : "; declared at line " + std::to_string(f->line)) + ")");
            return set(n, f->ct);
        }
        for (size_t i = 0; i < na; i++) {
            if (i < np) coerce(args->kids[i], f->pct[i], "argument " + std::to_string(i + 1) + " of '" + n->text + "'");
            else {
                CType t = args->kids[i]->ct.decay();
                if (t.isVoid()) err(args->kids[i], "void value passed to '" + n->text + "'");
                else if (t.isStruct()) err(args->kids[i], "a struct cannot be passed to '" + n->text + "' (pass a member or a pointer)");
            }
        }
        if (f->builtin && (n->text == "printf" || n->text == "scanf")) checkFormat(n, n->text == "scanf");
        return set(n, f->ct);
    }

    void requireCond(Node* c, const char* what) {
        R.checks++;
        if (!isErr(c->ct) && !c->ct.decay().isScalar()) err(c, std::string("the condition of '") + what + "' must be a number or a pointer, not " + q(c->ct));
        if (c->kind == "Assign" && c->text == "=") once(c, "assigncond" + std::to_string(c->line), "assignment used as a condition: did you mean '=='?");
    }

    // ================================================================ scopes
    void openScope(const std::string& kind) {
        blockCounter++;
        T.enter((curFn ? curFn->name : std::string("global")) + "/" + kind + std::to_string(blockCounter));
        tags.emplace_back();
    }
    void closeScope() {
        auto closing = T.exit();
        tags.pop_back();
        std::sort(closing.begin(), closing.end(), [](Symbol* a, Symbol* b) { return a->line < b->line; });
        for (Symbol* s : closing)
            if (s->kind == "variable" && s->uses == 0) warnAt(s->line, s->col, "unused variable '" + s->name + "'");
    }

    // ================================================================ initialisers
    // flatten  {1, 2, {3, 4}}  into (offset, width, value) items for the object of type t
    void flatten(const CType& t, Node*& init, int off, std::vector<InitItem>& out, bool global, const std::string& name) {
        if (t.isArray()) {
            CType e = t.elem();
            int es = ctSize(e), n = t.layers[0];
            if (init->kind == "StrLit" && e.base == Ty::Char && !e.isAddr()) {
                if ((int)init->text.size() > n) warn(init, "initialiser string for '" + name + "' is too long (" + std::to_string(init->text.size()) + " characters for " + std::to_string(n) + ")");
                for (int i = 0; i < n && i <= (int)init->text.size(); i++) {
                    InitItem it; it.off = off + i; it.width = 1; it.kind = 'i'; it.iv = i < (int)init->text.size() ? (signed char)init->text[i] : 0;
                    out.push_back(it);
                }
                expr(init);
                return;
            }
            if (init->kind != "InitList") { err(init, "array '" + name + "' must be initialised with '{ ... }'" + (e.base == Ty::Char ? " or a string" : "")); return; }
            if ((int)init->kids.size() > n) warn(init, "excess elements in the initialiser of '" + name + "' (" + std::to_string(init->kids.size()) + " for " + std::to_string(n) + ")");
            for (int i = 0; i < (int)init->kids.size() && i < n; i++) flatten(e, init->kids[i], off + i * es, out, global, name);
            return;
        }
        if (t.isStruct()) {
            if (init->kind != "InitList") {
                CType v = val(init);
                if (isErr(v)) return;
                if (global || v != t) { err(init, global ? "a global struct must be initialised with '{ ... }'" : "incompatible types: cannot initialise " + q(t) + " with " + q(v)); return; }
                InitItem it; it.off = off; it.kind = 'm'; it.expr = init; it.size = ctSize(t); out.push_back(it);
                return;
            }
            const auto& fs = t.rec->fields;
            if (init->kids.size() > (t.rec->isUnion ? 1 : fs.size())) warn(init, "excess elements in the initialiser of '" + name + "'");
            for (size_t i = 0; i < init->kids.size() && i < fs.size(); i++) {
                flatten(fs[i].type, init->kids[i], off + fs[i].offset, out, global, name);
                if (t.rec->isUnion) break;
            }
            return;
        }
        // a scalar
        if (init->kind == "InitList") {
            if (init->kids.empty()) { InitItem it; it.off = off; it.width = ctSize(t); it.kind = 'i'; out.push_back(it); return; }
            if (init->kids.size() > 1) warn(init, "excess elements in the scalar initialiser of '" + name + "'");
            flatten(t, init->kids[0], off, out, global, name);
            return;
        }
        val(init);
        if (isErr(init->ct)) return;
        coerce(init, t, "initialisation of '" + name + "'");
        InitItem it; it.off = off; it.width = ctSize(t); it.isFloat = t.isFloat();
        if (!global) { it.kind = 'e'; it.expr = init; out.push_back(it); return; }
        // globals: the value must be known when the program is linked
        Node* e = init;
        CVal c = constEval(e);
        if (c.ok) {
            if (t.isFloat()) { it.kind = 'f'; it.fv = c.num(); }
            else { it.kind = 'i'; it.iv = c.isF ? (long long)c.f : c.i; if (t.base == Ty::Char && !t.isAddr()) it.iv = (signed char)it.iv; }
            out.push_back(it);
            return;
        }
        while (e->kind == "Cast" || e->kind == "CastExpr") e = e->kids.back();
        if (t.isPtr() && e->kind == "StrLit") { it.kind = 'S'; it.sym = e->text; out.push_back(it); return; }
        if (t.isPtr() && (e->kind == "AddrOf" || e->kind == "Ident")) {
            Node* x = e->kind == "AddrOf" ? e->kids[0] : e;
            if (x->kind == "Ident" && (e->kind == "AddrOf" || x->ct.isArray())) {
                Symbol* s = T.lookup(x->text);
                if (s && s->level == 0 && s->kind == "variable") { it.kind = 's'; it.sym = s->irName; out.push_back(it); return; }
            }
        }
        err(init, "initializer element of '" + name + "' is not constant (a global needs a value known before the program runs)");
    }

    // ================================================================ declarations
    void varDecl(Node* d, bool global) {
        Node* typeNode = d->kids.back();
        CType base = baseType(typeNode);
        const std::string& attr = typeNode->attr;
        bool isTypedef = attr.find("typedef") != std::string::npos;
        bool isStatic = attr.find("static") != std::string::npos;
        bool isExtern = attr.find("extern") != std::string::npos;
        for (size_t i = 0; i + 1 < d->kids.size(); i++) {
            Node* v = d->kids[i];
            Node* init = nullptr;
            for (Node* k : v->kids) if (k->kind == "Init") init = k;
            CType t = declType(base, v, false, init);
            v->ct = t; v->type = t.cls();
            if (isErr(t)) continue;
            if (isTypedef) {
                if (init) err(v, "typedef '" + v->text + "' is initialised (like a variable)");
                Symbol p; p.name = v->text; p.kind = "typedef"; p.ct = t; p.type = t.cls(); p.line = v->line; p.col = v->col; p.defined = true; p.irName = v->text;
                if (!T.declare(p)) { Symbol* prev = T.lookupCurrent(v->text); if (!(prev->kind == "typedef" && prev->ct == t)) err(v, "redefinition of '" + v->text + "'"); }
                v->note = "typedef for " + ctStr(t);
                continue;
            }
            if (t.isVoid()) { err(v, "variable '" + v->text + "' declared void"); continue; }
            if (t.base == Ty::Struct && !t.isPtr() && t.rec && !t.rec->complete && !isExtern) { err(v, "storage size of '" + v->text + "' isn't known (" + q(t) + " is incomplete)"); continue; }
            bool asGlobal = global || isStatic || isExtern;
            Symbol proto;
            proto.name = v->text; proto.kind = "variable"; proto.ct = t; proto.type = t.cls();
            proto.line = v->line; proto.col = v->col; proto.defined = !isExtern; proto.isStatic = isStatic; proto.isExtern = isExtern; proto.hasInit = init != nullptr;
            if (global || isExtern) proto.irName = v->text;
            else if (isStatic) proto.irName = (curFn ? curFn->name : std::string("s")) + "__" + v->text + (staticCounter++ ? "_" + std::to_string(staticCounter) : "");
            else proto.irName = uniqueName(v->text);
            Symbol* s = T.declare(proto);
            if (!s) {
                Symbol* prev = T.lookupCurrent(v->text);
                bool ok = global && prev->kind == "variable" && prev->ct.decay() == t.decay() && !(prev->hasInit && init);
                if (!ok) {
                    err(v, (prev->kind == "variable" && prev->ct != t ? "conflicting types for '" : "redeclaration of '") + v->text +
                           "' (previous declaration at line " + std::to_string(prev->line) + ")");
                    continue;
                }
                s = prev;
                if (t.isArray() && prev->ct.isArray() && prev->ct.layers[0] == 0) prev->ct = t;
                if (!isExtern) s->defined = true;
                if (init) s->hasInit = true;
            }
            v->type = s->ct.cls(); v->ct = s->ct; v->irName = s->irName;
            v->note = (isStatic && !global ? "static local, " : "") + std::string("declared in scope ") + s->scope + ", level " + std::to_string(s->level) +
                      ", " + ctStr(s->ct) + " (" + std::to_string(ctSize(s->ct)) + " bytes)";
            refs.push_back({v, s});
            if (init && isExtern && !global) { err(init, "'extern' variable '" + v->text + "' has an initialiser"); continue; }
            if (asGlobal && !isExtern) {
                bool exists = false;
                for (auto& gd : g_globalDefs) if (gd.irName == s->irName) { exists = true; if (init) gd.var = v; gd.ct = s->ct; }
                if (!exists) g_globalDefs.push_back({s->irName, s->ct, v, isStatic});
            }
            if (!init) continue;
            Node*& e = init->kids[0];
            if (asGlobal) { std::vector<InitItem> items; flatten(t, e, 0, items, true, v->text); g_inits[v] = items; continue; }
            if (t.isArray() || t.isStruct() || e->kind == "InitList") {
                std::vector<InitItem> items;
                flatten(t, e, 0, items, false, v->text);
                g_inits[v] = items;
                continue;
            }
            val(e);
            if (!isErr(e->ct)) coerce(e, t, "initialisation of '" + v->text + "'");
        }
    }

    bool alwaysReturns(Node* s) {
        if (!s) return false;
        const std::string& k = s->kind;
        if (k == "Return") return true;
        if (k == "ExprStmt" && s->kids[0]->kind == "Call" && s->kids[0]->text == "exit") return true;
        if (k == "Block") { for (Node* c : s->kids) if (alwaysReturns(c)) return true; return false; }
        if (k == "If" && s->kids.size() == 3) return alwaysReturns(s->kids[1]) && alwaysReturns(s->kids[2]);
        if (k == "Label") return alwaysReturns(s->kids[0]);
        auto hasBreak = [&](Node* b, auto&& self) -> bool {
            if (!b) return false;
            if (b->kind == "Break") return true;
            if (b->kind == "While" || b->kind == "For" || b->kind == "DoWhile" || b->kind == "Switch") return false;
            for (Node* c : b->kids) if (self(c, self)) return true;
            return false;
        };
        if (k == "While") { CVal c = constEval(s->kids[0]); return c.ok && c.num() != 0 && !hasBreak(s->kids[1], hasBreak); }
        if (k == "DoWhile") { CVal c = constEval(s->kids[1]); return (c.ok && c.num() != 0 && !hasBreak(s->kids[0], hasBreak)) || alwaysReturns(s->kids[0]); }
        if (k == "For") return s->kids[1]->kind == "Empty" && !hasBreak(s->kids[3], hasBreak);
        return false;
    }

    void function(Node* f) {
        Node* typeNode = f->kids[0];
        CType ret = baseType(typeNode);
        for (int i = 0; i < f->ptr; i++) ret.layers.insert(ret.layers.begin(), -1);
        bool isDef = f->kind == "FuncDef";
        if (typeNode->attr.find("typedef") != std::string::npos) err(f, "a function cannot be declared with 'typedef' here");
        if (ret.isStruct()) { err(f, "function '" + f->text + "' returns a struct by value: not supported (return a pointer, or fill a struct passed by pointer)"); ret = ERR(); }
        std::vector<CType> pts;
        Node* ps = f->kids[1];
        if (ps->text == "...") err(f, "function '" + f->text + "' has a variable argument list ('...'): only printf and scanf can, user functions cannot");
        for (Node* p : ps->kids) {
            CType pt = declType(baseType(p->kids[0]), p, true, nullptr);
            if (pt.isVoid()) { err(p, "parameter '" + (p->text.empty() ? std::string("?") : p->text) + "' declared void"); pt = ERR(); }
            if (pt.isStruct()) { err(p, "parameter '" + p->text + "' is a struct passed by value: not supported (pass a pointer: " + ctStr(pt) + " *" + p->text + ")"); pt = ERR(); }
            p->ct = pt; p->type = pt.cls();
            pts.push_back(pt);
        }
        if (f->text == "main") {
            if (!ret.isVoid() && !(ret.isIntegral() && ret.base == Ty::Int)) err(f, "'main' must return 'int'");
            else if (ret.isVoid()) warn(f, "return type of 'main' is not 'int' (the exit code will be 0)");
            if (pts.size() == 1 || pts.size() > 2) warn(f, "'main' takes no parameters or (int argc, char *argv[])");
        }
        Symbol* s = T.lookupGlobal(f->text);
        if (s && s->builtin) {                                   // the program defines its own version of a library function
            if (isDef || s->ct != ret) { s->builtin = false; s->ct = ret; s->type = ret.cls(); s->pct = pts; s->variadic = false; s->params.clear(); for (auto& p : pts) s->params.push_back(p.cls()); s->line = f->line; }
        } else if (s) {
            if (s->kind != "function") { err(f, "'" + f->text + "' redeclared as a different kind of symbol (previous declaration at line " + std::to_string(s->line) + ")"); s = nullptr; }
            else {
                bool same = s->ct == ret && s->pct.size() == pts.size();
                for (size_t i = 0; same && i < pts.size(); i++) if (s->pct[i] != pts[i]) same = false;
                if (!same) err(f, "conflicting types for '" + f->text + "' (previous declaration at line " + std::to_string(s->line) + ")");
                if (s->defined && isDef) err(f, "redefinition of function '" + f->text + "' (previous definition at line " + std::to_string(s->line) + ")");
            }
        } else {
            Symbol proto;
            proto.name = f->text; proto.kind = "function"; proto.ct = ret; proto.type = ret.cls(); proto.pct = pts;
            for (auto& p : pts) proto.params.push_back(p.cls());
            proto.line = f->line; proto.col = f->col; proto.irName = f->text;
            proto.isStatic = typeNode->attr.find("static") != std::string::npos;
            s = T.declare(proto);
            if (!s) s = T.lookupGlobal(f->text);
        }
        f->ct = ret; f->type = ret.cls();
        f->note = ctStr(ret) + " " + f->text + "(" + [&] { std::string a; for (size_t i = 0; i < pts.size(); i++) a += (i ? ", " : "") + ctStr(pts[i]); return a; }() + ")";
        if (s && isDef) { s->defined = true; s->line = f->line; }
        if (!isDef) return;

        curFn = s; curRet = ret; reported.clear(); nameCount.clear(); labelsDefined.clear(); gotos.clear();
        T.enter(f->text);
        tags.emplace_back();
        for (Node* p : ps->kids) {
            if (p->text.empty()) { err(p, "parameter name omitted in the definition of '" + f->text + "'"); continue; }
            Symbol proto;
            proto.name = p->text; proto.kind = "parameter"; proto.ct = p->ct; proto.type = p->ct.cls();
            proto.line = p->line; proto.col = p->col; proto.defined = true; proto.irName = uniqueName(p->text);
            Symbol* sym = T.declare(proto);
            if (!sym) err(p, "redefinition of parameter '" + p->text + "'");
            else { p->irName = sym->irName; refs.push_back({p, sym}); }
        }
        fnBody = true;
        block(f->kids[2]);
        for (auto& g : gotos) if (!labelsDefined.count(g.first)) err(g.second, "label '" + g.first + "' used but not defined");
        closeScope();
        if (!ret.isVoid() && !isErr(ret) && f->text != "main" && !alwaysReturns(f->kids[2]))
            warnAt(f->line, f->col, "control may reach the end of non-void function '" + f->text + "' without a return");
        curFn = nullptr;
    }

    // ================================================================ statements
    void block(Node* b) {
        bool own = !fnBody;
        fnBody = false;
        if (own) openScope("block");
        for (Node* s : b->kids) stmt(s);
        if (own) closeScope();
    }

    void stmt(Node* s) {
        if (!s) return;
        const std::string& k = s->kind;
        if (k == "VarDecl") varDecl(s, false);
        else if (k == "FuncProto") function(s);
        else if (k == "ExprStmt") {
            val(s->kids[0]);
            Node* e = s->kids[0];
            if (e->kind == "Binary" && (e->text == "==" || e->text == "<" || e->text == ">" || e->text == "!=")) warn(e, "statement with no effect (did you mean '=' instead of '" + e->text + "'?)");
        }
        else if (k == "Block") block(s);
        else if (k == "If") {
            val(s->kids[0]); requireCond(s->kids[0], "if");
            if (s->kids[1]->kind == "Empty" && s->kids[1]->line == s->line) warn(s->kids[1], "empty body after 'if (...)': is the ';' a mistake?");
            stmt(s->kids[1]);
            if (s->kids.size() == 3) stmt(s->kids[2]);
        } else if (k == "While") {
            val(s->kids[0]); requireCond(s->kids[0], "while");
            if (s->kids[1]->kind == "Empty" && s->kids[1]->line == s->line) warn(s->kids[1], "empty body after 'while (...)': is the ';' a mistake?");
            loopDepth++; stmt(s->kids[1]); loopDepth--;
        } else if (k == "DoWhile") {
            loopDepth++; stmt(s->kids[0]); loopDepth--;
            val(s->kids[1]); requireCond(s->kids[1], "do-while");
        } else if (k == "For") {
            openScope("for");
            if (s->kids[0]->kind == "VarDecl") varDecl(s->kids[0], false); else stmt(s->kids[0]);
            if (s->kids[1]->kind != "Empty") { val(s->kids[1]); requireCond(s->kids[1], "for"); }
            if (s->kids[2]->kind != "Empty") val(s->kids[2]);
            loopDepth++; stmt(s->kids[3]); loopDepth--;
            closeScope();
        } else if (k == "Switch") {
            CType t = val(s->kids[0]);
            R.checks++;
            if (!isErr(t) && !t.isIntegral()) err(s->kids[0], "switch quantity is not an integer (have " + q(t) + ")");
            switches.emplace_back();
            switchDepth++;
            stmt(s->kids[1]);
            switchDepth--;
            s->note = std::to_string(switches.back().cases.size()) + " case(s)" + (switches.back().defaultLine ? " + default" : "");
            switches.pop_back();
        } else if (k == "Case") {
            val(s->kids[0]);
            R.checks++;
            if (!switchDepth) err(s, "'case' label not within a switch statement");
            else {
                CVal c = constEval(s->kids[0]);
                if (!c.ok || c.isF) err(s->kids[0], "case label does not reduce to an integer constant");
                else {
                    s->ival = c.i;
                    auto& cs = switches.back().cases;
                    if (cs.count(c.i)) err(s, "duplicate case value " + std::to_string(c.i) + " (previously used at line " + std::to_string(cs[c.i]) + ")");
                    else cs[c.i] = s->line;
                }
            }
            stmt(s->kids[1]);
        } else if (k == "Default") {
            if (!switchDepth) err(s, "'default' label not within a switch statement");
            else if (switches.back().defaultLine) err(s, "multiple default labels in one switch (previous at line " + std::to_string(switches.back().defaultLine) + ")");
            else switches.back().defaultLine = s->line;
            stmt(s->kids[0]);
        } else if (k == "Return") {
            R.checks++;
            Node*& v = s->kids[0];
            if (v->kind != "Empty") {
                val(v);
                if (curRet.isVoid()) { if (!isErr(v->ct)) err(s, "'return' with a value in function '" + curFn->name + "' returning void"); }
                else coerce(v, curRet, "return value of '" + curFn->name + "'");
                Node* x = v; while (x->kind == "Cast") x = x->kids[0];
                if (x->kind == "AddrOf" && x->kids[0]->kind == "Ident") { Symbol* sy = T.lookup(x->kids[0]->text); if (sy && sy->level > 0 && !sy->isStatic) warn(s, "function returns the address of local variable '" + sy->name + "' (it disappears when the function returns)"); }
                if (x->kind == "Ident" && x->ct.isArray()) { Symbol* sy = T.lookup(x->text); if (sy && sy->level > 0 && !sy->isStatic) warn(s, "function returns the address of local array '" + sy->name + "' (it disappears when the function returns)"); }
            } else if (!curRet.isVoid() && !isErr(curRet))
                err(s, "'return' with no value in function '" + curFn->name + "' returning " + q(curRet));
        } else if (k == "Break") { if (!loopDepth && !switchDepth) err(s, "'break' statement not within a loop or switch"); }
        else if (k == "Continue") { if (!loopDepth) err(s, "'continue' statement not within a loop"); }
        else if (k == "Goto") gotos.push_back({s->text, s});
        else if (k == "Label") {
            if (labelsDefined.count(s->text)) err(s, "duplicate label '" + s->text + "' (previous at line " + std::to_string(labelsDefined[s->text]) + ")");
            else labelsDefined[s->text] = s->line;
            stmt(s->kids[0]);
        }
    }

    void program(Node* p) {
        for (auto& b : builtins()) {
            Symbol bf; bf.name = b.name; bf.kind = "function"; bf.ct = parseSimple(b.ret); bf.type = bf.ct.cls(); bf.defined = true; bf.builtin = true; bf.irName = b.name;
            bf.variadic = b.variadic;
            for (auto pa : b.params) { bf.pct.push_back(parseSimple(pa)); bf.params.push_back(bf.pct.back().cls()); }
            bf.scope = b.header;
            T.declare(bf);
        }
        for (Node* item : p->kids) {
            if (item->kind == "FuncDef" || item->kind == "FuncProto") function(item);
            else if (item->kind == "VarDecl") varDecl(item, true);
        }
        Symbol* m = T.lookupGlobal("main");
        if (!m || m->kind != "function" || !m->defined) note(0, 0, "no 'main' function in this file: the start-up code crt0.o calls main, so another file must define it");
        for (auto& s : T.symbols()) {
            if (s->kind == "function" && !s->defined && !s->builtin && s->uses > 0)
                note(s->line, s->col, "function '" + s->name + "' is declared but not defined in this file: the call stays an undefined symbol in the object file and the linker must find it in another file or in libc.a");
            if (s->kind == "variable" && s->level == 0 && s->uses == 0 && !s->isExtern) warnAt(s->line, s->col, "unused global variable '" + s->name + "'");
        }
        // hand the IR generator what it needs to know about every variable
        for (auto& r : refs) {
            Node* n = r.first;
            Symbol* s = r.second;
            n->irName = s->irName;
            n->flags = 0;
            if (s->level == 0 || s->isStatic || s->isExtern) n->flags |= NF_GLOBAL;
            if (s->isStatic) n->flags |= NF_STATIC;
            if (s->kind == "parameter") n->flags |= NF_PARAM;
            if (s->inMemory()) n->flags |= NF_MEMORY;
            if (n->kind == "Ident") n->ct = s->ct;          // a later complete declaration (int a[]; ... int a[5];)
        }
    }
};

} // namespace

void semanticAnalyze(Node* root, SemResult& r) {
    g_globalDefs.clear();
    g_inits.clear();
    Sem s(r);
    s.program(root);
}
