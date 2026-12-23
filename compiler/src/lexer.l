%{
/* ============================================================================
 * lexer.l  -  FRONT END, PHASE 1: LEXICAL ANALYSIS  (Lex / Flex specification)
 * ----------------------------------------------------------------------------
 * Every rule is   REGULAR-EXPRESSION   { action }.
 * Flex converts all the regular expressions into ONE deterministic finite
 * automaton (regex -> NFA -> DFA -> minimised DFA) and generates lexer.cpp.
 * At each position the scanner takes the LONGEST match (maximal munch);
 * if two rules match the same length, the rule written FIRST wins.
 *
 * Keywords are NOT separate rules: every word matches the one {ID} rule and
 * its action looks the word up in the reserved-word HASH TABLE (keywords.h).
 * A word declared with typedef is returned as TYPE_NAME (the "lexer hack":
 * C's grammar needs to know whether  T * x;  declares x or multiplies).
 * Each token is returned to the Yacc parser AND stored in g_tokens, our own
 * DynamicArray (dynamic_array.h), so the front end can display the stream.
 * ========================================================================== */
#include <string>
#include <vector>
#include "ast.h"
#include "front.h"
#include "keywords.h"
#include "parser.hpp"

// The reserved-word table: one hash table shared by both lexers (33 C keywords).
const KeywordTable& keywordTable() {
    static const KeywordTable* table = [] {          // built once (thread-safe static init)
        KeywordTable* t = new KeywordTable;
        const KeywordInfo kws[] = {
            {"auto", AUTO, "AUTO"}, {"break", BREAK, "BREAK"}, {"case", CASE, "CASE"}, {"char", CHAR, "CHAR"},
            {"const", CONST, "CONST"}, {"continue", CONTINUE, "CONTINUE"}, {"default", DEFAULT, "DEFAULT"}, {"do", DO, "DO"},
            {"double", DOUBLE, "DOUBLE"}, {"else", ELSE, "ELSE"}, {"enum", ENUM, "ENUM"}, {"extern", EXTERN, "EXTERN"},
            {"float", FLOAT, "FLOAT"}, {"for", FOR, "FOR"}, {"goto", GOTO, "GOTO"}, {"if", IF, "IF"},
            {"inline", INLINE, "INLINE"}, {"int", INT, "INT"}, {"long", LONG, "LONG"}, {"register", REGISTER, "REGISTER"},
            {"return", RETURN, "RETURN"}, {"short", SHORT, "SHORT"}, {"signed", SIGNED, "SIGNED"}, {"sizeof", SIZEOF, "SIZEOF"},
            {"static", STATIC, "STATIC"}, {"struct", STRUCT, "STRUCT"}, {"switch", SWITCH, "SWITCH"}, {"typedef", TYPEDEF, "TYPEDEF"},
            {"union", UNION, "UNION"}, {"unsigned", UNSIGNED, "UNSIGNED"}, {"void", VOID, "VOID"}, {"volatile", VOLATILE, "VOLATILE"},
            {"while", WHILE, "WHILE"}};
        for (auto& k : kws) t->insert(k);
        return t;
    }();
    return *table;
}

int yycolumn = 1;
#define YY_USER_ACTION                                  \
    yylloc.first_line = yylloc.last_line = yylineno;    \
    yylloc.first_column = yycolumn;                     \
    yylloc.last_column = yycolumn + yyleng - 1;         \
    yycolumn += yyleng;

// every token is stored in our own DynamicArray (amortised O(1) pushBack)
static int tok(int code, const char* cls, const char* name) {
    g_tokens.pushBack(TokenRec{name, cls, yytext, yylloc.first_line, yylloc.first_column});
    yylval = g_arena.make("tok", yytext, yylloc.first_line, yylloc.first_column);
    return code;
}

static void lexError(const std::string& msg) {
    g_diags.push_back({"lexical", "error", yylloc.first_line, yylloc.first_column, msg});
}

// escape sequences: \n \t \r \a \b \f \v \\ \' \" \? \xHH \ooo
static std::string unescape(const char* s, size_t n) {
    std::string out;
    for (size_t i = 0; i < n; i++) {
        if (s[i] != '\\' || i + 1 >= n) { out += s[i]; continue; }
        char c = s[++i];
        switch (c) {
            case 'n': out += '\n'; break;
            case 't': out += '\t'; break;
            case 'r': out += '\r'; break;
            case 'a': out += '\a'; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'v': out += '\v'; break;
            case 'x': {
                int v = 0, k = 0;
                while (i + 1 < n && isxdigit((unsigned char)s[i + 1]) && k < 2) { char h = s[++i]; v = v * 16 + (isdigit((unsigned char)h) ? h - '0' : tolower(h) - 'a' + 10); k++; }
                out += (char)v; break;
            }
            default:
                if (c >= '0' && c <= '7') {
                    int v = c - '0', k = 1;
                    while (i + 1 < n && s[i + 1] >= '0' && s[i + 1] <= '7' && k < 3) { v = v * 8 + (s[++i] - '0'); k++; }
                    out += (char)v;
                } else out += c;
        }
    }
    return out;
}

static int intTok() {
    std::string err, v = intLiteralValue(yytext, err);
    if (!err.empty()) { lexError(err); return -1; }
    int r = tok(INTLIT, "literal", "INT_LITERAL");
    yylval->text = v;
    return r;
}
static int floatTok() {
    int r = tok(FLOATLIT, "literal", "FLOAT_LITERAL");
    std::string v = yytext;
    if (!v.empty() && strchr("fFlL", v.back())) v.pop_back();
    yylval->text = v;
    return r;
}
%}

