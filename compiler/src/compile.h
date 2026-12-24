// compile.h - one compilation from source text to a JSON description of every phase
#pragma once
#include <string>
#include <cstdint>
#include <vector>
#include "json.h"

struct Options {
    std::string mode = "rd";        // "rd" = hand-written (recursive descent), "yacc" = Lex/Yacc (LALR)
    int K = 6;                      // allocatable registers per class
    bool graphColouring = true;     // register allocator: graph colouring or linear scan
    bool optimise = true;
    bool run = true;                // assemble + simulate
    bool trace = true;              // record parse traces / trees (off for benchmarks)
    long long steps = 2000000;      // instruction limit
    long long timeMs = 5000;        // time limit of the simulated run
    long long stackKB = 1024;       // memory (stack) limit of the simulated run
    bool derivation = false;        // also produce leftmost / rightmost derivations as text (CLI --derive)
    std::string input;              // standard input of the program (scanf, getchar)
};

// Reentrant: may be called from several threads at once (the Lex/Yacc part
// is serialised internally because the generated scanner and parser use
// global variables).
J compileSource(const std::string& source, const Options& opt);

// A program made of several C files: each is compiled to assembly and then
// assembled into its own object file; the linker joins them with crt0.o and
// libc.a, the loader starts the result and the CPU runs it.
// The result has the program-wide stages at the top level and the per-file
// compiler phases in "modules".
struct SourceFile { std::string name, source; };
// exeOut / objOut (optional) receive the bytes of a.out and of every x.o
J buildProgram(const std::vector<SourceFile>& files, const Options& opt,
               std::vector<uint8_t>* exeOut = nullptr, std::vector<std::vector<uint8_t>>* objOut = nullptr);

// link object files read from disk with crt0.o and libc.a (minic a.o b.o -o prog)
struct ObjectFile;
struct Executable;
J linkWithRuntime(const std::vector<ObjectFile>& objects, Executable& exe);

// helpers shared with main.cpp
std::string diagLine(const J& d);                 // "[SEMANTIC ERROR] Line 5: ..." (FR-14 format)
