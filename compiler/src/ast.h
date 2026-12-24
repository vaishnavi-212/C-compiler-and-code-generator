// ============================================================================
// ast.h  -  Abstract Syntax Tree shared by both parsers and every later phase
// ----------------------------------------------------------------------------
// The tree is built by the parser (the Bison actions or the recursive-descent
// functions - both build exactly the same shapes). One generic n-ary Node keeps
// the parser actions short and makes the tree easy to walk and to serialise.
//
// Version 7 adds the C type system:
//   CType  = base type (int, float, char, void, struct/union) + a list of
//            LAYERS, outermost first: -1 = pointer, n >= 0 = array of n.
//            int *p          ->  int    [-1]
//            int a[3][4]     ->  int    [3, 4]
//            char *names[5]  ->  char   [5, -1]
//            struct node *n  ->  struct [-1]  (rec = the struct's layout)
//   Record = the layout of a struct or union (member offsets, size, alignment)
// ============================================================================
#pragma once
#include <memory>
#include <string>
#include <vector>

// Ty is the VALUE CLASS used by the IR and the back end (which register file,
// which instructions). Pointers and arrays are addresses, so their class is Int.
enum class Ty { Unknown, Int, Float, Char, Void, String, Error, Struct };

inline const char* tyName(Ty t) {
    switch (t) {
        case Ty::Int: return "int";
        case Ty::Float: return "float";
        case Ty::Char: return "char";
        case Ty::Void: return "void";
        case Ty::String: return "string";
        case Ty::Error: return "<error>";
        case Ty::Struct: return "struct";
        default: return "?";
    }
}

struct Record;

struct CType {
    Ty base = Ty::Unknown;
    Record* rec = nullptr;          // struct / union layout when base == Ty::Struct
    std::vector<int> layers;        // outermost first: -1 pointer, n >= 0 array of n elements
    bool isPtr() const { return !layers.empty() && layers[0] == -1; }
    bool isArray() const { return !layers.empty() && layers[0] >= 0; }
    bool isScalarBase() const { return layers.empty(); }
    bool isAddr() const { return !layers.empty(); }                 // pointer or array
    bool isStruct() const { return layers.empty() && base == Ty::Struct; }
    bool isVoid() const { return layers.empty() && base == Ty::Void; }
    bool isFloat() const { return layers.empty() && base == Ty::Float; }
    bool isIntegral() const { return layers.empty() && (base == Ty::Int || base == Ty::Char); }
    bool isArith() const { return isIntegral() || isFloat(); }
    bool isScalar() const { return isArith() || isPtr(); }          // usable as a condition
    bool isVoidPtr() const { return layers.size() == 1 && layers[0] == -1 && base == Ty::Void; }
    CType elem() const { CType c = *this; if (!c.layers.empty()) c.layers.erase(c.layers.begin()); return c; }   // *p, a[i]
    CType addrOf() const { CType c = *this; c.layers.insert(c.layers.begin(), -1); return c; }                   // &x
    CType decay() const { CType c = *this; if (c.isArray()) c.layers[0] = -1; return c; }                       // array -> pointer
    Ty cls() const { if (!layers.empty()) return Ty::Int; return base == Ty::Char ? Ty::Char : base; }          // IR value class
    bool operator==(const CType& o) const { return base == o.base && rec == o.rec && layers == o.layers; }
    bool operator!=(const CType& o) const { return !(*this == o); }
    static CType of(Ty t) { CType c; c.base = t; return c; }
};

struct Field { std::string name; CType type; int offset = 0; int line = 0; };
struct Record {
    std::string name;               // tag ("node"), or "<anonymous>"
    bool isUnion = false, complete = false;
    std::vector<Field> fields;
    int size = 0, align = 1, line = 0;
    const Field* find(const std::string& n) const { for (auto& f : fields) if (f.name == n) return &f; return nullptr; }
};

int ctSize(const CType& t);          // sizeof: char 1, int / float / pointer 4, arrays and structs by layout
int ctAlign(const CType& t);
std::string ctStr(const CType& t);   // "int*", "int[3][4]", "struct node*", "int(*)[4]"

// node flags set by semantic analysis (read by the IR generator)
enum NodeFlag { NF_MEMORY = 1, NF_GLOBAL = 2, NF_STATIC = 4, NF_PARAM = 8 };

struct Node {
    std::string kind;    // Program, FuncDef, Block, VarDecl, If, While, For, Return, Binary, ...
    std::string text;    // identifier name, operator, literal value, type name
    int line = 0, col = 0;
    std::vector<Node*> kids;
    int ptr = 0;         // declarators and type names: number of '*' (int **p -> 2)
    std::string attr;    // Type nodes: storage class and qualifiers ("static const")

    // filled in by semantic analysis
    Ty type = Ty::Unknown;   // value class (Int for pointers and arrays)
    CType ct;                // the full C type
    std::string note;        // e.g. "declared at line 3 (scope main)"
    std::string irName;      // unique name used in IR for variables (handles shadowing)
    long long ival = 0;      // constant value (sizeof, enum constants, case labels, member offsets)
    int flags = 0;           // NodeFlag bits for variables

    Node(std::string k, std::string t = "", int l = 0, int c = 0)
        : kind(std::move(k)), text(std::move(t)), line(l), col(c) {}
    Node* add(Node* n) { if (n) kids.push_back(n); return this; }
};

// All nodes (and struct layouts) are owned by this arena and freed together when
// compilation ends (also on syntax errors, where Yacc may discard half-built subtrees).
struct NodeArena {
    std::vector<std::unique_ptr<Node>> all;
    std::vector<std::unique_ptr<Record>> recs;
    Node* make(const std::string& k, const std::string& t = "", int l = 0, int c = 0) {
        all.push_back(std::make_unique<Node>(k, t, l, c));
        return all.back().get();
    }
    Record* record() { recs.push_back(std::make_unique<Record>()); return recs.back().get(); }
    void clear() { all.clear(); recs.clear(); }
};

extern thread_local NodeArena g_arena;
