// ============================================================================
// linker.cpp - STAGE 2b: LINKER   (object files + libc.a  ->  executable)
// ----------------------------------------------------------------------------
// 1. SYMBOL RESOLUTION  every undefined symbol must be defined by exactly one
//    object file. Undefined symbols that are still open are looked up in the
//    archive libc.a, and a member is linked only if it defines one of them.
//    Errors: "undefined reference to `f`", "multiple definition of `x`".
// 2. SECTION MERGING    the .text of all files go one after another into
//    one .text, the same for .rodata and .data.
// 3. ADDRESS ASSIGNMENT .text starts at 0x00400000 (then .rodata), .data at
//    0x10010000; every symbol gets   address = section base + piece offset + value.
// 4. RELOCATION         every hole recorded by the assembler is filled:
//       P = address of the hole, S = address of the symbol, A = addend
//       R_RISCV_JAL          jal offset         = S + A - P
//       R_RISCV_BRANCH       branch offset      = S + A - P
//       R_RISCV_PCREL_HI20   auipc upper bits   = (S + A - P + 0x800) >> 12
//       R_RISCV_PCREL_LO12_I addi lower 12 bits = (S + A - P) - (hi << 12),
//                            with S and P taken from the matching auipc
//       R_RISCV_32           32-bit word        = S + A
// 5. OUTPUT             an ELF executable whose entry point is _start.
// ============================================================================
#include <algorithm>
#include <array>
#include <cstdio>
#include <map>
#include <set>
#include <sstream>
#include "isa.h"
#include "objfile.h"

namespace {

std::string hex8(uint32_t v) { char b[16]; snprintf(b, sizeof b, "%08x", v); return b; }
std::string hx(uint32_t v) { char b[16]; snprintf(b, sizeof b, "0x%08x", v); return b; }

uint32_t getWord(const std::vector<uint8_t>& b, uint32_t o) { return (uint32_t)b[o] | (uint32_t)b[o + 1] << 8 | (uint32_t)b[o + 2] << 16 | (uint32_t)b[o + 3] << 24; }
void setWord(std::vector<uint8_t>& b, uint32_t o, uint32_t v) { for (int k = 0; k < 4; k++) b[o + k] = (v >> (8 * k)) & 0xff; }

uint32_t jImm(int32_t v) {
    uint32_t u = (uint32_t)v;
    return ((u >> 20) & 1) << 31 | ((u >> 1) & 0x3ff) << 21 | ((u >> 11) & 1) << 20 | ((u >> 12) & 0xff) << 12;
}
uint32_t bImm(int32_t v) {
    uint32_t u = (uint32_t)v;
    return ((u >> 12) & 1) << 31 | ((u >> 5) & 0x3f) << 25 | ((u >> 1) & 0xf) << 8 | ((u >> 11) & 1) << 7;
}

// function that contains offset 'off' of .text in object 'o' (for error messages)
std::string functionAt(const ObjectFile& o, uint32_t off) {
    for (auto& y : o.syms) if (y.type == 'F' && y.sec == SEC_TEXT && off >= y.value && off < y.value + std::max(y.size, 1u)) return y.name;
    return "";
}

}  // namespace

