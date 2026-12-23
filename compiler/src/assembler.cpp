// ============================================================================
// assembler.cpp - STAGE 2a: ASSEMBLER   (assembly text  ->  relocatable object file)
// ----------------------------------------------------------------------------
// A classic TWO-PASS assembler:
//   pass 1  walks the source with a LOCATION COUNTER per section (.text,
//           .rodata, .data), works out how many bytes every line needs
//           (a pseudo-instruction such as  la  needs two machine words) and
//           records the offset of every label in the SYMBOL TABLE.
//   pass 2  expands pseudo-instructions, encodes every instruction into its
//           32-bit word (isa.cpp) and fills in the data bytes.
// What the assembler can NOT finish is left as a hole plus a RELOCATION
// entry for the linker:
//   * a call to a global function (it may be in another file, and even when
//     it is here its final address is only known after linking)   R_RISCV_JAL
//   * the address of a variable or string: code and data end up in different
//     segments whose distance only the linker knows      R_RISCV_PCREL_HI20/LO12_I
// Branches to local labels in the same function are finished here: the
// distance between two instructions of one section never changes.
// ============================================================================
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include "isa.h"
#include "objfile.h"

const char* SEC_NAME[SEC_COUNT] = {"UND", ".text", ".rodata", ".data"};

std::string relName(int t) {
    switch (t) {
        case R_RISCV_32: return "R_RISCV_32";
        case R_RISCV_BRANCH: return "R_RISCV_BRANCH";
        case R_RISCV_JAL: return "R_RISCV_JAL";
        case R_RISCV_PCREL_HI20: return "R_RISCV_PCREL_HI20";
        case R_RISCV_PCREL_LO12_I: return "R_RISCV_PCREL_LO12_I";
    }
    return "R_RISCV_" + std::to_string(t);
}

