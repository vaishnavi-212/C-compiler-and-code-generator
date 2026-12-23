// ============================================================================
// irgen.cpp - FRONT END, PHASE 4: INTERMEDIATE CODE GENERATION (three-address code)
// ----------------------------------------------------------------------------
// Syntax-directed translation by a post-order walk of the annotated AST:
// children are translated first (their values land in temporaries t1, t2 ...),
// then the parent emits one instruction.  Control flow (if / while / do /
// for / switch / goto / && / || / ?:) becomes labels and conditional jumps.
//
// Every expression is translated in one of two ways:
//   rvalue(e)  -> an operand holding e's VALUE
//   lvalue(e)  -> WHERE e lives: an IR variable (a register candidate), or a
//                 memory address + width (arrays, structs, *p, a[i], s.x, p->x,
//                 globals and variables whose address is taken)
// so  a[i] = x  becomes   t1 = i * 4;  t2 = &a;  t3 = t2 + t1;  *t3 = x
// Pointer arithmetic is scaled by the element size the semantic phase stored.
// ============================================================================
#include <cstdio>
#include <map>
#include <set>
#include "ir.h"

std::string Opnd::s() const {
    char buf[64];
    switch (k) {
        case Var: case Temp: return name;
        case Mem: return name;
        case IntC: return std::to_string(iv);
        case FltC: {
            snprintf(buf, sizeof buf, "%g", fv);
            std::string r = buf;
            if (r.find_first_of(".eEn") == std::string::npos) r += ".0";
            return r;
        }
        case Str: return ".str" + std::to_string(iv);
        default: return "";
    }
}

static const char* sym(const std::string& op) {
    if (op == "add") return "+"; if (op == "sub") return "-"; if (op == "mul") return "*";
    if (op == "div") return "/"; if (op == "mod") return "%"; if (op == "lt") return "<";
    if (op == "gt") return ">"; if (op == "le") return "<="; if (op == "ge") return ">=";
    if (op == "eq") return "=="; if (op == "ne") return "!="; if (op == "and") return "&";
    if (op == "or") return "|"; if (op == "xor") return "^"; if (op == "shl") return "<<"; if (op == "shr") return ">>";
    return "?";
}

std::string Instr::s() const {
    std::string w = width == 1 ? "(char*)" : isFloat ? "(float*)" : "";
    if (op == "copy") return dst.s() + " = " + a.s();
    if (op == "neg") return dst.s() + " = -" + a.s();
    if (op == "not") return dst.s() + " = !" + a.s();
    if (op == "bnot") return dst.s() + " = ~" + a.s();
    if (op == "i2f") return dst.s() + " = (float) " + a.s();
    if (op == "f2i") return dst.s() + " = (int) " + a.s();
    if (op == "addr") return dst.s() + " = &" + a.s();
    if (op == "load") return dst.s() + " = *" + w + a.s();
    if (op == "store") return "*" + w + a.s() + " = " + b.s();
    if (op == "label") return label + ":";
    if (op == "goto") return "goto " + label;
    if (op == "iffalse") return "ifFalse " + a.s() + " goto " + label;
    if (op == "param") return "param " + a.s();
    if (op == "call") return (dst.none() ? std::string("") : dst.s() + " = ") + "call " + label + ", " + std::to_string(nargs);
    if (op == "ret") return a.none() ? "return" : "return " + a.s();
    return dst.s() + " = " + a.s() + " " + sym(op) + " " + b.s();
}

namespace {

struct LV {
    bool mem = false;
    Opnd var;          // !mem: the IR variable
    Opnd addr;         // mem: the address
    int width = 4;
    bool isFloat = false;
};

int widthOf(const CType& t) { return (t.base == Ty::Char && !t.isAddr()) ? 1 : 4; }

struct Gen {
    IRProgram P;
    IRFunc* F = nullptr;
    std::vector<std::string> breaks, continues;
    std::map<const Node*, std::string> caseLabels;
    int curLine = 0;

