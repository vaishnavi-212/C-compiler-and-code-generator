// ============================================================================
// hand_lexer.cpp - FRONT END, PHASE 1 (hand-written mode): LEXICAL ANALYSIS
// ----------------------------------------------------------------------------
// A hand-coded DFA. Each readX() function is one family of DFA states and the
// switch on the current character is the transition function.
//   * peek(k) looks ahead without consuming, advance() consumes one character;
//     '\0' is the end-of-input sentinel, so nothing reads out of bounds
//   * maximal munch: '<' then '<' then '=' is ONE token '<<=' (readOperator)
//   * words: read the whole word first, then ask the reserved-word HASH TABLE
//     (keywords.h) whether it is a keyword - so "integer" is one identifier
//   * numbers: decimal, octal (017), hexadecimal (0x1F), suffixes u/l,
//     floats with a fraction and/or an exponent (1.5, .5, 2e10, 3.0f)
//   * tokens are stored in DynamicArray<Token>: amortised O(1) pushBack
// Time O(n): the position only moves forward, one character at a time.
// ============================================================================
#include <cctype>
#include <cstdlib>
#include <cstring>
#include "front.h"
#include "hand_front.h"
#include "keywords.h"

const char* tokenTypeName(TokenType t) {
    static const char* names[] = {"KEYWORD", "IDENTIFIER", "INTEGER", "FLOAT_NUMBER", "CHARACTER", "STRING",
        "PLUS", "MINUS", "STAR", "SLASH", "PERCENT", "ASSIGN", "EQUAL", "NOT_EQUAL", "LESS", "LESS_EQUAL",
        "GREATER", "GREATER_EQUAL", "AND", "OR", "NOT", "INCREMENT", "DECREMENT",
        "AMP", "PIPE", "CARET", "TILDE", "SHL", "SHR", "QUESTION", "COLON", "DOT", "ARROW", "ELLIPSIS",
        "ADD_ASSIGN", "SUB_ASSIGN", "MUL_ASSIGN", "DIV_ASSIGN", "MOD_ASSIGN", "AND_ASSIGN", "OR_ASSIGN", "XOR_ASSIGN", "SHL_ASSIGN", "SHR_ASSIGN",
        "LPAREN", "RPAREN", "LBRACE", "RBRACE", "LBRACKET", "RBRACKET", "SEMICOLON", "COMMA", "PREPROCESSOR", "UNKNOWN", "END_OF_FILE"};
    return names[(int)t];
}

// decoded value of an integer literal ("0x1F" -> "31", "017" -> "15", "10u" -> "10")
std::string intLiteralValue(const std::string& lexeme, std::string& err) {
    std::string d = lexeme;
    while (!d.empty() && strchr("uUlL", d.back())) d.pop_back();
    if (d.size() > 1 && d[0] == '0' && d[1] != 'x' && d[1] != 'X')
        for (char c : d) if (c == '8' || c == '9') { err = "invalid digit '" + std::string(1, c) + "' in octal constant '" + lexeme + "'"; return "0"; }
    unsigned long long v = strtoull(d.c_str(), nullptr, 0);
    if (v > 0xffffffffULL) err = "integer constant '" + lexeme + "' is too large for 32 bits";
    return std::to_string(v);
}

namespace {

class Lexer {
public:
    Lexer(const std::string& src, DynamicArray<Token>& out) : source(src), tokens(out) {}

    //@scan tokenize
    void tokenize() {
        while (peek() != '\0') {
            char c = peek();
            if (c == '\n') { advance(); continue; }
            if (isspace((unsigned char)c)) { advance(); continue; }
            if (c == '/' && (peek(1) == '/' || peek(1) == '*')) { skipComment(); continue; }
            startLine = line; startCol = col; startPos = position;
            if (c == '#' && atLineStart()) { readDirective(); continue; }
            if (isalpha((unsigned char)c) || c == '_') { readIdentifier(); continue; }
            if (isdigit((unsigned char)c) || (c == '.' && isdigit((unsigned char)peek(1)))) { readNumber(); continue; }
            if (c == '"') { readString(); continue; }
            if (c == '\'') { readCharacter(); continue; }
            readOperator();
        }
        startLine = line; startCol = col;
        Token eof; eof.type = TokenType::END_OF_FILE; eof.value = eof.lexeme = "EOF"; eof.line = line; eof.col = col;
        tokens.pushBack(eof);
    }
    //@end

private:
    const std::string& source;
    DynamicArray<Token>& tokens;
    int position = 0, line = 1, col = 1;
    int startLine = 1, startCol = 1, startPos = 0;