// ---------------------------------------------------------------- run-time library
// Programs need code they did not write: something that calls main() and
// exits afterwards (crt0), and the library functions (libc). They are written
// in assembly and assembled like any other module. The library is an ARCHIVE:
// the linker only takes a member if the program refers to one of its symbols.
const std::vector<RuntimeSource>& runtimeSources() {
    static const std::vector<RuntimeSource> v = {
        {"crt0.o", "crt0.s",
         "# crt0.s - C run-time start-up code. The linker makes _start the ENTRY POINT\n"
         "# of every program: the loader sets pc = _start, and _start calls main.\n"
         "    .text\n"
         "    .globl  _start\n"
         "_start:\n"
         "    la      gp, __global_pointer$   # global pointer; the symbol is defined by the linker\n"
         "    call    main                    # main is in another object file -> relocation\n"
         "    li      a7, 93                  # environment call 93 = exit(a0); a0 = main's return value\n"
         "    ecall\n"},
        {"printf.o", "libc/printf.s",
         "# printf.s - int printf(const char *format, ...)            member of libc.a\n"
         "# A variadic function: the caller passes the arguments in a1-a7 and then on\n"
         "# the stack. printf stores a1-a7 just below the stack arguments, so ALL the\n"
         "# arguments lie one after another in memory (this is how va_list works),\n"
         "# then asks the environment to do the formatting, like a system call.\n"
         "    .text\n"
         "    .globl  printf\n"
         "printf:\n"
         "    addi    sp, sp, -32             # register save area\n"
         "    sw      a1, 4(sp)\n"
         "    sw      a2, 8(sp)\n"
         "    sw      a3, 12(sp)\n"
         "    sw      a4, 16(sp)\n"
         "    sw      a5, 20(sp)\n"
         "    sw      a6, 24(sp)\n"
         "    sw      a7, 28(sp)              # the stack arguments follow at 32(sp)\n"
         "    addi    a1, sp, 4               # a1 = va_list: address of the first argument\n"
         "    li      a7, 1024                # environment call 1024 = formatted output (a0 = format)\n"
         "    ecall                           # a0 = number of characters printed\n"
         "    addi    sp, sp, 32\n"
         "    ret\n"},
        {"putchar.o", "libc/putchar.s",
         "# putchar.s - int putchar(int c)                            member of libc.a\n"
         "    .text\n"
         "    .globl  putchar\n"
         "putchar:\n"
         "    li      a7, 11                  # environment call 11 = print the character in a0\n"
         "    ecall\n"
         "    ret                             # returns c (still in a0)\n"},
        {"abs.o", "libc/abs.s",
         "# abs.s - int abs(int x)                                    member of libc.a\n"
         "    .text\n"
         "    .globl  abs\n"
         "abs:\n"
         "    bge     a0, zero, .Ldone        # x >= 0: nothing to do\n"
         "    sub     a0, zero, a0            # x = -x\n"
         ".Ldone:\n"
         "    ret\n"},
        {"exit.o", "libc/exit.s",
         "# exit.s - void exit(int status)                            member of libc.a\n"
         "    .text\n"
         "    .globl  exit\n"
         "exit:\n"
         "    li      a7, 93                  # environment call 93 = exit(a0)\n"
         "    ecall\n"},
        {"scanf.o", "libc/scanf.s",
         "# scanf.s - int scanf(const char *format, ...)             member of libc.a\n"
         "# Variadic like printf: the arguments are the ADDRESSES where the values go.\n"
         "# a1-a7 are stored next to the stack arguments to form the va_list.\n"
         "    .text\n"
         "    .globl  scanf\n"
         "scanf:\n"
         "    addi    sp, sp, -32\n"
         "    sw      a1, 4(sp)\n"
         "    sw      a2, 8(sp)\n"
         "    sw      a3, 12(sp)\n"
         "    sw      a4, 16(sp)\n"
         "    sw      a5, 20(sp)\n"
         "    sw      a6, 24(sp)\n"
         "    sw      a7, 28(sp)\n"
         "    addi    a1, sp, 4               # a1 = va_list\n"
         "    li      a7, 1025                # environment call 1025 = formatted input (reads the program's input)\n"
         "    ecall                           # a0 = number of values stored, -1 at end of input\n"
         "    addi    sp, sp, 32\n"
         "    ret\n"},
        {"getchar.o", "libc/getchar.s",
         "# getchar.s - int getchar(void)                            member of libc.a\n"
         "    .text\n"
         "    .globl  getchar\n"
         "getchar:\n"
         "    li      a7, 1026                # environment call 1026 = read one character (-1 = EOF)\n"
         "    ecall\n"
         "    ret\n"},
        {"puts.o", "libc/puts.s",
         "# puts.s - int puts(const char *s)                         member of libc.a\n"
         "    .text\n"
         "    .globl  puts\n"
         "puts:\n"
         "    li      a7, 4                   # environment call 4 = print the string at a0\n"
         "    ecall\n"
         "    li      a0, 10                  # then a newline\n"
         "    li      a7, 11\n"
         "    ecall\n"
         "    li      a0, 0\n"
         "    ret\n"},
        {"strlen.o", "libc/strlen.s",
         "# strlen.s - int strlen(const char *s)                     member of libc.a\n"
         "    .text\n"
         "    .globl  strlen\n"
         "strlen:\n"
         "    mv      t0, a0                  # t0 walks along the string\n"
         ".Lloop:\n"
         "    lb      t1, 0(t0)\n"
         "    beqz    t1, .Ldone              # the terminating '\\0'\n"
         "    addi    t0, t0, 1\n"
         "    j       .Lloop\n"
         ".Ldone:\n"
         "    sub     a0, t0, a0              # length = end - start\n"
         "    ret\n"},
        {"strcpy.o", "libc/strcpy.s",
         "# strcpy.s - char *strcpy(char *dst, const char *src)     member of libc.a\n"
         "    .text\n"
         "    .globl  strcpy\n"
         "strcpy:\n"
         "    mv      t0, a0\n"
         ".Lcopy:\n"
         "    lb      t1, 0(a1)\n"
         "    sb      t1, 0(t0)               # copies the '\\0' too\n"
         "    addi    a1, a1, 1\n"
         "    addi    t0, t0, 1\n"
         "    bnez    t1, .Lcopy\n"
         "    ret                             # returns dst (still in a0)\n"},
        {"strcat.o", "libc/strcat.s",
         "# strcat.s - char *strcat(char *dst, const char *src)     member of libc.a\n"
         "    .text\n"
         "    .globl  strcat\n"
         "strcat:\n"
         "    mv      t0, a0\n"
         ".Lend:\n"
         "    lb      t1, 0(t0)               # find the end of dst\n"
         "    beqz    t1, .Lcopy\n"
         "    addi    t0, t0, 1\n"
         "    j       .Lend\n"
         ".Lcopy:\n"
         "    lb      t1, 0(a1)\n"
         "    sb      t1, 0(t0)\n"
         "    addi    a1, a1, 1\n"
         "    addi    t0, t0, 1\n"
         "    bnez    t1, .Lcopy\n"
         "    ret\n"},
        {"strcmp.o", "libc/strcmp.s",
         "# strcmp.s - int strcmp(const char *a, const char *b)     member of libc.a\n"
         "    .text\n"
         "    .globl  strcmp\n"
         "strcmp:\n"
         ".Lloop:\n"
         "    lbu     t0, 0(a0)\n"
         "    lbu     t1, 0(a1)\n"
         "    bne     t0, t1, .Ldiff\n"
         "    beqz    t0, .Ldiff              # both ended: equal\n"
         "    addi    a0, a0, 1\n"
         "    addi    a1, a1, 1\n"
         "    j       .Lloop\n"
         ".Ldiff:\n"
         "    sub     a0, t0, t1              # < 0, 0 or > 0\n"
         "    ret\n"},
        {"memset.o", "libc/memset.s",
         "# memset.s - void *memset(void *p, int c, int n)          member of libc.a\n"
         "    .text\n"
         "    .globl  memset\n"
         "memset:\n"
         "    mv      t0, a0\n"
         "    add     t1, a0, a2              # end address\n"
         ".Lloop:\n"
         "    bge     t0, t1, .Ldone\n"
         "    sb      a1, 0(t0)\n"
         "    addi    t0, t0, 1\n"
         "    j       .Lloop\n"
         ".Ldone:\n"
         "    ret\n"},
        {"rand.o", "libc/rand.s",
         "# rand.s - int rand(void), void srand(int seed)            member of libc.a\n"
         "# A linear congruential generator:  seed = seed * 1103515245 + 12345\n"
         "    .data\n"
         "__rand_seed:\n"
         "    .word 1\n"
         "    .text\n"
         "    .globl  rand\n"
         "    .globl  srand\n"
         "rand:\n"
         "    la      t0, __rand_seed\n"
         "    lw      t1, 0(t0)\n"
         "    li      t2, 1103515245\n"
         "    mul     t1, t1, t2\n"
         "    li      t2, 12345\n"
         "    add     t1, t1, t2\n"
         "    sw      t1, 0(t0)\n"
         "    srli    a0, t1, 16\n"
         "    li      t2, 32767               # RAND_MAX\n"
         "    and     a0, a0, t2\n"
         "    ret\n"
         "srand:\n"
         "    la      t0, __rand_seed\n"
         "    sw      a0, 0(t0)\n"
         "    ret\n"},
        {"malloc.o", "libc/malloc.s",
         "# malloc.s - void *malloc(int n), calloc(int k, int n), free(void *p)   member of libc.a\n"
         "# A bump allocator over a 256 KB heap in the data segment: each block starts\n"
         "# 8-byte aligned right after the previous one. free() does nothing, so memory is\n"
         "# never reused - and therefore still zero, which is what calloc needs.\n"
         "    .data\n"
         "__heap_next:\n"
         "    .word __heap\n"
         "__heap:\n"
         "    .zero 262144\n"
         "__heap_end:\n"
         "    .text\n"
         "    .globl  malloc\n"
         "    .globl  calloc\n"
         "    .globl  free\n"
         "malloc:\n"
         "    blt     a0, zero, .Lfail\n"
         "    la      t0, __heap_next\n"
         "    lw      t1, 0(t0)               # first free byte\n"
         "    addi    t1, t1, 7\n"
         "    andi    t1, t1, -8              # align to 8\n"
         "    add     t2, t1, a0              # end of the new block\n"
         "    la      t3, __heap_end\n"
         "    bltu    t3, t2, .Lfail          # does not fit: return NULL\n"
         "    sw      t2, 0(t0)\n"
         "    mv      a0, t1\n"
         "    ret\n"
         ".Lfail:\n"
         "    li      a0, 0\n"
         "    ret\n"
         "calloc:\n"
         "    mul     a0, a0, a1\n"
         "    j       malloc\n"
         "free:\n"
         "    ret\n"},
        {"math.o", "libc/math.s",
         "# math.s - sqrt pow fabs floor ceil sin cos exp log         member of libc.a\n"
         "# Single precision: the argument(s) in fa0 (fa1), the result in fa0.\n"
         "# Environment call 1027 computes function number a0.\n"
         "    .text\n"
         "    .globl  sqrt\n"
         "    .globl  pow\n"
         "    .globl  fabs\n"
         "    .globl  floor\n"
         "    .globl  ceil\n"
         "    .globl  sin\n"
         "    .globl  cos\n"
         "    .globl  exp\n"
         "    .globl  log\n"
         "sqrt:\n"
         "    li      a0, 0\n"
         "    j       .Lcall\n"
         "pow:\n"
         "    li      a0, 1\n"
         "    j       .Lcall\n"
         "fabs:\n"
         "    li      a0, 2\n"
         "    j       .Lcall\n"
         "floor:\n"
         "    li      a0, 3\n"
         "    j       .Lcall\n"
         "ceil:\n"
         "    li      a0, 4\n"
         "    j       .Lcall\n"
         "sin:\n"
         "    li      a0, 5\n"
         "    j       .Lcall\n"
         "cos:\n"
         "    li      a0, 6\n"
         "    j       .Lcall\n"
         "exp:\n"
         "    li      a0, 7\n"
         "    j       .Lcall\n"
         "log:\n"
         "    li      a0, 8\n"
         ".Lcall:\n"
         "    li      a7, 1027\n"
         "    ecall\n"
         "    ret\n"},
        {"ctype.o", "libc/ctype.s",
         "# ctype.s - isdigit isalpha isalnum isspace isupper islower toupper tolower   member of libc.a\n"
         "# Range checks with one unsigned comparison:  c - 'a' < 26  (unsigned) <=> 'a' <= c <= 'z'\n"
         "    .text\n"
         "    .globl  isdigit\n"
         "    .globl  isalpha\n"
         "    .globl  isalnum\n"
         "    .globl  isspace\n"
         "    .globl  isupper\n"
         "    .globl  islower\n"
         "    .globl  toupper\n"
         "    .globl  tolower\n"
         "isdigit:\n"
         "    addi    t0, a0, -48\n"
         "    sltiu   a0, t0, 10\n"
         "    ret\n"
         "islower:\n"
         "    addi    t0, a0, -97\n"
         "    sltiu   a0, t0, 26\n"
         "    ret\n"
         "isupper:\n"
         "    addi    t0, a0, -65\n"
         "    sltiu   a0, t0, 26\n"
         "    ret\n"
         "isalpha:\n"
         "    ori     t0, a0, 32              # 'A'..'Z' -> 'a'..'z'\n"
         "    addi    t0, t0, -97\n"
         "    sltiu   a0, t0, 26\n"
         "    ret\n"
         "isalnum:\n"
         "    addi    t0, a0, -48\n"
         "    sltiu   t1, t0, 10\n"
         "    ori     t0, a0, 32\n"
         "    addi    t0, t0, -97\n"
         "    sltiu   t0, t0, 26\n"
         "    or      a0, t0, t1\n"
         "    ret\n"
         "isspace:\n"
         "    li      t0, 32\n"
         "    beq     a0, t0, .Lyes\n"
         "    addi    t0, a0, -9              # \\t \\n \\v \\f \\r = 9..13\n"
         "    sltiu   a0, t0, 5\n"
         "    ret\n"
         ".Lyes:\n"
         "    li      a0, 1\n"
         "    ret\n"
         "toupper:\n"
         "    addi    t0, a0, -97\n"
         "    sltiu   t0, t0, 26\n"
         "    beqz    t0, .Lup\n"
         "    addi    a0, a0, -32\n"
         ".Lup:\n"
         "    ret\n"
         "tolower:\n"
         "    addi    t0, a0, -65\n"
         "    sltiu   t0, t0, 26\n"
         "    beqz    t0, .Llow\n"
         "    addi    a0, a0, 32\n"
         ".Llow:\n"
         "    ret\n"},
    };
    return v;
}