    Opnd T() { return Opnd::tmp("t" + std::to_string(++F->temps)); }
    std::string L() { return "L" + std::to_string(++F->labels); }
    void emit(Instr i) { i.line = curLine; F->code.push_back(i); }
    void emitCopy(Opnd d, Opnd a) { Instr i; i.op = "copy"; i.dst = d; i.a = a; emit(i); }
    void label(const std::string& l) { Instr i; i.op = "label"; i.label = l; emit(i); }
    void jump(const std::string& l) { Instr i; i.op = "goto"; i.label = l; emit(i); }
    void ifFalse(Opnd c, const std::string& l) { Instr i; i.op = "iffalse"; i.a = c; i.label = l; emit(i); }
    Opnd op2(const std::string& op, Opnd a, Opnd b, bool fl = false) {
        Instr i; i.op = op; i.dst = T(); i.a = a; i.b = b; i.isFloat = fl; emit(i); return i.dst;
    }
    Opnd op1(const std::string& op, Opnd a, bool fl = false) { Instr i; i.op = op; i.dst = T(); i.a = a; i.isFloat = fl; emit(i); return i.dst; }
    Opnd addrOf(const std::string& name, bool global) { Instr i; i.op = "addr"; i.dst = T(); i.a = Opnd::mem(name, global); emit(i); return i.dst; }
    Opnd load(Opnd addr, int width, bool fl) { Instr i; i.op = "load"; i.dst = T(); i.a = addr; i.width = width; i.isFloat = fl; emit(i); return i.dst; }
    void store(Opnd addr, Opnd v, int width, bool fl) { Instr i; i.op = "store"; i.a = addr; i.b = v; i.width = width; i.isFloat = fl; emit(i); }
    Opnd plus(Opnd a, long long off) { return off == 0 ? a : op2("add", a, Opnd::ic(off)); }
    // i * size, with the constant folded and powers of two as shifts
    Opnd scale(Opnd i, long long size) {
        if (size == 1) return i;
        if (i.k == Opnd::IntC) return Opnd::ic(i.iv * size);
        int sh = -1;
        for (int k = 0; k < 31; k++) if ((1LL << k) == size) sh = k;
        return sh >= 0 ? op2("shl", i, Opnd::ic(sh)) : op2("mul", i, Opnd::ic(size));
    }
    Opnd trunc8(Opnd x) {
        if (x.k == Opnd::IntC) return Opnd::ic((signed char)x.iv);
        return op2("shr", op2("shl", x, Opnd::ic(24)), Opnd::ic(24));
    }
    void addObj(const std::string& name, const CType& t) {
        for (auto& o : F->objs) if (o.name == name) return;
        IRFunc::Obj o; o.name = name; o.size = std::max(1, ctSize(t)); o.align = 4;
        F->objs.push_back(o);
    }

    // ---------------------------------------------------------------- lvalues
    LV lvalue(Node* n) {
        if (n->line) curLine = n->line;
        LV r;
        r.width = widthOf(n->ct);
        r.isFloat = n->ct.isFloat();
        const std::string& k = n->kind;
        if (k == "Ident") {
            bool g = n->flags & NF_GLOBAL;
            if (n->flags & NF_MEMORY) { r.mem = true; r.addr = addrOf(n->irName, g); }
            else r.var = Opnd::var(n->irName, g);
            return r;
        }
        r.mem = true;
        if (k == "Index") {
            Opnd base = rvalue(n->kids[0]);
            Opnd idx = rvalue(n->kids[1]);
            Opnd off = scale(idx, n->ival);
            r.addr = off.k == Opnd::IntC ? plus(base, off.iv) : op2("add", base, off);
        } else if (k == "Deref") r.addr = rvalue(n->kids[0]);
        else if (k == "Member") { LV b = lvalue(n->kids[0]); r.addr = plus(b.mem ? b.addr : b.var, n->ival); }
        else if (k == "Arrow") r.addr = plus(rvalue(n->kids[0]), n->ival);
        else r.addr = rvalue(n);
        return r;
    }
    Opnd read(const LV& l) { return l.mem ? load(l.addr, l.width, l.isFloat) : l.var; }
    void write(const LV& l, Opnd v) { if (l.mem) store(l.addr, v, l.width, l.isFloat); else emitCopy(l.var, v); }

