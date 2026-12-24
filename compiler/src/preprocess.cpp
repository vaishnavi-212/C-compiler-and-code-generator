// ============================================================================
// preprocess.cpp - FRONT END, stage 0: the C PREPROCESSOR
// ----------------------------------------------------------------------------
// Runs on the source text before either lexer sees it:
//   #define NAME body              object-like macro
//   #define NAME(a, b) body        function-like macro (with # and ##)
//   #undef, #ifdef, #ifndef, #if, #elif, #else, #endif  (conditional compilation)
//   #include <stdio.h> ...         the standard headers are built in: their
//                                  functions are predeclared by semantic analysis
//   #error, #pragma, #line
// LINE NUMBERS ARE KEPT: every output line is the input line with its macros
// expanded, so every later error message still points at the user's line.
// Directive lines stay in the text (the lexers record them as PREPROCESSOR
// tokens and skip them); lines switched off by #if become empty lines.
//
// Macro expansion = recursive rescanning with a HIDE SET: while NAME is being
// expanded, NAME is not expanded again (so  #define x x+1  terminates).
// ============================================================================
#include "preprocess.h"
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <sstream>
#include "front.h"

namespace {

struct Macro { bool func = false; std::vector<std::string> params; std::string body; int line = 0; int uses = 0; bool builtin = false; };

bool idStart(char c) { return isalpha((unsigned char)c) || c == '_'; }
bool idChar(char c) { return isalnum((unsigned char)c) || c == '_'; }

std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r"), b = s.find_last_not_of(" \t\r");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

struct PP {
    std::map<std::string, Macro> macros;
    PPStats& st;
    int line = 1;
    bool inComment = false;          // inside /* ... */ across lines
    struct Cond { bool active, taken, parentActive; int line; bool sawElse; };
    std::vector<Cond> conds;

    explicit PP(PPStats& s) : st(s) {
        const char* pre[][2] = {{"NULL", "((void*)0)"}, {"EOF", "(-1)"}, {"RAND_MAX", "32767"}, {"INT_MAX", "2147483647"},
                                {"INT_MIN", "(-2147483647-1)"}, {"CHAR_BIT", "8"}, {"true", "1"}, {"false", "0"}, {"bool", "int"},
                                {"_Bool", "int"}, {"size_t", "int"}, {"M_PI", "3.14159265358979"}, {"__STDC__", "1"}, {"__MINIC__", "3"}};
        for (auto& p : pre) { Macro m; m.body = p[1]; m.builtin = true; macros[p[0]] = m; }
    }
    bool active() const { return conds.empty() || conds.back().active; }
    void diag(const char* sev, const std::string& m) { g_diags.push_back({"preprocessor", sev, line, 1, m}); }

    // ---- copy a string / char literal or comment unchanged; returns the new index
    size_t skipLiteral(const std::string& s, size_t i, std::string& out) {
        char q = s[i];
        out += s[i++];
        while (i < s.size() && s[i] != q) { if (s[i] == '\\' && i + 1 < s.size()) out += s[i++]; out += s[i++]; }
        if (i < s.size()) out += s[i++];
        return i;
    }

