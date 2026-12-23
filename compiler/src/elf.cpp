// ============================================================================
// elf.cpp - reading and writing ELF32 files for RISC-V
// ----------------------------------------------------------------------------
// ELF (Executable and Linkable Format) is the file format of object files
// and executables on Linux and on RISC-V toolchains:
//
//   +-----------------+  ELF header: magic 7f 'E' 'L' 'F', 32/64 bit, endianness,
//   | ELF header      |  type (REL = object file, EXEC = executable), machine
//   +-----------------+  (243 = RISC-V), entry point, where the tables are
//   | program headers |  EXEC only: the SEGMENTS the loader must place in memory
//   +-----------------+
//   | .text           |  machine code
//   | .rodata         |  constants (string literals, float constants)
//   | .data           |  initialised global variables
//   | .rela.text      |  REL only: relocations (holes the linker must fill)
//   | .symtab .strtab |  symbol table and the names it uses
//   | .shstrtab       |  names of the sections
//   +-----------------+
//   | section headers |  one entry per section: name, type, offset, size ...
//   +-----------------+
// ============================================================================
#include <cstdio>
#include <cstring>
#include <map>
#include "objfile.h"

namespace {

const uint16_t EM_RISCV = 243;
const uint32_t EF_RISCV_FLOAT_ABI_SINGLE = 0x2;
enum { SHT_NULL = 0, SHT_PROGBITS = 1, SHT_SYMTAB = 2, SHT_STRTAB = 3, SHT_RELA = 4 };
enum { SHF_WRITE = 1, SHF_ALLOC = 2, SHF_EXECINSTR = 4, SHF_INFO_LINK = 0x40 };
const uint16_t SHN_ABS = 0xfff1;

struct Out {
    std::vector<uint8_t> b;
    void u8(uint8_t v) { b.push_back(v); }
    void u16(uint16_t v) { u8(v & 0xff); u8(v >> 8); }
    void u32(uint32_t v) { for (int k = 0; k < 4; k++) u8((v >> (8 * k)) & 0xff); }
    void align(size_t a) { while (b.size() % a) u8(0); }
    void pad(size_t to) { while (b.size() < to) u8(0); }
    void put32(size_t at, uint32_t v) { for (int k = 0; k < 4; k++) b[at + k] = (v >> (8 * k)) & 0xff; }
    void put16(size_t at, uint16_t v) { b[at] = v & 0xff; b[at + 1] = v >> 8; }
    void bytes(const std::vector<uint8_t>& v) { b.insert(b.end(), v.begin(), v.end()); }
};

struct StrTab {
    std::vector<uint8_t> b{0};
    std::map<std::string, uint32_t> at;
    uint32_t add(const std::string& s) {
        if (s.empty()) return 0;
        auto it = at.find(s);
        if (it != at.end()) return it->second;
        uint32_t o = (uint32_t)b.size();
        for (char c : s) b.push_back((uint8_t)c);
        b.push_back(0);
        return at[s] = o;
    }
};

struct SecHdr { uint32_t name, type, flags, addr, offset, size, link, info, align, entsize; };

void header(Out& o, uint16_t type, uint32_t entry, uint32_t phoff, uint16_t phnum) {
    const uint8_t ident[16] = {0x7f, 'E', 'L', 'F', 1 /*32-bit*/, 1 /*little endian*/, 1 /*version*/, 0 /*System V ABI*/};
    for (uint8_t c : ident) o.u8(c);
    o.u16(type); o.u16(EM_RISCV); o.u32(1); o.u32(entry); o.u32(phoff);
    o.u32(0);                                  // e_shoff, patched later
    o.u32(EF_RISCV_FLOAT_ABI_SINGLE);
    o.u16(52); o.u16(phnum ? 32 : 0); o.u16(phnum); o.u16(40);
    o.u16(0); o.u16(0);                        // e_shnum, e_shstrndx, patched later
}

void sectionTable(Out& o, std::vector<SecHdr>& sh, uint16_t shstrndx) {
    o.align(4);
    o.put32(32, (uint32_t)o.b.size());
    for (auto& s : sh) { o.u32(s.name); o.u32(s.type); o.u32(s.flags); o.u32(s.addr); o.u32(s.offset); o.u32(s.size); o.u32(s.link); o.u32(s.info); o.u32(s.align); o.u32(s.entsize); }
    o.put16(48, (uint16_t)sh.size());
    o.put16(50, shstrndx);
}

uint32_t secFlags(int s) { return s == SEC_TEXT ? SHF_ALLOC | SHF_EXECINSTR : s == SEC_DATA ? SHF_ALLOC | SHF_WRITE : SHF_ALLOC; }

uint8_t stInfo(const ObjSymbol& y) {
    uint8_t t = y.type == 'F' ? 2 : y.type == 'O' ? 1 : y.type == 'S' ? 4 : 0;
    return (uint8_t)((y.global ? 1 : 0) << 4 | t);
}

void writeSymtab(Out& o, const std::vector<ObjSymbol>& syms, StrTab& str, SecHdr& h, const int* shndx) {
    o.align(4);
    h.offset = (uint32_t)o.b.size();
    for (auto& y : syms) {
        o.u32(str.add(y.name)); o.u32(y.value); o.u32(y.size); o.u8(y.name.empty() ? 0 : stInfo(y)); o.u8(0);
        o.u16(y.type == 'S' ? SHN_ABS : (uint16_t)shndx[y.sec]);
    }
    h.size = (uint32_t)o.b.size() - h.offset;
    h.type = SHT_SYMTAB; h.align = 4; h.entsize = 16;
    uint32_t firstGlobal = (uint32_t)syms.size();
    for (size_t i = 0; i < syms.size(); i++) if (syms[i].global) { firstGlobal = (uint32_t)i; break; }
    h.info = firstGlobal;
}

}  // namespace