    // copy `size` bytes (struct assignment)
    void copyMem(Opnd dst, Opnd src, int size) {
        int words = size / 4;
        if (words > 32) {
            Opnd d = T(), s = T(), e = T();
            emitCopy(d, dst); emitCopy(s, src);
            emitCopy(e, op2("add", dst, Opnd::ic(words * 4)));
            std::string top = L();
            label(top);
            store(d, load(s, 4, false), 4, false);
            emitCopy(d, op2("add", d, Opnd::ic(4)));
            emitCopy(s, op2("add", s, Opnd::ic(4)));
            ifFalse(op2("ge", d, e), top);
        } else
            for (int i = 0; i < words; i++) store(plus(dst, i * 4), load(plus(src, i * 4), 4, false), 4, false);
        for (int i = words * 4; i < size; i++) store(plus(dst, i), load(plus(src, i), 1, false), 1, false);
    }
    void zeroMem(Opnd dst, int size) {
        int words = size / 4;
        if (words > 16) {
            Opnd d = T(), e = T();
            emitCopy(d, dst);
            emitCopy(e, op2("add", dst, Opnd::ic(words * 4)));
            std::string top = L();
            label(top);
            store(d, Opnd::ic(0), 4, false);
            emitCopy(d, op2("add", d, Opnd::ic(4)));
            ifFalse(op2("ge", d, e), top);
        } else
            for (int i = 0; i < words; i++) store(plus(dst, i * 4), Opnd::ic(0), 4, false);
        for (int i = words * 4; i < size; i++) store(plus(dst, i), Opnd::ic(0), 1, false);
    }

    // value conversion between classes (implicit Cast nodes and explicit casts)
    Opnd convert(Opnd v, const CType& from, const CType& to) {
        if (to.isVoid()) return Opnd::ic(0);
        bool ff = from.decay().isFloat(), tf = to.isFloat();
        if (tf && !ff) return v.k == Opnd::IntC ? Opnd::fc((float)v.iv) : op1("i2f", v);
        if (!tf && ff) v = v.k == Opnd::FltC ? Opnd::ic((long long)v.fv) : op1("f2i", v);
        if (to.base == Ty::Char && !to.isAddr() && !(from.base == Ty::Char && !from.isAddr())) v = trunc8(v);
        return v;
    }

    static std::string opName(const std::string& s) {
        if (s == "+") return "add"; if (s == "-") return "sub"; if (s == "*") return "mul";
        if (s == "/") return "div"; if (s == "%") return "mod"; if (s == "<") return "lt";
        if (s == ">") return "gt"; if (s == "<=") return "le"; if (s == ">=") return "ge";
        if (s == "==") return "eq"; if (s == "!=") return "ne"; if (s == "&") return "and";
        if (s == "|") return "or"; if (s == "^") return "xor"; if (s == "<<") return "shl"; return "shr";
    }

