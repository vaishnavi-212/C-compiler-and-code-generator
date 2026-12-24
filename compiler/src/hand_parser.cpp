// ============================================================================
// hand_parser.cpp - FRONT END, PHASE 2 (hand-written mode): RECURSIVE-DESCENT PARSER
// ----------------------------------------------------------------------------
// Top-down, predictive, no backtracking. ONE C++ FUNCTION PER NON-TERMINAL:
// the BNF production is written as a comment above each function and the body
// does exactly what the production says - a terminal is matched, a
// non-terminal is a call. That is how the grammar is "in the code".
//
// The grammar is the LL form of C (the Yacc grammar's left recursion
// E -> E + T | T  removed into  E -> T E',  E' -> + T E' | eps): a top-down
// parser calling add_expr first in add_expr would recurse forever. Left
// associativity is kept with an INHERITED attribute: the tree built so far is
// passed down into the "_more" function and wrapped there.
// The expression grammar has one level per C precedence level (15 levels,
// from ',' down to postfix operators), so precedence is IN the grammar.
//
// Lookahead: one token everywhere except four decisions that need a second
// token - the grammar is LL(2) there:
//   '(' type ')'   a cast       versus  '(' expr ')'     (cast_expr, sizeof_arg)
//   ID ':'         a label      versus  an expression statement
//   VOID ')'       f(void)      versus  a parameter of type void*
// and declarations start with a type, which for a typedef name means asking
// the typedef table (the parser's version of the "lexer hack").
//
// Every function also records:  a node of the CONCRETE PARSE TREE (every
// grammar symbol) and a step of the CALL TRACE (call / apply / match / return).
// Errors: panic-mode recovery at statement and declaration level - report,
// skip to ';' or '}', continue - so several syntax errors are reported in one run.
//
// Markers  //@rule <non-terminal> ... //@end  let the front end show the code
// of each grammar rule next to the rule itself.
// ============================================================================
#include <set>
#include <sstream>
#include "ast.h"
#include "front.h"
#include "hand_front.h"

