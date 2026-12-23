// ============================================================================
// clib.h - the parts of the C library that talk to the outside world, shared by
//          the RISC-V CPU (environment calls from libc.a) and the TAC
//          interpreter, so both produce exactly the same output:
//   format()   printf's formatting:  %d %i %u %x %X %o %c %s %f %e %g %p %%
//              with flags (- + space # 0), width, precision, '*', and the
//              length modifiers h l ll z (accepted; every value is 32-bit)
//   scan()     scanf's parsing:      %d %i %u %x %o %c %s %f %e %g %[*] and
//              literal characters; returns the number of values stored, or -1
//              (EOF) if the input ended before the first conversion
//   math()     sqrt pow fabs floor ceil sin cos exp log  (single precision)
//   lcg        rand / srand: the classic linear congruential generator
// ============================================================================
#pragma once
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>

namespace clib {

inline float asFloat(uint32_t u) { float f; memcpy(&f, &u, 4); return f; }
inline uint32_t asBits(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }

// nextWord(): the next 32-bit argument;  str(addr): the C string at addr
inline std::string format(const std::string& fmt, const std::function<uint32_t()>& nextWord, const std::function<std::string(uint32_t)>& str) {
    std::string out;
    for (size_t k = 0; k < fmt.size(); k++) {
        if (fmt[k] != '%') { out += fmt[k]; continue; }
        size_t j = k + 1;
        std::string spec = "%";
        while (j < fmt.size() && strchr("-+ #0", fmt[j])) spec += fmt[j++];
        if (j < fmt.size() && fmt[j] == '*') { spec += std::to_string((int32_t)nextWord()); j++; }
        else while (j < fmt.size() && isdigit((unsigned char)fmt[j])) spec += fmt[j++];
        if (j < fmt.size() && fmt[j] == '.') {
            spec += fmt[j++];
            if (j < fmt.size() && fmt[j] == '*') { spec += std::to_string((int32_t)nextWord()); j++; }
            else while (j < fmt.size() && isdigit((unsigned char)fmt[j])) spec += fmt[j++];
        }
        while (j < fmt.size() && strchr("hlLzjt", fmt[j])) j++;          // length modifiers: all values are 32-bit
        if (j >= fmt.size()) { out += fmt.substr(k); break; }
        char conv = fmt[j];
        char buf[512];
        buf[0] = 0;
        switch (conv) {
            case '%': strcpy(buf, "%"); break;
            case 'd': case 'i': snprintf(buf, sizeof buf, (spec + "d").c_str(), (int32_t)nextWord()); break;
            case 'u': case 'x': case 'X': case 'o': snprintf(buf, sizeof buf, (spec + conv).c_str(), (unsigned)nextWord()); break;
            case 'c': snprintf(buf, sizeof buf, (spec + "c").c_str(), (int)(unsigned char)nextWord()); break;
            case 'f': case 'F': case 'e': case 'E': case 'g': case 'G': snprintf(buf, sizeof buf, (spec + conv).c_str(), (double)asFloat(nextWord())); break;
            case 'p': snprintf(buf, sizeof buf, "0x%x", (unsigned)nextWord()); break;
            case 's': {
                uint32_t a = nextWord();
                std::string s = a ? str(a) : std::string("(null)");
                std::string out2(s.size() + 600, '\0');
                int n = snprintf(&out2[0], out2.size(), (spec + "s").c_str(), s.c_str());
                out2.resize(n > 0 ? std::min<size_t>((size_t)n, out2.size() - 1) : 0);
                out += out2;
                k = j;
                continue;
            }
            default: out += fmt.substr(k, j - k + 1); k = j; continue;
        }
        out += buf;
        k = j;
    }
    return out;
}

struct ScanTarget {
    std::function<uint32_t()> nextAddr;                       // where the next value goes
    std::function<void(uint32_t, int32_t)> storeInt;
    std::function<void(uint32_t, float)> storeFloat;
    std::function<void(uint32_t, uint8_t)> storeByte;
};

inline int scan(const std::string& fmt, const std::string& in, size_t& pos, const ScanTarget& t) {
    int stored = 0;
    bool any = false;                                         // did a conversion consume input?
    auto ws = [&] { while (pos < in.size() && isspace((unsigned char)in[pos])) pos++; };
    for (size_t k = 0; k < fmt.size(); k++) {
        char f = fmt[k];
        if (isspace((unsigned char)f)) { ws(); continue; }
        if (f != '%') { if (pos < in.size() && in[pos] == f) { pos++; continue; } break; }
        k++;
        if (k < fmt.size() && fmt[k] == '%') { ws(); if (pos < in.size() && in[pos] == '%') { pos++; continue; } break; }
        bool skip = false;
        if (k < fmt.size() && fmt[k] == '*') { skip = true; k++; }
        int width = 0;
        while (k < fmt.size() && isdigit((unsigned char)fmt[k])) width = width * 10 + (fmt[k++] - '0');
        while (k < fmt.size() && strchr("hlLzjt", fmt[k])) k++;
        if (k >= fmt.size()) break;
        char c = fmt[k];
        if (c != 'c') ws();
        if (pos >= in.size()) return (stored == 0 && !any) ? -1 : stored;
        if (c == 'c') {
            int n = width ? width : 1;
            uint32_t a = skip ? 0 : t.nextAddr();
            for (int i = 0; i < n && pos < in.size(); i++) { if (!skip) t.storeByte(a + i, (uint8_t)in[pos]); pos++; }
            any = true;
            if (!skip) stored++;
            continue;
        }
        if (c == 's') {
            uint32_t a = skip ? 0 : t.nextAddr();
            int i = 0;
            while (pos < in.size() && !isspace((unsigned char)in[pos]) && (!width || i < width)) { if (!skip) t.storeByte(a + i, (uint8_t)in[pos]); pos++; i++; }
            if (!skip) { t.storeByte(a + i, 0); stored++; }
            any = true;
            continue;
        }
        size_t lim = width ? std::min(in.size(), pos + width) : in.size();
        std::string piece = in.substr(pos, lim - pos);
        char* end = nullptr;
        if (strchr("dixuo", c)) {
            int base = c == 'x' ? 16 : c == 'o' ? 8 : c == 'i' ? 0 : 10;
            long long v = strtoll(piece.c_str(), &end, base);
            if (end == piece.c_str()) break;                  // no number here: stop (matching failure)
            pos += (size_t)(end - piece.c_str());
            any = true;
            if (!skip) { t.storeInt(t.nextAddr(), (int32_t)v); stored++; }
        } else if (strchr("feEgGaF", c)) {
            float v = strtof(piece.c_str(), &end);
            if (end == piece.c_str()) break;
            pos += (size_t)(end - piece.c_str());
            any = true;
            if (!skip) { t.storeFloat(t.nextAddr(), v); stored++; }
        } else break;
    }
    return stored;
}

// math library: id 0 sqrt, 1 pow, 2 fabs, 3 floor, 4 ceil, 5 sin, 6 cos, 7 exp, 8 log
inline float math(int id, float a, float b) {
    switch (id) {
        case 0: return std::sqrt(a);
        case 1: return std::pow(a, b);
        case 2: return std::fabs(a);
        case 3: return std::floor(a);
        case 4: return std::ceil(a);
        case 5: return std::sin(a);
        case 6: return std::cos(a);
        case 7: return std::exp(a);
        case 8: return std::log(a);
    }
    return 0;
}
inline int mathId(const std::string& n) {
    static const char* names[] = {"sqrt", "pow", "fabs", "floor", "ceil", "sin", "cos", "exp", "log"};
    for (int i = 0; i < 9; i++) if (n == names[i]) return i;
    return -1;
}

// rand(): seed = seed * 1103515245 + 12345;  return (seed >> 16) & 0x7fff   (RAND_MAX = 32767)
inline int32_t lcgNext(uint32_t& seed) { seed = seed * 1103515245u + 12345u; return (int32_t)((seed >> 16) & 0x7fff); }

}  // namespace clib