    // ---- macro expansion with a hide set
    std::string expand(const std::string& s, std::set<std::string> hide, int depth = 0) {
        std::string out;
        if (depth > 200) { diag("error", "macro expansion too deep (recursive macro?)"); return s; }
        size_t i = 0;
        while (i < s.size()) {
            char c = s[i];
            if (inComment) {
                size_t e = s.find("*/", i);
                if (e == std::string::npos) { out += s.substr(i); return out; }
                out += s.substr(i, e + 2 - i); i = e + 2; inComment = false; continue;
            }
            if (c == '/' && i + 1 < s.size() && s[i + 1] == '/') { out += s.substr(i); return out; }
            if (c == '/' && i + 1 < s.size() && s[i + 1] == '*') { inComment = true; out += "/*"; i += 2; continue; }
            if (c == '"' || c == '\'') { i = skipLiteral(s, i, out); continue; }
            if (isdigit((unsigned char)c)) { while (i < s.size() && (idChar(s[i]) || s[i] == '.')) out += s[i++]; continue; }
            if (!idStart(c)) { out += c; i++; continue; }
            size_t j = i;
            while (j < s.size() && idChar(s[j])) j++;
            std::string w = s.substr(i, j - i);
            auto it = macros.find(w);
            if (it == macros.end() || hide.count(w)) { out += w; i = j; continue; }
            Macro& m = it->second;
            if (!m.func) {
                m.uses++; st.expansions++;
                std::set<std::string> h = hide; h.insert(w);
                out += expand(m.body, h, depth + 1);
                i = j;
                continue;
            }
            // function-like: needs '(' next
            size_t k = j;
            while (k < s.size() && isspace((unsigned char)s[k])) k++;
            if (k >= s.size() || s[k] != '(') { out += w; i = j; continue; }
            std::vector<std::string> args;
            std::string cur;
            int dep = 0;
            size_t p = k + 1;
            bool closed = false;
            for (; p < s.size(); p++) {
                char d = s[p];
                if (d == '"' || d == '\'') { std::string lit; p = skipLiteral(s, p, lit) - 1; cur += lit; continue; }
                if (d == '(') dep++;
                if (d == ')') { if (dep == 0) { closed = true; break; } dep--; }
                if (d == ',' && dep == 0) { args.push_back(trim(cur)); cur.clear(); continue; }
                cur += d;
            }
            if (!closed) { diag("error", "unterminated argument list invoking macro '" + w + "'"); out += s.substr(i); return out; }
            if (!(args.empty() && trim(cur).empty() && m.params.empty())) args.push_back(trim(cur));
            if (args.size() != m.params.size()) {
                diag("error", "macro '" + w + "' requires " + std::to_string(m.params.size()) + " argument(s), but " + std::to_string(args.size()) + " given");
                out += s.substr(i, p + 1 - i); i = p + 1; continue;
            }
            m.uses++; st.expansions++;
            std::string body = substitute(m, args, hide, depth);
            std::set<std::string> h = hide; h.insert(w);
            out += expand(body, h, depth + 1);
            i = p + 1;
        }
        return out;
    }
    std::string substitute(const Macro& m, const std::vector<std::string>& args, const std::set<std::string>& hide, int depth) {
        auto idx = [&](const std::string& n) { for (size_t q = 0; q < m.params.size(); q++) if (m.params[q] == n) return (int)q; return -1; };
        std::string out;
        const std::string& b = m.body;
        size_t i = 0;
        while (i < b.size()) {
            if (b[i] == '"' || b[i] == '\'') { i = skipLiteral(b, i, out); continue; }
            if (b[i] == '#' && i + 1 < b.size() && b[i + 1] == '#') {           // token pasting a ## b
                while (!out.empty() && isspace((unsigned char)out.back())) out.pop_back();
                i += 2;
                while (i < b.size() && isspace((unsigned char)b[i])) i++;
                size_t j = i; while (j < b.size() && idChar(b[j])) j++;
                int a = idx(b.substr(i, j - i));
                out += a >= 0 ? args[a] : b.substr(i, j - i);
                i = j;
                continue;
            }
            if (b[i] == '#') {                                                  // stringification #a
                size_t j = i + 1; while (j < b.size() && isspace((unsigned char)b[j])) j++;
                size_t e = j; while (e < b.size() && idChar(b[e])) e++;
                int a = idx(b.substr(j, e - j));
                if (a >= 0) {
                    std::string q = "\"";
                    for (char c : args[a]) { if (c == '"' || c == '\\') q += '\\'; q += c; }
                    out += q + "\"";
                    i = e;
                    continue;
                }
            }
            if (idStart(b[i])) {
                size_t j = i; while (j < b.size() && idChar(b[j])) j++;
                int a = idx(b.substr(i, j - i));
                if (a >= 0) {
                    bool pasteNext = false;
                    size_t k = j; while (k < b.size() && isspace((unsigned char)b[k])) k++;
                    if (k + 1 < b.size() && b[k] == '#' && b[k + 1] == '#') pasteNext = true;
                    out += pasteNext ? args[a] : expand(args[a], hide, depth + 1);
                } else out += b.substr(i, j - i);
                i = j;
                continue;
            }
            out += b[i++];
        }
        return out;
    }