namespace {

// ---------------------------------------------------------------- the LL grammar
// Rule numbers are the positions in this list (rule 0 is unused).
const char* RD_RULES[] = {
    "",
    /*  1*/ "program         -> ext_list",
    /*  2*/ "ext_list        -> ext ext_list",
    /*  3*/ "ext_list        -> ε",
    /*  4*/ "ext             -> decl_spec ext_rest",
    /*  5*/ "ext_rest        -> ';'",
    /*  6*/ "ext_rest        -> declarator ext_tail",
    /*  7*/ "ext_tail        -> '(' params ')' func_body",
    /*  8*/ "ext_tail        -> dims init_opt init_more ';'",
    /*  9*/ "func_body       -> block",
    /* 10*/ "func_body       -> ';'",
    /* 11*/ "decl_spec       -> spec spec_more",
    /* 12*/ "spec_more       -> spec spec_more",
    /* 13*/ "spec_more       -> ε",
    /* 14*/ "spec            -> storage",
    /* 15*/ "spec            -> qualifier",
    /* 16*/ "spec            -> base_type",
    /* 17*/ "spec            -> struct_spec",
    /* 18*/ "spec            -> enum_spec",
    /* 19*/ "spec            -> TYPE_NAME",
    /* 20*/ "storage         -> TYPEDEF",
    /* 21*/ "storage         -> EXTERN",
    /* 22*/ "storage         -> STATIC",
    /* 23*/ "storage         -> AUTO",
    /* 24*/ "storage         -> REGISTER",
    /* 25*/ "qualifier       -> CONST",
    /* 26*/ "qualifier       -> VOLATILE",
    /* 27*/ "qualifier       -> INLINE",
    /* 28*/ "base_type       -> VOID",
    /* 29*/ "base_type       -> CHAR",
    /* 30*/ "base_type       -> SHORT",
    /* 31*/ "base_type       -> INT",
    /* 32*/ "base_type       -> LONG",
    /* 33*/ "base_type       -> FLOAT",
    /* 34*/ "base_type       -> DOUBLE",
    /* 35*/ "base_type       -> SIGNED",
    /* 36*/ "base_type       -> UNSIGNED",
    /* 37*/ "struct_spec     -> su_kw su_rest",
    /* 38*/ "su_kw           -> STRUCT",
    /* 39*/ "su_kw           -> UNION",
    /* 40*/ "su_rest         -> ID su_body_opt",
    /* 41*/ "su_rest         -> su_body",
    /* 42*/ "su_body_opt     -> su_body",
    /* 43*/ "su_body_opt     -> ε",
    /* 44*/ "su_body         -> '{' member_list '}'",
    /* 45*/ "member_list     -> member member_list",
    /* 46*/ "member_list     -> ε",
    /* 47*/ "member          -> decl_spec declarator dims member_more ';'",
    /* 48*/ "member_more     -> ',' declarator dims member_more",
    /* 49*/ "member_more     -> ε",
    /* 50*/ "enum_spec       -> ENUM enum_rest",
    /* 51*/ "enum_rest       -> ID enum_body_opt",
    /* 52*/ "enum_rest       -> enum_body",
    /* 53*/ "enum_body_opt   -> enum_body",
    /* 54*/ "enum_body_opt   -> ε",
    /* 55*/ "enum_body       -> '{' enumerator enum_more '}'",
    /* 56*/ "enum_more       -> ',' enum_tail",
    /* 57*/ "enum_more       -> ε",
    /* 58*/ "enum_tail       -> enumerator enum_more",
    /* 59*/ "enum_tail       -> ε",
    /* 60*/ "enumerator      -> ID enum_val",
    /* 61*/ "enum_val        -> '=' cond_expr",
    /* 62*/ "enum_val        -> ε",
    /* 63*/ "declarator      -> '*' ptr_qual declarator",
    /* 64*/ "declarator      -> ID",
    /* 65*/ "ptr_qual        -> qualifier ptr_qual",
    /* 66*/ "ptr_qual        -> ε",
    /* 67*/ "dims            -> '[' dim_size ']' dims",
    /* 68*/ "dims            -> ε",
    /* 69*/ "dim_size        -> cond_expr",
    /* 70*/ "dim_size        -> ε",
    /* 71*/ "init_opt        -> '=' initializer",
    /* 72*/ "init_opt        -> ε",
    /* 73*/ "initializer     -> assign_expr",
    /* 74*/ "initializer     -> '{' init_items '}'",
    /* 75*/ "init_items      -> initializer init_items_more",
    /* 76*/ "init_items      -> ε",
    /* 77*/ "init_items_more -> ',' init_items",
    /* 78*/ "init_items_more -> ε",
    /* 79*/ "init_more       -> ',' declarator dims init_opt init_more",
    /* 80*/ "init_more       -> ε",
    /* 81*/ "params          -> VOID",
    /* 82*/ "params          -> param_list",
    /* 83*/ "params          -> ε",
    /* 84*/ "param_list      -> param param_more",
    /* 85*/ "param_more      -> ',' param param_more",
    /* 86*/ "param_more      -> ',' ELLIPSIS",
    /* 87*/ "param_more      -> ε",
    /* 88*/ "param           -> decl_spec param_decl",
    /* 89*/ "param_decl      -> '*' ptr_qual param_decl",
    /* 90*/ "param_decl      -> ID dims",
    /* 91*/ "param_decl      -> dims",
    /* 92*/ "block           -> '{' item_list '}'",
    /* 93*/ "item_list       -> item item_list",
    /* 94*/ "item_list       -> ε",
    /* 95*/ "item            -> local_decl",
    /* 96*/ "item            -> stmt",
    /* 97*/ "local_decl      -> decl_spec local_rest",
    /* 98*/ "local_rest      -> ';'",
    /* 99*/ "local_rest      -> declarator local_tail",
    /*100*/ "stmt            -> block",
    /*101*/ "stmt            -> ';'",
    /*102*/ "stmt            -> expr ';'",
    /*103*/ "stmt            -> IF '(' expr ')' stmt else_part",
    /*104*/ "stmt            -> WHILE '(' expr ')' stmt",
    /*105*/ "stmt            -> DO stmt WHILE '(' expr ')' ';'",
    /*106*/ "stmt            -> FOR '(' for_init opt_expr ';' opt_expr ')' stmt",
    /*107*/ "stmt            -> SWITCH '(' expr ')' stmt",
    /*108*/ "stmt            -> CASE cond_expr ':' stmt",
    /*109*/ "stmt            -> DEFAULT ':' stmt",
    /*110*/ "stmt            -> RETURN opt_expr ';'",
    /*111*/ "stmt            -> BREAK ';'",
    /*112*/ "stmt            -> CONTINUE ';'",
    /*113*/ "stmt            -> GOTO ID ';'",
    /*114*/ "stmt            -> ID ':' stmt",
    /*115*/ "else_part       -> ELSE stmt",
    /*116*/ "else_part       -> ε",
    /*117*/ "for_init        -> local_decl",
    /*118*/ "for_init        -> expr ';'",
    /*119*/ "for_init        -> ';'",
    /*120*/ "opt_expr        -> expr",
    /*121*/ "opt_expr        -> ε",
    /*122*/ "expr            -> assign_expr expr_more",
    /*123*/ "expr_more       -> ',' assign_expr expr_more",
    /*124*/ "expr_more       -> ε",
    /*125*/ "assign_expr     -> cond_expr assign_rest",
    /*126*/ "assign_rest     -> assign_op assign_expr",
    /*127*/ "assign_rest     -> ε",
    /*128*/ "assign_op       -> '='",
    /*129*/ "assign_op       -> ADD_ASSIGN",
    /*130*/ "assign_op       -> SUB_ASSIGN",
    /*131*/ "assign_op       -> MUL_ASSIGN",
    /*132*/ "assign_op       -> DIV_ASSIGN",
    /*133*/ "assign_op       -> MOD_ASSIGN",
    /*134*/ "assign_op       -> AND_ASSIGN",
    /*135*/ "assign_op       -> OR_ASSIGN",
    /*136*/ "assign_op       -> XOR_ASSIGN",
    /*137*/ "assign_op       -> SHL_ASSIGN",
    /*138*/ "assign_op       -> SHR_ASSIGN",
    /*139*/ "cond_expr       -> lor_expr cond_rest",
    /*140*/ "cond_rest       -> '?' expr ':' cond_expr",
    /*141*/ "cond_rest       -> ε",
    /*142*/ "lor_expr        -> land_expr lor_more",
    /*143*/ "lor_more        -> OR land_expr lor_more",
    /*144*/ "lor_more        -> ε",
    /*145*/ "land_expr       -> bor_expr land_more",
    /*146*/ "land_more       -> AND bor_expr land_more",
    /*147*/ "land_more       -> ε",
    /*148*/ "bor_expr        -> bxor_expr bor_more",
    /*149*/ "bor_more        -> '|' bxor_expr bor_more",
    /*150*/ "bor_more        -> ε",
    /*151*/ "bxor_expr       -> band_expr bxor_more",
    /*152*/ "bxor_more       -> '^' band_expr bxor_more",
    /*153*/ "bxor_more       -> ε",
    /*154*/ "band_expr       -> eq_expr band_more",
    /*155*/ "band_more       -> '&' eq_expr band_more",
    /*156*/ "band_more       -> ε",
    /*157*/ "eq_expr         -> rel_expr eq_more",
    /*158*/ "eq_more         -> EQ rel_expr eq_more",
    /*159*/ "eq_more         -> NE rel_expr eq_more",
    /*160*/ "eq_more         -> ε",
    /*161*/ "rel_expr        -> shift_expr rel_more",
    /*162*/ "rel_more        -> '<' shift_expr rel_more",
    /*163*/ "rel_more        -> '>' shift_expr rel_more",
    /*164*/ "rel_more        -> LE shift_expr rel_more",
    /*165*/ "rel_more        -> GE shift_expr rel_more",
    /*166*/ "rel_more        -> ε",
    /*167*/ "shift_expr      -> add_expr shift_more",
    /*168*/ "shift_more      -> SHL add_expr shift_more",
    /*169*/ "shift_more      -> SHR add_expr shift_more",
    /*170*/ "shift_more      -> ε",
    /*171*/ "add_expr        -> mul_expr add_more",
    /*172*/ "add_more        -> '+' mul_expr add_more",
    /*173*/ "add_more        -> '-' mul_expr add_more",
    /*174*/ "add_more        -> ε",
    /*175*/ "mul_expr        -> cast_expr mul_more",
    /*176*/ "mul_more        -> '*' cast_expr mul_more",
    /*177*/ "mul_more        -> '/' cast_expr mul_more",
    /*178*/ "mul_more        -> '%' cast_expr mul_more",
    /*179*/ "mul_more        -> ε",
    /*180*/ "cast_expr       -> '(' type_name ')' cast_expr",
    /*181*/ "cast_expr       -> unary_expr",
    /*182*/ "unary_expr      -> INC unary_expr",
    /*183*/ "unary_expr      -> DEC unary_expr",
    /*184*/ "unary_expr      -> unary_op cast_expr",
    /*185*/ "unary_expr      -> SIZEOF sizeof_arg",
    /*186*/ "unary_expr      -> postfix_expr",
    /*187*/ "unary_op        -> '-'",
    /*188*/ "unary_op        -> '+'",
    /*189*/ "unary_op        -> '!'",
    /*190*/ "unary_op        -> '~'",
    /*191*/ "unary_op        -> '*'",
    /*192*/ "unary_op        -> '&'",
    /*193*/ "sizeof_arg      -> '(' type_name ')'",
    /*194*/ "sizeof_arg      -> unary_expr",
    /*195*/ "type_name       -> decl_spec abs_ptr",
    /*196*/ "abs_ptr         -> '*' abs_ptr",
    /*197*/ "abs_ptr         -> ε",
    /*198*/ "postfix_expr    -> primary postfix_more",
    /*199*/ "postfix_more    -> '[' expr ']' postfix_more",
    /*200*/ "postfix_more    -> '(' args ')' postfix_more",
    /*201*/ "postfix_more    -> '.' ID postfix_more",
    /*202*/ "postfix_more    -> ARROW ID postfix_more",
    /*203*/ "postfix_more    -> INC postfix_more",
    /*204*/ "postfix_more    -> DEC postfix_more",
    /*205*/ "postfix_more    -> ε",
    /*206*/ "primary         -> ID",
    /*207*/ "primary         -> INTLIT",
    /*208*/ "primary         -> FLOATLIT",
    /*209*/ "primary         -> CHARLIT",
    /*210*/ "primary         -> STRLIT str_more",
    /*211*/ "primary         -> '(' expr ')'",
    /*212*/ "str_more        -> STRLIT str_more",
    /*213*/ "str_more        -> ε",
    /*214*/ "args            -> arg_list",
    /*215*/ "args            -> ε",
    /*216*/ "arg_list        -> assign_expr arg_more",
    /*217*/ "arg_more        -> ',' assign_expr arg_more",
    /*218*/ "arg_more        -> ε",
    /*219*/ "local_tail      -> '(' params ')' ';'",
    /*220*/ "local_tail      -> dims init_opt init_more ';'",};

const int RD_RULE_COUNT = sizeof(RD_RULES) / sizeof(RD_RULES[0]);

struct SyntaxError {};
struct TooManyErrors {};

bool isTypeKw(const std::string& w) {
    static const std::set<std::string> k = {"typedef", "extern", "static", "auto", "register", "const", "volatile", "inline",
        "void", "char", "short", "int", "long", "float", "double", "signed", "unsigned", "struct", "union", "enum"};
    return k.count(w) > 0;
}

// grammar symbol (as written in the BNF) for a token
std::string termSym(const Token& t) {
    switch (t.type) {
        case TokenType::KEYWORD: { std::string u = t.value; for (auto& c : u) c = (char)toupper((unsigned char)c); return u; }
        case TokenType::IDENTIFIER: return g_typedefNames.count(t.value) ? "TYPE_NAME" : "ID";
        case TokenType::INTEGER: return "INTLIT";
        case TokenType::FLOAT_NUMBER: return "FLOATLIT";
        case TokenType::CHARACTER: return "CHARLIT";
        case TokenType::STRING: return "STRLIT";
        case TokenType::EQUAL: return "EQ";
        case TokenType::NOT_EQUAL: return "NE";
        case TokenType::LESS_EQUAL: return "LE";
        case TokenType::GREATER_EQUAL: return "GE";
        case TokenType::AND: return "AND";
        case TokenType::OR: return "OR";
        case TokenType::INCREMENT: return "INC";
        case TokenType::DECREMENT: return "DEC";
        case TokenType::SHL: return "SHL";
        case TokenType::SHR: return "SHR";
        case TokenType::ARROW: return "ARROW";
        case TokenType::ELLIPSIS: return "ELLIPSIS";
        case TokenType::ADD_ASSIGN: case TokenType::SUB_ASSIGN: case TokenType::MUL_ASSIGN: case TokenType::DIV_ASSIGN:
        case TokenType::MOD_ASSIGN: case TokenType::AND_ASSIGN: case TokenType::OR_ASSIGN: case TokenType::XOR_ASSIGN:
        case TokenType::SHL_ASSIGN: case TokenType::SHR_ASSIGN: return tokenTypeName(t.type);
        case TokenType::END_OF_FILE: return "$";
        default: return "'" + t.lexeme + "'";
    }
}

class Parser {
public:
    bool record = true;                 // record the call trace (off for benchmarks)
    Parser(const DynamicArray<Token>& toks, CstArena& arena, RDResult& res) : tokens(toks), cst(arena), R(res) {
        for (size_t i = 0; i < toks.size(); i++) if (toks[i].type != TokenType::PREPROCESSOR) idx.push_back(i);
    }

