#!/bin/sh
# Build the compiler on Linux / macOS (needs g++, make; flex + bison to regenerate)
cd "$(dirname "$0")/compiler" || exit 1
if command -v flex >/dev/null && command -v bison >/dev/null; then make; else echo "flex/bison not found: using the generated files in compiler/build"; make prebuilt; fi
