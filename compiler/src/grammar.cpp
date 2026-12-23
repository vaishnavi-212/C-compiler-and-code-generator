// grammar.cpp - concrete parse tree and grammar descriptions as JSON
#include "hand_front.h"

namespace { thread_local int g_cstBudget = 0; }

J cstToJson(const CNode* n, int depth) {
    if (depth == 0) g_cstBudget = 30000;          // cap the size sent to the front end
    J o = J::obj();
    o.set("s", n->sym);
    if (n->terminal) o.set("t", n->text);
    if (n->rule >= 0) o.set("r", n->rule);
    if (n->error) o.set("e", true);
    if (n->synthetic) o.set("syn", true);
    if (n->line) o.set("l", n->line);
    if (!n->kids.empty()) {
        J k = J::arr();
        for (CNode* c : n->kids) {
            if (--g_cstBudget <= 0 || depth > 900) { o.set("cut", true); break; }
            k.push(cstToJson(c, depth + 1));
        }
        o.set("k", std::move(k));
    }
    return o;
}

J grammarJson(const GrammarInfo& g, bool) {
    J prods = J::arr();
    for (size_t i = 1; i < g.prods.size(); i++) {
        J rhs = J::arr();
        for (auto& s : g.prods[i].rhs) rhs.push(s);
        prods.push(J::obj().set("n", (int)i).set("lhs", g.prods[i].lhs).set("rhs", rhs));
    }
    return J::obj().set("name", g.name).set("kind", g.kind).set("rules", prods);
}

// ---------------------------------------------------------------- declaration specifiers
#include <algorithm>
#include <sstream>
#include "ast.h"
#include "front.h"

void specAdd(Node* t, Node* s) {
    if (s->kind == "Type") {                                // struct / union / enum / typedef name
        if (!t->text.empty()) g_diags.push_back({"syntax", "error", s->line, s->col, "two or more data types in declaration specifiers ('" + t->text + "' and '" + s->text + "')"});
        t->text = s->text;
        for (Node* k : s->kids) t->add(k);
        return;
    }
    t->attr += (t->attr.empty() ? "" : " ") + s->text;     // a keyword: collected, decided in specFinish
}

void specFinish(Node* t) {
    static const char* order[] = {"typedef", "extern", "static", "auto", "register", "const", "volatile", "inline"};
    std::istringstream in(t->attr);
    std::string w;
    std::vector<std::string> words;
    while (in >> w) words.push_back(w);
    auto count = [&](const char* k) { return (int)std::count(words.begin(), words.end(), std::string(k)); };
    std::string attr;
    for (auto o : order) if (count(o)) attr += (attr.empty() ? "" : " ") + std::string(o);
    int nStorage = count("typedef") + count("extern") + count("static") + count("auto") + count("register");
    if (nStorage > 1) g_diags.push_back({"syntax", "error", t->line, t->col, "multiple storage classes in declaration specifiers"});
    int v = count("void"), c = count("char"), sh = count("short"), i = count("int"), l = count("long"), f = count("float"),
        d = count("double"), si = count("signed"), u = count("unsigned");
    int kinds = (v > 0) + (c > 0) + (f > 0) + (d > 0) + (i > 0 || sh > 0 || l > 0);
    bool bad = (kinds > 1 && !(d && l && kinds == 2)) || (u && si) || ((u || si) && (v || f || d)) || (sh && l) || (!t->text.empty() && (v || c || sh || i || l || f || d || si || u));
    if (bad) g_diags.push_back({"syntax", "error", t->line, t->col, "two or more data types in declaration specifiers"});
    if (t->text.empty()) {
        if (f) t->text = "float";
        else if (d) t->text = "double";
        else if (v) t->text = "void";
        else if (c) t->text = u ? "unsigned char" : "char";
        else if (i || sh || l || si || u) t->text = u ? "unsigned int" : "int";
        else { t->text = "int"; g_diags.push_back({"syntax", "warning", t->line, t->col, "type specifier missing, defaults to 'int'"}); }
        if (sh) attr += (attr.empty() ? "" : " ") + std::string("short");
        if (l) attr += (attr.empty() ? "" : " ") + std::string(l > 1 ? "long long" : "long");
    }
    t->attr = attr;
}

void fixVoidParams(Node* ps) {
    if (ps->kids.size() == 1) {
        Node* p = ps->kids[0];
        if (p->text.empty() && p->ptr == 0 && p->kids.size() == 1 && p->kids[0]->text == "void" && p->kids[0]->attr.empty()) ps->kids.clear();
    }
}

void registerTypedefs(Node* decl) {
    if (decl->kids.empty()) return;
    Node* type = decl->kids.back();
    if (type->attr.find("typedef") == std::string::npos) return;
    for (size_t i = 0; i + 1 < decl->kids.size(); i++) g_typedefNames.insert(decl->kids[i]->text);
}