namespace {

std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r"), b = s.find_last_not_of(" \t\r");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

std::vector<std::string> splitArgs(const std::string& s) {
    std::vector<std::string> v;
    std::string cur;
    bool q = false;
    for (size_t i = 0; i < s.size(); i++) {
        char c = s[i];
        if (c == '"' && (i == 0 || s[i - 1] != '\\')) q = !q;
        if (c == ',' && !q) { v.push_back(trim(cur)); cur.clear(); } else cur += c;
    }
    if (!trim(cur).empty()) v.push_back(trim(cur));
    return v;
}

std::string unquote(const std::string& s) {
    std::string out;
    size_t a = s.find('"'), b = s.rfind('"');
    if (a == std::string::npos || b <= a) return out;
    for (size_t i = a + 1; i < b; i++) {
        if (s[i] == '\\' && i + 1 < b) {
            char c = s[++i];
            if (c == 'n') out += '\n'; else if (c == 't') out += '\t'; else if (c == 'r') out += '\r';
            else if (c == '0') out += '\0';
            else if (c == 'u' && i + 4 < b) { out += (char)strtol(s.substr(i + 1, 4).c_str(), nullptr, 16); i += 4; }
            else out += c;
        } else out += s[i];
    }
    return out;
}

bool isNum(const std::string& s) {
    if (s.empty()) return false;
    char* e; strtoll(s.c_str(), &e, 0);
    return *e == 0;
}

std::string hex8(uint32_t v) { char b[16]; snprintf(b, sizeof b, "%08x", v); return b; }

struct Line { int no; std::string label, mn; std::vector<std::string> args; bool dir; std::string src; };

struct Asm {
    std::string objName;
    std::vector<Line> lines;
    // symbol table built by pass 1: name -> (section, offset)
    struct Sym { int sec = SEC_UND; uint32_t value = 0; bool global = false; bool defined = false; int line = 0; };
    std::map<std::string, Sym> sym;
    std::vector<std::string> order;            // symbols in order of first appearance
    struct NamedReloc { int sec; uint32_t offset; int type; std::string sym; int32_t addend; int line; };
    std::vector<NamedReloc> rel;
    std::vector<uint8_t> bytes[SEC_COUNT];
    J pass1 = J::arr(), listing = J::arr(), dataItems[SEC_COUNT];
    int pseudo = 0, resolvedHere = 0, pcrelCount = 0;
    std::set<std::string> referencedByReloc;