    Node* parse() {
        Node* root = nullptr;
        try { root = program(); }
        catch (const TooManyErrors&) { root = programNode; }
        return root;
    }

private:
    const DynamicArray<Token>& tokens;
    std::vector<size_t> idx;            // positions of the tokens the parser reads (directives skipped)
    size_t current = 0;
    CstArena& cst;
    RDResult& R;
    std::vector<CNode*> stack;          // concrete-tree nodes of the rules currently active = the call stack
    Node* programNode = nullptr;
    static const int TRACE_CAP = 6000;

    // ---------------- token helpers ----------------
    const Token& peek(int k = 0) const { size_t i = std::min(current + k, idx.size() - 1); return tokens[idx[i]]; }
    bool check(TokenType t, int k = 0) const { return peek(k).type == t; }
    bool checkKw(const char* kw, int k = 0) const { return peek(k).type == TokenType::KEYWORD && peek(k).value == kw; }
    // does a declaration / type name start at token k?  (keywords, or a typedef name)
    bool isTypeStart(int k = 0) const {
        const Token& t = peek(k);
        if (t.type == TokenType::KEYWORD) return isTypeKw(t.value);
        return t.type == TokenType::IDENTIFIER && g_typedefNames.count(t.value);
    }
    bool atEnd() const { return check(TokenType::END_OF_FILE); }

    // consume the current token as a terminal of the active rule
    Token advance() {
        Token t = peek();
        std::string sym = termSym(t);
        if (!atEnd()) current++;
        CNode* leaf = cst.make(sym);
        leaf->terminal = true; leaf->text = t.lexeme; leaf->line = t.line; leaf->col = t.col;
        if (!stack.empty()) stack.back()->kids.push_back(leaf);
        R.matches++;
        step("match", sym + "  '" + t.lexeme + "'");
        return t;
    }
    Token expect(TokenType type, const std::string& msg) {
        if (!check(type)) error(msg);
        return advance();
    }
    Token expectKw(const char* kw, const std::string& msg) {
        if (!checkKw(kw)) error(msg);
        return advance();
    }
    [[noreturn]] void error(const std::string& msg) {
        const Token& t = peek();
        std::string found = t.type == TokenType::END_OF_FILE ? "end of file" : "'" + t.lexeme + "'";
        g_diags.push_back({"syntax", "error", t.line, t.col, msg + " Found: " + found});
        R.errors++;
        step("error", msg + " Found: " + found);
        throw SyntaxError();
    }

    // ---------------- trace + concrete tree ----------------
    void step(const std::string& act, const std::string& detail) {
        if (!record) return;
        if ((int)R.trace.size() >= TRACE_CAP) { R.truncated = true; return; }
        J st = J::arr();
        for (CNode* n : stack) st.push(n->sym);
        const Token& t = peek();
        R.trace.push(J::obj().set("act", act).set("detail", detail).set("stack", st)
                         .set("la", t.type == TokenType::END_OF_FILE ? "$" : t.lexeme).set("pos", (long long)current));
    }
    // RAII guard: entering a function = entering a grammar rule
    struct Rule {
        Parser* p;
        CNode* node;
        Rule(Parser* parser, const char* nonTerminal) : p(parser) {
            node = p->cst.make(nonTerminal);
            node->line = p->peek().line; node->col = p->peek().col;
            if (!p->stack.empty()) p->stack.back()->kids.push_back(node);
            p->stack.push_back(node);
            p->R.calls++;
            if ((int)p->stack.size() > p->R.maxDepth) p->R.maxDepth = (int)p->stack.size();
            if (p->stack.size() > 1500) p->error("The program is nested too deeply.");
            p->step("call", nonTerminal);
        }
        void use(int rule) {                     // the production chosen by the lookahead
            node->rule = rule;
            p->step("apply", std::to_string(rule) + ": " + RD_RULES[rule]);
        }
        ~Rule() {
            p->step("return", node->sym);
            p->stack.pop_back();
        }
    };

    // ---------------- AST helpers (same node shapes as the Yacc actions) ----------------
    Node* N(const char* kind, const std::string& text, int line, int col) { return g_arena.make(kind, text, line, col); }
    Node* N(const char* kind, const std::string& text, const Token& at) { return N(kind, text, at.line, at.col); }
    Node* bin(const Token& op, Node* l, Node* r) { return N("Binary", op.lexeme, op)->add(l)->add(r); }

    // panic mode: skip to a synchronising token -
    //   ';' (consumed), a '}' that closes the current block (kept), or a keyword that
    //   starts a new statement on a later line (kept). Braces opened while skipping
    //   are skipped as a pair, so a stray '{ }' does not end the function early.
    bool startsStatement(const Token& t) const {
        static const std::set<std::string> k = {"if", "while", "for", "do", "return", "switch", "break", "continue", "goto"};
        return t.type == TokenType::KEYWORD && (k.count(t.value) || isTypeKw(t.value));
    }
    void synchronize(bool topLevel) {
        size_t start = current;
        int errLine = peek().line, depth = 0;
        CNode* err = cst.make("error");
        err->terminal = true; err->error = true; err->line = peek().line; err->col = peek().col;
        std::string skipped;
        while (!atEnd()) {
            if (check(TokenType::SEMICOLON)) { skipped += ";"; current++; break; }
            if (check(TokenType::LBRACE)) depth++;
            if (check(TokenType::RBRACE)) {
                if (depth > 0) depth--;
                else { if (topLevel) { skipped += "}"; current++; } break; }
            }
            if (depth == 0 && current > start && peek().line > errLine && startsStatement(peek()) && !topLevel) break;
            skipped += peek().lexeme + " ";
            current++;
        }
        if (current == start && !atEnd() && topLevel) current++;
        err->text = skipped.empty() ? "(nothing skipped)" : skipped;
        if (!stack.empty()) stack.back()->kids.push_back(err);
        step("recover", "panic mode: skipped " + (skipped.empty() ? std::string("nothing") : "'" + skipped + "'"));
        if (R.errors >= 30) throw TooManyErrors();
    }

    // =====================================================================
    //  ONE FUNCTION PER NON-TERMINAL
    // =====================================================================

    //@rule program
    // program -> ext_list
    Node* program() {
        Rule r(this, "program");
        r.use(1);
        programNode = N("Program", "", 1, 1);
        R.cst = r.node;
        extList(programNode);
        return programNode;
    }
    //@end

    //@rule ext_list
    // ext_list -> ext ext_list  |  ε                 (ε when the input has ended)
    // A loop, not recursion, so a long program does not make the call stack deep.
    void extList(Node* prog) {
        Rule r(this, "ext_list");
        if (atEnd()) { r.use(3); return; }
        r.use(2);
        try {
            Node* item = ext();
            if (item) prog->add(item);
        } catch (const SyntaxError&) { synchronize(true); }
        extList(prog);
    }
    //@end

    //@rule ext
    // ext -> decl_spec ext_rest           a function, a prototype, global variables or a type definition
    Node* ext() {
        Rule r(this, "ext");
        if (!isTypeStart()) error("Expected a declaration or function (a type such as 'int').");
        r.use(4);
        Node* type = declSpec();
        return extRest(type);
    }
    //@end

    //@rule ext_rest
    // ext_rest -> ';'  |  declarator ext_tail        (';' alone: struct S {...}; or enum {...};)
    Node* extRest(Node* type) {
        Rule r(this, "ext_rest");
        if (check(TokenType::SEMICOLON)) {
            r.use(5);
            advance();
            return N("VarDecl", "global", type->line, type->col)->add(type);
        }
        r.use(6);
        Node* d = declarator();
        return extTail(type, d);
    }
    //@end