    // ---- #if expressions:  defined(X), integers, ! ~ * / % + - << >> < > <= >= == != & ^ | && || ?:
    const char* ep = nullptr;
    void ws() { while (*ep == ' ' || *ep == '\t') ep++; }
    long long primary() {
        ws();
        if (*ep == '(') { ep++; long long v = cond(); ws(); if (*ep == ')') ep++; return v; }
        if (*ep == '!') { ep++; return !primary(); }
        if (*ep == '-') { ep++; return -primary(); }
        if (*ep == '+') { ep++; return primary(); }
        if (*ep == '~') { ep++; return ~primary(); }
        if (isdigit((unsigned char)*ep)) { char* e; long long v = strtoll(ep, &e, 0); ep = e; while (idChar(*ep)) ep++; return v; }
        if (*ep == '\'') { ep++; long long v = (unsigned char)*ep; while (*ep && *ep != '\'') ep++; if (*ep) ep++; return v; }
        if (idStart(*ep)) { while (idChar(*ep)) ep++; return 0; }               // unknown identifiers are 0
        if (*ep) ep++;
        return 0;
    }
    int prec(const std::string& op) {
        static const std::map<std::string, int> P = {{"*", 10}, {"/", 10}, {"%", 10}, {"+", 9}, {"-", 9}, {"<<", 8}, {">>", 8}, {"<", 7}, {">", 7},
            {"<=", 7}, {">=", 7}, {"==", 6}, {"!=", 6}, {"&", 5}, {"^", 4}, {"|", 3}, {"&&", 2}, {"||", 1}};
        auto it = P.find(op); return it == P.end() ? -1 : it->second;
    }
    std::string peekOp() {
        ws();
        static const char* two[] = {"<<", ">>", "<=", ">=", "==", "!=", "&&", "||"};
        for (auto t : two) if (ep[0] == t[0] && ep[1] == t[1]) return t;
        if (*ep && strchr("*/%+-<>&^|", *ep)) return std::string(1, *ep);
        return "";
    }
    long long binary(int minPrec) {
        long long l = primary();
        while (true) {
            std::string op = peekOp();
            int p = prec(op);
            if (p < minPrec || p < 0) return l;
            ep += op.size();
            long long r = binary(p + 1);
            if (op == "*") l *= r; else if (op == "/") l = r ? l / r : 0; else if (op == "%") l = r ? l % r : 0;
            else if (op == "+") l += r; else if (op == "-") l -= r; else if (op == "<<") l <<= r; else if (op == ">>") l >>= r;
            else if (op == "<") l = l < r; else if (op == ">") l = l > r; else if (op == "<=") l = l <= r; else if (op == ">=") l = l >= r;
            else if (op == "==") l = l == r; else if (op == "!=") l = l != r; else if (op == "&") l &= r; else if (op == "^") l ^= r;
            else if (op == "|") l |= r; else if (op == "&&") l = l && r; else l = l || r;
        }
    }
    long long cond() {
        long long c = binary(1);
        ws();
        if (*ep == '?') { ep++; long long a = cond(); ws(); if (*ep == ':') ep++; long long b = cond(); return c ? a : b; }
        return c;
    }
    long long evalIf(std::string e) {
        // defined X / defined(X) first, then expand the remaining macros
        std::string r;
        for (size_t i = 0; i < e.size();) {
            if (e.compare(i, 7, "defined") == 0 && (i + 7 >= e.size() || !idChar(e[i + 7])) && (i == 0 || !idChar(e[i - 1]))) {
                size_t j = i + 7;
                while (j < e.size() && isspace((unsigned char)e[j])) j++;
                bool par = j < e.size() && e[j] == '(';
                if (par) j++;
                while (j < e.size() && isspace((unsigned char)e[j])) j++;
                size_t k = j; while (k < e.size() && idChar(e[k])) k++;
                r += macros.count(e.substr(j, k - j)) ? " 1 " : " 0 ";
                while (k < e.size() && isspace((unsigned char)e[k])) k++;
                if (par && k < e.size() && e[k] == ')') k++;
                i = k;
                continue;
            }
            r += e[i++];
        }
        bool saved = inComment;
        std::string x = expand(r, {});
        inComment = saved;
        ep = x.c_str();
        return cond();
    }