    Sym& S(const std::string& n) { if (!sym.count(n)) order.push_back(n); return sym[n]; }

    void fail(int line, const std::string& m) { throw std::runtime_error("line " + std::to_string(line) + ": " + m); }

    void parse(const std::string& src) {
        std::istringstream in(src);
        std::string raw;
        int no = 0;
        while (std::getline(in, raw)) {
            no++;
            std::string s;
            bool q = false;
            for (size_t i = 0; i < raw.size(); i++) {           // strip the comment
                if (raw[i] == '"' && (i == 0 || raw[i - 1] != '\\')) q = !q;
                if (raw[i] == '#' && !q) break;
                s += raw[i];
            }
            s = trim(s);
            while (true) {                                      // labels "name:"
                size_t c = s.find(':');
                if (c == std::string::npos || s.find('"') < c) break;
                std::string l = trim(s.substr(0, c));
                bool ok = !l.empty();
                for (char ch : l) if (!(isalnum((unsigned char)ch) || ch == '_' || ch == '.' || ch == '$')) ok = false;
                if (!ok) break;
                lines.push_back({no, l, "", {}, false, l + ":"});
                s = trim(s.substr(c + 1));
            }
            if (s.empty()) continue;
            size_t sp = s.find_first_of(" \t");
            Line L{no, "", sp == std::string::npos ? s : s.substr(0, sp), {}, s[0] == '.', s};
            std::string rest = sp == std::string::npos ? "" : trim(s.substr(sp));
            if (L.mn == ".string" || L.mn == ".asciz") L.args = {rest}; else L.args = splitArgs(rest);
            lines.push_back(L);
        }
    }

    static int secOf(const Line& L, int cur) {
        if (L.mn == ".text") return SEC_TEXT;
        if (L.mn == ".data") return SEC_DATA;
        if (L.mn == ".rodata") return SEC_RODATA;
        if (L.mn == ".section" && !L.args.empty()) {
            const std::string& a = L.args[0];
            if (a.compare(0, 5, ".text") == 0) return SEC_TEXT;
            if (a.compare(0, 7, ".rodata") == 0) return SEC_RODATA;
            if (a.compare(0, 5, ".data") == 0 || a.compare(0, 4, ".bss") == 0) return SEC_DATA;
        }
        return cur;
    }

