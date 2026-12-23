// ============================================================================
// isa.h - the RV32IMF instruction set: registers, instruction formats,
//         ENCODING (assembler) and DECODING (CPU) of 32-bit machine words
// ----------------------------------------------------------------------------
// Every RISC-V instruction is one 32-bit word. The low 7 bits are the OPCODE;
// the other fields depend on the format:
//
//   R  | funct7 | rs2 | rs1 | funct3 |   rd   | opcode |   register-register
//   I  |   imm[11:0]  | rs1 | funct3 |   rd   | opcode |   immediate, loads, jalr
//   S  | imm[11:5]| rs2 | rs1 | funct3 |imm[4:0]| opcode |   stores
//   B  | imm[12|10:5] | rs2 | rs1 | f3 |imm[4:1|11]| opc  |   branches (offset/2)
//   U  |        imm[31:12]           |   rd   | opcode |   lui, auipc
//   J  |  imm[20|10:1|11|19:12]      |   rd   | opcode |   jal (offset/2)
//
// The assembler uses encode() to build the word; the CPU uses decode() to
// take the same word apart again, field by field.
// ============================================================================
#pragma once
#include <cstdint>
#include <map>
#include <string>

namespace isa {

extern const char* XN[32];     // ABI names of x0..x31  (zero, ra, sp, gp, ...)
extern const char* FN[32];     // ABI names of f0..f31  (ft0, ..., fs0, ..., fa0, ...)
int xreg(const std::string& s);   // "a0" / "x10" -> 10   (throws if unknown)
int freg(const std::string& s);   // "fa0" / "f10" -> 10

struct OpInfo { char fmt; uint32_t opc, f3, f7; };
const std::map<std::string, OpInfo>& ops();      // mnemonic -> format, opcode, funct3, funct7

// which operands are FLOAT registers: d = rd, a = rs1, b = rs2
void fkinds(const std::string& op, bool& d, bool& a, bool& b);

// one decoded (or to-be-encoded) instruction
struct Inst {
    std::string op;              // real RV32 mnemonic ("" = illegal instruction)
    int rd = 0, rs1 = 0, rs2 = 0;
    int32_t imm = 0;             // sign-extended immediate (byte offset for B and J)
    int rm = 7;                  // float rounding mode (7 = dynamic, 1 = round towards zero)
    char fmt = 'R';
    uint32_t word = 0;           // the 32-bit machine word
    // pipeline model: register written / read (0-31 int, 32-63 float, -1 none)
    int w = -1, r1 = -1, r2 = -1;
    bool load = false;
};

uint32_t encode(Inst& m);                 // fills m.word and m.fmt from op/rd/rs1/rs2/imm
Inst decode(uint32_t word);               // the hardware decoder: op == "" if the word is illegal
std::string text(const Inst& m, const std::string& target = "");   // "addi     a0, a0, 1"
void deps(Inst& m);                       // fills w / r1 / r2 / load

// bit fields of a word in its format, for the studio: [{name, bits, value}, ...] as text
std::string fieldsJson(uint32_t word, char fmt);

}  // namespace isa