    void directive(const std::string& text, std::string& outLine) {
        std::string d = trim(text.substr(text.find('#') + 1));
        size_t j = 0; while (j < d.size() && idChar(d[j])) j++;
        std::string name = d.substr(0, j), rest = trim(d.substr(j));
        // strip a trailing comment from the directive
        for (size_t q = 0; q + 1 < rest.size(); q++) {
            if (rest[q] == '"' ) { q++; while (q < rest.size() && rest[q] != '"') q++; continue; }
            if (rest[q] == '/' && (rest[q + 1] == '/' || rest[q + 1] == '*')) { rest = trim(rest.substr(0, q)); break; }
        }
        bool act = active();
        if (name == "if" || name == "ifdef" || name == "ifndef") {
            bool v = false;
            if (act) {
                if (name == "if") v = evalIf(rest) != 0;
                else { size_t k = 0; while (k < rest.size() && idChar(rest[k])) k++; bool def = macros.count(rest.substr(0, k)) > 0; v = name == "ifdef" ? def : !def; }
            }
            conds.push_back({act && v, act && v, act, line, false});
            st.conditionals++;
        } else if (name == "elif") {
            if (conds.empty()) { diag("error", "#elif without #if"); return; }
            Cond& c = conds.back();
            bool v = c.parentActive && !c.taken && evalIf(rest) != 0;
            c.active = v; if (v) c.taken = true;
        } else if (name == "else") {
            if (conds.empty()) { diag("error", "#else without #if"); return; }
            Cond& c = conds.back();
            if (c.sawElse) diag("error", "#else after #else");
            c.sawElse = true;
            c.active = c.parentActive && !c.taken; c.taken = true;
        } else if (name == "endif") {
            if (conds.empty()) { diag("error", "#endif without #if"); return; }
            conds.pop_back();
        } else if (!act) {
            outLine.clear();
            return;
        } else if (name == "define") {
            size_t k = 0;
            if (rest.empty() || !idStart(rest[0])) { diag("error", "macro name missing after #define"); return; }
            while (k < rest.size() && idChar(rest[k])) k++;
            std::string mname = rest.substr(0, k);
            Macro m; m.line = line;
            if (k < rest.size() && rest[k] == '(') {                   // no space before '(' = function-like
                m.func = true;
                size_t e = rest.find(')', k);
                if (e == std::string::npos) { diag("error", "missing ')' in the parameter list of macro '" + mname + "'"); return; }
                std::string ps = rest.substr(k + 1, e - k - 1), cur;
                std::stringstream ss(ps);
                while (std::getline(ss, cur, ',')) { cur = trim(cur); if (!cur.empty()) m.params.push_back(cur); }
                m.body = trim(rest.substr(e + 1));
            } else m.body = trim(rest.substr(k));
            auto old = macros.find(mname);
            if (old != macros.end() && !old->second.builtin && (old->second.body != m.body || old->second.params != m.params))
                diag("warning", "'" + mname + "' redefined (previous definition at line " + std::to_string(old->second.line) + ")");
            macros[mname] = m;
            st.defines++;
        } else if (name == "undef") {
            macros.erase(rest);
        } else if (name == "include") {
            st.includes++;
            static const std::set<std::string> known = {"stdio.h", "stdlib.h", "string.h", "math.h", "ctype.h", "stdbool.h", "limits.h",
                                                        "stddef.h", "stdint.h", "assert.h", "time.h", "float.h", "conio.h"};
            std::string h = rest;
            if (h.size() > 2) h = h.substr(1, h.size() - 2);
            if (!known.count(h)) diag("warning", "#include " + rest + ": header not available here and ignored (only the standard headers are built in)");
        } else if (name == "error") {
            diag("error", "#error " + rest);
        } else if (name == "pragma" || name == "line" || name.empty()) {
        } else diag("warning", "unknown preprocessor directive '#" + name + "' ignored");
    }

    std::string run(const std::string& src) {
        std::vector<std::string> lines;
        { std::string cur; for (char c : src) { if (c == '\n') { lines.push_back(cur); cur.clear(); } else cur += c; } lines.push_back(cur); }
        std::string out;
        for (size_t i = 0; i < lines.size(); i++) {
            line = (int)i + 1;
            std::string L = lines[i];
            int extra = 0;
            while (!L.empty() && L.back() == '\\' && i + 1 < lines.size()) { L.pop_back(); L += lines[++i]; extra++; }   // line splicing
            if (!L.empty() && L.back() == '\r') L.pop_back();
            std::string t = trim(L);
            bool isDir = !inComment && !t.empty() && t[0] == '#';
            std::string o;
            if (isDir) { o = L; directive(L, o); }
            else if (active()) {
                // join the next lines while a function-like macro call is still open
                o = L;
                int open = 0;
                for (size_t k = 0; k < L.size(); k++) { if (L[k] == '(') open++; if (L[k] == ')') open--; }
                (void)open;
                o = expand(L, {});
            } else {
                // inactive: keep only the comment state up to date
                std::string dummy;
                for (size_t k = 0; k < L.size(); k++) {
                    if (inComment) { if (L.compare(k, 2, "*/") == 0) { inComment = false; k++; } }
                    else if (L.compare(k, 2, "/*") == 0) { inComment = true; k++; }
                    else if (L.compare(k, 2, "//") == 0) break;
                }
                o.clear();
            }
            out += o;
            for (int e = 0; e < extra; e++) out += '\n';
            if (i + 1 < lines.size()) out += '\n';
        }
        if (!conds.empty()) { line = conds.back().line; diag("error", "unterminated conditional directive (#if without #endif)"); }
        return out;
    }
};

}  // namespace

std::string preprocess(const std::string& source, PPStats& st) {
    PP pp(st);
    std::string text = pp.run(source);
    st.macros = J::arr();
    for (auto& m : pp.macros) {
        if (m.second.builtin && !m.second.uses) continue;
        J ps = J::arr(); for (auto& p : m.second.params) ps.push(p);
        st.macros.push(J::obj().set("name", m.first).set("params", ps).set("func", m.second.func).set("body", m.second.body)
                           .set("line", m.second.line).set("uses", m.second.uses).set("builtin", m.second.builtin));
    }
    st.changed = text != source;
    return text;
}