    int words(const Line& L) {                  // machine words needed by one instruction line
        if (L.mn == "la") return 2;
        if (L.mn == "li") {
            long long v = strtoll(L.args.size() > 1 ? L.args[1].c_str() : "0", nullptr, 0);
            return (v >= -2048 && v <= 2047) ? 1 : 2;
        }
        return 1;
    }

    static uint32_t dataAlign(const Line& L) {
        if (L.mn == ".word" || L.mn == ".float") return 4;
        if (L.mn == ".align" || L.mn == ".p2align") return 1u << atoi(L.args.empty() ? "0" : L.args[0].c_str());
        return 1;
    }
    uint32_t dataSize(const Line& L) {
        if (L.mn == ".word" || L.mn == ".float") return 4 * (uint32_t)L.args.size();
        if (L.mn == ".byte") return (uint32_t)L.args.size();
        if (L.mn == ".string" || L.mn == ".asciz") return (uint32_t)unquote(L.args[0]).size() + 1;
        if (L.mn == ".zero" || L.mn == ".space") return (uint32_t)atoi(L.args.empty() ? "0" : L.args[0].c_str());
        return 0;
    }

    // ------------------------------------------------------------ PASS 1
    void passOne() {
        int cur = SEC_TEXT;
        uint32_t lc[SEC_COUNT] = {0, 0, 0, 0};
        std::vector<std::string> fresh;          // labels that still point at the current location
        for (auto& L : lines) {
            if (!L.label.empty()) {
                Sym& s = S(L.label);
                if (s.defined) fail(L.no, "label '" + L.label + "' is defined twice (first on line " + std::to_string(s.line) + ")");
                s.defined = true; s.sec = cur; s.value = lc[cur]; s.line = L.no;
                fresh.push_back(L.label);
                pass1.push(J::obj().set("l", L.no).set("sec", SEC_NAME[cur]).set("lc", (long long)lc[cur]).set("size", 0).set("src", L.src).set("label", L.label));
                continue;
            }
            if (L.dir) {
                if (L.mn == ".globl" || L.mn == ".global") { for (auto& a : L.args) S(a).global = true; continue; }
                int ns = secOf(L, cur);
                if (ns != cur || L.mn == ".text" || L.mn == ".data" || L.mn == ".rodata" || L.mn == ".section") { cur = ns; fresh.clear(); continue; }
                uint32_t al = dataAlign(L);
                uint32_t before = lc[cur];
                lc[cur] = (lc[cur] + al - 1) & ~(al - 1);
                for (auto& f : fresh) if (sym[f].sec == cur && sym[f].value == before) sym[f].value = lc[cur];   // label moves with the alignment
                uint32_t sz = dataSize(L);
                if (sz || al > 1) pass1.push(J::obj().set("l", L.no).set("sec", SEC_NAME[cur]).set("lc", (long long)lc[cur]).set("size", (long long)sz).set("src", L.src));
                lc[cur] += sz;
                if (sz) fresh.clear();
                continue;
            }
            if (cur != SEC_TEXT) fail(L.no, "instruction '" + L.mn + "' outside the .text section");
            uint32_t sz = 4 * (uint32_t)words(L);
            pass1.push(J::obj().set("l", L.no).set("sec", ".text").set("lc", (long long)lc[cur]).set("size", (long long)sz).set("src", L.src));
            lc[cur] += sz;
            fresh.clear();
        }
    }

    // ------------------------------------------------------------ PASS 2
    int cur = SEC_TEXT;
    bool firstOfLine = true;
    const Line* curLine = nullptr;

    void emitWord(int sec, uint32_t w) { for (int k = 0; k < 4; k++) bytes[sec].push_back((w >> (8 * k)) & 0xff); }

    // emit one real instruction; 'reloc' (optional) describes the hole in it
    void put(isa::Inst m, const std::string& target = "", int relType = 0, const std::string& relSym = "", int32_t addend = 0) {
        uint32_t off = (uint32_t)bytes[SEC_TEXT].size();
        isa::encode(m);
        emitWord(SEC_TEXT, m.word);
        J e = J::obj();
        e.set("off", (long long)off).set("h", hex8(m.word)).set("f", std::string(1, m.fmt)).set("l", curLine->no);
        if (relType) {
            rel.push_back({SEC_TEXT, off, relType, relSym, addend, curLine->no});
            referencedByReloc.insert(relSym);
            e.set("t", isa::text(m)).set("rel", relName(relType) + "  " + relSym + (addend ? "+" + std::to_string(addend) : ""));
        } else e.set("t", isa::text(m, target));
        if (firstOfLine) {
            e.set("src", curLine->src);
            if (!isa::ops().count(curLine->mn)) e.set("pseudo", true);
        }
        firstOfLine = false;
        listing.push(e);
    }

    bool localText(const std::string& n) {
        auto it = sym.find(n);
        return it != sym.end() && it->second.defined && it->second.sec == SEC_TEXT && !it->second.global;
    }
    int32_t pcrel(const std::string& n) {
        return (int32_t)(sym[n].value - (uint32_t)bytes[SEC_TEXT].size());
    }
    void need(const std::vector<std::string>& A, size_t n) {
        if (A.size() < n) fail(curLine->no, "'" + curLine->mn + "' needs " + std::to_string(n) + " operands");
    }
    void memOperand(const std::string& a, int32_t& off, int& base) {     // "-12(s0)"
        size_t p = a.find('(');
        if (p == std::string::npos) fail(curLine->no, "expected offset(register), got '" + a + "'");
        off = p == 0 ? 0 : (int32_t)strtol(a.substr(0, p).c_str(), nullptr, 0);
        base = isa::xreg(trim(a.substr(p + 1, a.find(')') - p - 1)));
    }
    void reference(const std::string& n) { Sym& s = S(n); (void)s; }