    // ---------------------------------------------------------------- rvalues
    Opnd rvalue(Node* n) {
        if (n->line) curLine = n->line;
        const std::string& k = n->kind;
        if (k == "IntLit") return Opnd::ic(std::stoll(n->text));
        if (k == "CharLit") return Opnd::ic(n->text.empty() ? 0 : (signed char)n->text[0]);
        if (k == "FloatLit") return Opnd::fc((float)std::stod(n->text));
        if (k == "StrLit") { P.strings.push_back(n->text); return Opnd::str((long long)P.strings.size() - 1); }
        if (k == "SizeofType" || k == "SizeofExpr") return Opnd::ic(n->ival);
        if (k == "Ident" || k == "Index" || k == "Deref" || k == "Member" || k == "Arrow") {
            if (k == "Ident" && !(n->flags & NF_MEMORY) && !n->ct.isArray()) return Opnd::var(n->irName, n->flags & NF_GLOBAL);
            LV l = lvalue(n);
            if (n->ct.isArray() || n->ct.isStruct()) return l.mem ? l.addr : l.var;   // arrays decay: the address is the value
            return read(l);
        }
        if (k == "AddrOf") { LV l = lvalue(n->kids[0]); return l.mem ? l.addr : l.var; }
        if (k == "Cast") return convert(rvalue(n->kids[0]), n->kids[0]->ct, n->ct);
        if (k == "CastExpr") {
            Opnd v = rvalue(n->kids[1]);
            return convert(v, n->kids[1]->ct, n->ct);
        }
        if (k == "Comma") { rvalue(n->kids[0]); return rvalue(n->kids[1]); }
        if (k == "Assign") return assign(n);
        if (k == "IncDec") {
            LV l = lvalue(n->kids[0]);
            bool post = n->text[0] == 'x';
            bool inc = n->text.find("++") != std::string::npos;
            bool fl = l.isFloat;
            Opnd old = read(l);
            Opnd res;
            if (post && !l.mem) { res = T(); emitCopy(res, old); }
            else if (post) res = old;
            Opnd delta = fl ? Opnd::fc(1) : Opnd::ic(n->ct.isPtr() ? n->ival : 1);
            Opnd nv = op2(inc ? "add" : "sub", old, delta, fl);
            if (n->ct.base == Ty::Char && !n->ct.isAddr()) nv = trunc8(nv);
            write(l, nv);
            return post ? res : (l.mem ? nv : l.var);
        }
        if (k == "Unary") {
            Opnd o = rvalue(n->kids[0]);
            const std::string& t = n->text;
            if (t == "+") return o;
            return op1(t == "-" ? "neg" : t == "!" ? "not" : "bnot", o, n->kids[0]->ct.isFloat());
        }
        if (k == "Binary" && (n->text == "&&" || n->text == "||")) {
            Opnd t = T();
            if (n->text == "&&") {
                std::string Lf = L();
                emitCopy(t, Opnd::ic(0));
                Opnd a = rvalue(n->kids[0]); ifFalse(a, Lf);
                Opnd b = rvalue(n->kids[1]); ifFalse(b, Lf);
                emitCopy(t, Opnd::ic(1));
                label(Lf);
            } else {
                std::string Lb = L(), Lz = L(), Le = L();
                emitCopy(t, Opnd::ic(1));
                Opnd a = rvalue(n->kids[0]); ifFalse(a, Lb); jump(Le);
                label(Lb);
                Opnd b = rvalue(n->kids[1]); ifFalse(b, Lz); jump(Le);
                label(Lz); emitCopy(t, Opnd::ic(0));
                label(Le);
            }
            return t;
        }
        if (k == "Binary") {
            Opnd a = rvalue(n->kids[0]), b = rvalue(n->kids[1]);
            const std::string& op = n->text;
            if ((op == "+" || op == "-") && n->ct.isPtr() && n->ival > 0) {          // pointer +- integer
                Opnd off = scale(b, n->ival);
                return op2(op == "+" ? "add" : "sub", a, off);
            }
            if (op == "-" && n->ival < 0) {                                         // pointer - pointer
                Opnd d = op2("sub", a, b);
                return n->ival == -1 ? d : op2("div", d, Opnd::ic(-n->ival));
            }
            bool fl = n->kids[0]->ct.isFloat() || n->kids[1]->ct.isFloat();
            return op2(opName(op), a, b, fl);
        }
        if (k == "Cond") {
            Opnd t = T();
            std::string Le = L(), Lend = L();
            Opnd c = rvalue(n->kids[0]);
            ifFalse(c, Le);
            emitCopy(t, rvalue(n->kids[1]));
            jump(Lend);
            label(Le);
            emitCopy(t, rvalue(n->kids[2]));
            label(Lend);
            return t;
        }
        if (k == "Call") {
            std::vector<Opnd> vals;
            for (Node* a : n->kids[0]->kids) vals.push_back(rvalue(a));
            for (auto& v : vals) { Instr p; p.op = "param"; p.a = v; emit(p); }
            curLine = n->line;
            Instr c; c.op = "call"; c.label = n->text; c.nargs = (int)vals.size();
            if (!n->ct.isVoid()) c.dst = T();
            emit(c);
            return c.dst;
        }
        return Opnd::ic(0);
    }