    //@rule ext_tail
    // ext_tail -> '(' params ')' func_body          a function
    //           | dims init_opt init_more ';'       global variables
    Node* extTail(Node* type, Node* d) {
        Rule r(this, "ext_tail");
        if (check(TokenType::LPAREN)) {
            r.use(7);
            advance();
            Node* ps = params();
            expect(TokenType::RPAREN, "Expected ')' after the parameters.");
            Node* body = funcBody();
            Node* fn = N(body ? "FuncDef" : "FuncProto", d->text, d->line, d->col);
            fn->ptr = d->ptr;
            fn->add(type)->add(ps);
            if (body) fn->add(body);
            return fn;
        }
        r.use(8);
        Node* decl = N("VarDecl", "global", type->line, type->col);
        dims(d);
        initOpt(d);
        decl->add(d);
        initMore(decl);
        expect(TokenType::SEMICOLON, "Expected ';' after the declaration.");
        decl->add(type);
        registerTypedefs(decl);
        return decl;
    }
    //@end

    //@rule func_body
    // func_body -> block  |  ';'                     (';' = a prototype)
    Node* funcBody() {
        Rule r(this, "func_body");
        if (check(TokenType::SEMICOLON)) { r.use(10); advance(); return nullptr; }
        r.use(9);
        if (!check(TokenType::LBRACE)) error("Expected '{' (the function body) or ';' after the parameters.");
        return block();
    }
    //@end

    //@rule decl_spec
    // decl_spec -> spec spec_more          e.g.  static const unsigned int
    Node* declSpec() {
        Rule r(this, "decl_spec");
        r.use(11);
        Node* type = N("Type", "", peek());
        specAdd(type, spec());
        specMore(type);
        specFinish(type);
        return type;
    }
    //@end

    //@rule spec_more
    // spec_more -> spec spec_more  |  ε
    void specMore(Node* type) {
        Rule r(this, "spec_more");
        if (!isTypeStart()) { r.use(13); return; }
        r.use(12);
        specAdd(type, spec());
        specMore(type);
    }
    //@end

    //@rule spec
    // spec -> storage | qualifier | base_type | struct_spec | enum_spec | TYPE_NAME
    Node* spec() {
        Rule r(this, "spec");
        const Token t = peek();
        if (t.type == TokenType::IDENTIFIER) { r.use(19); advance(); return N("Type", t.value, t); }
        const std::string& v = t.value;
        if (v == "typedef" || v == "extern" || v == "static" || v == "auto" || v == "register") { r.use(14); return storage(); }
        if (v == "const" || v == "volatile" || v == "inline") { r.use(15); return qualifier(); }
        if (v == "struct" || v == "union") { r.use(17); return structSpec(); }
        if (v == "enum") { r.use(18); return enumSpec(); }
        r.use(16);
        return baseType();
    }
    //@end

    //@rule storage
    // storage -> TYPEDEF | EXTERN | STATIC | AUTO | REGISTER
    Node* storage() {
        Rule r(this, "storage");
        const std::string& v = peek().value;
        r.use(v == "typedef" ? 20 : v == "extern" ? 21 : v == "static" ? 22 : v == "auto" ? 23 : 24);
        Token t = advance();
        return N("tok", t.value, t);
    }
    //@end

    //@rule qualifier
    // qualifier -> CONST | VOLATILE | INLINE
    Node* qualifier() {
        Rule r(this, "qualifier");
        const std::string& v = peek().value;
        r.use(v == "const" ? 25 : v == "volatile" ? 26 : 27);
        Token t = advance();
        return N("tok", t.value, t);
    }
    //@end

    //@rule base_type
    // base_type -> VOID | CHAR | SHORT | INT | LONG | FLOAT | DOUBLE | SIGNED | UNSIGNED
    Node* baseType() {
        Rule r(this, "base_type");
        static const char* names[] = {"void", "char", "short", "int", "long", "float", "double", "signed", "unsigned"};
        int k = 0;
        while (k < 9 && peek().value != names[k]) k++;
        r.use(28 + k);
        Token t = advance();
        return N("tok", t.value, t);
    }
    //@end

    //@rule struct_spec
    // struct_spec -> su_kw su_rest
    Node* structSpec() {
        Rule r(this, "struct_spec");
        r.use(37);
        Token kw = suKw();
        return suRest(kw);
    }
    //@end

    //@rule su_kw
    // su_kw -> STRUCT | UNION
    Token suKw() {
        Rule r(this, "su_kw");
        r.use(checkKw("struct") ? 38 : 39);
        return advance();
    }
    //@end

    //@rule su_rest
    // su_rest -> ID su_body_opt  |  su_body        (a named or an anonymous struct)
    Node* suRest(const Token& kw) {
        Rule r(this, "su_rest");
        if (check(TokenType::IDENTIFIER)) {
            r.use(40);
            Token name = advance();
            Node* t = N("Type", kw.value + " " + name.value, kw);
            suBodyOpt(t);
            return t;
        }
        r.use(41);
        if (!check(TokenType::LBRACE)) error("Expected a name or '{' after '" + kw.value + "'.");
        Node* t = N("Type", kw.value, kw);
        t->add(suBody());
        return t;
    }
    //@end

    //@rule su_body_opt
    // su_body_opt -> su_body  |  ε                 (ε: a reference to a struct defined elsewhere)
    void suBodyOpt(Node* t) {
        Rule r(this, "su_body_opt");
        if (!check(TokenType::LBRACE)) { r.use(43); return; }
        r.use(42);
        t->add(suBody());
    }
    //@end

    //@rule su_body
    // su_body -> '{' member_list '}'
    Node* suBody() {
        Rule r(this, "su_body");
        r.use(44);
        Token open = expect(TokenType::LBRACE, "Expected '{'.");
        Node* m = N("Members", "", open);
        memberList(m);
        expect(TokenType::RBRACE, "Expected '}' after the members.");
        return m;
    }
    //@end

    //@rule member_list
    // member_list -> member member_list  |  ε
    void memberList(Node* m) {
        Rule r(this, "member_list");
        if (check(TokenType::RBRACE) || atEnd()) { r.use(46); return; }
        r.use(45);
        m->add(member());
        memberList(m);
    }
    //@end

    //@rule member
    // member -> decl_spec declarator dims member_more ';'
    Node* member() {
        Rule r(this, "member");
        if (!isTypeStart()) error("Expected a member declaration (a type such as 'int').");
        r.use(47);
        Node* type = declSpec();
        Node* d = N("VarDecl", "", type->line, type->col);
        Node* v = declarator();
        dims(v);
        d->add(v);
        memberMore(d);
        expect(TokenType::SEMICOLON, "Expected ';' after the member.");
        d->add(type);
        return d;
    }
    //@end

    //@rule member_more
    // member_more -> ',' declarator dims member_more  |  ε
    void memberMore(Node* d) {
        Rule r(this, "member_more");
        if (!check(TokenType::COMMA)) { r.use(49); return; }
        r.use(48);
        advance();
        Node* v = declarator();
        dims(v);
        d->add(v);
        memberMore(d);
    }
    //@end

    //@rule enum_spec
    // enum_spec -> ENUM enum_rest
    Node* enumSpec() {
        Rule r(this, "enum_spec");
        r.use(50);
        Token kw = advance();
        return enumRest(kw);
    }
    //@end

    //@rule enum_rest
    // enum_rest -> ID enum_body_opt  |  enum_body
    Node* enumRest(const Token& kw) {
        Rule r(this, "enum_rest");
        if (check(TokenType::IDENTIFIER)) {
            r.use(51);
            Token name = advance();
            Node* t = N("Type", "enum " + name.value, kw);
            enumBodyOpt(t);
            return t;
        }
        r.use(52);
        if (!check(TokenType::LBRACE)) error("Expected a name or '{' after 'enum'.");
        Node* t = N("Type", "enum", kw);
        t->add(enumBody());
        return t;
    }
    //@end

    //@rule enum_body_opt
    // enum_body_opt -> enum_body  |  ε
    void enumBodyOpt(Node* t) {
        Rule r(this, "enum_body_opt");
        if (!check(TokenType::LBRACE)) { r.use(54); return; }
        r.use(53);
        t->add(enumBody());
    }
    //@end

    //@rule enum_body
    // enum_body -> '{' enumerator enum_more '}'
    Node* enumBody() {
        Rule r(this, "enum_body");
        r.use(55);
        Token open = expect(TokenType::LBRACE, "Expected '{'.");
        Node* e = N("Enumerators", "", open);
        e->add(enumerator());
        enumMore(e);
        expect(TokenType::RBRACE, "Expected '}' after the enumerators.");
        return e;
    }
    //@end

    //@rule enum_more
    // enum_more -> ',' enum_tail  |  ε
    void enumMore(Node* e) {
        Rule r(this, "enum_more");
        if (!check(TokenType::COMMA)) { r.use(57); return; }
        r.use(56);
        advance();
        enumTail(e);
    }
    //@end