    void instr(const Line& L) {
        const std::string& mn = L.mn;
        auto& A = L.args;
        isa::Inst m;
        using isa::xreg; using isa::freg;
        firstOfLine = true;
        curLine = &L;
        if (!isa::ops().count(mn)) pseudo++;
        // ---- pseudo-instructions ----
        if (mn == "li") {
            need(A, 2);
            int32_t v = (int32_t)strtoll(A[1].c_str(), nullptr, 0);
            int rd = xreg(A[0]);
            if (v >= -2048 && v <= 2047) { m.op = "addi"; m.rd = rd; m.rs1 = 0; m.imm = v; put(m); }
            else {
                int32_t hi = (int32_t)(((int64_t)v + 0x800) >> 12), lo = v - (int32_t)((uint32_t)hi << 12);
                m.op = "lui"; m.rd = rd; m.imm = hi; put(m);
                isa::Inst n; n.op = "addi"; n.rd = rd; n.rs1 = rd; n.imm = lo; put(n);
            }
            return;
        }
        if (mn == "la") {
            // auipc rd, %pcrel_hi(sym)  /  addi rd, rd, %pcrel_lo(.Lpcrel_hiN)
            need(A, 2);
            int rd = xreg(A[0]);
            reference(A[1]);
            std::string hiLabel = ".Lpcrel_hi" + std::to_string(pcrelCount++);
            Sym& h = S(hiLabel);
            h.defined = true; h.sec = SEC_TEXT; h.value = (uint32_t)bytes[SEC_TEXT].size(); h.line = L.no;
            m.op = "auipc"; m.rd = rd; m.imm = 0; put(m, "", R_RISCV_PCREL_HI20, A[1]);
            isa::Inst n; n.op = "addi"; n.rd = rd; n.rs1 = rd; n.imm = 0; put(n, "", R_RISCV_PCREL_LO12_I, hiLabel);
            return;
        }
        if (mn == "mv") { need(A, 2); m.op = "addi"; m.rd = xreg(A[0]); m.rs1 = xreg(A[1]); m.imm = 0; put(m); return; }
        if (mn == "nop") { m.op = "addi"; put(m); return; }
        if (mn == "neg") { need(A, 2); m.op = "sub"; m.rd = xreg(A[0]); m.rs1 = 0; m.rs2 = xreg(A[1]); put(m); return; }
        if (mn == "not") { need(A, 2); m.op = "xori"; m.rd = xreg(A[0]); m.rs1 = xreg(A[1]); m.imm = -1; put(m); return; }
        if (mn == "seqz") { need(A, 2); m.op = "sltiu"; m.rd = xreg(A[0]); m.rs1 = xreg(A[1]); m.imm = 1; put(m); return; }
        if (mn == "snez") { need(A, 2); m.op = "sltu"; m.rd = xreg(A[0]); m.rs1 = 0; m.rs2 = xreg(A[1]); put(m); return; }
        if (mn == "j" || mn == "call" || mn == "jal") {
            need(A, 1);
            std::string target = A.size() == 1 ? A[0] : A[1];
            m.op = "jal"; m.rd = mn == "j" ? 0 : (A.size() == 1 ? 1 : xreg(A[0]));
            if (localText(target)) { m.imm = pcrel(target); resolvedHere++; put(m, target); }
            else { reference(target); put(m, "", R_RISCV_JAL, target); }
            return;
        }
        if (mn == "ret") { m.op = "jalr"; m.rd = 0; m.rs1 = 1; m.imm = 0; put(m); return; }
        if (mn == "jr") { need(A, 1); m.op = "jalr"; m.rd = 0; m.rs1 = xreg(A[0]); put(m); return; }
        if (mn == "beqz" || mn == "bnez" || (isa::ops().count(mn) && isa::ops().at(mn).fmt == 'B')) {
            bool z = mn == "beqz" || mn == "bnez";
            need(A, z ? 2 : 3);
            m.op = z ? (mn == "beqz" ? "beq" : "bne") : mn;
            m.rs1 = xreg(A[0]); m.rs2 = z ? 0 : xreg(A[1]);
            const std::string& target = z ? A[1] : A[2];
            if (isNum(target)) { m.imm = (int32_t)strtol(target.c_str(), nullptr, 0); put(m); }
            else if (sym.count(target) && sym[target].defined && sym[target].sec == SEC_TEXT) { m.imm = pcrel(target); resolvedHere++; put(m, target); }
            else { reference(target); put(m, "", R_RISCV_BRANCH, target); }
            return;
        }
        if (mn == "fmv.s" || mn == "fneg.s") {
            need(A, 2); m.op = mn == "fmv.s" ? "fsgnj.s" : "fsgnjn.s"; m.rd = freg(A[0]); m.rs1 = m.rs2 = freg(A[1]); put(m); return;
        }
        // ---- real instructions ----
        auto it = isa::ops().find(mn);
        if (it == isa::ops().end()) fail(L.no, "unknown instruction '" + mn + "'");
        const isa::OpInfo& info = it->second;
        m.op = mn;
        if (mn == "ecall") { put(m); return; }
        if (mn == "lw" || mn == "lb" || mn == "lbu" || mn == "flw") {
            need(A, 2); m.rd = mn == "flw" ? freg(A[0]) : xreg(A[0]); memOperand(A[1], m.imm, m.rs1); put(m); return;
        }
        if (info.fmt == 'S') { need(A, 2); m.rs2 = mn == "fsw" ? freg(A[0]) : xreg(A[0]); memOperand(A[1], m.imm, m.rs1); put(m); return; }
        if (mn == "jalr") {
            need(A, 1);
            if (A.size() == 1) { m.rd = 1; m.rs1 = xreg(A[0]); }
            else { m.rd = xreg(A[0]); if (A[1].find('(') != std::string::npos) memOperand(A[1], m.imm, m.rs1); else { m.rs1 = xreg(A[1]); m.imm = A.size() > 2 ? atoi(A[2].c_str()) : 0; } }
            put(m); return;
        }
        if (info.fmt == 'U') { need(A, 2); m.rd = xreg(A[0]); m.imm = (int32_t)strtol(A[1].c_str(), nullptr, 0); put(m); return; }
        if (info.fmt == 'I') { need(A, 3); m.rd = xreg(A[0]); m.rs1 = xreg(A[1]); m.imm = (int32_t)strtol(A[2].c_str(), nullptr, 0); put(m); return; }
        bool fd, fa, fb; isa::fkinds(mn, fd, fa, fb);
        if (mn == "fcvt.w.s" || mn == "fcvt.s.w" || mn == "fmv.x.w" || mn == "fmv.w.x") {
            need(A, 2);
            m.rd = fd ? freg(A[0]) : xreg(A[0]); m.rs1 = fa ? freg(A[1]) : xreg(A[1]);
            if (A.size() > 2 && A[2] == "rtz") m.rm = 1;
            put(m); return;
        }
        need(A, 3);
        m.rd = fd ? freg(A[0]) : xreg(A[0]); m.rs1 = fa ? freg(A[1]) : xreg(A[1]); m.rs2 = fb ? freg(A[2]) : xreg(A[2]);
        put(m);
    }