    Opnd assign(Node* n) {
        Node* lhs = n->kids[0];
        Node* rhs = n->kids[1];
        if (lhs->ct.isStruct()) {                                   // struct assignment: copy the bytes
            LV d = lvalue(lhs);
            Opnd s = rvalue(rhs);
            copyMem(d.addr, s, ctSize(lhs->ct));
            return d.addr;
        }
        LV l = lvalue(lhs);
        if (n->text == "=") {
            Opnd v = rvalue(rhs);
            write(l, v);
            return l.mem ? v : l.var;
        }
        std::string bop = n->text.substr(0, n->text.size() - 1);
        Opnd old = read(l);
        Opnd r = rvalue(rhs);
        Opnd res;
        if (lhs->ct.isPtr()) res = op2(bop == "+" ? "add" : "sub", old, scale(r, n->ival));
        else {
            bool lf = lhs->ct.isFloat(), fl = lf || rhs->ct.isFloat();
            Opnd a = (fl && !lf) ? op1("i2f", old) : old;
            res = op2(opName(bop), a, r, fl);
            if (fl && !lf) res = op1("f2i", res);
            if (lhs->ct.base == Ty::Char) res = trunc8(res);
        }
        write(l, res);
        return l.mem ? res : l.var;
    }

    // ---------------------------------------------------------------- statements
    void localVar(Node* v) {
        if (v->flags & NF_GLOBAL) return;                          // static / extern: lives in .data
        if (v->flags & NF_MEMORY) addObj(v->irName, v->ct);
        Node* init = nullptr;
        for (Node* k : v->kids) if (k->kind == "Init") init = k;
        if (!init) return;
        curLine = v->line;
        auto it = g_inits.find(v);
        if (it != g_inits.end()) {
            Opnd base = addrOf(v->irName, false);
            // C: the elements without an initialiser are zero. Small objects: store 0 only into the
            // bytes no item covers; large ones: clear everything with a loop first.
            int size = ctSize(v->ct);
            bool lone = it->second.size() == 1 && it->second[0].kind == 'm';
            bool cleared = false;
            if (!lone) {
                std::vector<char> cov(size, 0);
                for (auto& item : it->second) for (int b = 0; b < item.width && item.off + b < size; b++) cov[item.off + b] = 1;
                int gaps = 0; for (char c : cov) gaps += !c;
                if (size > 64 && gaps > 16) { zeroMem(base, size); cleared = true; }
                else
                    for (int o = 0; o < size;) {
                        bool word = o % 4 == 0 && o + 4 <= size && !cov[o] && !cov[o + 1] && !cov[o + 2] && !cov[o + 3];
                        if (word) { store(plus(base, o), Opnd::ic(0), 4, false); o += 4; }
                        else { if (!cov[o]) store(plus(base, o), Opnd::ic(0), 1, false); o++; }
                    }
            }
            for (auto& item : it->second) {
                if (item.kind == 'm') { copyMem(plus(base, item.off), rvalue(item.expr), item.size); continue; }
                if (cleared && item.kind == 'i' && item.iv == 0) continue;     // already zero
                Opnd val = item.kind == 'e' ? rvalue(item.expr) : item.kind == 'f' ? Opnd::fc(item.fv) : Opnd::ic(item.iv);
                store(plus(base, item.off), val, item.width, item.isFloat);
            }
            return;
        }
        Opnd val = rvalue(init->kids[0]);
        if (v->flags & NF_MEMORY) store(addrOf(v->irName, false), val, widthOf(v->ct), v->ct.isFloat());
        else emitCopy(Opnd::var(v->irName), val);
    }

    void collectCases(Node* s, std::vector<Node*>& out) {
        if (!s) return;
        if (s->kind == "Switch") return;                            // a nested switch has its own cases
        if (s->kind == "Case" || s->kind == "Default") out.push_back(s);
        for (Node* k : s->kids) if (k && k->kind != "VarDecl") collectCases(k, out);
    }

