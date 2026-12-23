@echo off
rem Build the compiler on Windows (MinGW g++ needed; WinFlexBison optional)
rem The new binary is built as minic_new.exe and replaces minic.exe only if the build succeeds.
cd /d "%~dp0compiler"
if not exist build mkdir build
if /i "%~1"=="generate" (
  echo Regenerating parser with win_bison and scanner with win_flex ...
  win_bison -d -v -o build\parser.cpp src\parser.y || goto :fail
  win_flex -o build\lexer.cpp src\lexer.l || goto :fail
)
g++ -std=gnu++17 -O2 -static -Wl,--stack,16777216 -Isrc -Ibuild -o minic_new.exe build\parser.cpp build\lexer.cpp src\preprocess.cpp src\hand_lexer.cpp src\hand_parser.cpp src\grammar.cpp src\semantic.cpp src\irgen.cpp src\analysis.cpp src\codegen.cpp src\vm.cpp src\isa.cpp src\assembler.cpp src\elf.cpp src\linker.cpp src\loader.cpp src\cpu.cpp src\compile.cpp src\threads_win32.cpp src\main.cpp -pthread || goto :fail
move /y minic_new.exe minic.exe >nul || goto :fail
echo.
echo Built compiler\minic.exe   Now run:  run.bat
exit /b 0
:fail
echo Build failed. Check the compiler messages above.
exit /b 1