%option noyywrap yylineno nounput noinput
%x COMMENT

DIGIT   [0-9]
LETTER  [A-Za-z_]
ID      {LETTER}({LETTER}|{DIGIT})*
EXP     [eE][+-]?{DIGIT}+
WS      [ \t\r\f\v]+

%%

"/*"                    { BEGIN(COMMENT); }
<COMMENT>"*/"           { BEGIN(INITIAL); }
<COMMENT>\n             { yycolumn = 1; }
<COMMENT>.              { }
<COMMENT><<EOF>>        { lexError("unterminated comment: '/*' has no matching '*/'"); BEGIN(INITIAL); return 0; }
"//".*                  { }
^[ \t]*"#".*            { g_tokens.pushBack(TokenRec{"PREPROCESSOR", "directive", yytext, yylloc.first_line, yylloc.first_column}); }

0[xX][0-9a-fA-F]+[uUlL]*                    { int r = intTok(); if (r >= 0) return r; }
{DIGIT}+"."{DIGIT}*{EXP}?[fFlL]?            { return floatTok(); }
"."{DIGIT}+{EXP}?[fFlL]?                    { return floatTok(); }
{DIGIT}+{EXP}[fFlL]?                        { return floatTok(); }
{DIGIT}+[uUlL]*                             { int r = intTok(); if (r >= 0) return r; }
{DIGIT}+{LETTER}({LETTER}|{DIGIT})*         { lexError(std::string("invalid suffix on number '") + yytext + "'"); }
{ID}                    {   /* one rule for every word; the reserved-word hash table decides */
                            int probes = 0;
                            const KeywordInfo* k = keywordTable().find(yytext, &probes);
                            g_lexStats.kwLookups++; g_lexStats.kwProbes += probes;
                            if (k) { g_lexStats.kwHits++; return tok(k->yaccToken, "keyword", k->name.c_str()); }
                            if (g_typedefNames.count(yytext)) return tok(TYPE_NAME, "identifier", "IDENTIFIER");
                            return tok(ID, "identifier", "IDENTIFIER");
                        }

