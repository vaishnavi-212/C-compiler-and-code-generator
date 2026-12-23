// ============================================================================
// loader.cpp - STAGE 2c: LOADER   (executable file  ->  process in memory)
// ----------------------------------------------------------------------------
// The loader is the part of the operating system that starts a program:
//   1. read the ELF header and check it (magic number, 32-bit, little endian,
//      RISC-V, executable)
//   2. for every PT_LOAD program header: create a memory SEGMENT at p_vaddr
//      with the permissions in p_flags, copy p_filesz bytes from the file and
//      fill the rest up to p_memsz with zeros (.bss)
//   3. create the STACK segment below 0x7ffffff0 (size = the memory limit)
//   4. set the registers: sp = top of the stack, pc = e_entry (_start);
//      every other register starts at 0
// Our linker writes static executables, so no dynamic libraries are loaded.
// ============================================================================
#include <algorithm>
#include <cstdio>
#include "objfile.h"

namespace {
std::string hx(uint32_t v) { char b[16]; snprintf(b, sizeof b, "0x%08x", v); return b; }
}

J loadExecutable(const std::vector<uint8_t>& f, const SimLimits& lim, Process& p) {
    J o = J::obj(), steps = J::arr();
    p = Process();
    auto fail = [&](const std::string& m) { steps.push(J::obj().set("step", "error").set("msg", m).set("ok", false)); o.set("steps", steps).set("error", "loader: " + m); return o; };
    auto ok = [&](const std::string& step, const std::string& m) { steps.push(J::obj().set("step", step).set("msg", m).set("ok", true)); };

    // ---- 1. ELF header ----
    if (f.size() < 52 || f[0] != 0x7f || f[1] != 'E' || f[2] != 'L' || f[3] != 'F') return fail("not an ELF file: the first bytes are not 7f 45 4c 46");
    if (f[4] != 1) return fail("not a 32-bit ELF file");
    if (f[5] != 1) return fail("not little endian");
    if (rd16(f, 18) != 243) return fail("built for another machine (e_machine = " + std::to_string(rd16(f, 18)) + "), not RISC-V");
    if (rd16(f, 16) != 2) return fail("not an executable (e_type = " + std::to_string(rd16(f, 16)) + "); object files must be linked first");
    uint32_t entry = rd32(f, 24), phoff = rd32(f, 28);
    uint16_t phnum = rd16(f, 44);
    ok("header", "ELF header: magic 7f 45 4c 46, ELF32, little endian, RISC-V, EXEC; entry point " + hx(entry) + ", " + std::to_string(phnum) + " program headers");

    // ---- 2. program headers -> segments ----
    J segs = J::arr();
    for (int i = 0; i < phnum; i++) {
        size_t a = phoff + 32 * (size_t)i;
        if (a + 32 > f.size()) return fail("program header " + std::to_string(i) + " is outside the file");
        if (rd32(f, a) != 1) continue;                     // only PT_LOAD
        uint32_t off = rd32(f, a + 4), va = rd32(f, a + 8), fsz = rd32(f, a + 16), msz = rd32(f, a + 20), fl = rd32(f, a + 24);
        if ((size_t)off + fsz > f.size()) return fail("segment " + std::to_string(i) + " is outside the file");
        if (msz > (64u << 20)) return fail("segment " + std::to_string(i) + " is too large");
        Segment s;
        s.x = fl & 1; s.w = (fl >> 1) & 1; s.r = (fl >> 2) & 1;
        s.name = s.x ? "text" : "data";
        s.base = va;
        s.bytes.assign(f.begin() + off, f.begin() + off + fsz);
        s.bytes.resize(msz, 0);                            // .bss would be the zero-filled tail
        std::string perm = std::string(s.r ? "R" : "-") + (s.w ? "W" : "-") + (s.x ? "X" : "-");
        ok("segment", "PT_LOAD: copy " + std::to_string(fsz) + " bytes from file offset " + hx(off) + " to " + hx(va) + " (" + perm + ")" +
                          (msz > fsz ? ", zero " + std::to_string(msz - fsz) + " more" : ""));
        segs.push(J::obj().set("name", s.name).set("vaddr", (long long)va).set("size", (long long)msz).set("filesz", (long long)fsz)
                      .set("fileOff", (long long)off).set("perm", perm));
        p.segs.push_back(std::move(s));
    }
    if (p.segs.empty()) return fail("no loadable segment");
    bool entryOk = false;
    for (auto& s : p.segs) if (s.x && entry >= s.base && entry < s.base + s.bytes.size()) entryOk = true;
    if (!entryOk) return fail("the entry point " + hx(entry) + " is not inside an executable segment");

    // ---- symbols (only for display, like a debugger) and the end of .text ----
    uint32_t shoff = rd32(f, 32);
    uint16_t shnum = rd16(f, 48), shstr = rd16(f, 50);
    auto shf = [&](int i, int k) { return rd32(f, shoff + 40 * (size_t)i + 4 * (size_t)k); };
    for (int i = 0; i < shnum && shoff; i++) {
        std::string nm;
        for (size_t q = shf(shstr, 4) + shf(i, 0); q < f.size() && f[q]; q++) nm += (char)f[q];
        if (nm == ".text") p.textEnd = shf(i, 3) + shf(i, 5);
        if (shf(i, 1) != 2) continue;                      // SHT_SYMTAB
        uint32_t strOff = shf((int)shf(i, 6), 4);
        for (uint32_t q = shf(i, 4); q + 16 <= shf(i, 4) + shf(i, 5); q += 16) {
            uint8_t info = f[q + 12];
            if ((info & 15) > 2) continue;
            std::string n;
            for (size_t c = strOff + rd32(f, q); c < f.size() && f[c]; c++) n += (char)f[c];
            if (n.empty() || n == "__global_pointer$" || n == "_etext" || n == "_edata" || n == "_end") continue;
            p.symbols.push_back({rd32(f, q + 4), n});
        }
    }
    std::sort(p.symbols.begin(), p.symbols.end());
    if (!p.textEnd) p.textEnd = p.segs[0].base + (uint32_t)p.segs[0].bytes.size();

    // ---- 3. stack ----
    uint32_t stackBytes = (uint32_t)std::max(16LL, std::min(lim.stackKB, 65536LL)) * 1024u;
    Segment st;
    st.name = "stack"; st.r = st.w = true; st.x = false;
    st.base = STACK_TOP - stackBytes;
    st.bytes.assign(stackBytes + 16, 0);                   // 16 bytes above the top, as the ABI keeps sp 16-byte aligned
    ok("stack", "stack segment " + hx(st.base) + " - " + hx(STACK_TOP) + " (" + std::to_string(stackBytes / 1024) + " KB, RW-), grows downwards");
    segs.push(J::obj().set("name", "stack").set("vaddr", (long long)st.base).set("size", (long long)stackBytes).set("filesz", 0).set("fileOff", -1).set("perm", "RW-"));
    p.segs.push_back(std::move(st));

    // ---- 4. registers ----
    p.pc = entry;
    p.sp = STACK_TOP;
    ok("registers", "pc = " + hx(entry) + " (_start), sp = " + hx(STACK_TOP) + ", all other registers = 0; jump to the entry point");
    p.ok = true;

    // memory dump of the loaded segments (first rows), for the studio
    J dump = J::arr();
    for (auto& s : p.segs) {
        if (s.name == "stack") continue;
        J rows = J::arr();
        size_t n = std::min<size_t>(s.bytes.size(), 16 * 48);
        for (size_t i = 0; i < n; i += 16) {
            std::string h, a;
            for (size_t k = i; k < i + 16 && k < s.bytes.size(); k++) {
                char b[4]; snprintf(b, sizeof b, "%02x", s.bytes[k]); h += b;
                a += (s.bytes[k] >= 32 && s.bytes[k] < 127) ? (char)s.bytes[k] : '.';
            }
            rows.push(J::obj().set("a", (long long)(s.base + i)).set("h", h).set("c", a));
        }
        dump.push(J::obj().set("name", s.name).set("base", (long long)s.base).set("size", (long long)s.bytes.size()).set("rows", rows)
                      .set("more", (long long)(s.bytes.size() - n)));
    }
    J syms = J::arr();
    for (auto& y : p.symbols) syms.push(J::obj().set("a", (long long)y.first).set("name", y.second));
    o.set("steps", steps).set("segments", segs).set("entry", (long long)entry).set("sp", (long long)STACK_TOP).set("textEnd", (long long)p.textEnd)
     .set("dump", dump).set("symbols", syms).set("fileBytes", (long long)f.size()).set("ok", true);
    return o;
}