// ---------------------------------------------------------------- object file (ET_REL)
std::vector<uint8_t> writeElfObject(const ObjectFile& obj) {
    Out o;
    header(o, 1 /*ET_REL*/, 0, 0, 0);
    StrTab shstr, str;
    std::vector<SecHdr> sh(1, SecHdr{0, 0, 0, 0, 0, 0, 0, 0, 0, 0});
    int shndx[SEC_COUNT] = {0, 0, 0, 0};
    for (int s = 1; s < SEC_COUNT; s++) {          // .text .rodata .data, always present (maybe empty)
        o.align(4);
        SecHdr h{shstr.add(SEC_NAME[s]), SHT_PROGBITS, secFlags(s), 0, (uint32_t)o.b.size(), (uint32_t)obj.sec[s].size(), 0, 0, 4, 0};
        o.bytes(obj.sec[s]);
        shndx[s] = (int)sh.size();
        sh.push_back(h);
    }
    int symtabIdx = (int)sh.size() + 0;
    // relocation sections come next, then .symtab, .strtab, .shstrtab
    std::vector<int> relSecs;
    for (int s = 1; s < SEC_COUNT; s++) for (auto& r : obj.relocs) if (r.sec == s) { relSecs.push_back(s); break; }
    symtabIdx = (int)sh.size() + (int)relSecs.size();
    for (int s : relSecs) {
        o.align(4);
        SecHdr h{shstr.add(std::string(".rela") + SEC_NAME[s]), SHT_RELA, SHF_INFO_LINK, 0, (uint32_t)o.b.size(), 0, (uint32_t)symtabIdx, (uint32_t)shndx[s], 4, 12};
        for (auto& r : obj.relocs) if (r.sec == s) { o.u32(r.offset); o.u32((uint32_t)r.sym << 8 | (uint32_t)r.type); o.u32((uint32_t)r.addend); }
        h.size = (uint32_t)o.b.size() - h.offset;
        sh.push_back(h);
    }
    SecHdr sym{shstr.add(".symtab"), 0, 0, 0, 0, 0, (uint32_t)symtabIdx + 1, 0, 4, 16};
    writeSymtab(o, obj.syms, str, sym, shndx);
    sh.push_back(sym);
    SecHdr strh{shstr.add(".strtab"), SHT_STRTAB, 0, 0, (uint32_t)o.b.size(), (uint32_t)str.b.size(), 0, 0, 1, 0};
    o.bytes(str.b);
    sh.push_back(strh);
    uint32_t shName = shstr.add(".shstrtab");
    SecHdr shs{shName, SHT_STRTAB, 0, 0, (uint32_t)o.b.size(), (uint32_t)shstr.b.size(), 0, 0, 1, 0};
    o.bytes(shstr.b);
    sh.push_back(shs);
    sectionTable(o, sh, (uint16_t)(sh.size() - 1));
    return o.b;
}