    void passTwo() {
        cur = SEC_TEXT;
        std::string pending;
        for (int s = 0; s < SEC_COUNT; s++) dataItems[s] = J::arr();
        for (auto& L : lines) {
            if (!L.label.empty()) { if (cur != SEC_TEXT) pending = L.label; continue; }
            if (L.dir) {
                int ns = secOf(L, cur);
                if (L.mn == ".text" || L.mn == ".data" || L.mn == ".rodata" || L.mn == ".section") { cur = ns; continue; }
                auto& B = bytes[cur];
                uint32_t al = dataAlign(L);
                while (B.size() % al) B.push_back(0);
                if (L.mn == ".word" || L.mn == ".float") {
                    for (auto& a : L.args) {
                        uint32_t u = 0, at = (uint32_t)B.size();
                        std::string relTxt;
                        if (L.mn == ".float") { float fv = strtof(a.c_str(), nullptr); memcpy(&u, &fv, 4); }
                        else if (isNum(a)) u = (uint32_t)strtoll(a.c_str(), nullptr, 0);
                        else { reference(a); rel.push_back({cur, at, R_RISCV_32, a, 0, L.no}); referencedByReloc.insert(a); relTxt = "R_RISCV_32  " + a; }
                        for (int k = 0; k < 4; k++) B.push_back((u >> (8 * k)) & 0xff);
                        J it = J::obj().set("off", (long long)at).set("label", pending).set("kind", L.mn.substr(1)).set("v", a).set("h", hex8(u)).set("l", L.no);
                        if (!relTxt.empty()) it.set("rel", relTxt);
                        dataItems[cur].push(it);
                        pending.clear();
                    }
                } else if (L.mn == ".byte") {
                    for (auto& a : L.args) {
                        uint32_t at = (uint32_t)B.size();
                        uint32_t u = (uint32_t)strtoll(a.c_str(), nullptr, 0);
                        B.push_back(u & 0xff);
                        dataItems[cur].push(J::obj().set("off", (long long)at).set("label", pending).set("kind", "byte").set("v", a).set("h", hex8(u & 0xff)).set("l", L.no));
                        pending.clear();
                    }
                } else if (L.mn == ".string" || L.mn == ".asciz") {
                    std::string s = unquote(L.args[0]);
                    uint32_t at = (uint32_t)B.size();
                    for (char c : s) B.push_back((uint8_t)c);
                    B.push_back(0);
                    dataItems[cur].push(J::obj().set("off", (long long)at).set("label", pending).set("kind", "string").set("v", L.args[0])
                                            .set("size", (long long)(s.size() + 1)).set("l", L.no));
                    pending.clear();
                } else if (L.mn == ".zero" || L.mn == ".space") {
                    uint32_t at = (uint32_t)B.size(), n = dataSize(L);
                    B.insert(B.end(), n, 0);
                    dataItems[cur].push(J::obj().set("off", (long long)at).set("label", pending).set("kind", "zero").set("v", L.args[0]).set("size", (long long)n).set("l", L.no));
                    pending.clear();
                }
                continue;
            }
            instr(L);
        }
    }
};

}  // namespace

