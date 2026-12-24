# Compiler Studio · Version 7

Compiler Studio compiles a teaching subset of C to 32-bit RISC-V, links ELF objects and runs the executable in a simulated CPU. The C++17 compiler works from the command line. The local dashboard uses Python 3 and browser JavaScript to display compiler results for the files in the editor.

## Build and run

Run commands from the repository root. Build first, especially after updating an existing checkout. The server can reuse an older local binary.

| Platform | Prerequisites | Build | Launch |
| --- | --- | --- | --- |
| macOS | Xcode Command Line Tools (`xcode-select --install`), Python 3 | `./build.sh` | `./run.sh` |
| Linux | GNU Make, g++ with C++17, Python 3. On Debian/Ubuntu install `build-essential python3` | `./build.sh` | `./run.sh` |
| Windows | MinGW-w64 g++ with pthread support and Python 3 on PATH | `.\build.bat` | `.\run.bat` |

Open [localhost:8000](http://localhost:8000). To use another port without opening a browser automatically, run `python3 server.py 8080 --no-browser` (Windows uses `py`). Stop with Ctrl+C. No JavaScript package installation is required.

The scanner, parser, parser header and Bison state report in `compiler/build/` belong together. Normal builds use the supplied files. After editing `lexer.l` or `parser.y`, run `make -C compiler generate` with Flex and modern GNU Bison, then rebuild. On macOS, set `BISON` to the modern binary if the system version is 2.3. Windows users with WinFlexBison can run `build.bat generate`.

## Architecture

```mermaid
flowchart TD
  C["C files"] --> F["1 Front End · preprocess, scan, parse, check types"]
  F -->|Three-address code| O["2 Optimizer · CFG, liveness, rewrite passes"]
  O --> G["3 Code Generation · allocate registers, emit assembly, assemble"]
  G -->|ELF objects| L["4 Linker and Loader · resolve symbols, patch references, map segments"]
  L --> CPU["RISC-V CPU simulation"]
  O --> VM["TAC interpreter"]
  VM --> Compare["Compare output and exit status"]
  CPU --> Compare
```

See the [detailed engine diagram](docs/architecture.mmd). The compiler driver in `compiler/src/compile.cpp` collects phase results and diagnostics. The studio sends source files and input to the local server, which invokes the compiler in a child process.

### 1 Front End

The preprocessor expands object and function macros, handles conditional compilation and recognises built-in headers. Choose the hand-written DFA scanner and recursive-descent parser or the Flex scanner and Bison LALR(1) parser. Both produce a concrete parse tree and a common AST. Dynamic arrays store tokens. Hash tables support keyword lookup and nested scopes. Semantic analysis resolves names and checks types before lowering expressions, branches and memory operations to three-address code (TAC).

The Parser panel shows derivations, grammar rules and traces. For the hand-written grammar the dashboard computes FIRST and FOLLOW sets from backend productions by iterating until the sets stop changing. Lex/Yacc exposes parser states and shift/reduce actions. Error recovery can report multiple problems. Later phases stop when a prerequisite fails.

### 2 Optimizer

Leaders partition TAC into basic blocks. Branch targets and fall-through paths form the control-flow graph. Backward liveness propagates uses and definitions across successors. Repeated passes fold constants, propagate constants and copies, simplify identities and branches, and eliminate dead code. Compare the original and transformed instructions in the optimisation view.

### 3 Code Generation

Inspect live intervals, the interference graph, graph colouring and stack spills. Linear scan is an alternative allocator. The generator emits RISC-V assembly. A two-pass assembler lays out sections and labels, expands pseudo-instructions and produces little-endian ELF32 objects with symbols and relocation records.

### 4 Linker and Loader

The static linker combines user objects, startup code and selected library members. It resolves symbols, merges sections and patches references. The fixed-address loader maps loadable segments at their linked addresses, zero-fills remaining storage, creates a downward-growing stack and initialises the stack pointer and entry PC.

The simulator fetches, decodes and executes instructions. Inspect registers, memory, output, diagnostics, instruction counts and the five-stage pipeline model. The integrated run compares output and exit status with the TAC interpreter. OS concepts include process isolation, execution budgets, segment permissions, stack and heap management, simulated system calls and worker threads for batch compilation.

## Try the studio

Choose an example, select **Hand-written** or **Lex / Yacc**, then use **Compile** or enable **Live**. Select a phase along the top. Use the theme button to switch palettes. Add a file with **+ file**, double-click a tab to rename it, or use × to remove it. The selected file drives the compiler views. Linking and execution cover the complete program.

| Example in `examples/` | What to inspect |
| --- | --- |
| `00_grammar_demo.c` | Fragment wrapping, tokens and derivations |
| `03_optimise_me.c` | TAC before and after optimisation |
| `05_register_pressure.c` | Allocation with a small register budget |
| `08_separate_compilation/` | Calls between two files and resolved relocations |
| `15_link_errors/` | Missing and duplicate definitions |
| `21_switch_scanf.c` | Program input from the matching .in file |
| `24_bst_malloc.c` | Recursive operations on heap-allocated nodes |

## Command line

Use `compiler/minic.exe` on Windows. The following shell commands write intermediate files in a temporary directory.

```sh
compiler/minic --mode yacc --lexer --parser examples/01_hello_loops.c
compiler/minic --ir --cfg --opt examples/03_optimise_me.c
compiler/minic -K 3 --alloc ls --regalloc --codegen examples/05_register_pressure.c
compiler/minic --link --load --run examples/08_separate_compilation/*.c
compiler/minic --input-file examples/21_switch_scanf.in examples/21_switch_scanf.c

root="$PWD"
(
  cd "$(mktemp -d)" || exit 1
  "$root/compiler/minic" -c "$root"/examples/08_separate_compilation/*.c
  "$root/compiler/minic" main.o mathlib.o -o prog
  "$root/compiler/minic" --exec prog
)
```

Use `-S` for assembly, `-O0` to disable optimisation, or `--json` for structured results. In JSON mode check `diagnostics` and `stoppedAt` even when the process exits successfully. A source fragment may be wrapped in a generated main function. Use a complete function for diagnostic tests.

## Language and target limits

- Supports integer, character, float and void types, pointers, fixed-size arrays, strings, structs, unions, enums, typedefs, casts, sizeof, global and static storage, prototypes, recursion, loops, switch, goto, short-circuit logic and bitwise operations.
- Only selected library functions and built-in headers are available. Examples exercise printf, scanf, getchar, string functions and malloc. Arbitrary header files are ignored with a warning.
- Variable-length arrays, function pointers and passing or returning structs by value are unsupported. Unsigned int uses signed 32-bit behaviour, long long is 32-bit and double uses single precision.
- The simulator handles the project's RV32I, M and single-precision F instruction subset. Pipeline statistics are educational estimates. Execution uses fixed addresses, static linking and a simulated runtime. Instruction, stack and time limits can stop a program.

## Tests

Build first. The reference suite needs a host C compiler named `gcc` (Apple Clang also works). Run from the repository root.

```sh
python3 tests/run_tests.py
python3 tests/test_pipeline.py
python3 tests/fuzz.py
```

The reference suite compares stdout and exit codes for 30 programs under five configurations and checks agreement with the TAC interpreter. The pipeline tests exercise both front ends, phase-specific errors and ELF round trips. The mutation test checks for crashes and malformed JSON over 200 deterministic inputs by default.