// ---------------------------------------------------------------- executable (ET_EXEC)
std::vector<uint8_t> writeElfExec(const ExecImage& x) {
    Out o;
    header(o, 2 /*ET_EXEC*/, x.entry, 52, 2);
    // two program headers, filled in once the offsets are known
    size_t ph = o.b.size();
    for (int i = 0; i < 2 * 32; i++) o.u8(0);
    StrTab shstr, str;
    std::vector<SecHdr> sh(1, SecHdr{0, 0, 0, 0, 0, 0, 0, 0, 0, 0});
    int shndx[SEC_COUNT] = {0, 0, 0, 0};
    // segment 1 (R X): .text followed by .rodata, at file offset 0x1000
    o.pad(0x1000);
    uint32_t textOff = (uint32_t)o.b.size();
    for (int s : {SEC_TEXT, SEC_RODATA}) {
        o.pad(textOff + (x.addr[s] - x.addr[SEC_TEXT]));
        SecHdr h{shstr.add(SEC_NAME[s]), SHT_PROGBITS, secFlags(s), x.addr[s], (uint32_t)o.b.size(), (uint32_t)x.bytes[s].size(), 0, 0, 4, 0};
        o.bytes(x.bytes[s]);
        shndx[s] = (int)sh.size();
        sh.push_back(h);
    }
    uint32_t textSize = (uint32_t)o.b.size() - textOff;
    // segment 2 (R W): .data, on the next page boundary of the file
    o.pad((o.b.size() + 0xfff) & ~(size_t)0xfff);
    uint32_t dataOff = (uint32_t)o.b.size();
    SecHdr dh{shstr.add(".data"), SHT_PROGBITS, secFlags(SEC_DATA), x.addr[SEC_DATA], dataOff, (uint32_t)x.bytes[SEC_DATA].size(), 0, 0, 4, 0};
    o.bytes(x.bytes[SEC_DATA]);
    shndx[SEC_DATA] = (int)sh.size();
    sh.push_back(dh);
    uint32_t dataSize = (uint32_t)x.bytes[SEC_DATA].size();
    // program headers: PT_LOAD = 1; flags X=1 W=2 R=4
    auto phdr = [&](size_t at, uint32_t off, uint32_t va, uint32_t sz, uint32_t flags) {
        o.put32(at, 1); o.put32(at + 4, off); o.put32(at + 8, va); o.put32(at + 12, va);
        o.put32(at + 16, sz); o.put32(at + 20, sz); o.put32(at + 24, flags); o.put32(at + 28, 0x1000);
    };
    phdr(ph, textOff, x.addr[SEC_TEXT], textSize, 4 | 1);
    phdr(ph + 32, dataOff, x.addr[SEC_DATA], dataSize, 4 | 2);
    // symbol table (kept so debuggers and our studio can show names)
    int symtabIdx = (int)sh.size();
    SecHdr sym{shstr.add(".symtab"), 0, 0, 0, 0, 0, (uint32_t)symtabIdx + 1, 0, 4, 16};
    writeSymtab(o, x.syms, str, sym, shndx);
    sh.push_back(sym);
    SecHdr strh{shstr.add(".strtab"), SHT_STRTAB, 0, 0, (uint32_t)o.b.size(), (uint32_t)str.b.size(), 0, 0, 1, 0};
    o.bytes(str.b);
    sh.push_back(strh);
    uint32_t shName = shstr.add(".shstrtab");
    SecHdr shs{shName, SHT_STRTAB, 0, 0, (uint32_t)o.b.size(), (uint32_t)shstr.b.size(), 0, 0, 1, 0};
    o.bytes(shstr.b);
    sh.push_back(shs);
    sectionTable(o, sh, (uint16_t)(sh.size() - 1));
    return o.b;
}

