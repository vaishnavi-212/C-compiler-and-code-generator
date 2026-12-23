// ============================================================================
// objfile.h - object files, executables and the back-end stages after the
//             compiler:  ASSEMBLER -> LINKER -> LOADER -> CPU
// ----------------------------------------------------------------------------
//   main.s --assembler--> main.o  (ELF relocatable: machine code with holes,
//                                   symbol table, relocation table)
//   crt0.o + main.o + ... + libc.a --linker--> a.out (ELF executable)
//   a.out --loader--> process image in memory (segments, stack, registers)
//   process --CPU--> fetch / decode / execute the machine words
// Both file formats are real ELF32 for RISC-V (e_machine 243), so they can
// also be inspected with standard tools such as  llvm-objdump -d -r -t main.o
// ============================================================================
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "json.h"

// --------------------------------------------------------------- object file
enum SecId { SEC_UND = 0, SEC_TEXT = 1, SEC_RODATA = 2, SEC_DATA = 3, SEC_COUNT = 4 };
extern const char* SEC_NAME[SEC_COUNT];          // "", ".text", ".rodata", ".data"

enum RelType {                                    // RISC-V ELF relocation types (psABI numbers)
    R_RISCV_32 = 1,                               //  .word sym          value = S + A
    R_RISCV_BRANCH = 16,                          //  beq ..., sym       value = S + A - P   (B format)
    R_RISCV_JAL = 17,                             //  jal / call sym     value = S + A - P   (J format)
    R_RISCV_PCREL_HI20 = 23,                      //  auipc rd, %pcrel_hi(sym)       upper 20 bits of S + A - P
    R_RISCV_PCREL_LO12_I = 24,                    //  addi rd, rd, %pcrel_lo(label)  lower 12 bits (I format)
};
std::string relName(int type);

struct ObjSymbol {
    std::string name;
    int sec = SEC_UND;           // section it is defined in (SEC_UND = undefined: must come from another file)
    uint32_t value = 0;          // offset inside that section
    uint32_t size = 0;
    bool global = false;         // .globl -> visible to the linker; otherwise local to this file
    char type = 'N';             // 'F' function, 'O' data object, 'N' no type, 'S' file name
};

struct Reloc {
    int sec = SEC_TEXT;          // section that contains the hole
    uint32_t offset = 0;         // where the hole is, inside that section
    int type = R_RISCV_JAL;
    int sym = 0;                 // index into the symbol table
    int32_t addend = 0;
};

struct ObjectFile {
    std::string name;                        // "main.o", "crt0.o", "libc.a(printf.o)"
    std::string source;                      // file it came from ("main.c", "crt0.s")
    std::vector<uint8_t> sec[SEC_COUNT];     // contents of .text / .rodata / .data
    std::vector<ObjSymbol> syms;             // [0] is always the null symbol
    std::vector<Reloc> relocs;
    int find(const std::string& n) const { for (size_t i = 1; i < syms.size(); i++) if (syms[i].name == n) return (int)i; return -1; }
};

// ELF32 files
std::vector<uint8_t> writeElfObject(const ObjectFile& o);                 // ET_REL
bool readElfObject(const std::vector<uint8_t>& f, ObjectFile& o, std::string& err);
J elfSummary(const std::vector<uint8_t>& f);                              // header + section table + program headers, for the studio

// what the linker hands to the ELF writer for an executable
struct ExecImage {
    uint32_t entry = 0;
    uint32_t addr[SEC_COUNT] = {0, 0, 0, 0};          // final address of .text / .rodata / .data
    std::vector<uint8_t> bytes[SEC_COUNT];
    std::vector<ObjSymbol> syms;                      // value = final address
};
std::vector<uint8_t> writeElfExec(const ExecImage& x);                    // ET_EXEC with two PT_LOAD segments

// little-endian helpers shared by the ELF code and the loader
inline uint32_t rd32(const std::vector<uint8_t>& b, size_t o) { return o + 4 <= b.size() ? (uint32_t)b[o] | (uint32_t)b[o + 1] << 8 | (uint32_t)b[o + 2] << 16 | (uint32_t)b[o + 3] << 24 : 0; }
inline uint16_t rd16(const std::vector<uint8_t>& b, size_t o) { return o + 2 <= b.size() ? (uint16_t)(b[o] | b[o + 1] << 8) : 0; }

// limits of one simulated run (OSPP: a program must not run or grow forever)
struct SimLimits { long long steps = 2000000; long long timeMs = 5000; long long stackKB = 1024; std::string input; };   // input: what the program reads (scanf, getchar)

// --------------------------------------------------------------- memory map
const uint32_t TEXT_BASE = 0x00400000;   // code (and read-only data) start here
const uint32_t DATA_BASE = 0x10010000;   // global variables
const uint32_t STACK_TOP = 0x7ffffff0;   // the stack grows down from here

// --------------------------------------------------------------- stages
// ASSEMBLER: one .s file -> object file
J assembleModule(const std::string& objName, const std::string& sourceName, const std::string& asmText, ObjectFile& obj);

// the run-time library, written in assembly: crt0.s (start-up code) and the members of libc.a
struct RuntimeSource { std::string member, file, text; };
const std::vector<RuntimeSource>& runtimeSources();     // [0] = crt0, then the libc.a members

// LINKER: object files (+ the archive libc.a) -> executable
struct Executable {
    std::vector<uint8_t> elf;                // the ELF executable file (a.out)
    uint32_t entry = 0;
    bool ok = false;
};
J linkObjects(const std::vector<ObjectFile>& inputs, const std::vector<ObjectFile>& archive, Executable& exe);

// LOADER: executable file -> process in memory
struct Segment {
    std::string name;                        // "text", "data", "stack"
    uint32_t base = 0;
    std::vector<uint8_t> bytes;
    bool r = true, w = false, x = false;
};
struct Process {
    std::vector<Segment> segs;
    uint32_t pc = 0, sp = 0;
    std::vector<std::pair<uint32_t, std::string>> symbols;   // address -> name (from the symbol table, for display)
    uint32_t textEnd = 0;                                      // end of the executable code
    bool ok = false;
};
J loadExecutable(const std::vector<uint8_t>& elf, const SimLimits& lim, Process& proc);

// CPU: fetch - decode - execute
J executeProcess(Process& proc, const SimLimits& lim);