    //@rule enum_tail
    // enum_tail -> enumerator enum_more  |  ε        (ε: a trailing comma before '}')
    void enumTail(Node* e) {
        Rule r(this, "enum_tail");
        if (check(TokenType::RBRACE)) { r.use(59); return; }
        r.use(58);
        e->add(enumerator());
        enumMore(e);
    }
    //@end

    //@rule enumerator
    // enumerator -> ID enum_val
    Node* enumerator() {
        Rule r(this, "enumerator");
        r.use(60);
        Token name = expect(TokenType::IDENTIFIER, "Expected an enumerator name.");
        Node* n = N("Enumerator", name.value, name);
        Node* v = enumVal();
        if (v) n->add(v);
        return n;
    }
    //@end

    //@rule enum_val
    // enum_val -> '=' cond_expr  |  ε
    Node* enumVal() {
        Rule r(this, "enum_val");
        if (!check(TokenType::ASSIGN)) { r.use(62); return nullptr; }
        r.use(61);
        advance();
        return condExpr();
    }
    //@end

    //@rule declarator
    // declarator -> '*' ptr_qual declarator  |  ID       (int **p: two stars, then the name)
    Node* declarator() {
        Rule r(this, "declarator");
        if (check(TokenType::STAR)) {
            r.use(63);
            advance();
            ptrQual();
            Node* d = declarator();
            d->ptr++;
            return d;
        }
        r.use(64);
        if (check(TokenType::LPAREN)) error("Function pointers and parenthesised declarators are not supported.");
        Token name = expect(TokenType::IDENTIFIER, "Expected a name in the declaration.");
        return N("Var", name.value, name);
    }
    //@end

    //@rule ptr_qual
    // ptr_qual -> qualifier ptr_qual  |  ε          (int * const p)
    void ptrQual() {
        Rule r(this, "ptr_qual");
        if (!(checkKw("const") || checkKw("volatile"))) { r.use(66); return; }
        r.use(65);
        qualifier();
        ptrQual();
    }
    //@end

    //@rule dims
    // dims -> '[' dim_size ']' dims  |  ε           (int a[3][4])
    void dims(Node* v) {
        Rule r(this, "dims");
        if (!check(TokenType::LBRACKET)) { r.use(68); return; }
        r.use(67);
        Token open = advance();
        Node* d = N("Dim", "", open);
        Node* size = dimSize();
        if (size) d->add(size);
        expect(TokenType::RBRACKET, "Expected ']' after the array size.");
        v->add(d);
        dims(v);
    }
    //@end

    //@rule dim_size
    // dim_size -> cond_expr  |  ε                   (int a[] = {...}: size from the initialiser)
    Node* dimSize() {
        Rule r(this, "dim_size");
        if (check(TokenType::RBRACKET)) { r.use(70); return nullptr; }
        r.use(69);
        return condExpr();
    }
    //@end

    //@rule init_opt
    // init_opt -> '=' initializer  |  ε
    void initOpt(Node* v) {
        Rule r(this, "init_opt");
        if (!check(TokenType::ASSIGN)) { r.use(72); return; }
        r.use(71);
        Token eq = advance();
        v->add(N("Init", "", eq)->add(initializer()));
    }
    //@end

    //@rule initializer
    // initializer -> assign_expr  |  '{' init_items '}'
    Node* initializer() {
        Rule r(this, "initializer");
        if (!check(TokenType::LBRACE)) { r.use(73); return assignExpr(); }
        r.use(74);
        Token open = advance();
        Node* list = N("InitList", "", open);
        initItems(list);
        expect(TokenType::RBRACE, "Expected '}' at the end of the initialiser list.");
        return list;
    }
    //@end

    //@rule init_items
    // init_items -> initializer init_items_more  |  ε
    void initItems(Node* list) {
        Rule r(this, "init_items");
        if (check(TokenType::RBRACE)) { r.use(76); return; }
        r.use(75);
        list->add(initializer());
        initItemsMore(list);
    }
    //@end

    //@rule init_items_more
    // init_items_more -> ',' init_items  |  ε
    void initItemsMore(Node* list) {
        Rule r(this, "init_items_more");
        if (!check(TokenType::COMMA)) { r.use(78); return; }
        r.use(77);
        advance();
        initItems(list);
    }
    //@end

    //@rule init_more
    // init_more -> ',' declarator dims init_opt init_more  |  ε
    void initMore(Node* decl) {
        Rule r(this, "init_more");
        if (!check(TokenType::COMMA)) { r.use(80); return; }
        r.use(79);
        advance();
        Node* v = declarator();
        dims(v);
        initOpt(v);
        decl->add(v);
        initMore(decl);
    }
    //@end

    //@rule params
    // params -> VOID  |  param_list  |  ε
    // 'void' alone needs a second token of lookahead: "void )" versus "void *p"
    Node* params() {
        Rule r(this, "params");
        Node* ps = N("Params", "", 0, 0);
        if (checkKw("void") && check(TokenType::RPAREN, 1)) { r.use(81); advance(); return ps; }
        if (isTypeStart()) { r.use(82); paramList(ps); return ps; }
        r.use(83);
        return ps;
    }
    //@end

    //@rule param_list
    // param_list -> param param_more
    void paramList(Node* ps) {
        Rule r(this, "param_list");
        r.use(84);
        ps->add(param());
        paramMore(ps);
    }
    //@end

    //@rule param_more
    // param_more -> ',' param param_more  |  ',' ELLIPSIS  |  ε
    void paramMore(Node* ps) {
        Rule r(this, "param_more");
        if (!check(TokenType::COMMA)) { r.use(87); return; }
        if (check(TokenType::ELLIPSIS, 1)) { r.use(86); advance(); advance(); ps->text = "..."; return; }
        r.use(85);
        advance();
        ps->add(param());
        paramMore(ps);
    }
    //@end

    //@rule param
    // param -> decl_spec param_decl
    Node* param() {
        Rule r(this, "param");
        if (!isTypeStart()) error("Expected a parameter type.");
        r.use(88);
        Node* type = declSpec();
        Node* p = paramDecl(type);
        p->kids.insert(p->kids.begin(), type);
        return p;
    }
    //@end

    //@rule param_decl
    // param_decl -> '*' ptr_qual param_decl  |  ID dims  |  dims       (the name is optional in a prototype)
    Node* paramDecl(Node* type) {
        Rule r(this, "param_decl");
        if (check(TokenType::STAR)) {
            r.use(89);
            advance();
            ptrQual();
            Node* p = paramDecl(type);
            p->ptr++;
            return p;
        }
        if (check(TokenType::IDENTIFIER)) {
            r.use(90);
            Token name = advance();
            Node* p = N("Param", name.value, name);
            dims(p);
            return p;
        }
        r.use(91);
        Node* p = N("Param", "", type->line, type->col);
        dims(p);
        return p;
    }
    //@end

    //@rule block
    // block -> '{' item_list '}'
    Node* block() {
        Rule r(this, "block");
        r.use(92);
        Token open = expect(TokenType::LBRACE, "Expected '{'.");
        Node* b = N("Block", "", open);
        itemList(b);
        expect(TokenType::RBRACE, "Expected '}'.");
        return b;
    }
    //@end

    //@rule item_list
    // item_list -> item item_list  |  ε             (ε when the next token is '}' or the end)
    void itemList(Node* b) {
        Rule r(this, "item_list");
        if (check(TokenType::RBRACE) || atEnd()) { r.use(94); return; }
        r.use(93);
        try {
            Node* s = item();
            if (s) b->add(s);
        } catch (const SyntaxError&) {
            synchronize(false);
            b->add(N("Empty", "", peek()));
        }
        itemList(b);
    }
    //@end

    //@rule item
    // item -> local_decl  |  stmt                  (a type or typedef name starts a declaration)
    Node* item() {
        Rule r(this, "item");
        if (isTypeStart()) { r.use(95); return localDecl(); }
        r.use(96);
        return stmt();
    }
    //@end

    //@rule local_decl
    // local_decl -> decl_spec local_rest
    Node* localDecl() {
        Rule r(this, "local_decl");
        r.use(97);
        Node* type = declSpec();
        return localRest(type);
    }
    //@end

    //@rule local_rest
    // local_rest -> ';'  |  declarator local_tail
    Node* localRest(Node* type) {
        Rule r(this, "local_rest");
        if (check(TokenType::SEMICOLON)) {
            r.use(98);
            advance();
            return N("VarDecl", "", type->line, type->col)->add(type);
        }
        r.use(99);
        Node* d = declarator();
        return localTail(type, d);
    }
    //@end