// ---------------------------------------------------------------- reading
namespace {
struct Sh { std::string name; uint32_t type, flags, addr, offset, size, link, info, align, entsize; };

bool sections(const std::vector<uint8_t>& f, std::vector<Sh>& out, std::string& err) {
    if (f.size() < 52 || f[0] != 0x7f || f[1] != 'E' || f[2] != 'L' || f[3] != 'F') { err = "not an ELF file (bad magic number)"; return false; }
    if (f[4] != 1 || f[5] != 1) { err = "not a 32-bit little-endian ELF file"; return false; }
    if (rd16(f, 18) != EM_RISCV) { err = "not a RISC-V file (e_machine = " + std::to_string(rd16(f, 18)) + ")"; return false; }
    uint32_t shoff = rd32(f, 32);
    uint16_t shnum = rd16(f, 48), shstrndx = rd16(f, 50);
    if (shoff + 40ull * shnum > f.size()) { err = "section header table outside the file"; return false; }
    for (int i = 0; i < shnum; i++) {
        size_t a = shoff + 40 * (size_t)i;
        out.push_back(Sh{"", rd32(f, a + 4), rd32(f, a + 8), rd32(f, a + 12), rd32(f, a + 16), rd32(f, a + 20), rd32(f, a + 24), rd32(f, a + 28), rd32(f, a + 32), rd32(f, a + 36)});
        out.back().flags = rd32(f, a + 8);
        out.back().name = std::to_string(rd32(f, a));      // index for now
    }
    if (shstrndx < out.size()) {
        const Sh& ss = out[shstrndx];
        for (auto& s : out) {
            uint32_t n = (uint32_t)std::stoul(s.name);
            std::string nm;
            for (size_t p = ss.offset + n; p < f.size() && p < ss.offset + ss.size && f[p]; p++) nm += (char)f[p];
            s.name = nm;
        }
    }
    return true;
}
std::string cstrAt(const std::vector<uint8_t>& f, size_t p) { std::string s; while (p < f.size() && f[p]) s += (char)f[p++]; return s; }
}  // namespace

bool readElfObject(const std::vector<uint8_t>& f, ObjectFile& o, std::string& err) {
    std::vector<Sh> sh;
    if (!sections(f, sh, err)) return false;
    if (rd16(f, 16) != 1) { err = "not a relocatable object file (e_type is not ET_REL)"; return false; }
    std::map<int, int> secMap;                     // ELF section index -> SecId
    for (size_t i = 0; i < sh.size(); i++) {
        int id = sh[i].name == ".text" ? SEC_TEXT : sh[i].name == ".rodata" ? SEC_RODATA : sh[i].name == ".data" ? SEC_DATA : -1;
        if (id < 0) continue;
        secMap[(int)i] = id;
        if (sh[i].offset + (size_t)sh[i].size > f.size()) { err = "section " + sh[i].name + " outside the file"; return false; }
        o.sec[id].assign(f.begin() + sh[i].offset, f.begin() + sh[i].offset + sh[i].size);
    }
    for (auto& s : sh) {
        if (s.type != SHT_SYMTAB) continue;
        const Sh& st = sh[s.link];
        for (uint32_t p = s.offset; p + 16 <= s.offset + s.size; p += 16) {
            ObjSymbol y;
            y.name = cstrAt(f, st.offset + rd32(f, p));
            y.value = rd32(f, p + 4); y.size = rd32(f, p + 8);
            uint8_t info = f[p + 12]; uint16_t ndx = rd16(f, p + 14);
            y.global = (info >> 4) == 1;
            int t = info & 15;
            y.type = t == 2 ? 'F' : t == 1 ? 'O' : t == 4 ? 'S' : 'N';
            y.sec = secMap.count(ndx) ? secMap[ndx] : SEC_UND;
            o.syms.push_back(y);
        }
    }
    for (auto& s : sh) {
        if (s.type != SHT_RELA) continue;
        int target = secMap.count((int)s.info) ? secMap[(int)s.info] : -1;
        if (target < 0) continue;
        for (uint32_t p = s.offset; p + 12 <= s.offset + s.size; p += 12) {
            Reloc r; r.sec = target; r.offset = rd32(f, p);
            uint32_t info = rd32(f, p + 4);
            r.sym = (int)(info >> 8); r.type = (int)(info & 0xff); r.addend = (int32_t)rd32(f, p + 8);
            o.relocs.push_back(r);
        }
    }
    if (o.syms.empty()) o.syms.push_back(ObjSymbol());
    return true;
}