J linkObjects(const std::vector<ObjectFile>& given, const std::vector<ObjectFile>& archive, Executable& exe) {
    J out = J::obj();
    exe = Executable();
    std::vector<ObjectFile> objs = given;
    J inputs = J::arr(), errors = J::arr(), steps = J::arr();
    for (auto& o : objs) inputs.push(J::obj().set("name", o.name).set("from", o.source).set("kind", o.name == "crt0.o" ? "start-up code" : "object file"));

    // ------------------------------------------------ 1. symbol resolution
    const std::set<std::string> linkerDefined = {"__global_pointer$", "_etext", "_edata", "_end"};
    struct Def { int obj, sym; };
    std::map<std::string, Def> defs;
    std::map<std::string, std::vector<int>> refs;            // symbol -> objects that use it
    std::vector<std::string> undefinedOrder;
    auto scan = [&](int oi) {
        const ObjectFile& o = objs[oi];
        for (size_t i = 1; i < o.syms.size(); i++) {
            const ObjSymbol& y = o.syms[i];
            if (!y.global || y.type == 'S' || y.name.empty()) continue;
            if (y.sec == SEC_UND) {
                auto& r = refs[y.name];
                if (std::find(r.begin(), r.end(), oi) == r.end()) r.push_back(oi);
                if (std::find(undefinedOrder.begin(), undefinedOrder.end(), y.name) == undefinedOrder.end()) undefinedOrder.push_back(y.name);
                continue;
            }
            auto it = defs.find(y.name);
            if (it != defs.end()) {
                errors.push(J::obj().set("kind", "multiple definition").set("sym", y.name).set("obj", o.name)
                                .set("msg", o.name + ": multiple definition of `" + y.name + "`; first defined in " + objs[it->second.obj].name));
            } else defs[y.name] = Def{oi, (int)i};
        }
    };
    for (size_t i = 0; i < objs.size(); i++) scan((int)i);
    steps.push(J::obj().set("step", "read").set("msg", "read " + std::to_string(objs.size()) + " object files and their symbol tables"));

    // archive members are taken only when they define a symbol that is still undefined
    J members = J::arr();
    std::vector<bool> taken(archive.size(), false);
    std::vector<std::string> reason(archive.size());
    bool changed = true;
    while (changed) {
        changed = false;
        for (size_t m = 0; m < archive.size(); m++) {
            if (taken[m]) continue;
            for (auto& y : archive[m].syms) {
                if (!y.global || y.sec == SEC_UND || y.name.empty()) continue;
                if (refs.count(y.name) && !defs.count(y.name)) {
                    taken[m] = true;
                    std::string who;
                    for (int r : refs[y.name]) who += (who.empty() ? "" : ", ") + objs[r].name;
                    reason[m] = "defines `" + y.name + "`, used by " + who;
                    objs.push_back(archive[m]);
                    objs.back().name = "libc.a(" + archive[m].name + ")";
                    inputs.push(J::obj().set("name", objs.back().name).set("from", archive[m].source).set("kind", "archive member").set("reason", reason[m]));
                    scan((int)objs.size() - 1);
                    changed = true;
                    break;
                }
            }
        }
    }
    for (size_t m = 0; m < archive.size(); m++) {
        J d = J::arr();
        for (auto& y : archive[m].syms) if (y.global && y.sec != SEC_UND && !y.name.empty()) d.push(y.name);
        members.push(J::obj().set("name", archive[m].name).set("defines", d).set("taken", (bool)taken[m]).set("reason", taken[m] ? reason[m] : "not needed: nothing refers to it"));
    }
    out.set("archive", J::obj().set("name", "libc.a").set("members", members));

    for (auto& n : undefinedOrder) {
        if (defs.count(n) || linkerDefined.count(n)) continue;
        for (int oi : refs[n]) {
            const ObjectFile& o = objs[oi];
            int si = o.find(n);
            for (auto& r : o.relocs) {
                if (r.sym != si) continue;
                std::string fn = r.sec == SEC_TEXT ? functionAt(o, r.offset) : "";
                char where[64]; snprintf(where, sizeof where, "(%s+0x%x)", SEC_NAME[r.sec], r.offset);
                errors.push(J::obj().set("kind", "undefined reference").set("sym", n).set("obj", o.name)
                                .set("msg", o.name + ": in function `" + (fn.empty() ? "?" : fn) + "` " + where + ": undefined reference to `" + n + "`"));
                break;
            }
        }
    }
    if (!defs.count("_start")) errors.push(J::obj().set("kind", "entry").set("sym", "_start").set("msg", "cannot find entry symbol `_start`"));
    steps.push(J::obj().set("step", "resolve").set("msg", std::to_string(defs.size()) + " global symbols defined, " + std::to_string(undefinedOrder.size()) + " referenced from other files"));

    // ------------------------------------------------ 2 + 3. merge sections, assign addresses
    std::vector<std::array<uint32_t, SEC_COUNT>> pieceOff(objs.size());
    uint32_t size[SEC_COUNT] = {0, 0, 0, 0};
    for (int s = 1; s < SEC_COUNT; s++)
        for (size_t i = 0; i < objs.size(); i++) {
            size[s] = (size[s] + 3) & ~3u;
            pieceOff[i][s] = size[s];
            size[s] += (uint32_t)objs[i].sec[s].size();
        }
    uint32_t base[SEC_COUNT];
    base[SEC_UND] = 0;
    base[SEC_TEXT] = TEXT_BASE;
    base[SEC_RODATA] = (TEXT_BASE + size[SEC_TEXT] + 15) & ~15u;
    base[SEC_DATA] = DATA_BASE;
    uint32_t etext = base[SEC_RODATA] + size[SEC_RODATA], edata = DATA_BASE + size[SEC_DATA];
    std::map<std::string, uint32_t> special = {{"__global_pointer$", DATA_BASE + 0x800}, {"_etext", etext}, {"_edata", edata}, {"_end", edata}};

    J layout = J::arr();
    for (int s = 1; s < SEC_COUNT; s++) {
        J pieces = J::arr();
        for (size_t i = 0; i < objs.size(); i++)
            if (!objs[i].sec[s].empty())
                pieces.push(J::obj().set("obj", objs[i].name).set("addr", (long long)(base[s] + pieceOff[i][s])).set("off", (long long)pieceOff[i][s]).set("size", (long long)objs[i].sec[s].size()));
        layout.push(J::obj().set("name", SEC_NAME[s]).set("addr", (long long)base[s]).set("size", (long long)size[s]).set("pieces", pieces)
                        .set("segment", s == SEC_DATA ? "data (RW-)" : "text (R-X)"));
    }
    out.set("layout", layout);
    steps.push(J::obj().set("step", "merge").set("msg", "merged .text, .rodata and .data of " + std::to_string(objs.size()) + " files"));

    auto addrOf = [&](int oi, int si, bool& ok) -> uint32_t {
        const ObjSymbol& y = objs[oi].syms[si];
        ok = true;
        if (y.sec != SEC_UND) return base[y.sec] + pieceOff[oi][y.sec] + y.value;
        auto sp = special.find(y.name);
        if (sp != special.end()) return sp->second;
        auto d = defs.find(y.name);
        if (d == defs.end()) { ok = false; return 0; }
        const ObjSymbol& z = objs[d->second.obj].syms[d->second.sym];
        return base[z.sec] + pieceOff[d->second.obj][z.sec] + z.value;
    };

    // global symbol table
    J gsyms = J::arr();
    for (auto& d : defs) {
        const ObjSymbol& y = objs[d.second.obj].syms[d.second.sym];
        bool ok;
        uint32_t a = addrOf(d.second.obj, d.second.sym, ok);
        J r = J::arr();
        for (int oi : refs[d.first]) r.push(objs[oi].name);
        gsyms.push(J::obj().set("name", d.first).set("obj", objs[d.second.obj].name).set("sec", SEC_NAME[y.sec]).set("value", (long long)y.value)
                       .set("addr", (long long)a).set("size", (long long)y.size).set("type", y.type == 'F' ? "FUNC" : y.type == 'O' ? "OBJECT" : "NOTYPE").set("refs", r));
    }
    for (auto& sp : special) {
        J r = J::arr();
        for (int oi : refs[sp.first]) r.push(objs[oi].name);
        gsyms.push(J::obj().set("name", sp.first).set("obj", "(linker)").set("sec", "ABS").set("value", (long long)sp.second).set("addr", (long long)sp.second)
                       .set("size", 0).set("type", "NOTYPE").set("refs", r).set("linker", true));
    }
    out.set("symbols", gsyms);

    // ------------------------------------------------ 4. relocation
    std::vector<uint8_t> merged[SEC_COUNT];
    for (int s = 1; s < SEC_COUNT; s++) {
        merged[s].assign(size[s], 0);
        for (size_t i = 0; i < objs.size(); i++) std::copy(objs[i].sec[s].begin(), objs[i].sec[s].end(), merged[s].begin() + pieceOff[i][s]);
    }
    J rel = J::arr();
    std::map<uint32_t, int32_t> hiValue;          // address of an auipc -> its full pc-relative value
    for (int pass = 0; pass < 2; pass++)
        for (size_t oi = 0; oi < objs.size(); oi++)
            for (auto& r : objs[oi].relocs) {
                bool hiPass = r.type == R_RISCV_PCREL_HI20;
                if ((pass == 0) != hiPass) continue;
                if (r.sym <= 0 || r.sym >= (int)objs[oi].syms.size()) continue;
                const std::string& name = objs[oi].syms[r.sym].name;
                bool ok;
                uint32_t S = addrOf((int)oi, r.sym, ok);
                if (!ok) continue;                                    // already reported as undefined
                uint32_t off = pieceOff[oi][r.sec] + r.offset;
                uint32_t P = base[r.sec] + off;
                int32_t A = r.addend;
                uint32_t before = getWord(merged[r.sec], off), after = before;
                int32_t v = 0;
                std::string formula;
                char buf[200];
                if (r.type == R_RISCV_JAL || r.type == R_RISCV_BRANCH) {
                    v = (int32_t)(S + (uint32_t)A - P);
                    bool jal = r.type == R_RISCV_JAL;
                    int32_t lim = jal ? (1 << 20) : (1 << 12);
                    if (v < -lim || v >= lim) {
                        errors.push(J::obj().set("kind", "relocation").set("sym", name).set("obj", objs[oi].name)
                                        .set("msg", objs[oi].name + ": relocation " + relName(r.type) + " out of range: `" + name + "` is too far away"));
                        continue;
                    }
                    after = jal ? (before & 0x00000fffu) | jImm(v) : (before & 0x01fff07fu) | bImm(v);
                    snprintf(buf, sizeof buf, "S + A - P = %s + %d - %s = %d", hx(S).c_str(), A, hx(P).c_str(), v);
                    formula = buf;
                } else if (r.type == R_RISCV_PCREL_HI20) {
                    v = (int32_t)(S + (uint32_t)A - P);
                    int32_t hi = (int32_t)(((int64_t)v + 0x800) >> 12);
                    hiValue[P] = v;
                    after = (before & 0xfffu) | ((uint32_t)hi << 12);
                    snprintf(buf, sizeof buf, "S + A - P = %s - %s = %d;  hi20 = (%d + 0x800) >> 12 = %d", hx(S + (uint32_t)A).c_str(), hx(P).c_str(), v, v, hi);
                    formula = buf;
                } else if (r.type == R_RISCV_PCREL_LO12_I) {
                    auto it = hiValue.find(S);                   // S is the address of the matching auipc
                    if (it == hiValue.end()) {
                        errors.push(J::obj().set("kind", "relocation").set("sym", name).set("obj", objs[oi].name)
                                        .set("msg", objs[oi].name + ": R_RISCV_PCREL_LO12_I without a matching R_RISCV_PCREL_HI20"));
                        continue;
                    }
                    int32_t full = it->second;
                    int32_t hi = (int32_t)(((int64_t)full + 0x800) >> 12);
                    v = full - (int32_t)((uint32_t)hi << 12);
                    after = (before & 0x000fffffu) | (((uint32_t)v & 0xfff) << 20);
                    snprintf(buf, sizeof buf, "value of the auipc at %s = %d;  lo12 = %d - (%d << 12) = %d", hx(S).c_str(), full, full, hi, v);
                    formula = buf;
                } else if (r.type == R_RISCV_32) {
                    v = (int32_t)(S + (uint32_t)A);
                    after = (uint32_t)v;
                    snprintf(buf, sizeof buf, "S + A = %s + %d = %s", hx(S).c_str(), A, hx((uint32_t)v).c_str());
                    formula = buf;
                } else continue;
                setWord(merged[r.sec], off, after);
                J e = J::obj();
                e.set("obj", objs[oi].name).set("sec", SEC_NAME[r.sec]).set("off", (long long)r.offset).set("P", (long long)P).set("type", relName(r.type))
                 .set("sym", name).set("S", (long long)S).set("A", A).set("value", v).set("before", hex8(before)).set("after", hex8(after)).set("formula", formula);
                if (r.sec == SEC_TEXT) {
                    e.set("textBefore", isa::text(isa::decode(before))).set("textAfter", isa::text(isa::decode(after)));
                    e.set("fn", functionAt(objs[oi], r.offset));
                }
                rel.push(e);
            }
    // keep the table in address order
    std::vector<J> rv(rel.items().begin(), rel.items().end());
    std::stable_sort(rv.begin(), rv.end(), [](const J& a, const J& b) { return a.get("P").num() < b.get("P").num(); });
    J relSorted = J::arr();
    for (auto& r : rv) relSorted.push(r);
    out.set("relocs", relSorted);
    steps.push(J::obj().set("step", "relocate").set("msg", std::to_string(rv.size()) + " relocations applied"));

    out.set("inputs", inputs).set("errors", errors).set("steps", steps);
    J stats = J::obj().set("objects", (long long)objs.size()).set("globals", (long long)defs.size()).set("relocations", (long long)rv.size())
                      .set("textBytes", (long long)size[SEC_TEXT]).set("rodataBytes", (long long)size[SEC_RODATA]).set("dataBytes", (long long)size[SEC_DATA])
                      .set("errors", (long long)errors.size());
    out.set("stats", stats);
    if (errors.size()) { out.set("ok", false); return out; }

    // ------------------------------------------------ 5. write the executable
    ExecImage x;
    for (int s = 1; s < SEC_COUNT; s++) { x.addr[s] = base[s]; x.bytes[s] = merged[s]; }
    x.syms.push_back(ObjSymbol());
    for (int g = 0; g < 2; g++)                 // locals first, then globals
        for (size_t oi = 0; oi < objs.size(); oi++)
            for (size_t si = 1; si < objs[oi].syms.size(); si++) {
                ObjSymbol y = objs[oi].syms[si];
                if (y.type == 'S' || y.sec == SEC_UND || y.name.compare(0, 2, ".L") == 0 || y.global != (g == 1)) continue;
                y.value = base[y.sec] + pieceOff[oi][y.sec] + y.value;
                x.syms.push_back(y);
            }
    for (auto& sp : special) { ObjSymbol y; y.name = sp.first; y.value = sp.second; y.global = true; y.sec = SEC_DATA; y.type = 'N'; x.syms.push_back(y); }
    bool okEntry;
    x.entry = addrOf(defs["_start"].obj, defs["_start"].sym, okEntry);
    exe.elf = writeElfExec(x);
    exe.entry = x.entry;
    exe.ok = true;

    // ------------------------------------------------ link map (like ld -Map)
    std::ostringstream map;
    char line[200];
    map << "Memory map of a.out (entry point _start = " << hx(x.entry) << ")\n\n";
    for (int s = 1; s < SEC_COUNT; s++) {
        snprintf(line, sizeof line, "%-12s %s  %6u bytes\n", SEC_NAME[s], hx(base[s]).c_str(), size[s]);
        map << line;
        for (size_t oi = 0; oi < objs.size(); oi++) {
            if (objs[oi].sec[s].empty()) continue;
            snprintf(line, sizeof line, " %-11s %s  %6u bytes  %s\n", SEC_NAME[s], hx(base[s] + pieceOff[oi][s]).c_str(), (unsigned)objs[oi].sec[s].size(), objs[oi].name.c_str());
            map << line;
            for (auto& y : objs[oi].syms)
                if (y.sec == s && y.type != 'S' && y.name.compare(0, 2, ".L") != 0 && !y.name.empty()) {
                    snprintf(line, sizeof line, "             %s          %s%s\n", hx(base[s] + pieceOff[oi][s] + y.value).c_str(), y.name.c_str(), y.global ? "" : "  (local)");
                    map << line;
                }
        }
        map << "\n";
    }
    for (auto& sp : special) { snprintf(line, sizeof line, "%-24s = %s   (defined by the linker)\n", sp.first.c_str(), hx(sp.second).c_str()); map << line; }
    out.set("map", map.str());
    std::string head;
    for (size_t i = 0; i < std::min<size_t>(exe.elf.size(), 116); i++) { char h[3]; snprintf(h, sizeof h, "%02x", exe.elf[i]); head += h; }
    out.set("entry", (long long)x.entry).set("exe", elfSummary(exe.elf)).set("exeHead", head).set("exeBytes", (long long)exe.elf.size()).set("ok", true);
    steps.push(J::obj().set("step", "write").set("msg", "wrote a.out: " + std::to_string(exe.elf.size()) + " bytes, entry point " + hx(x.entry)));
    out.set("steps", steps);
    return out;
}