    char peek(int offset = 0) const {
        if (position + offset >= (int)source.size()) return '\0';
        return source[position + offset];
    }
    char advance() {
        if (position >= (int)source.size()) return '\0';
        char c = source[position++];
        if (c == '\n') { line++; col = 1; } else col++;
        return c;
    }
    bool atLineStart() const {
        for (int i = position - 1; i >= 0 && source[i] != '\n'; i--) if (!isspace((unsigned char)source[i])) return false;
        return true;
    }
    void addToken(TokenType type, const std::string& value) {
        Token t; t.type = type; t.value = value; t.line = startLine; t.col = startCol;
        t.lexeme = source.substr(startPos, position - startPos);
        tokens.pushBack(t);
        static const char* cls[] = {"keyword", "identifier", "literal", "literal", "literal", "literal"};
        std::string c = (int)type <= 5 ? cls[(int)type] : type == TokenType::PREPROCESSOR ? "directive"
                      : (type >= TokenType::LPAREN && type <= TokenType::COMMA) ? "punctuation" : "operator";
        g_tokens.pushBack(TokenRec{tokenTypeName(type), c, t.lexeme, t.line, t.col});
    }
    void error(const std::string& msg) { g_diags.push_back({"lexical", "error", startLine, startCol, msg}); }

    //@scan skipComment
    void skipComment() {
        int l = line, c = col;
        advance();
        if (advance() == '/') { while (peek() != '\n' && peek() != '\0') advance(); return; }
        while (true) {                                   // block comment
            if (peek() == '\0') { g_diags.push_back({"lexical", "error", l, c, "unterminated comment: '/*' has no matching '*/'"}); return; }
            if (peek() == '*' && peek(1) == '/') { advance(); advance(); return; }
            advance();
        }
    }
    //@end
    //@scan readDirective
    void readDirective() {                               // already handled by the preprocessor: recorded, not parsed
        while (peek() != '\n' && peek() != '\0') advance();
        addToken(TokenType::PREPROCESSOR, source.substr(startPos, position - startPos));
    }
    //@end
    //@scan readIdentifier
    void readIdentifier() {
        std::string word;
        while (isalnum((unsigned char)peek()) || peek() == '_') word += advance();
        int probes = 0;
        g_lexStats.kwLookups++;
        const KeywordInfo* k = keywordTable().find(word, &probes);   // reserved-word hash table
        g_lexStats.kwProbes += probes;
        if (k) { g_lexStats.kwHits++; addToken(TokenType::KEYWORD, word); }
        else addToken(TokenType::IDENTIFIER, word);
    }
    //@end
    //@scan readNumber
    void readNumber() {
        std::string number;
        bool isFloat = false;
        if (peek() == '0' && (peek(1) == 'x' || peek(1) == 'X') && isxdigit((unsigned char)peek(2))) {     // hexadecimal
            number += advance(); number += advance();
            while (isxdigit((unsigned char)peek())) number += advance();
        } else {
            while (isdigit((unsigned char)peek())) number += advance();
            if (peek() == '.') {                                         // fraction (1.5  1.  .5)
                isFloat = true;
                number += advance();
                while (isdigit((unsigned char)peek())) number += advance();
            }
            if ((peek() == 'e' || peek() == 'E') &&
                (isdigit((unsigned char)peek(1)) || ((peek(1) == '+' || peek(1) == '-') && isdigit((unsigned char)peek(2))))) {   // exponent
                isFloat = true;
                number += advance();
                if (peek() == '+' || peek() == '-') number += advance();
                while (isdigit((unsigned char)peek())) number += advance();
            }
        }
        std::string value = number;
        if (isFloat) { if (strchr("fFlL", peek())) advance(); }          // 3.0f
        else while (strchr("uUlL", peek()) && peek()) advance();           // 10u  10UL
        if (isalnum((unsigned char)peek()) || peek() == '_') {           // 12abc: a number cannot run into letters
            std::string bad = source.substr(startPos, position - startPos);
            while (isalnum((unsigned char)peek()) || peek() == '_') bad += advance();
            error("invalid suffix on number '" + bad + "'");
            return;
        }
        if (!isFloat) {
            std::string err;
            value = intLiteralValue(source.substr(startPos, position - startPos), err);
            if (!err.empty()) { error(err); return; }
        }
        addToken(isFloat ? TokenType::FLOAT_NUMBER : TokenType::INTEGER, value);
    }
    //@end
    //@scan escape
    char escape() {                                      // after a backslash
        char c = advance();
        switch (c) {
            case 'n': return '\n';
            case 't': return '\t';
            case 'r': return '\r';
            case 'a': return '\a';
            case 'b': return '\b';
            case 'f': return '\f';
            case 'v': return '\v';
            case 'x': {                                  // \x41
                int v = 0, n = 0;
                while (isxdigit((unsigned char)peek()) && n < 2) { char h = advance(); v = v * 16 + (isdigit((unsigned char)h) ? h - '0' : (tolower(h) - 'a' + 10)); n++; }
                return (char)v;
            }
            default:
                if (c >= '0' && c <= '7') {              // \0  \101  (octal)
                    int v = c - '0', n = 1;
                    while (peek() >= '0' && peek() <= '7' && n < 3) { v = v * 8 + (advance() - '0'); n++; }
                    return (char)v;
                }
                return c;                                // \\ \' \" \? and anything else
        }
    }
    //@end
    //@scan readString
    void readString() {
        advance();                                       // opening "
        std::string value;
        while (peek() != '"') {
            if (peek() == '\n' || peek() == '\0') { error("unterminated string literal"); return; }
            if (peek() == '\\') { advance(); value += escape(); } else value += advance();
        }
        advance();                                       // closing "
        addToken(TokenType::STRING, value);
    }
    //@end
    //@scan readCharacter
    void readCharacter() {
        advance();                                       // opening '
        std::string value;
        while (peek() != '\'') {
            if (peek() == '\n' || peek() == '\0') { error("unterminated character constant"); return; }
            if (peek() == '\\') { advance(); value += escape(); } else value += advance();
        }
        advance();
        if (value.size() != 1) { error(value.empty() ? "empty character constant ''" : "multi-character character constant '" + value + "'"); return; }
        addToken(TokenType::CHARACTER, value);
    }
    //@end
    //@scan readOperator
    // Maximal munch: try the longest operator first (3 characters, then 2, then 1).
    void readOperator() {
        struct Op { const char* s; TokenType t; };
        static const Op ops[] = {
            {"<<=", TokenType::SHL_ASSIGN}, {">>=", TokenType::SHR_ASSIGN}, {"...", TokenType::ELLIPSIS},
            {"++", TokenType::INCREMENT}, {"--", TokenType::DECREMENT}, {"==", TokenType::EQUAL}, {"!=", TokenType::NOT_EQUAL},
            {"<=", TokenType::LESS_EQUAL}, {">=", TokenType::GREATER_EQUAL}, {"&&", TokenType::AND}, {"||", TokenType::OR},
            {"<<", TokenType::SHL}, {">>", TokenType::SHR}, {"->", TokenType::ARROW},
            {"+=", TokenType::ADD_ASSIGN}, {"-=", TokenType::SUB_ASSIGN}, {"*=", TokenType::MUL_ASSIGN}, {"/=", TokenType::DIV_ASSIGN},
            {"%=", TokenType::MOD_ASSIGN}, {"&=", TokenType::AND_ASSIGN}, {"|=", TokenType::OR_ASSIGN}, {"^=", TokenType::XOR_ASSIGN},
            {"+", TokenType::PLUS}, {"-", TokenType::MINUS}, {"*", TokenType::STAR}, {"/", TokenType::SLASH}, {"%", TokenType::PERCENT},
            {"=", TokenType::ASSIGN}, {"<", TokenType::LESS}, {">", TokenType::GREATER}, {"!", TokenType::NOT},
            {"&", TokenType::AMP}, {"|", TokenType::PIPE}, {"^", TokenType::CARET}, {"~", TokenType::TILDE},
            {"?", TokenType::QUESTION}, {":", TokenType::COLON}, {".", TokenType::DOT},
            {"(", TokenType::LPAREN}, {")", TokenType::RPAREN}, {"{", TokenType::LBRACE}, {"}", TokenType::RBRACE},
            {"[", TokenType::LBRACKET}, {"]", TokenType::RBRACKET}, {";", TokenType::SEMICOLON}, {",", TokenType::COMMA}};
        for (auto& o : ops) {
            int n = (int)strlen(o.s), k = 0;
            while (k < n && peek(k) == o.s[k]) k++;
            if (k == n) { for (int i = 0; i < n; i++) advance(); addToken(o.t, o.s); return; }
        }
        char c = advance();
        if (c == '@' || c == '$' || c == '`' || c == '\\') error(std::string("invalid character '") + c + "' in program");
        else if ((unsigned char)c >= 0x80) error("invalid character (non-ASCII byte) in program");
        else error(std::string("invalid character '") + c + "'");
    }
    //@end
};

} // namespace

void handLex(const std::string& source, DynamicArray<Token>& out) {
    Lexer(source, out).tokenize();
}