    //@rule local_tail
    // local_tail -> '(' params ')' ';'                a function prototype inside a function
    //             | dims init_opt init_more ';'       local variables
    Node* localTail(Node* type, Node* d) {
        Rule r(this, "local_tail");
        if (check(TokenType::LPAREN)) {
            r.use(219);
            advance();
            Node* ps = params();
            expect(TokenType::RPAREN, "Expected ')' after the parameters.");
            expect(TokenType::SEMICOLON, "Expected ';' after the prototype (functions cannot be defined inside functions).");
            Node* fn = N("FuncProto", d->text, d->line, d->col);
            fn->ptr = d->ptr;
            return fn->add(type)->add(ps);
        }
        r.use(220);
        Node* decl = N("VarDecl", "", type->line, type->col);
        dims(d);
        initOpt(d);
        decl->add(d);
        initMore(decl);
        expect(TokenType::SEMICOLON, "Expected ';' after the declaration.");
        decl->add(type);
        registerTypedefs(decl);
        return decl;
    }
    //@end

    //@rule stmt
    // stmt -> block | ';' | expr ';' | IF '(' expr ')' stmt else_part | WHILE '(' expr ')' stmt
    //       | DO stmt WHILE '(' expr ')' ';' | FOR '(' for_init opt_expr ';' opt_expr ')' stmt
    //       | SWITCH '(' expr ')' stmt | CASE cond_expr ':' stmt | DEFAULT ':' stmt
    //       | RETURN opt_expr ';' | BREAK ';' | CONTINUE ';' | GOTO ID ';' | ID ':' stmt
    // The first token decides the alternative (the FIRST sets are disjoint);
    // only 'ID :' (a label) needs the second token.
    Node* stmt() {
        Rule r(this, "stmt");
        const Token start = peek();
        if (check(TokenType::SEMICOLON)) { r.use(101); advance(); return N("Empty", "", start); }
        if (check(TokenType::LBRACE)) { r.use(100); return block(); }
        if (checkKw("if")) {
            r.use(103);
            advance();
            expect(TokenType::LPAREN, "Expected '(' after 'if'.");
            Node* cond = expr();
            expect(TokenType::RPAREN, "Expected ')' after the condition.");
            Node* then = stmt();
            Node* els = elsePart();
            Node* n = N("If", els ? "else" : "", start);
            n->add(cond)->add(then);
            if (els) n->add(els);
            return n;
        }
        if (checkKw("while")) {
            r.use(104);
            advance();
            expect(TokenType::LPAREN, "Expected '(' after 'while'.");
            Node* cond = expr();
            expect(TokenType::RPAREN, "Expected ')' after the condition.");
            Node* body = stmt();
            return N("While", "", start)->add(cond)->add(body);
        }
        if (checkKw("do")) {
            r.use(105);
            advance();
            Node* body = stmt();
            expectKw("while", "Expected 'while' after the body of 'do'.");
            expect(TokenType::LPAREN, "Expected '(' after 'while'.");
            Node* cond = expr();
            expect(TokenType::RPAREN, "Expected ')' after the condition.");
            expect(TokenType::SEMICOLON, "Expected ';' after 'do ... while (...)'.");
            return N("DoWhile", "", start)->add(body)->add(cond);
        }
        if (checkKw("for")) {
            r.use(106);
            advance();
            expect(TokenType::LPAREN, "Expected '(' after 'for'.");
            Node* init = forInit();
            Node* cond = optExpr();
            expect(TokenType::SEMICOLON, "Expected ';' after the loop condition.");
            Node* stepE = optExpr();
            expect(TokenType::RPAREN, "Expected ')' after the loop header.");
            Node* body = stmt();
            return N("For", "", start)->add(init)->add(cond)->add(stepE)->add(body);
        }
        if (checkKw("switch")) {
            r.use(107);
            advance();
            expect(TokenType::LPAREN, "Expected '(' after 'switch'.");
            Node* e = expr();
            expect(TokenType::RPAREN, "Expected ')' after the switch expression.");
            Node* body = stmt();
            return N("Switch", "", start)->add(e)->add(body);
        }
        if (checkKw("case")) {
            r.use(108);
            advance();
            Node* v = condExpr();
            expect(TokenType::COLON, "Expected ':' after the case value.");
            Node* s = stmt();
            return N("Case", "", start)->add(v)->add(s);
        }
        if (checkKw("default")) {
            r.use(109);
            advance();
            expect(TokenType::COLON, "Expected ':' after 'default'.");
            return N("Default", "", start)->add(stmt());
        }
        if (checkKw("return")) {
            r.use(110);
            advance();
            Node* v = optExpr();
            expect(TokenType::SEMICOLON, "Expected ';' after 'return'.");
            return N("Return", "", start)->add(v);
        }
        if (checkKw("break")) { r.use(111); advance(); expect(TokenType::SEMICOLON, "Expected ';' after 'break'."); return N("Break", "", start); }
        if (checkKw("continue")) { r.use(112); advance(); expect(TokenType::SEMICOLON, "Expected ';' after 'continue'."); return N("Continue", "", start); }
        if (checkKw("goto")) {
            r.use(113);
            advance();
            Token label = expect(TokenType::IDENTIFIER, "Expected a label name after 'goto'.");
            expect(TokenType::SEMICOLON, "Expected ';' after 'goto'.");
            return N("Goto", label.value, start);
        }
        if (check(TokenType::IDENTIFIER) && check(TokenType::COLON, 1)) {      // two tokens of lookahead
            r.use(114);
            Token name = advance();
            advance();
            return N("Label", name.value, name)->add(stmt());
        }
        if (checkKw("else")) error("'else' without a matching 'if'.");
        if (isTypeStart()) error("A declaration is not allowed here (put it in a block: { ... }).");
        r.use(102);
        Node* e = expr();
        expect(TokenType::SEMICOLON, "Expected ';' after the expression.");
        return N("ExprStmt", "", start)->add(e);
    }
    //@end

    //@rule else_part
    // else_part -> ELSE stmt  |  ε
    // Dangling else: taking the ELSE greedily binds it to the NEAREST if.
    Node* elsePart() {
        Rule r(this, "else_part");
        if (!checkKw("else")) { r.use(116); return nullptr; }
        r.use(115);
        advance();
        return stmt();
    }
    //@end

    //@rule for_init
    // for_init -> local_decl  |  expr ';'  |  ';'
    Node* forInit() {
        Rule r(this, "for_init");
        if (isTypeStart()) { r.use(117); return localDecl(); }
        if (check(TokenType::SEMICOLON)) { r.use(119); advance(); return N("Empty", "", 0, 0); }
        r.use(118);
        const Token start = peek();
        Node* e = N("ExprStmt", "", start)->add(expr());
        expect(TokenType::SEMICOLON, "Expected ';' after the loop initialisation.");
        return e;
    }
    //@end

    //@rule opt_expr
    // opt_expr -> expr  |  ε                        (ε when the next token is ';' or ')')
    Node* optExpr() {
        Rule r(this, "opt_expr");
        if (check(TokenType::SEMICOLON) || check(TokenType::RPAREN)) { r.use(121); return N("Empty", "", 0, 0); }
        r.use(120);
        return expr();
    }
    //@end

    //@rule expr
    // expr -> assign_expr expr_more              (the comma operator, lowest precedence)
    Node* expr() {
        Rule r(this, "expr");
        r.use(122);
        Node* left = assignExpr();
        return exprMore(left);
    }
    //@end

    //@rule expr_more
    // expr_more -> ',' assign_expr expr_more  |  ε
    Node* exprMore(Node* left) {
        Rule r(this, "expr_more");
        if (!check(TokenType::COMMA)) { r.use(124); return left; }
        r.use(123);
        Token op = advance();
        Node* right = assignExpr();
        return exprMore(N("Comma", ",", op)->add(left)->add(right));
    }
    //@end

    //@rule assign_expr
    // assign_expr -> cond_expr assign_rest
    // The left side is parsed as an expression; semantic analysis checks that it
    // is an lvalue (a variable, a[i], *p, s.x ...). Calling assign_expr again on the
    // right makes '=' RIGHT-associative:  a = b = 5  is  a = (b = 5).
    Node* assignExpr() {
        Rule r(this, "assign_expr");
        r.use(125);
        Node* left = condExpr();
        return assignRest(left);
    }
    //@end

    //@rule assign_rest
    // assign_rest -> assign_op assign_expr  |  ε
    Node* assignRest(Node* left) {
        Rule r(this, "assign_rest");
        TokenType t = peek().type;
        bool isAssign = t == TokenType::ASSIGN || (t >= TokenType::ADD_ASSIGN && t <= TokenType::SHR_ASSIGN);
        if (!isAssign) { r.use(127); return left; }
        r.use(126);
        Token op = assignOp();
        Node* right = assignExpr();
        return N("Assign", op.lexeme, op)->add(left)->add(right);
    }
    //@end