J elfSummary(const std::vector<uint8_t>& f) {
    J o = J::obj();
    std::vector<Sh> sh;
    std::string err;
    if (!sections(f, sh, err)) return o.set("error", err);
    char b[64];
    std::string magic;
    for (int i = 0; i < 16; i++) { snprintf(b, sizeof b, "%02x ", f[i]); magic += b; }
    uint16_t type = rd16(f, 16);
    snprintf(b, sizeof b, "0x%08x", rd32(f, 24));
    o.set("magic", magic).set("class", "ELF32").set("data", "little endian").set("type", type == 1 ? "REL (relocatable object file)" : type == 2 ? "EXEC (executable file)" : "other")
     .set("machine", "RISC-V (243)").set("flags", "0x2 (single-precision float ABI)").set("entry", b)
     .set("phoff", (long long)rd32(f, 28)).set("phnum", (long long)rd16(f, 44)).set("shoff", (long long)rd32(f, 32)).set("shnum", (long long)rd16(f, 48))
     .set("bytes", (long long)f.size());
    static const char* tn[] = {"NULL", "PROGBITS", "SYMTAB", "STRTAB", "RELA"};
    J secs = J::arr();
    for (size_t i = 0; i < sh.size(); i++) {
        std::string fl;
        if (sh[i].flags & SHF_WRITE) fl += "W";
        if (sh[i].flags & SHF_ALLOC) fl += "A";
        if (sh[i].flags & SHF_EXECINSTR) fl += "X";
        if (sh[i].flags & SHF_INFO_LINK) fl += "I";
        secs.push(J::obj().set("i", (long long)i).set("name", sh[i].name).set("type", sh[i].type < 5 ? tn[sh[i].type] : "?")
                      .set("addr", (long long)sh[i].addr).set("off", (long long)sh[i].offset).set("size", (long long)sh[i].size).set("flags", fl)
                      .set("link", (long long)sh[i].link).set("info", (long long)sh[i].info).set("entsize", (long long)sh[i].entsize));
    }
    o.set("sections", secs);
    J ph = J::arr();
    uint32_t phoff = rd32(f, 28);
    for (int i = 0; i < rd16(f, 44); i++) {
        size_t a = phoff + 32 * (size_t)i;
        uint32_t fl = rd32(f, a + 24);
        std::string flags = std::string(fl & 4 ? "R" : "-") + (fl & 2 ? "W" : "-") + (fl & 1 ? "X" : "-");
        ph.push(J::obj().set("type", rd32(f, a) == 1 ? "LOAD" : "other").set("off", (long long)rd32(f, a + 4)).set("vaddr", (long long)rd32(f, a + 8))
                    .set("filesz", (long long)rd32(f, a + 16)).set("memsz", (long long)rd32(f, a + 20)).set("flags", flags).set("align", (long long)rd32(f, a + 28)));
    }
    o.set("segments", ph);
    return o;
}