\'(\\.|\\[0-7]{1,3}|\\x[0-9a-fA-F]{1,2}|[^\\'\n])\'   { int r = tok(CHARLIT, "literal", "CHAR_LITERAL"); yylval->text = unescape(yytext + 1, yyleng - 2); return r; }
\'\'                    { lexError("empty character constant ''"); }
\'(\\.|[^\\'\n])+\'     { lexError(std::string("multi-character character constant ") + yytext); }
\'(\\.|[^\\'\n])*       { lexError("unterminated character constant"); }
\"(\\.|[^\\"\n])*\"     { int r = tok(STRLIT, "literal", "STRING_LITERAL"); yylval->text = unescape(yytext + 1, yyleng - 2); return r; }
\"(\\.|[^\\"\n])*       { lexError("unterminated string literal"); }

"<<="                   { return tok(SHL_ASSIGN, "operator", "SHL_ASSIGN"); }
">>="                   { return tok(SHR_ASSIGN, "operator", "SHR_ASSIGN"); }
"..."                   { return tok(ELLIPSIS, "operator", "ELLIPSIS"); }
"++"                    { return tok(INC, "operator", "INCREMENT"); }
"--"                    { return tok(DEC, "operator", "DECREMENT"); }
"=="                    { return tok(EQ, "operator", "EQUAL"); }
"!="                    { return tok(NE, "operator", "NOT_EQUAL"); }
"<="                    { return tok(LE, "operator", "LESS_EQUAL"); }
">="                    { return tok(GE, "operator", "GREATER_EQUAL"); }
"&&"                    { return tok(AND, "operator", "AND"); }
"||"                    { return tok(OR, "operator", "OR"); }
"<<"                    { return tok(SHL, "operator", "SHL"); }
">>"                    { return tok(SHR, "operator", "SHR"); }
"->"                    { return tok(ARROW, "operator", "ARROW"); }
"+="                    { return tok(ADD_ASSIGN, "operator", "ADD_ASSIGN"); }
"-="                    { return tok(SUB_ASSIGN, "operator", "SUB_ASSIGN"); }
"*="                    { return tok(MUL_ASSIGN, "operator", "MUL_ASSIGN"); }
"/="                    { return tok(DIV_ASSIGN, "operator", "DIV_ASSIGN"); }
"%="                    { return tok(MOD_ASSIGN, "operator", "MOD_ASSIGN"); }
"&="                    { return tok(AND_ASSIGN, "operator", "AND_ASSIGN"); }
"|="                    { return tok(OR_ASSIGN, "operator", "OR_ASSIGN"); }
"^="                    { return tok(XOR_ASSIGN, "operator", "XOR_ASSIGN"); }
"+"                     { return tok('+', "operator", "PLUS"); }
"-"                     { return tok('-', "operator", "MINUS"); }
"*"                     { return tok('*', "operator", "STAR"); }
"/"                     { return tok('/', "operator", "SLASH"); }
"%"                     { return tok('%', "operator", "PERCENT"); }
"<"                     { return tok('<', "operator", "LESS"); }
">"                     { return tok('>', "operator", "GREATER"); }
"="                     { return tok('=', "operator", "ASSIGN"); }
"!"                     { return tok('!', "operator", "NOT"); }
"&"                     { return tok('&', "operator", "AMP"); }
"|"                     { return tok('|', "operator", "PIPE"); }
"^"                     { return tok('^', "operator", "CARET"); }
"~"                     { return tok('~', "operator", "TILDE"); }
"?"                     { return tok('?', "operator", "QUESTION"); }
":"                     { return tok(':', "operator", "COLON"); }
"."                     { return tok('.', "operator", "DOT"); }
"("                     { return tok('(', "punctuation", "LPAREN"); }
")"                     { return tok(')', "punctuation", "RPAREN"); }
"{"                     { return tok('{', "punctuation", "LBRACE"); }
"}"                     { return tok('}', "punctuation", "RBRACE"); }
"["                     { return tok('[', "punctuation", "LBRACKET"); }
"]"                     { return tok(']', "punctuation", "RBRACKET"); }
";"                     { return tok(';', "punctuation", "SEMICOLON"); }
","                     { return tok(',', "punctuation", "COMMA"); }

\n                      { yycolumn = 1; }
{WS}                    { }
.                       { lexError(std::string("invalid character '") + yytext + "'"); }

%%