    //@rule assign_op
    // assign_op -> '=' | ADD_ASSIGN | SUB_ASSIGN | MUL_ASSIGN | DIV_ASSIGN | MOD_ASSIGN
    //            | AND_ASSIGN | OR_ASSIGN | XOR_ASSIGN | SHL_ASSIGN | SHR_ASSIGN
    Token assignOp() {
        Rule r(this, "assign_op");
        TokenType t = peek().type;
        r.use(t == TokenType::ASSIGN ? 128 : 129 + ((int)t - (int)TokenType::ADD_ASSIGN));
        return advance();
    }
    //@end

    //@rule cond_expr
    // cond_expr -> lor_expr cond_rest
    Node* condExpr() {
        Rule r(this, "cond_expr");
        r.use(139);
        Node* c = lorExpr();
        return condRest(c);
    }
    //@end

    //@rule cond_rest
    // cond_rest -> '?' expr ':' cond_expr  |  ε    (right-associative: a ? b : c ? d : e)
    Node* condRest(Node* c) {
        Rule r(this, "cond_rest");
        if (!check(TokenType::QUESTION)) { r.use(141); return c; }
        r.use(140);
        Token q = advance();
        Node* a = expr();
        expect(TokenType::COLON, "Expected ':' in the conditional expression.");
        Node* b = condExpr();
        return N("Cond", "?:", q)->add(c)->add(a)->add(b);
    }
    //@end

    // ---- the binary levels: X -> Y X_more,  X_more -> op Y X_more | ε  (left-associative)
    //@rule lor_expr
    // lor_expr -> land_expr lor_more
    Node* lorExpr() { Rule r(this, "lor_expr"); r.use(142); return lorMore(landExpr()); }
    //@end
    //@rule lor_more
    // lor_more -> OR land_expr lor_more  |  ε
    Node* lorMore(Node* left) {
        Rule r(this, "lor_more");
        if (!check(TokenType::OR)) { r.use(144); return left; }
        r.use(143);
        Token op = advance();
        return lorMore(bin(op, left, landExpr()));
    }
    //@end
    //@rule land_expr
    // land_expr -> bor_expr land_more
    Node* landExpr() { Rule r(this, "land_expr"); r.use(145); return landMore(borExpr()); }
    //@end
    //@rule land_more
    // land_more -> AND bor_expr land_more  |  ε
    Node* landMore(Node* left) {
        Rule r(this, "land_more");
        if (!check(TokenType::AND)) { r.use(147); return left; }
        r.use(146);
        Token op = advance();
        return landMore(bin(op, left, borExpr()));
    }
    //@end
    //@rule bor_expr
    // bor_expr -> bxor_expr bor_more
    Node* borExpr() { Rule r(this, "bor_expr"); r.use(148); return borMore(bxorExpr()); }
    //@end
    //@rule bor_more
    // bor_more -> '|' bxor_expr bor_more  |  ε
    Node* borMore(Node* left) {
        Rule r(this, "bor_more");
        if (!check(TokenType::PIPE)) { r.use(150); return left; }
        r.use(149);
        Token op = advance();
        return borMore(bin(op, left, bxorExpr()));
    }
    //@end
    //@rule bxor_expr
    // bxor_expr -> band_expr bxor_more
    Node* bxorExpr() { Rule r(this, "bxor_expr"); r.use(151); return bxorMore(bandExpr()); }
    //@end
    //@rule bxor_more
    // bxor_more -> '^' band_expr bxor_more  |  ε
    Node* bxorMore(Node* left) {
        Rule r(this, "bxor_more");
        if (!check(TokenType::CARET)) { r.use(153); return left; }
        r.use(152);
        Token op = advance();
        return bxorMore(bin(op, left, bandExpr()));
    }
    //@end
    //@rule band_expr
    // band_expr -> eq_expr band_more
    Node* bandExpr() { Rule r(this, "band_expr"); r.use(154); return bandMore(eqExpr()); }
    //@end
    //@rule band_more
    // band_more -> '&' eq_expr band_more  |  ε
    Node* bandMore(Node* left) {
        Rule r(this, "band_more");
        if (!check(TokenType::AMP)) { r.use(156); return left; }
        r.use(155);
        Token op = advance();
        return bandMore(bin(op, left, eqExpr()));
    }
    //@end
    //@rule eq_expr
    // eq_expr -> rel_expr eq_more
    Node* eqExpr() { Rule r(this, "eq_expr"); r.use(157); return eqMore(relExpr()); }
    //@end
    //@rule eq_more
    // eq_more -> EQ rel_expr eq_more  |  NE rel_expr eq_more  |  ε
    Node* eqMore(Node* left) {
        Rule r(this, "eq_more");
        if (!check(TokenType::EQUAL) && !check(TokenType::NOT_EQUAL)) { r.use(160); return left; }
        r.use(check(TokenType::EQUAL) ? 158 : 159);
        Token op = advance();
        return eqMore(bin(op, left, relExpr()));
    }
    //@end
    //@rule rel_expr
    // rel_expr -> shift_expr rel_more
    Node* relExpr() { Rule r(this, "rel_expr"); r.use(161); return relMore(shiftExpr()); }
    //@end
    //@rule rel_more
    // rel_more -> '<' shift_expr rel_more | '>' shift_expr rel_more
    //           | LE shift_expr rel_more  | GE shift_expr rel_more  |  ε
    Node* relMore(Node* left) {
        Rule r(this, "rel_more");
        TokenType t = peek().type;
        if (t != TokenType::LESS && t != TokenType::GREATER && t != TokenType::LESS_EQUAL && t != TokenType::GREATER_EQUAL) { r.use(166); return left; }
        r.use(t == TokenType::LESS ? 162 : t == TokenType::GREATER ? 163 : t == TokenType::LESS_EQUAL ? 164 : 165);
        Token op = advance();
        return relMore(bin(op, left, shiftExpr()));
    }
    //@end
    //@rule shift_expr
    // shift_expr -> add_expr shift_more
    Node* shiftExpr() { Rule r(this, "shift_expr"); r.use(167); return shiftMore(addExpr()); }
    //@end
    //@rule shift_more
    // shift_more -> SHL add_expr shift_more  |  SHR add_expr shift_more  |  ε
    Node* shiftMore(Node* left) {
        Rule r(this, "shift_more");
        if (!check(TokenType::SHL) && !check(TokenType::SHR)) { r.use(170); return left; }
        r.use(check(TokenType::SHL) ? 168 : 169);
        Token op = advance();
        return shiftMore(bin(op, left, addExpr()));
    }
    //@end
    //@rule add_expr
    // add_expr -> mul_expr add_more                 (textbook:  E -> T E')
    Node* addExpr() { Rule r(this, "add_expr"); r.use(171); return addMore(mulExpr()); }
    //@end
    //@rule add_more
    // add_more -> '+' mul_expr add_more  |  '-' mul_expr add_more  |  ε
    //                                               (textbook:  E' -> + T E' | eps)
    // `left` is an inherited attribute: the tree built so far. Wrapping it as the
    // left child before recursing makes + and - LEFT-associative: a-b-c = (a-b)-c.
    Node* addMore(Node* left) {
        Rule r(this, "add_more");
        if (!check(TokenType::PLUS) && !check(TokenType::MINUS)) { r.use(174); return left; }
        r.use(check(TokenType::PLUS) ? 172 : 173);
        Token op = advance();
        return addMore(bin(op, left, mulExpr()));
    }
    //@end
    //@rule mul_expr
    // mul_expr -> cast_expr mul_more                (textbook:  T -> F T')
    Node* mulExpr() { Rule r(this, "mul_expr"); r.use(175); return mulMore(castExpr()); }
    //@end
    //@rule mul_more
    // mul_more -> '*' cast_expr mul_more  |  '/' cast_expr mul_more  |  '%' cast_expr mul_more  |  ε
    Node* mulMore(Node* left) {
        Rule r(this, "mul_more");
        TokenType t = peek().type;
        if (t != TokenType::STAR && t != TokenType::SLASH && t != TokenType::PERCENT) { r.use(179); return left; }
        r.use(t == TokenType::STAR ? 176 : t == TokenType::SLASH ? 177 : 178);
        Token op = advance();
        return mulMore(bin(op, left, castExpr()));
    }
    //@end

    //@rule cast_expr
    // cast_expr -> '(' type_name ')' cast_expr  |  unary_expr
    // '(' followed by a type is a cast - two tokens of lookahead.
    Node* castExpr() {
        Rule r(this, "cast_expr");
        if (check(TokenType::LPAREN) && isTypeStart(1)) {
            r.use(180);
            Token open = advance();
            Node* t = typeName();
            expect(TokenType::RPAREN, "Expected ')' after the type in the cast.");
            Node* e = castExpr();
            return N("CastExpr", "", open)->add(t)->add(e);
        }
        r.use(181);
        return unaryExpr();
    }
    //@end