    void stmt(Node* s) {
        if (!s) return;
        if (s->line) curLine = s->line;
        const std::string& k = s->kind;
        if (k == "VarDecl") {
            if (s->kids.back()->attr.find("typedef") != std::string::npos) return;
            for (size_t i = 0; i + 1 < s->kids.size(); i++) localVar(s->kids[i]);
        } else if (k == "ExprStmt") rvalue(s->kids[0]);
        else if (k == "Block") for (Node* c : s->kids) stmt(c);
        else if (k == "If") {
            Opnd c = rvalue(s->kids[0]);
            std::string Lelse = L();
            ifFalse(c, Lelse);
            stmt(s->kids[1]);
            if (s->kids.size() == 3) {
                std::string Lend = L();
                jump(Lend); label(Lelse); stmt(s->kids[2]); label(Lend);
            } else label(Lelse);
        } else if (k == "While") {
            std::string Ltop = L(), Lend = L();
            label(Ltop);
            curLine = s->line;
            Opnd c = rvalue(s->kids[0]);
            ifFalse(c, Lend);
            breaks.push_back(Lend); continues.push_back(Ltop);
            stmt(s->kids[1]);
            breaks.pop_back(); continues.pop_back();
            jump(Ltop); label(Lend);
        } else if (k == "DoWhile") {
            std::string Ltop = L(), Lcond = L(), Lend = L();
            label(Ltop);
            breaks.push_back(Lend); continues.push_back(Lcond);
            stmt(s->kids[0]);
            breaks.pop_back(); continues.pop_back();
            label(Lcond);
            curLine = s->kids[1]->line ? s->kids[1]->line : s->line;
            Opnd c = rvalue(s->kids[1]);
            ifFalse(c, Lend);
            jump(Ltop);
            label(Lend);
        } else if (k == "For") {
            stmt(s->kids[0]);
            std::string Ltop = L(), Lstep = L(), Lend = L();
            label(Ltop);
            curLine = s->line;
            if (s->kids[1]->kind != "Empty") { Opnd c = rvalue(s->kids[1]); ifFalse(c, Lend); }
            breaks.push_back(Lend); continues.push_back(Lstep);
            stmt(s->kids[3]);
            breaks.pop_back(); continues.pop_back();
            label(Lstep);
            curLine = s->line;
            if (s->kids[2]->kind != "Empty") rvalue(s->kids[2]);
            jump(Ltop); label(Lend);
        } else if (k == "Switch") {
            // a chain of comparisons (linear search through the case values) - see the handbook
            // for the jump-table alternative
            Opnd v = rvalue(s->kids[0]);
            Opnd t = T();
            emitCopy(t, v);
            std::vector<Node*> cases;
            collectCases(s->kids[1], cases);
            std::string Lend = L(), Ldef;
            for (Node* c : cases) {
                std::string l = L();
                caseLabels[c] = l;
                if (c->kind == "Default") Ldef = l;
                else ifFalse(op2("ne", t, Opnd::ic(c->ival)), l);
            }
            jump(Ldef.empty() ? Lend : Ldef);
            breaks.push_back(Lend);
            stmt(s->kids[1]);
            breaks.pop_back();
            label(Lend);
        } else if (k == "Case" || k == "Default") {
            label(caseLabels[s]);
            stmt(s->kids.back());
        } else if (k == "Return") {
            Instr r; r.op = "ret";
            if (s->kids[0]->kind != "Empty") r.a = rvalue(s->kids[0]);
            curLine = s->line; emit(r);
        } else if (k == "Break") { if (!breaks.empty()) jump(breaks.back()); }
        else if (k == "Continue") { if (!continues.empty()) jump(continues.back()); }
        else if (k == "Goto") jump("U_" + s->text);
        else if (k == "Label") { label("U_" + s->text); stmt(s->kids[0]); }
    }