J assembleModule(const std::string& objName, const std::string& sourceName, const std::string& asmText, ObjectFile& obj) {
    J o = J::obj();
    o.set("name", objName).set("source", sourceName).set("asm", asmText);
    Asm a;
    a.objName = objName;
    obj = ObjectFile();
    obj.name = objName;
    obj.source = sourceName;
    try {
        a.parse(asmText);
        a.passOne();
        // the symbol table as pass 1 left it
        J p1syms = J::arr();
        for (auto& n : a.order) {
            auto& s = a.sym[n];
            if (!s.defined) continue;
            p1syms.push(J::obj().set("name", n).set("sec", SEC_NAME[s.sec]).set("value", (long long)s.value).set("line", s.line));
        }
        o.set("pass1", a.pass1).set("pass1Symbols", p1syms);
        a.passTwo();
    } catch (const std::exception& e) {
        o.set("error", std::string("assembler: ") + e.what());
        return o;
    }
    for (int s = 1; s < SEC_COUNT; s++) obj.sec[s] = a.bytes[s];

    // ---- final symbol table: null, file, locals, then globals (ELF order) ----
    obj.syms.push_back(ObjSymbol());
    ObjSymbol file; file.name = sourceName; file.type = 'S'; file.sec = SEC_UND;
    obj.syms.push_back(file);
    std::vector<std::string> names;
    for (auto& n : a.order) {
        auto& s = a.sym[n];
        bool keep = n.compare(0, 2, ".L") != 0 || a.referencedByReloc.count(n);
        if (!s.defined && !s.global && !a.referencedByReloc.count(n)) keep = false;
        if (keep) names.push_back(n);
    }
    auto mk = [&](const std::string& n) {
        auto& s = a.sym[n];
        ObjSymbol y;
        y.name = n;
        y.sec = s.defined ? s.sec : SEC_UND;
        y.value = s.value;
        y.global = s.global || !s.defined;           // an undefined symbol is always global (external)
        y.type = !s.defined || n.compare(0, 2, ".L") == 0 ? 'N' : s.sec == SEC_TEXT ? 'F' : 'O';
        return y;
    };
    for (auto& n : names) { ObjSymbol y = mk(n); if (!y.global) obj.syms.push_back(y); }
    for (auto& n : names) { ObjSymbol y = mk(n); if (y.global) obj.syms.push_back(y); }
    // sizes: up to the next symbol of the same section
    for (auto& y : obj.syms) {
        if (y.type != 'F' && y.type != 'O') continue;
        uint32_t end = (uint32_t)obj.sec[y.sec].size();
        for (auto& z : a.sym) if (z.second.defined && z.second.sec == y.sec && z.second.value > y.value && z.first.compare(0, 2, ".L") != 0 && z.second.value < end) end = z.second.value;
        if (y.sec != SEC_TEXT)
            for (auto& z : a.sym) if (z.second.defined && z.second.sec == y.sec && z.second.value > y.value && z.second.value < end) end = z.second.value;
        y.size = end - y.value;
    }
    for (auto& r : a.rel) {
        Reloc x; x.sec = r.sec; x.offset = r.offset; x.type = r.type; x.addend = r.addend; x.sym = obj.find(r.sym);
        obj.relocs.push_back(x);
    }

    // ---- JSON for the studio ----
    J syms = J::arr();
    for (size_t i = 1; i < obj.syms.size(); i++) {
        auto& y = obj.syms[i];
        syms.push(J::obj().set("i", (long long)i).set("name", y.name).set("sec", y.type == 'S' ? "ABS" : SEC_NAME[y.sec]).set("value", (long long)y.value)
                      .set("size", (long long)y.size).set("bind", y.global ? "GLOBAL" : "LOCAL")
                      .set("type", y.type == 'F' ? "FUNC" : y.type == 'O' ? "OBJECT" : y.type == 'S' ? "FILE" : "NOTYPE"));
    }
    J rels = J::arr();
    for (auto& r : a.rel) {
        rels.push(J::obj().set("sec", SEC_NAME[r.sec]).set("off", (long long)r.offset).set("type", relName(r.type)).set("sym", r.sym)
                      .set("addend", r.addend).set("l", r.line).set("external", !a.sym[r.sym].defined));
    }
    J sizes = J::obj();
    for (int s = 1; s < SEC_COUNT; s++) sizes.set(SEC_NAME[s], (long long)obj.sec[s].size());
    std::vector<uint8_t> elf = writeElfObject(obj);
    std::string hex;
    hex.reserve(elf.size() * 2);
    for (uint8_t b : elf) { char h[3]; snprintf(h, sizeof h, "%02x", b); hex += h; }
    int undefined = 0;
    for (auto& y : obj.syms) if (y.global && y.sec == SEC_UND && !y.name.empty()) undefined++;
    o.set("text", a.listing).set("rodata", a.dataItems[SEC_RODATA]).set("data", a.dataItems[SEC_DATA])
     .set("symbols", syms).set("relocs", rels).set("sizes", sizes)
     .set("stats", J::obj().set("instructions", (long long)(obj.sec[SEC_TEXT].size() / 4)).set("pseudo", a.pseudo)
                        .set("resolvedLocally", a.resolvedHere).set("relocations", (long long)obj.relocs.size()).set("undefined", undefined)
                        .set("lines", (long long)a.lines.size()))
     .set("elf", elfSummary(elf)).set("elfHex", hex).set("elfBytes", (long long)elf.size());
    return o;
}