    //@rule unary_expr
    // unary_expr -> INC unary_expr | DEC unary_expr | unary_op cast_expr | SIZEOF sizeof_arg | postfix_expr
    Node* unaryExpr() {
        Rule r(this, "unary_expr");
        const Token t = peek();
        if (t.type == TokenType::INCREMENT || t.type == TokenType::DECREMENT) {
            r.use(t.type == TokenType::INCREMENT ? 182 : 183);
            advance();
            Node* x = unaryExpr();
            return N("IncDec", t.type == TokenType::INCREMENT ? "++x" : "--x", t)->add(x);
        }
        if (t.type == TokenType::MINUS || t.type == TokenType::PLUS || t.type == TokenType::NOT || t.type == TokenType::TILDE ||
            t.type == TokenType::STAR || t.type == TokenType::AMP) {
            r.use(184);
            Token op = unaryOp();
            Node* x = castExpr();
            if (op.type == TokenType::STAR) return N("Deref", "*", op)->add(x);
            if (op.type == TokenType::AMP) return N("AddrOf", "&", op)->add(x);
            return N("Unary", op.lexeme, op)->add(x);
        }
        if (checkKw("sizeof")) {
            r.use(185);
            advance();
            return sizeofArg(t);
        }
        r.use(186);
        return postfixExpr();
    }
    //@end

    //@rule unary_op
    // unary_op -> '-' | '+' | '!' | '~' | '*' | '&'
    Token unaryOp() {
        Rule r(this, "unary_op");
        TokenType t = peek().type;
        r.use(t == TokenType::MINUS ? 187 : t == TokenType::PLUS ? 188 : t == TokenType::NOT ? 189 : t == TokenType::TILDE ? 190 : t == TokenType::STAR ? 191 : 192);
        return advance();
    }
    //@end

    //@rule sizeof_arg
    // sizeof_arg -> '(' type_name ')'  |  unary_expr          (sizeof(int)  /  sizeof x)
    Node* sizeofArg(const Token& kw) {
        Rule r(this, "sizeof_arg");
        if (check(TokenType::LPAREN) && isTypeStart(1)) {
            r.use(193);
            advance();
            Node* t = typeName();
            expect(TokenType::RPAREN, "Expected ')' after the type.");
            return N("SizeofType", "sizeof", kw)->add(t);
        }
        r.use(194);
        return N("SizeofExpr", "sizeof", kw)->add(unaryExpr());
    }
    //@end

    //@rule type_name
    // type_name -> decl_spec abs_ptr                (int*, struct node*, unsigned char ...)
    Node* typeName() {
        Rule r(this, "type_name");
        r.use(195);
        Node* t = declSpec();
        t->ptr = absPtr();
        return t;
    }
    //@end

    //@rule abs_ptr
    // abs_ptr -> '*' abs_ptr  |  ε
    int absPtr() {
        Rule r(this, "abs_ptr");
        if (!check(TokenType::STAR)) { r.use(197); return 0; }
        r.use(196);
        advance();
        return 1 + absPtr();
    }
    //@end

    //@rule postfix_expr
    // postfix_expr -> primary postfix_more
    Node* postfixExpr() {
        Rule r(this, "postfix_expr");
        r.use(198);
        Node* p = primary();
        return postfixMore(p);
    }
    //@end

    //@rule postfix_more
    // postfix_more -> '[' expr ']' postfix_more | '(' args ')' postfix_more | '.' ID postfix_more
    //               | ARROW ID postfix_more | INC postfix_more | DEC postfix_more | ε
    Node* postfixMore(Node* base) {
        Rule r(this, "postfix_more");
        const Token t = peek();
        switch (t.type) {
            case TokenType::LBRACKET: {
                r.use(199);
                advance();
                Node* i = expr();
                expect(TokenType::RBRACKET, "Expected ']' after the index.");
                return postfixMore(N("Index", "[]", t)->add(base)->add(i));
            }
            case TokenType::LPAREN: {
                r.use(200);
                advance();
                Node* a = args();
                expect(TokenType::RPAREN, "Expected ')' after the arguments.");
                Node* call;
                if (base->kind == "Ident") call = N("Call", base->text, base->line, base->col)->add(a);
                else call = N("Call", "", t)->add(a)->add(base);          // not a plain name: reported by semantic analysis
                return postfixMore(call);
            }
            case TokenType::DOT: case TokenType::ARROW: {
                r.use(t.type == TokenType::DOT ? 201 : 202);
                advance();
                Token name = expect(TokenType::IDENTIFIER, "Expected a member name after '" + t.lexeme + "'.");
                return postfixMore(N(t.type == TokenType::DOT ? "Member" : "Arrow", name.value, t)->add(base));
            }
            case TokenType::INCREMENT: case TokenType::DECREMENT: {
                r.use(t.type == TokenType::INCREMENT ? 203 : 204);
                advance();
                return postfixMore(N("IncDec", t.type == TokenType::INCREMENT ? "x++" : "x--", base->line, base->col)->add(base));
            }
            default:
                r.use(205);
                return base;
        }
    }
    //@end

    //@rule primary
    // primary -> ID | INTLIT | FLOATLIT | CHARLIT | STRLIT str_more | '(' expr ')'
    Node* primary() {
        Rule r(this, "primary");
        const Token t = peek();
        switch (t.type) {
            case TokenType::IDENTIFIER: r.use(206); advance(); return N("Ident", t.value, t);
            case TokenType::INTEGER: r.use(207); advance(); return N("IntLit", t.value, t);
            case TokenType::FLOAT_NUMBER: r.use(208); advance(); return N("FloatLit", t.value, t);
            case TokenType::CHARACTER: r.use(209); advance(); return N("CharLit", t.value, t);
            case TokenType::STRING: {
                r.use(210);
                advance();
                Node* s = N("StrLit", t.value, t);
                strMore(s);
                return s;
            }
            case TokenType::LPAREN: {
                r.use(211);
                advance();
                Node* inner = expr();
                expect(TokenType::RPAREN, "Expected ')'.");
                return inner;                            // the parentheses only shaped the tree
            }
            default:
                if (isTypeStart()) error("Expected an expression (a type name cannot be used as a value).");
                error("Expected an expression.");
        }
    }
    //@end

    //@rule str_more
    // str_more -> STRLIT str_more  |  ε            ("abc" "def" is one string: "abcdef")
    void strMore(Node* s) {
        Rule r(this, "str_more");
        if (!check(TokenType::STRING)) { r.use(213); return; }
        r.use(212);
        s->text += advance().value;
        strMore(s);
    }
    //@end

    //@rule args
    // args -> arg_list  |  ε                        (ε when the next token is ')')
    Node* args() {
        Rule r(this, "args");
        Node* a = N("Args", "", 0, 0);
        if (check(TokenType::RPAREN)) { r.use(215); return a; }
        r.use(214);
        argList(a);
        return a;
    }
    //@end

    //@rule arg_list
    // arg_list -> assign_expr arg_more
    void argList(Node* a) {
        Rule r(this, "arg_list");
        r.use(216);
        a->add(assignExpr());
        argMore(a);
    }
    //@end

    //@rule arg_more
    // arg_more -> ',' assign_expr arg_more  |  ε
    void argMore(Node* a) {
        Rule r(this, "arg_more");
        if (!check(TokenType::COMMA)) { r.use(218); return; }
        r.use(217);
        advance();
        a->add(assignExpr());
        argMore(a);
    }
    //@end
};

GrammarInfo buildRd() {
    GrammarInfo g;
    g.name = "LL grammar (recursive descent)";
    g.kind = "LL";
    g.prods.push_back({});
    for (int i = 1; i < RD_RULE_COUNT; i++) {
        std::string s = RD_RULES[i];
        size_t arrow = s.find("->");
        Production p;
        std::string lhs = s.substr(0, arrow);
        while (!lhs.empty() && lhs.back() == ' ') lhs.pop_back();
        p.lhs = lhs;
        std::istringstream rest(s.substr(arrow + 2));
        std::string w;
        while (rest >> w) if (w != "ε") p.rhs.push_back(w);
        g.prods.push_back(p);
    }
    return g;
}

} // namespace

const GrammarInfo& rdGrammar() {
    static const GrammarInfo g = buildRd();
    return g;
}

RDResult handParse(const DynamicArray<Token>& tokens, CstArena& cst, bool record) {
    RDResult res;
    Parser p(tokens, cst, res);
    p.record = record;
    res.ast = p.parse();
    return res;
}