    void function(Node* f) {
        P.funcs.push_back(IRFunc());
        F = &P.funcs.back();
        F->name = f->text;
        F->ret = f->ct.isVoid() ? Ty::Void : f->ct.cls();
        curLine = f->line;
        std::vector<Node*> memParams;
        for (Node* p : f->kids[1]->kids) {
            bool mem = p->flags & NF_MEMORY;
            F->params.push_back(mem ? p->irName + "_arg" : p->irName);
            F->ptypes.push_back(p->ct.cls());
            if (mem) memParams.push_back(p);
        }
        for (Node* p : memParams) {                               // &param: copy the incoming value into memory
            addObj(p->irName, p->ct);
            store(addrOf(p->irName, false), Opnd::var(p->irName + "_arg"), widthOf(p->ct), p->ct.isFloat());
        }
        stmt(f->kids[2]);
        if (F->code.empty() || F->code.back().op != "ret") {
            Instr r; r.op = "ret";
            if (F->ret != Ty::Void) r.a = F->ret == Ty::Float ? Opnd::fc(0) : Opnd::ic(0);
            emit(r);
        }
    }

    void program(Node* root) {
        for (auto& gd : g_globalDefs) {
            GlobalVar g;
            g.name = gd.irName;
            g.size = std::max(1, ctSize(gd.ct));
            g.align = std::max(1, ctAlign(gd.ct));
            g.scalar = !gd.ct.isArray() && !gd.ct.isStruct();
            g.isFloat = gd.ct.isFloat();
            g.isStatic = gd.isStatic;
            g.type = ctStr(gd.ct);
            auto it = g_inits.find(gd.var);
            if (it != g_inits.end())
                for (auto item : it->second) {
                    if (item.kind == 'S') { P.strings.push_back(item.sym); item.kind = 's'; item.sym = ".str" + std::to_string(P.strings.size() - 1); }
                    g.items.push_back(item);
                }
            P.globals.push_back(g);
        }
        for (auto& b : builtins()) {
            std::string r = b.ret;
            P.protos[b.name] = r == "float" ? Ty::Float : r == "void" ? Ty::Void : Ty::Int;
        }
        for (Node* item : root->kids)
            if (item->kind == "FuncDef" || item->kind == "FuncProto") P.protos[item->text] = item->ct.isVoid() ? Ty::Void : item->ct.cls();
        for (Node* item : root->kids)
            if (item->kind == "FuncDef") function(item);
    }
};
} // namespace

IRProgram generateIR(Node* root) {
    Gen g;
    g.program(root);
    return g.P;
}

J irToJson(const IRProgram& p) {
    J o = J::obj();
    J g = J::arr();
    for (auto& gv : p.globals) {
        std::string init;
        for (size_t i = 0; i < gv.items.size() && i < 12; i++) {
            auto& it = gv.items[i];
            if (!init.empty()) init += ", ";
            if (gv.items.size() > 1) init += "[" + std::to_string(it.off) + "]=";
            if (it.kind == 'f') { char b[32]; snprintf(b, sizeof b, "%g", it.fv); init += b; }
            else if (it.kind == 's') init += "&" + it.sym;
            else init += std::to_string(it.iv);
        }
        if (gv.items.size() > 12) init += ", ...";
        if (init.empty()) init = "0";
        g.push(J::obj().set("name", gv.name).set("init", init).set("size", gv.size).set("type", gv.type).set("static", gv.isStatic));
    }
    o.set("globals", g);
    J st = J::arr();
    for (auto& s : p.strings) st.push(s);
    o.set("strings", st);
    J fs = J::arr();
    size_t total = 0;
    for (auto& f : p.funcs) {
        J code = J::arr();
        for (auto& i : f.code) code.push(J::obj().set("text", i.s()).set("op", i.op).set("line", i.line));
        total += f.code.size();
        J params = J::arr();
        for (auto& pa : f.params) params.push(pa);
        J objs = J::arr();
        for (auto& ob : f.objs) objs.push(J::obj().set("name", ob.name).set("size", ob.size));
        fs.push(J::obj().set("name", f.name).set("ret", tyName(f.ret)).set("params", params).set("code", code)
                    .set("temps", f.temps).set("labels", f.labels).set("objects", objs));
    }
    o.set("functions", fs);
    o.set("count", total);
    return o;
}
