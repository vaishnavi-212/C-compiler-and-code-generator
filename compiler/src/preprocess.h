// preprocess.h - the C preprocessor (front end, stage 0)
#pragma once
#include <string>
#include "json.h"

struct PPStats { int defines = 0, expansions = 0, includes = 0, conditionals = 0; bool changed = false; J macros = J::arr(); };

// Expands macros and conditional compilation; keeps every line on its line number.
// Diagnostics go to g_diags with phase "preprocessor".
std::string preprocess(const std::string& source, PPStats& st);
