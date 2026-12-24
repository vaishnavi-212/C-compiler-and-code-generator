# Build with the bundled Flex and Bison outputs.
CXX      ?= g++
BISON    ?= bison
FLEX     ?= flex
CXXFLAGS ?= -std=gnu++17 -O2 -Wall -Wno-unused-function -Wno-sign-compare -Wno-misleading-indentation
LDFLAGS  ?= -pthread
SRC      = src/preprocess.cpp src/hand_lexer.cpp src/hand_parser.cpp src/grammar.cpp src/semantic.cpp src/irgen.cpp src/analysis.cpp \
           src/codegen.cpp src/vm.cpp src/isa.cpp src/assembler.cpp src/elf.cpp src/linker.cpp src/loader.cpp src/cpu.cpp src/compile.cpp src/threads_win32.cpp src/main.cpp
BIN      = minic

all: $(BIN)

generate:
	@mkdir -p build
	$(BISON) -d -v -o build/parser.cpp src/parser.y
	$(FLEX) -o build/lexer.cpp src/lexer.l

$(BIN): build/parser.cpp build/parser.hpp build/lexer.cpp $(SRC) src/*.h
	$(CXX) $(CXXFLAGS) -Isrc -Ibuild -o $@ build/parser.cpp build/lexer.cpp $(SRC) $(LDFLAGS)

prebuilt: all

clean:
	rm -f $(BIN)

.PHONY: all prebuilt generate clean
