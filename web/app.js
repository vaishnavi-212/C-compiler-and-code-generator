/* Compiler Studio V7 front end — renders every phase of the four engines:
   Front End · Optimizer · Code Generation · Linker / Loader / Execution */
"use strict";

const PHASES = [
  { id: "pre", name: "Preprocess", tool: "cpp", h: "--p-pre", title: "Preprocessor",
    desc: "Before the lexer runs, #define macros are expanded (with # and ##), #if / #ifdef / #else blocks are kept or blanked, and #include of a standard header is accepted (its functions are built in). Every line stays on its line number, so later errors still point at your code." },
  { id: "lex", name: "Lexer", tool: "Lex", h: "--p-lex", title: "Lexical analysis",
    desc: "Flex turns the regular expressions of lexer.l into one DFA. The scanner reads characters, always takes the longest match, and hands tokens to the parser." },
  { id: "parse", name: "Parser", tool: "Yacc", h: "--p-parse", title: "Syntax analysis",
    desc: "Bison builds an LALR(1) table from the grammar in parser.y. Step through every shift and reduce the parser made on your program." },
  { id: "ast", name: "AST", h: "--p-ast", title: "Abstract syntax tree",
    desc: "Each reduce runs a semantic action that builds one tree node. After semantic analysis every expression carries its type." },
  { id: "sem", name: "Semantic", h: "--p-sem", title: "Semantic analysis",
    desc: "A stack of hash tables records every name per scope. Each use is resolved innermost-first and every operator, call and assignment is type checked." },
  { id: "ir", name: "IR", h: "--p-ir", title: "Intermediate code",
    desc: "A post-order walk of the annotated tree emits three-address code: one operator per instruction, temporaries for partial results, labels and jumps for control flow." },
  { id: "cfg", name: "CFG", h: "--p-cfg", title: "Control-flow graph and liveness",
    desc: "Leaders split the code into basic blocks. A backward data-flow analysis computes which variables are live entering and leaving each block." },
  { id: "opt", name: "Optimiser", h: "--p-opt", title: "Optimisation",
    desc: "Passes run repeatedly until nothing changes: constant folding, propagation, algebraic identities, branch simplification and dead-code elimination." },
  { id: "gen", name: "RISC-V", h: "--p-gen", title: "RISC-V code generation",
    desc: "Register allocation places values in K callee-saved registers; the rest are spilled to the stack frame. Every TAC instruction becomes RV72IMF assembly: the result is the assembly file that the assembler turns into machine code." },
  { id: "asm", name: "Assembler", h: "--p-asm", title: "Assembler: assembly → object file",
    desc: "Pass 1 walks the .s file with a location counter per section and records the address of every label. Pass 2 expands pseudo-instructions and encodes each instruction as a 32-bit word. What cannot be known yet (calls to other files, addresses of data) is left as a hole with a relocation entry. The result is an ELF relocatable object file (.o)." },
  { id: "link", name: "Linker", h: "--p-link", title: "Linker: object files → executable",
    desc: "The linker reads crt0.o, your object files and the members of libc.a it needs, gives every global symbol exactly one definition, places the sections one after another in memory, and patches every relocation hole with the final address. The result is the ELF executable a.out." },
  { id: "load", name: "Loader", h: "--p-load", title: "Loader: executable → process in memory",
    desc: "The loader checks the ELF header, copies each PT_LOAD segment from the file to its virtual address with its permissions, creates the stack, sets sp and pc = the entry point _start, and starts the CPU." },
  { id: "run", name: "CPU", h: "--p-run", title: "Execution: fetch, decode, execute",
    desc: "The RV72IMF processor fetches the 32-bit word at pc from the loaded text segment, decodes its fields (opcode, registers, immediate) and executes it, with a 5-stage pipeline model, inside a separate process with instruction, stack and time limits." },
  { id: "rep", name: "Report", h: "--p-rep", title: "Engine report",
    desc: "Key measures from this build, grouped by the four engines: Front End, Optimizer, Code Generation, and Linker / Loader / Execution." },
];
const STAGES = [
  { id: "front", n: 1, name: "Front End", phases: ["pre", "lex", "parse", "ast", "sem", "ir"], g: "var(--p-pre), var(--p-lex), var(--p-parse), var(--p-ast), var(--p-sem), var(--p-ir)", c: "--p-sem" },
  { id: "optim", n: 2, name: "Optimizer", phases: ["cfg", "opt"], g: "var(--p-cfg), var(--p-opt)", c: "--p-opt" },
  { id: "codegen", n: 3, name: "Code Generation", phases: ["gen", "asm"], g: "var(--p-gen), var(--p-asm)", c: "--p-gen" },
  { id: "link", n: 4, name: "Linker and Loader", phases: ["link", "load", "run", "rep"], g: "var(--p-link), var(--p-load), var(--p-run), var(--p-rep)", c: "--p-link" },
];
const COMPILE_PHASES = ["pre", "lex", "parse", "ast", "sem", "ir", "cfg", "opt", "gen"];
const stageOf = (id) => STAGES.find((st) => st.phases.includes(id));
const COMPILE_STOPS = ["preprocessor", "lexical", "syntax", "semantic", "codegen"];
const baseName = (f) => String(f || "main.c").replace(/\.c$/, "");

const S = {
  res: null, grammar: null, examples: [], phase: "lex",
  input: "", mode: "rd", alloc: "gc", K: 6, optimise: true, steps: 2000000, timeMs: 5000, stackKB: 1024,
  parseViewSet: false, kpi: null, batch: null, busy: "",
  lr: { i: 0, timer: null, speed: 120, sel: -1 }, parseView: "deriv", lexView: "stream",
  astColl: new Set(), astT: null, symScope: "global", symPick: null,
  irView: "after", fn: {}, cfgView: "after", cfgSel: 0, passIdx: 0, genView: "fn",
  markLine: 0, markTok: null, lastSrc: "",
  files: [{ name: "main.c", source: "" }], fileIdx: 0, full: null,
  asmView: "pass", asmObj: "", linkView: "resolve", relSel: 0, loadView: "steps", loadStep: 0,
};

const $ = (s, el = document) => el.querySelector(s);
function saveSettings() {
  try { localStorage.setItem("cs-settings", JSON.stringify({ mode: S.mode, alloc: S.alloc, K: S.K })); } catch (e) {}
}
function loadSettings() {
  try { const v = JSON.parse(localStorage.getItem("cs-settings") || "{}"); if (v.mode) S.mode = v.mode; if (v.alloc) S.alloc = v.alloc; if (v.K) S.K = v.K; } catch (e) {}
}
// phase texts depend on which front end is selected
function phaseInfo(p) {
  const yacc = S.mode === "yacc";
  const o = { ...p };
  if (p.id === "lex") {
    o.tool = yacc ? "Lex" : "hand-written";
    o.desc = yacc ? "Flex turns the regular expressions of lexer.l into one DFA that always takes the longest match. Every token is stored in our own dynamic array, and one hash table tells keywords from identifiers."
                  : "Our hand-coded DFA reads the source one character at a time and always takes the longest match. Every token is stored in our own dynamic array, and one hash table tells keywords from identifiers.";
  }
  if (p.id === "parse") {
    o.tool = yacc ? "Yacc" : "recursive descent";
    o.desc = yacc ? "Bison builds an LALR(1) parser from the grammar in parser.y. See the rightmost derivation of any statement, its parse tree, each grammar rule with its action, and every shift and reduce."
                  : "One C++ function per grammar rule, chosen by looking at the next token. See the leftmost derivation of any statement, its parse tree, the code of every rule, and the parser's calls step by step.";
  }
  if (p.id === "ast") o.desc = yacc ? "Each reduce runs the rule's action, which builds one tree node. After semantic analysis every expression carries its type."
                                    : "Each rule function returns the node it built. After semantic analysis every expression carries its type.";
  if (p.id === "gen") o.desc = `${S.alloc === "ls" ? "Linear scan over live intervals" : "Graph colouring (Chaitin-Briggs) of the interference graph"} places values in K callee-saved registers; the rest are spilled to the stack frame. Every TAC instruction becomes RV72IMF assembly: the result is the assembly file ${esc(baseName(curFile().name))}.s, which the assembler turns into machine code.`;
  return o;
}
const esc = (s) => String(s ?? "").replace(/[&<>"]/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;" }[c]));
const cssv = (v) => getComputedStyle(document.documentElement).getPropertyValue(v).trim();
const fmtMs = (v) => (v == null ? "" : v < 1 ? v.toFixed(2) + " ms" : v < 100 ? v.toFixed(1) + " ms" : Math.round(v) + " ms");
const plural = (n, w) => `${n} ${w}${n === 1 ? "" : "s"}`;

/* ============================== editor ============================== */
const src = $("#src"), hl = $("#hl"), gutter = $("#gutter");
const KW = new Set(["if", "else", "while", "for", "return", "break", "continue"]);
const TY = new Set(["int", "float", "char", "void"]);
const LEXRE = /(\/\*[\s\S]*?(?:\*\/|$))|(\/\/[^\n]*)|(^[ \t]*#[^\n]*)|("(?:\\.|[^"\\\n])*"?)|('(?:\\.|[^'\\\n])*'?)|(\d+(?:\.\d+)?[A-Za-z_]*)|([A-Za-z_]\w*)|(\+\+|--|==|!=|<=|>=|&&|\|\||[-+*/%<>=!])/gm;

function highlight() {
  const text = src.value;
  const cls = new Array(text.length).fill("");
  let m;
  LEXRE.lastIndex = 0;
  while ((m = LEXRE.exec(text))) {
    let c = "";
    if (m[1] || m[2]) c = "k-com"; else if (m[3]) c = "k-pp"; else if (m[4] || m[5]) c = "k-str";
    else if (m[6]) c = "k-num"; else if (m[7]) c = KW.has(m[7]) ? "k-kw" : TY.has(m[7]) ? "k-ty" : (m[7] === "printf" ? "k-pp" : "");
    else if (m[8]) c = "k-op";
    if (c) for (let i = m.index; i < m.index + m[0].length; i++) cls[i] = c;
  }
  const errLines = new Set(), warnLines = new Set();
  for (const d of S.res?.diagnostics || []) if (d.line) (d.severity === "error" ? errLines : warnLines).add(d.line);
  const lines = text.split("\n");
  let pos = 0, html = "";
  lines.forEach((ln, li) => {
    const lineNo = li + 1;
    let out = "", run = "", runC = null;
    const tm = S.markTok && S.markTok.line === lineNo ? S.markTok : null;
    for (let i = 0; i <= ln.length; i++) {
      const inMark = tm && i + 1 >= tm.col && i + 1 < tm.col + tm.len;
      const c = i < ln.length ? cls[pos + i] + (inMark ? " tokmark" : "") : null;
      if (c !== runC) {
        if (run) out += runC ? `<span class="${runC}">${esc(run)}</span>` : esc(run);
        run = ""; runC = c;
      }
      if (i < ln.length) run += ln[i];
    }
    const lc = ["line"];
    if (S.markLine === lineNo) lc.push("mark");
    if (errLines.has(lineNo)) lc.push("eline");
    html += `<span class="${lc.join(" ")}">${out || " "}</span>`;
    pos += ln.length + 1;
  });
  hl.innerHTML = html;
  let g = "";
  for (let i = 1; i <= lines.length; i++) {
    const c = errLines.has(i) ? "e" : warnLines.has(i) ? "w" : "";
    g += `<div class="${c}">${i}</div>`;
  }
  gutter.innerHTML = g;
}

function markSource(line, tok) {
  S.markLine = line || 0;
  S.markTok = tok || null;
  highlight();
  if (line) {
    const ed = $("#editor");
    const y = (line - 1) * 21;
    if (y < ed.scrollTop || y > ed.scrollTop + ed.clientHeight - 60) ed.scrollTop = Math.max(0, y - ed.clientHeight / 3);
  }
}

function gotoLine(line, col) {
  const lines = src.value.split("\n");
  let p = 0;
  for (let i = 0; i < line - 1 && i < lines.length; i++) p += lines[i].length + 1;
  p += Math.max(0, (col || 1) - 1);
  src.focus();
  src.setSelectionRange(p, p);
  markSource(line);
}

src.addEventListener("input", () => { S.files[S.fileIdx].source = src.value; highlight(); scheduleCompile(); });
src.addEventListener("keydown", (e) => {
  if (e.key === "Tab") {
    e.preventDefault();
    const a = src.selectionStart, b = src.selectionEnd;
    src.setRangeText("    ", a, b, "end");
    S.files[S.fileIdx].source = src.value;
    highlight(); scheduleCompile();
  }
});
document.addEventListener("keydown", (e) => {
  if ((e.ctrlKey || e.metaKey) && e.key === "Enter") { e.preventDefault(); compile(); }
});

let compileTimer = null;
function scheduleCompile() {
  if (!$("#liveChk").checked) return;
  clearTimeout(compileTimer);
  compileTimer = setTimeout(compile, 650);
}

/* ============================== compile ============================== */
async function api(path, body) {
  if (window.DEMO) return demoApi(path, body);
  const r = await fetch(path, body ? { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify(body) } : undefined);
  return r.json();
}
function demoApi(path, body) {
  if (path === "/api/grammar") return window.DEMO.grammar;
  if (path === "/api/examples") return window.DEMO.examples;
  if (path === "/api/kpi") return window.DEMO.kpi || { fatal: "The KPI benchmark runs only in the local studio." };
  if (path === "/api/batch") return (window.DEMO.batch || {})[body.mode] || { fatal: "Batch compilation runs only in the local studio." };
  const key = JSON.stringify(body.files.map((f) => [f.name, f.source]));
  const same = (r) => JSON.stringify(r.files) === key;
  const R = window.DEMO.results;
  const hit = R.find((r) => same(r) && r.K === body.K && r.mode === body.mode && r.alloc === body.alloc)
    || R.find((r) => same(r) && r.mode === body.mode && r.K === body.K)
    || R.find((r) => same(r) && r.mode === body.mode);
  const fill = (res, r0) => {   // the preview stores the front end once per mode, and crt0.o / libc.a once
    if (res.objects && !res.runtime && window.DEMO.runtime) res.runtime = JSON.parse(JSON.stringify(window.DEMO.runtime));
    if (!res.sharedFront) return res;
    const base = R.find((r) => same(r) && r.mode === r0.mode && !r.result.sharedFront);
    if (!base) return res;
    for (const k in base.result) if (!(k in res)) res[k] = JSON.parse(JSON.stringify(base.result[k]));
    if (res.modules && base.result.modules) res.modules.forEach((m, i) => { for (const k in base.result.modules[i]) if (!(k in m)) m[k] = JSON.parse(JSON.stringify(base.result.modules[i][k])); });
    return res;
  };
  if (hit) return fill(JSON.parse(JSON.stringify(hit.result)), hit);
  const any = R.find((r) => same(r));
  if (any) return fill(JSON.parse(JSON.stringify(any.result)), any);
  return { demoMiss: true };
}

/* ============================== source files ============================== */
// The program may consist of several .c files. Each one is compiled and
// assembled on its own (stage 1 shows the file in the selected tab); the
// linker then joins all the object files.
function curFile() { return S.files[S.fileIdx] || S.files[0]; }
function renderFileTabs() {
  const el = $("#fileTabs");
  const errs = new Set((S.full?.diagnostics || []).filter((d) => d.severity === "error" && d.file).map((d) => d.file));
  el.innerHTML = S.files.map((f, i) => `<div class="ftab ${i === S.fileIdx ? "on" : ""} ${errs.has(f.name) ? "err" : ""}" data-i="${i}" data-tip="${i === S.fileIdx ? "Double-click to rename" : "Show " + esc(f.name)}"><span class="fn">${esc(f.name)}</span>${S.files.length > 1 ? `<button class="x" data-x="${i}" aria-label="Remove ${esc(f.name)}">×</button>` : ""}</div>`).join("") +
    `<button class="ftab-add" id="addFile" data-tip="Add another C file: it is compiled separately and joined by the linker">+ file</button>`;
  el.querySelectorAll(".ftab").forEach((t) => {
    t.addEventListener("click", (e) => { if (e.target.closest(".x") || e.target.tagName === "INPUT") return; selectFile(+t.dataset.i); });
    t.addEventListener("dblclick", () => renameFile(+t.dataset.i, t));
  });
  el.querySelectorAll(".x").forEach((b) => b.addEventListener("click", () => {
    const i = +b.dataset.x;
    S.files.splice(i, 1);
    S.fileIdx = Math.min(S.fileIdx > i ? S.fileIdx - 1 : S.fileIdx, S.files.length - 1);
    showFile(); compile();
  }));
  $("#addFile").onclick = () => {
    let n = 1; while (S.files.some((f) => f.name === `util${n > 1 ? n : ""}.c`)) n++;
    const name = `util${n > 1 ? n : ""}.c`;
    S.files.push({ name, source: `// ${name} - compiled on its own, then linked with the other files.\n// Declare its functions in main.c, for example:  int twice(int x);\nint twice(int x) {\n    return 2 * x;\n}\n` });
    S.fileIdx = S.files.length - 1;
    showFile(); compile();
  };
}
function renameFile(i, tab) {
  const f = S.files[i];
  const sp = tab.querySelector(".fn");
  const inp = document.createElement("input");
  inp.value = f.name;
  sp.replaceWith(inp);
  inp.focus(); inp.select();
  let done = false;
  const commit = (ok) => {
    if (done) return; done = true;
    let v = inp.value.trim();
    if (ok && v && v !== f.name) {
      if (!/\.c$/.test(v)) v += ".c";
      if (/^[A-Za-z_][A-Za-z0-9_]{0,40}\.c$/.test(v) && !S.files.some((g) => g.name === v)) { f.name = v; compile(); }
    }
    renderFileTabs();
  };
  inp.addEventListener("keydown", (e) => { if (e.key === "Enter") commit(true); if (e.key === "Escape") commit(false); });
  inp.addEventListener("blur", () => commit(true));
}
function showFile() {
  src.value = curFile().source;
  S.markLine = 0; S.markTok = null;
  renderFileTabs();
  highlight();
}
function selectFile(i) {
  if (i === S.fileIdx) return;
  S.fileIdx = i;
  S.asmObj = "";
  S.lr.i = 0; S.astColl.clear(); S.treeT = {}; S.cstColl = new Set(); S.stmtSel = null; S.passIdx = 0; S.cfgSel = 0; S.symPick = null; stopLR();
  S.fn = {};
  compose();
  showFile();
  renderRail(false); renderDiag(); renderPhase();
}
// S.full is the answer for the whole program; S.res is what the views read:
// the compiler phases of the selected file + the program-wide stages.
function compose() {
  const F = S.full;
  if (!F || F.fatal || F.demoMiss) { S.res = F; return; }
  const mods = F.modules && F.modules.length ? F.modules : null;
  const name = curFile().name;
  const m = mods ? (mods.find((x) => x.file === name) || mods[S.fileIdx] || mods[0]) : null;
  const R = m ? { ...F, ...m, kpi: { ...F.kpi, ...m.kpi }, timing: { ...F.timing, ...m.timing } } : { ...F };
  R.progStop = F.stoppedAt || "";
  R.stoppedAt = m ? (m.stoppedAt || "") : (COMPILE_STOPS.includes(F.stoppedAt) ? F.stoppedAt : "");
  R.allDiagnostics = F.diagnostics || [];
  R.diagnostics = R.allDiagnostics.filter((d) => !d.file || d.file === name);
  R.fileName = name;
  S.res = R;
}

let compileSeq = 0;
async function compile() {
  const seq = ++compileSeq;
  const files = S.files.map((f) => ({ name: f.name, source: f.source }));
  const body = { files, input: S.input, mode: S.mode, alloc: S.alloc, K: S.K, optimise: S.optimise, steps: S.steps, timeMs: S.timeMs, stackKB: S.stackKB };
  $("#compileBtn").disabled = true;
  try {
    const res = await api("/api/compile", body);
    if (seq !== compileSeq) return;
    if (res.demoMiss) {
      $("#diag").innerHTML = `<div class="d-item warning" style="grid-template-columns:1fr"><span>This online preview shows the example programs only, so your edit was not compiled. Run the studio on your computer (python server.py) to compile any program.</span></div>`;
      return;
    }
    const sig = JSON.stringify(files) + S.mode + S.input;
    const changed = S.lastSrc !== sig;
    S.lastSrc = sig;
    S.full = res;
    if (changed) { S.simI = 0; S.mcSel = 0; stopSim(); S.lr.i = 0; S.astColl.clear(); S.treeT = {}; S.cstColl = new Set(); S.stmtSel = null; S.passIdx = 0; S.cfgSel = 0; S.symPick = null; S.relSel = 0; S.loadStep = 0; stopLR(); }
    compose();
    if (!res.fatal && S.res.parse) S.lr.i = Math.min(S.lr.i, S.res.parse.steps.length - 1);
    renderFileTabs();
    renderRail(true);
    renderDiag();
    highlight();
    renderPhase();
  } catch (err) {
    console.error(err);
    S.full = S.res = { fatal: "Compiler server unavailable. Check the terminal or restart with ./run.sh or run.bat." };
    renderRail(false); renderPhase();
  } finally {
    $("#compileBtn").disabled = false;
  }
}

/* ============================== rail ============================== */
function phaseStatus(id) {
  const r = S.res;
  if (!r || r.fatal) return "";
  const k = r.kpi || {};
  const stop = r.stoppedAt, ps = r.progStop || "";
  const before = (list) => list.includes(ps);
  switch (id) {
    case "pre": return stop === "preprocessor" ? "err" : "done";
    case "lex": return stop === "preprocessor" ? "skip" : k.lexErrors ? "err" : "done";
    case "parse": return stop === "preprocessor" || stop === "lexical" ? "skip" : k.syntaxErrors ? "err" : "done";
    case "ast": return r.ast ? "done" : "skip";
    case "sem": return stop === "preprocessor" || stop === "lexical" || stop === "syntax" ? "skip" : k.semanticErrors ? "err" : "done";
    case "gen": return stop === "codegen" ? "err" : stop ? "skip" : "done";
    case "asm": return before(COMPILE_STOPS) ? "skip" : ps === "assembler" ? "err" : r.objects ? "done" : "skip";
    case "link": return before([...COMPILE_STOPS, "assembler"]) ? "skip" : ps === "linker" ? "err" : r.link ? "done" : "skip";
    case "load": return before([...COMPILE_STOPS, "assembler", "linker"]) ? "skip" : ps === "loader" ? "err" : r.load ? "done" : "skip";
    case "run": return before([...COMPILE_STOPS, "assembler", "linker", "loader"]) || !r.riscv ? "skip" : r.run?.error ? "err" : "done";
    case "rep": return "done";
    default: return stop ? "skip" : "done";
  }
}
function phaseMetric(id) {
  const r = S.res;
  if (!r || r.fatal) return "";
  const k = r.kpi || {}, t = r.timing || {};
  const st = phaseStatus(id);
  if (st === "skip") return "not run";
  switch (id) {
    case "pre": return st === "err" ? "error" : `${(r.preprocess?.macros || []).filter((m) => !m.builtin).length} macros`;
    case "lex": return k.lexErrors ? plural(k.lexErrors, "error") : `${k.tokens} tokens`;
    case "parse": return k.syntaxErrors ? plural(k.syntaxErrors, "error") : r.mode === "yacc" ? `${k.shifts + k.reductions} steps` : `${k.calls} calls`;
    case "ast": return `${k.astNodes} nodes`;
    case "sem": return k.semanticErrors ? plural(k.semanticErrors, "error") : `${k.symbols} symbols`;
    case "ir": return `${k.irBefore} instr`;
    case "cfg": return `${(r.cfg || []).reduce((a, f) => a + f.blocks.length, 0)} blocks`;
    case "opt": return `−${Math.round(k.irReduction || 0)}%`;
    case "gen": return `${(r.asm?.functions || []).reduce((a, f) => a + f.instructions, 0)} lines`;
    case "asm": { const o = curObject(r); return st === "err" ? "error" : o ? `${o.name} ${o.elfBytes} B` : ""; }
    case "link": return st === "err" ? plural((r.link?.errors || []).length, "error") : `${r.link?.stats?.relocations ?? 0} relocs`;
    case "load": return st === "err" ? "failed" : `${(r.load?.segments || []).length} segments`;
    case "run": return r.run?.error ? "stopped" : `CPI ${(+k.cpi || 0).toFixed(2)}`;
    case "rep": return fmtMs(t.total);
  }
  return "";
}
function curObject(r) {
  const objs = r.objects || [];
  return objs.find((o) => o.source === r.fileName) || objs[S.fileIdx] || objs[0];
}
function renderRail(animate) {
  const rail = $("#rail");
  const r = S.res;
  let html = `<span class="pulse" id="pulse"></span>`;
  let num = 0;
  const cur = stageOf(S.phase);
  const fname = r && !r.fatal ? r.fileName || curFile().name : curFile().name;
  const subs = { front: `${fname} → tokens → AST → TAC`, optim: `CFG, liveness, passes`, codegen: `registers → .s → ${baseName(fname)}.o`, link: `.o → a.out → memory → CPU` };
  STAGES.forEach((st, si) => {
    const sts = st.phases.map(phaseStatus);
    const stCls = sts.every((x) => x === "skip") ? "skip" : "";
    if (si) {
      const prevDone = STAGES[si - 1].phases.filter((x) => x !== "rep").every((x) => phaseStatus(x) === "done");
      const art = si === 1 ? "TAC" : si === 2 ? "optimised TAC" : (S.files.length > 1 ? `${S.files.length} × .o` : `${baseName(fname)}.o`);
      html += `<div class="st-link ${prevDone ? "done" : r && !r.fatal ? "skip" : ""}"><span class="arr">→</span><span class="art">${esc(art)}</span></div>`;
    }
    html += `<section class="stage ${stCls} ${cur === st ? "cur" : ""}" style="--st:var(${st.c})"><button class="st-h" data-st="${st.id}" data-tip="Go to the first phase of stage ${st.n}"><span class="st-n">${st.n}</span><b>${st.name}</b><small>${esc(subs[st.id])}</small></button><div class="st-ph" style="--n:${st.phases.length};--g:${st.g}">`;
    st.phases.forEach((id) => {
      num++;
      const p = PHASES.find((x) => x.id === id);
      const stt = phaseStatus(id);
      const cls = ["ph", stt, S.phase === id ? "active" : ""].join(" ");
      const pi = phaseInfo(p);
      const tip = `${pi.title}${pi.tool ? " (" + pi.tool + ")" : ""}`;
      html += `<button class="${cls}" style="--h:var(${p.h})" data-ph="${id}" data-tip="${esc(tip)}"><span class="dot">${stt === "err" ? "!" : num}</span><span class="nm">${p.name}</span><span class="mt">${esc(phaseMetric(id))}</span></button>`;
    });
    html += `</div></section>`;
  });
  rail.innerHTML = html;
  rail.querySelectorAll(".ph").forEach((b) => b.addEventListener("click", () => setPhase(b.dataset.ph)));
  rail.querySelectorAll(".st-h").forEach((b) => b.addEventListener("click", () => setPhase(STAGES.find((x) => x.id === b.dataset.st).phases[0])));
  if (animate && r && !r.fatal) {
    const order = PHASES.map((p) => p.id).filter((id) => id !== "rep");
    let last = order.length - 1;
    const firstBad = order.findIndex((id) => phaseStatus(id) !== "done");
    if (firstBad >= 0) last = Math.max(0, phaseStatus(order[firstBad]) === "err" ? firstBad : firstBad - 1);
    const dots = [...rail.querySelectorAll(".ph .dot")];
    const rr = rail.getBoundingClientRect(), a = dots[0].getBoundingClientRect(), b = dots[last].getBoundingClientRect();
    const pulse = $("#pulse");
    pulse.style.top = `${a.top - rr.top + a.height / 2 - 6}px`;
    pulse.style.setProperty("--from", `${a.left - rr.left + a.width / 2 - 6}px`);
    pulse.style.setProperty("--to", `${b.left - rr.left + b.width / 2 - 6}px`);
    requestAnimationFrame(() => pulse.classList.add("go"));
  }
}
function setPhase(id) {
  S.phase = id;
  if (id !== "parse") stopLR();
  if (id !== "run") stopSim();
  renderRail(false);
  renderPhase();
}

/* ============================== diagnostics ============================== */
const DIAG_PHASE = { preprocessor: "pre", lexical: "lex", syntax: "parse", semantic: "sem", codegen: "gen", assembler: "asm", linker: "link", loader: "load", runtime: "run", driver: "parse" };
function renderDiag() {
  const el = $("#diag");
  const r = S.res;
  if (!r || r.fatal) { el.innerHTML = ""; return; }
  const rank = { error: 0, warning: 1 };
  const ds = (r.allDiagnostics || []).map((d, i) => [d, i]).sort((a, b) => (rank[a[0].severity] ?? 2) - (rank[b[0].severity] ?? 2) || a[1] - b[1]).map((x) => x[0]);
  const multi = S.files.length > 1;
  if (!ds.length) { el.innerHTML = `<div class="d-ok">No errors or warnings: compiled, assembled, linked, loaded and run.</div>`; return; }
  el.innerHTML = ds.map((d, i) => `<div class="d-item ${d.severity}" data-i="${i}">
      <span class="ph-tag">${esc(d.phase)}</span><span class="loc">${multi && d.file ? `<span class="fl">${esc(d.file)}</span> ` : ""}${d.line ? d.line + ":" + d.col : "—"}</span><span>${esc(d.msg)}</span></div>`).join("");
  el.querySelectorAll(".d-item").forEach((x) => x.addEventListener("click", () => {
    const d = ds[+x.dataset.i];
    if (d.file && d.file !== curFile().name) {
      const i = S.files.findIndex((f) => f.name === d.file);
      if (i >= 0) selectFile(i);
    }
    if (d.line) gotoLine(d.line, d.col);
    if (DIAG_PHASE[d.phase]) setPhase(DIAG_PHASE[d.phase]);
  }));
}

/* ============================== phase pane ============================== */
function head(p, tools = "") {
  p = phaseInfo(p);
  const st = stageOf(p.id);
  $("#phasePane").style.setProperty("--h", `var(${p.h})`);
  $("#phaseHead").innerHTML = `<div><div class="crumb">Engine ${st.n} · <b>${st.name}</b></div><h2>${p.title}</h2><p>${p.desc}</p></div><div class="tools">${tools}</div>`;
}
function renderPhase() {
  const p = PHASES.find((x) => x.id === S.phase);
  const body = $("#phaseBody");
  const r = S.res;
  if (!r) { head(p); body.innerHTML = `<div class="empty"><strong>Compiling…</strong></div>`; return; }
  if (r.fatal) { head(p); body.innerHTML = `<div class="fatal">${esc(r.fatal)}</div>`; return; }
  const st = phaseStatus(p.id);
  if (st === "skip" && p.id !== "rep") {
    head(p);
    const ps = r.progStop;
    let why;
    if (COMPILE_PHASES.includes(p.id)) why = `Compilation of ${esc(r.fileName)} stopped because ${({ preprocessor: "the preprocessor", lexical: "the lexer", syntax: "the parser", semantic: "semantic analysis", codegen: "code generation" })[r.stoppedAt] || "an earlier phase"} reported errors. Fix them (listed under the editor) and this phase will appear.`;
    else if (COMPILE_STOPS.includes(ps)) why = `${S.full?.stoppedFile ? `<code>${esc(S.full.stoppedFile)}</code>` : "A source file"} did not compile, so there is no assembly to assemble and nothing to link. A build stops at the first stage that fails, like <code>make</code>.`;
    else why = `The build stopped at the ${esc(ps)} stage, which reported errors (listed under the editor), so this stage had nothing to work on.`;
    body.innerHTML = `<div class="empty"><strong>This phase did not run</strong>${why}</div>`;
    return;
  }
  ({ pre: viewPre, lex: viewLex, parse: viewParse, ast: viewAst, sem: viewSem, ir: viewIR, cfg: viewCFG, opt: viewOpt, gen: viewGen, asm: viewAsm, link: viewLink, load: viewLoad, run: viewRun, rep: viewReport })[p.id](p, body, r);
}
const seg = (name, opts, cur) => `<div class="seg" data-seg="${name}">${opts.map(([v, l]) => `<button data-v="${v}" class="${v === cur ? "on" : ""}">${l}</button>`).join("")}</div>`;
function bindSeg(root, name, fn) {
  root.querySelectorAll(`[data-seg="${name}"] button`).forEach((b) => b.addEventListener("click", () => fn(b.dataset.v)));
}
const stat = (v, l) => `<div class="stat"><b>${v}</b><span>${l}</span></div>`;

/* ---------- generic tree drawing (AST and concrete parse tree) ---------- */
// cfg: { kids(n), label(n) -> {top, main, extra}, color(n), cls(n), key, coll:Set, tip(n), onHover(n) }
function drawTree(host, root, cfg) {
  const nodes = [];
  const prep = (n, d, path) => {
    n._id = path; n._d = d; nodes.push(n);
    const L = cfg.label(n);
    n._L = L;
    n._w = Math.max(L.top.length * 7.2, L.main.length * 7.4 + (L.extra ? L.extra.length * 6.6 + 10 : 0)) + 20;
    cfg.kids(n).forEach((c, i) => prep(c, d + 1, path + "." + i));
  };
  prep(root, 0, "0");
  const GAP = 12, VY = 66, H = 40;
  const kidsOf = (n) => (cfg.coll.has(n._id) ? [] : cfg.kids(n));
  const layout = (n, x0) => {
    const kids = kidsOf(n);
    if (!kids.length) { n._x = x0 + n._w / 2; return n._w; }
    let x = x0, total = 0;
    kids.forEach((c) => { const w = layout(c, x); x += w + GAP; total += w + GAP; });
    total -= GAP;
    if (n._w > total) {
      const shift = (n._w - total) / 2;
      const move = (m) => { m._x += shift; kidsOf(m).forEach(move); };
      kids.forEach(move);
      total = n._w;
    }
    n._x = (kids[0]._x + kids[kids.length - 1]._x) / 2;
    return total;
  };
  const W = layout(root, 20) + 40;
  let maxD = 0, svg = "";
  const draw = (n) => {
    const y = 20 + n._d * VY;
    maxD = Math.max(maxD, n._d);
    const kids = kidsOf(n);
    for (const c of kids) {
      const cy = 20 + c._d * VY;
      svg += `<path class="edge" d="M${n._x},${y + H} C${n._x},${y + H + 18} ${c._x},${cy - 18} ${c._x},${cy}"/>`;
    }
    kids.forEach(draw);
    const coll = cfg.coll.has(n._id);
    const cnt = coll ? countTree(n, cfg.kids) - 1 : 0;
    const L = n._L;
    svg += `<g class="tn ${cfg.kids(n).length ? "" : "leaf"} ${coll ? "coll" : ""} ${cfg.cls ? cfg.cls(n) : ""}" data-id="${n._id}" style="--h2:var(${cfg.color(n)})" transform="translate(${n._x - n._w / 2},${y})">
      <rect width="${n._w}" height="${H}"/>
      <text class="kind" x="10" y="15">${esc(L.top)}${coll ? `  +${cnt}` : ""}</text>
      <text x="10" y="32">${esc(L.main)}${L.extra ? `<tspan class="ty" dx="6">${esc(L.extra)}</tspan>` : ""}</text></g>`;
  };
  draw(root);
  const HH = 20 + (maxD + 1) * VY + 20;
  host.innerHTML = `<svg><g>${svg}</g></svg><span class="tree-hint">Drag to pan, scroll to zoom, click a node to fold it</span>`;
  const g = host.querySelector("g");
  S.treeT = S.treeT || {};
  const fit = () => {
    const cw = host.clientWidth, ch = host.clientHeight;
    const kk = Math.max(0.6, Math.min(1.1, cw / W, ch / HH));
    const rootX = root._x * kk;
    S.treeT[cfg.key] = { k: kk, x: W * kk <= cw ? (cw - W * kk) / 2 : Math.min(0, Math.max(cw - W * kk, cw / 2 - rootX)), y: 6 };
    apply();
  };
  const apply = () => { const t = S.treeT[cfg.key]; g.setAttribute("transform", `translate(${t.x},${t.y}) scale(${t.k})`); };
  if (!S.treeT[cfg.key]) fit(); else apply();
  let drag = null;
  host.onmousedown = (e) => { const t = S.treeT[cfg.key]; drag = { x: e.clientX, y: e.clientY, ox: t.x, oy: t.y, moved: false }; };
  window.onmousemove = (e) => { if (!drag) return; const t = S.treeT[cfg.key]; const dx = e.clientX - drag.x, dy = e.clientY - drag.y; if (Math.abs(dx) + Math.abs(dy) > 3) drag.moved = true; t.x = drag.ox + dx; t.y = drag.oy + dy; apply(); };
  window.onmouseup = () => { setTimeout(() => (drag = null), 0); };
  host.onwheel = (e) => {
    e.preventDefault();
    const t = S.treeT[cfg.key];
    const rect = host.getBoundingClientRect();
    const mx = e.clientX - rect.left, my = e.clientY - rect.top;
    const k2 = Math.max(0.15, Math.min(3, t.k * (e.deltaY < 0 ? 1.12 : 1 / 1.12)));
    t.x = mx - ((mx - t.x) * k2) / t.k; t.y = my - ((my - t.y) * k2) / t.k; t.k = k2; apply();
  };
  host.querySelectorAll(".tn").forEach((el) => {
    const n = nodes.find((x) => x._id === el.dataset.id);
    el.addEventListener("click", () => {
      if (drag && drag.moved) return;
      if (!cfg.kids(n).length) return;
      cfg.coll.has(n._id) ? cfg.coll.delete(n._id) : cfg.coll.add(n._id);
      renderPhase();
    });
    el.addEventListener("mouseenter", () => { if (cfg.onHover) cfg.onHover(n); el.dataset.tip = cfg.tip(n); });
  });
  return { fit, nodes };
}
function countTree(n, kids) { return 1 + kids(n).reduce((a, c) => a + countTree(c, kids), 0); }
function countNodes(n) { return countTree(n, (x) => x.c || []); }

/* ---------- concrete parse tree helpers and derivations ---------- */
const cstKids = (n) => n.k || [];
function cstText(n) {
  if (n.t != null && !n.k) return n.e ? "" : n.t === "$" ? "" : n.t;
  return cstKids(n).map(cstText).filter((x) => x !== "").join(" ");
}
function cstStatements(root) {
  const out = [];
  const walk = (n, depth) => {
    if (!n) return;
    if (n.s === "stmt" && !n.syn) { out.push({ node: n, depth }); depth++; }
    cstKids(n).forEach((k) => walk(k, depth));
  };
  walk(root, 0);
  return out;
}
// Each step expands one non-terminal of the sentential form by the production its node used.
function derivationSteps(root, leftmost) {
  let form = [root];
  const steps = [{ form, at: -1, len: 1, node: null }];
  for (let guard = 0; guard < 4000; guard++) {
    let pick = -1;
    if (leftmost) { for (let i = 0; i < form.length; i++) if (form[i].k || (form[i].r != null && form[i].t == null)) { pick = i; break; } }
    else { for (let i = form.length - 1; i >= 0; i--) if (form[i].k || (form[i].r != null && form[i].t == null)) { pick = i; break; } }
    if (pick < 0) break;
    const n = form[pick];
    const kids = cstKids(n);
    form = form.slice(0, pick).concat(kids, form.slice(pick + 1));
    steps.push({ form, at: pick, len: kids.length, node: n });
  }
  return steps;
}
function symHtml(n, hot) {
  const isT = n.t != null && !n.k;
  const txt = isT ? (n.t === "$" ? "$" : n.t) : n.s;
  return `<span class="${isT ? "dv-t" : "dv-n"}${hot ? " hot" : ""}">${esc(txt)}</span>`;
}

/* ---------- 1. lexer ---------- */
const CLASSES = ["keyword", "identifier", "literal", "operator", "punctuation", "directive"];
function codeHtml(code) {
  const KW = new Set(["if", "else", "while", "for", "return", "switch", "case", "break", "default", "continue", "const", "static", "int", "char", "void", "bool", "auto", "struct", "true", "false", "nullptr", "throw", "try", "catch", "Node", "Token", "TokenType", "std", "string"]);
  const RE = /(\/\/.*$)|("(?:\\.|[^"\\])*")|('(?:\\.|[^'\\])*')|([A-Za-z_]\w*)/gm;
  let out = "", last = 0, m;
  while ((m = RE.exec(code))) {
    out += esc(code.slice(last, m.index));
    if (m[1]) out += `<span class="c-c">${esc(m[1])}</span>`;
    else if (m[2] || m[3]) out += `<span class="c-s">${esc(m[0])}</span>`;
    else out += KW.has(m[4]) ? `<span class="c-k">${esc(m[4])}</span>` : esc(m[4]);
    last = RE.lastIndex;
  }
  return out + esc(code.slice(last));
}
function viewLex(p, body, r) {
  const yacc = r.mode === "yacc";
  head(p, seg("lexv", [["stream", "Token stream"], ["table", "Table"], ["store", "Storage and hashing"], ["rules", yacc ? "Lex rules" : "Scanner code"]], S.lexView));
  bindSeg($("#phaseHead"), "lexv", (v) => { S.lexView = v; renderPhase(); });
  const toks = r.tokens, k = r.kpi, LS = r.lexStore || {};
  const tc = r.tokenClasses || {};
  const total = toks.length || 1;
  let h = `<div class="stats">${stat(toks.length, "tokens")}${stat(k.lines, "source lines")}${stat(LS.array ? LS.array.capacity : "—", "array capacity")}${stat(LS.keywords ? LS.keywords.hits : 0, "keywords found by hashing")}${stat(k.lexErrors, "lexical errors")}${stat(fmtMs(r.timing.lex), "scan time")}</div>`;
  h += `<div class="bars">${CLASSES.filter((c) => tc[c]).map((c) => `<i class="c-${c}" style="width:${(100 * tc[c]) / total}%"></i>`).join("")}</div>
        <div class="legend">${CLASSES.filter((c) => tc[c]).map((c) => `<span class="c-${c}">${c} ${tc[c]}</span>`).join("")}</div>`;
  if (S.lexView === "stream") {
    h += `<div class="h3" style="margin-top:18px">Tokens in the order the parser receives them</div><div class="tok-stream">`;
    let line = 0;
    toks.forEach((t, i) => {
      if (line && t.line !== line) h += `<span class="tk nl"></span>`;
      line = t.line;
      h += `<span class="tk c-${t.cls}" data-i="${i}"><span class="lx">${esc(t.lex)}</span><span class="nm">${esc(t.name)}</span></span>`;
    });
    h += `</div>`;
  } else if (S.lexView === "table") {
    h += `<div class="h3" style="margin-top:18px">Token table</div><div class="box scroll"><table class="t"><thead><tr><th>#</th><th>Token</th><th>Lexeme</th><th>Class</th><th>Line</th><th>Col</th></tr></thead><tbody>`;
    toks.forEach((t, i) => { h += `<tr class="tkrow" data-i="${i}"><td class="m">${i + 1}</td><td class="m">${esc(t.name)}</td><td><code>${esc(t.lex)}</code></td><td>${t.cls}</td><td class="m">${t.line}</td><td class="m">${t.col}</td></tr>`; });
    h += `</tbody></table></div>`;
  } else if (S.lexView === "store") {
    const A = LS.array, K = LS.keywords;
    const maxCap = Math.max(...A.history);
    h += `<div class="grid2" style="margin-top:16px">
      <div class="box"><div class="bh">DynamicArray&lt;Token&gt; <span class="note" style="font-weight:400;margin-left:auto">dynamic_array.h</span></div><div class="bb">
        <p class="note" style="margin-top:0">Every token is pushed into our own growable array. It starts with room for 10 and doubles when full, so a push is O(1) amortised: the copies made by all the resizes add up to less than 2 × size.</p>
        <div class="growth">${A.history.map((c, i) => `<div class="gb" style="--w:${(100 * c) / maxCap}%"><span class="gl">${i === 0 ? "start" : "resize " + i}</span><span class="gbar"><i style="width:${(100 * Math.min(c, A.size)) / maxCap}%"></i></span><span class="gc">${c}</span></div>`).join("")}</div>
        <div class="kpi" style="margin-top:10px"><div>Tokens stored</div><div>${A.size}</div><div>Final capacity</div><div>${A.capacity}</div><div>Resizes (doublings)</div><div>${A.resizes}</div><div>Elements copied by resizes</div><div>${A.copies}</div><div>Copies per push</div><div>${(+A.copiesPerPush).toFixed(2)}</div></div>
        ${r.snippet ? `<p class="note">The array also holds the tokens of the main() wrapper added around your fragment.</p>` : ""}</div></div>
      <div class="box"><div class="bh">Reserved-word hash table <span class="note" style="font-weight:400;margin-left:auto">keywords.h</span></div><div class="bb">
        <p class="note" style="margin-top:0">${yacc ? "Flex matches every word with one {ID} rule" : "readIdentifier() reads the whole word"}; then the word is looked up here. Found means keyword, not found means identifier. djb2 hash, 31 buckets, chaining.</p>
        <div class="buckets kwb">${K.buckets.map((b, i) => `<div class="bk ${b.length ? "used" : ""}"><span class="i">${i}</span><span class="slot"></span>${b.map((w, j) => `${j ? '<span class="arrow">→</span>' : ""}<span class="sym">${esc(w)}</span>`).join("")}</div>`).join("")}</div>
        <div class="kpi" style="margin-top:10px"><div>Words looked up</div><div>${K.lookups}</div><div>Keywords found</div><div>${K.hits}</div><div>Identifiers (not found)</div><div>${K.lookups - K.hits}</div><div>Chain nodes compared per lookup</div><div>${(+K.avgProbes).toFixed(2)}</div></div></div></div></div>`;
  } else if (yacc) {
    const rules = S.grammar?.lex || [];
    h += `<div class="h3" style="margin-top:18px">Rules from lexer.l, in priority order</div>
      <p class="note">Flex turns these regular expressions into one DFA. The longest match wins; on a tie, the rule written first wins. Keywords are not separate rules: the one {ID} rule asks the reserved-word hash table.</p>
      <div class="box scroll"><table class="t"><thead><tr><th>#</th><th>Regular expression</th><th>Produces</th><th>Action</th></tr></thead><tbody>`;
    rules.forEach((x, i) => {
      const prod = x.token === "error" ? `<span style="color:var(--err)">lexical error</span>` : x.token === "skip" || !x.token ? `<span class="note">${x.action.startsWith("g_tokens") ? "directive (recorded)" : "skipped"}</span>` : `<code>${esc(x.token)}</code>`;
      h += `<tr><td class="m">${i + 1}</td><td><code>${esc(x.re)}</code></td><td>${prod}</td><td><code class="note">${esc(x.action.length > 70 ? x.action.slice(0, 68) + "…" : x.action)}</code></td></tr>`;
    });
    h += `</tbody></table></div>`;
  } else {
    const code = S.grammar?.scanCode || {};
    const names = Object.keys(code);
    if (!names.includes(S.scanFn)) S.scanFn = "readIdentifier";
    const about = { tokenize: "the main loop: the DFA's start state", skipComment: "// and /* */ comments", readDirective: "#include lines", readIdentifier: "words, then the keyword hash lookup", readNumber: "integers, floats and the 12abc check", escape: "\\n \\t \\0 in literals", readString: "string literals", readCharacter: "char literals and the 'ab' check", two: "maximal munch for two-character operators", readOperator: "operators and punctuation" };
    h += `<div class="h3" style="margin-top:18px">The hand-written scanner (hand_lexer.cpp)</div>
      <p class="note">A DFA coded by hand: each function is a family of states, the switch on the current character is the transition function. peek() looks ahead, advance() consumes.</p>
      <div class="fn-tabs">${seg("scanfn", names.map((n) => [n, n + "()"]), S.scanFn)}</div>
      <div class="box"><div class="bh"><code>${esc(S.scanFn)}()</code><span class="note" style="font-weight:400;margin-left:auto">${esc(about[S.scanFn] || "")}</span></div><pre class="code">${codeHtml(code[S.scanFn] || "")}</pre></div>`;
  }
  body.innerHTML = h;
  bindSeg(body, "scanfn", (v) => { S.scanFn = v; renderPhase(); });
  body.querySelectorAll("[data-i]").forEach((el) => {
    const t = toks[+el.dataset.i];
    el.addEventListener("mouseenter", () => markSource(t.line, { line: t.line, col: t.col, len: t.lex.length }));
    el.addEventListener("mouseleave", () => markSource(0));
    el.dataset.tip = `${t.name}, ${t.cls}, line ${t.line} column ${t.col}`;
  });
}

/* ---------- 2. parser ---------- */
function stopLR() { if (S.lr.timer) { clearInterval(S.lr.timer); S.lr.timer = null; } }
function grammarOf(mode) {
  const G = S.grammar || {};
  if (mode === "yacc") return (G.yaccRules || []).map((r) => ({ n: r.n, lhs: r.lhs, rhs: r.rhs === "%empty" ? [] : r.rhs.split(" "), action: r.action }));
  return ((G.rd && G.rd.rules) || []).map((r) => ({ n: r.n, lhs: r.lhs, rhs: r.rhs }));
}
function ruleText(rule) { return rule ? `${rule.lhs} → ${rule.rhs.length ? rule.rhs.join(" ") : "ε"}` : "?"; }
function selectedRoot(r) {
  const stmts = r.cst ? cstStatements(r.cst) : [];
  if (S.stmtSel === "program" || !stmts.length) return { root: r.cst, stmts };
  let i = S.stmtSel == null ? -1 : +S.stmtSel;
  if (i < 0 || i >= stmts.length) {
    // default: the longest top-level expression statement reads best
    let best = -1;
    stmts.forEach((s, j) => {
      if (s.depth === 0 && cstKids(s.node)[0] && cstKids(s.node)[0].s === "expr" && (best < 0 || cstText(s.node).length > cstText(stmts[best].node).length)) best = j;
    });
    i = best >= 0 ? best : 0;
    S.stmtSel = i;
  }
  return { root: stmts[i].node, stmts };
}
function stmtPicker(stmts) {
  return `<select id="stmtSel" aria-label="Statement">${stmts.map((s, i) => `<option value="${i}" ${String(S.stmtSel) === String(i) ? "selected" : ""}>line ${s.node.l || "?"}: ${esc("  ".repeat(s.depth) + cstText(s.node).slice(0, 60))}</option>`).join("")}<option value="program" ${S.stmtSel === "program" ? "selected" : ""}>whole program</option></select>`;
}
function viewParse(p, body, r) {
  const yacc = r.mode === "yacc";
  const views = [["deriv", "Derivation"], ["tree", "Parse tree"], ["grammar", "Grammar and code"], ["trace", yacc ? "LR trace" : "Call trace"]];
  if (yacc) views.push(["states", "LALR states"]);
  if (!views.some((v) => v[0] === S.parseView)) S.parseView = "deriv";
  head(p, seg("pv", views, S.parseView));
  bindSeg($("#phaseHead"), "pv", (v) => { S.parseView = v; stopLR(); renderPhase(); });
  const P = r.parse;
  if (!P) { body.innerHTML = `<div class="empty"><strong>The parser did not run</strong>The hand-written parser only starts when the token stream has no lexical errors.</div>`; return; }
  const rules = grammarOf(r.mode);
  const ruleUse = P.ruleUse || {};
  const statsHtml = yacc
    ? `<div class="stats">${stat(P.shifts, "shifts")}${stat(P.reductions, "reductions")}${stat(P.maxStack, "deepest stack")}${stat(Object.keys((S.grammar || {}).states || {}).length, "LALR(1) states")}${stat(S.grammar?.conflicts ?? "—", "conflicts")}${stat(fmtMs(r.timing.parse), "parse time")}</div>`
    : `<div class="stats">${stat(P.calls, "rule functions called")}${stat(P.matches, "tokens matched")}${stat(P.maxDepth, "deepest call stack")}${stat(rules.length, "grammar rules")}${stat("0", "backtracking")}${stat(fmtMs(r.timing.parse), "parse time")}</div>`;
  if (S.parseView === "states") return viewStates(body);
  if (S.parseView === "trace") return yacc ? viewLRTrace(body, r, statsHtml) : viewRDTrace(body, r, statsHtml);
  if (!r.cst) { body.innerHTML = statsHtml + `<div class="empty"><strong>No parse tree</strong></div>`; return; }
  const { root, stmts } = selectedRoot(r);
  const leftDefault = !yacc;
  if (S.derivLeft == null || S.derivMode !== r.mode) { S.derivLeft = leftDefault; S.derivMode = r.mode; }
  let h = statsHtml;
  if (S.parseView === "deriv") {
    const steps = derivationSteps(root, S.derivLeft);
    const NTset = new Set(rules.map((x) => x.lhs));
    const visible = steps.map((st, i) => ({ st, i })).filter(({ st, i }) => {
      if (!S.derivCompact || i === 0 || i === steps.length - 1) return true;
      const rl = rules[st.node.r - 1];
      if (!rl) return true;
      return !(rl.rhs.length === 0 || (rl.rhs.length === 1 && NTset.has(rl.rhs[0])));     // hide ε and unit (chain) steps
    });
    h += `<div class="lr-ctl">${stmtPicker(stmts)}
        ${seg("dvdir", [["L", "Leftmost"], ["R", "Rightmost"]], S.derivLeft ? "L" : "R")}
        <label class="toggle"><input type="checkbox" id="dvCompact" ${S.derivCompact ? "checked" : ""}><span>Hide chain steps</span></label></div>
      <p class="note" style="margin-top:0">${S.derivLeft ? "Leftmost derivation: always expand the leftmost non-terminal. This is the order in which recursive descent calls its functions." : "Rightmost derivation: always expand the rightmost non-terminal. An LR parser finds exactly these steps, in reverse, as its reductions."} Each line applies one grammar rule to the highlighted symbol. ${S.derivCompact ? `Showing ${visible.length} of ${steps.length} steps.` : `${steps.length - 1} steps.`}</p>
      <div class="deriv">`;
    visible.forEach(({ st, i }) => {
      const prev = i ? steps[i - 1] : null;
      const form = st.form.map((n, j) => symHtml(n, prev && j >= st.at && j < st.at + st.len)).join(" ");
      const rl = st.node ? rules[st.node.r - 1] : null;
      h += `<div class="dv"><span class="dn">${i === 0 ? "" : i}</span><span class="da">${i === 0 ? "" : "⇒"}</span><span class="df">${form || '<span class="dv-t">ε</span>'}</span>${rl ? `<button class="dr" data-lhs="${esc(rl.lhs)}" data-tip="Show the code of this rule">rule ${rl.n}: ${esc(ruleText(rl))}</button>` : `<span class="dr0">start symbol</span>`}</div>`;
    });
    h += `</div>`;
    body.innerHTML = h;
    bindSeg(body, "dvdir", (v) => { S.derivLeft = v === "L"; renderPhase(); });
    $("#dvCompact").onchange = (e) => { S.derivCompact = e.target.checked; renderPhase(); };
    body.querySelectorAll(".dr").forEach((b) => b.addEventListener("click", () => { S.ntSel = b.dataset.lhs; S.parseView = "grammar"; renderPhase(); }));
  } else if (S.parseView === "tree") {
    h += `<div class="lr-ctl">${stmtPicker(stmts)}<button class="btn" id="cstFit">Fit to view</button><span class="note">Every grammar symbol is a node: ${yacc ? "the tree an LR parser builds bottom-up, one reduction per inner node" : "the tree of function calls recursive descent made, one call per inner node"}. Compare it with the AST, which keeps only the meaning.</span></div>
      <div class="tree-wrap" id="cstWrap" style="height:calc(100% - 130px)"></div>`;
    body.innerHTML = h;
    S.cstColl = S.cstColl || new Set();
    const key = "cst" + S.stmtSel;
    const tv = drawTree($("#cstWrap"), root, {
      key, coll: S.cstColl, kids: cstKids,
      label: (n) => (n.t != null && !n.k ? { top: n.s, main: n.e ? "error" : n.t, extra: "" } : { top: n.s, main: n.r != null ? `rule ${n.r}` : "", extra: cstKids(n).length ? "" : "ε" }),
      color: (n) => (n.e ? "--err" : n.t != null && !n.k ? "--p-lex" : "--p-parse"),
      cls: (n) => (n.t != null && !n.k ? "term" : ""),
      tip: (n) => (n.t != null && !n.k ? `terminal ${n.s} '${n.t}'${n.l ? ", line " + n.l : ""}` : `${n.s}: ${ruleText(rules[n.r - 1])}`),
      onHover: (n) => n.l && markSource(n.l),
    });
    $("#cstFit").onclick = tv.fit;
  } else if (S.parseView === "grammar") {
    const used = {};
    const walk = (n) => { if (n.r != null && n.t == null) used[n.r] = (used[n.r] || 0) + 1; cstKids(n).forEach(walk); };
    walk(root);
    const lhsList = [...new Set(rules.map((x) => x.lhs))];
    if (!lhsList.includes(S.ntSel)) S.ntSel = lhsList.find((l) => /^(add_expr|expr)$/.test(l)) || lhsList[0];
    h += `<div class="lr-ctl">${stmtPicker(stmts)}<span class="note">Rules used by this statement are highlighted. Click a non-terminal to see the code that implements it.</span></div>
      <div class="gram-wrap"><div class="box"><div class="bh">${yacc ? "Yacc grammar (parser.y), LALR(1)" : "LL grammar, one C++ function per non-terminal"}</div><div class="bb rules scroll gram-list">`;
    let last = "";
    for (const ru of rules) {
      const hit = used[ru.n];
      h += `<div class="r ${ru.lhs === S.ntSel ? "cur" : hit ? "hit" : ""}" data-lhs="${esc(ru.lhs)}"><span class="n">${ru.n}</span><span>${ru.lhs === last ? `<span class="bar">|</span>` : `<span class="lhs">${esc(ru.lhs)}</span> →`} ${esc(ru.rhs.length ? ru.rhs.join(" ") : "ε")}</span><span class="u">${hit ? "×" + hit : ruleUse[ru.n] ? "" : ""}</span></div>`;
      last = ru.lhs;
    }
    h += `</div></div><div class="box"><div class="bh">${yacc ? "Rules and semantic actions for" : "The function that parses"} <code>${esc(S.ntSel)}</code></div>`;
    if (yacc) {
      h += `<pre class="code">${rules.filter((x) => x.lhs === S.ntSel).map((x, i) => `<span class="c-c">/* rule ${x.n} */</span>\n${i === 0 ? esc(x.lhs) + "\n    : " : "    | "}${esc(x.rhs.join(" ") || "%empty")}\n        ${codeHtml(x.action || "")}`).join("\n")}\n    ;</pre>
        <p class="note" style="padding:0 12px 10px">The action in braces runs every time Bison reduces by that rule; <code>$1, $2 …</code> are the values of the right-hand side symbols and <code>$$</code> is the new node.</p>`;
    } else {
      h += `<pre class="code">${codeHtml((S.grammar.rdCode || {})[S.ntSel] || "// no code found")}</pre>
        <p class="note" style="padding:0 12px 10px">Read it next to the rule: every terminal in the rule is an <code>advance()</code> / <code>expect()</code>, every non-terminal is a function call, and <code>r.use(n)</code> records which alternative the lookahead chose.</p>`;
    }
    h += `</div></div>`;
    if (!yacc) h += firstFollowHtml(rules);
    else h += `<div class="box" style="margin-top:14px"><div class="bh">Same expressions, two grammars</div><div class="bb grid2" style="gap:12px">
        <div><b>LR (Yacc): left recursion is fine</b><pre class="code">add_expr : add_expr '+' term
         | add_expr '-' term
         | term
term     : term '*' factor | ... | factor</pre></div>
        <div><b>LL (recursive descent): left recursion removed</b><pre class="code">add_expr  → term add_expr'
add_expr' → '+' term add_expr' | '-' term add_expr' | ε
term      → factor term'</pre></div></div></div>`;
    body.innerHTML = h;
    body.querySelectorAll(".gram-list .r").forEach((el) => el.addEventListener("click", () => { S.ntSel = el.dataset.lhs; renderPhase(); }));
    const cur = $(".gram-list .r.cur");
    if (cur) cur.parentElement.scrollTop = cur.offsetTop - 80;
  }
  const ss = $("#stmtSel");
  if (ss) ss.onchange = (e) => { S.stmtSel = e.target.value; S.cstColl = new Set(); renderPhase(); };
}
function firstFollowHtml(rules) {
  const NT = new Set(rules.map((r) => r.lhs));
  const first = {}, follow = {};
  NT.forEach((n) => { first[n] = new Set(); follow[n] = new Set(); });
  const firstOf = (seq) => {
    const out = new Set();
    for (const s of seq) {
      if (!NT.has(s)) { out.add(s); return out; }
      first[s].forEach((x) => x !== "ε" && out.add(x));
      if (!first[s].has("ε")) return out;
    }
    out.add("ε");
    return out;
  };
  let changed = true;
  while (changed) {
    changed = false;
    for (const r of rules) {
      const f = firstOf(r.rhs);
      f.forEach((x) => { if (!first[r.lhs].has(x)) { first[r.lhs].add(x); changed = true; } });
    }
  }
  follow[rules[0].lhs].add("$");
  changed = true;
  while (changed) {
    changed = false;
    for (const r of rules)
      r.rhs.forEach((s, i) => {
        if (!NT.has(s)) return;
        const f = firstOf(r.rhs.slice(i + 1));
        f.forEach((x) => { if (x !== "ε" && !follow[s].has(x)) { follow[s].add(x); changed = true; } });
        if (f.has("ε")) follow[r.lhs].forEach((x) => { if (!follow[s].has(x)) { follow[s].add(x); changed = true; } });
      });
  }
  // LL(1) table: predict sets; a cell with two rules is a conflict
  const conflicts = [];
  NT.forEach((A) => {
    const cell = {};
    rules.filter((r) => r.lhs === A).forEach((r) => {
      const f = firstOf(r.rhs);
      const pred = new Set([...f].filter((x) => x !== "ε"));
      if (f.has("ε")) follow[A].forEach((x) => pred.add(x));
      pred.forEach((t) => { (cell[t] = cell[t] || []).push(r.n); });
    });
    Object.entries(cell).forEach(([t, rs]) => { if (rs.length > 1) conflicts.push({ A, t, rs }); });
  });
  const fmt = (set) => [...set].sort().map(esc).join("  ");
  return `<div class="box" style="margin-top:14px"><div class="bh">FIRST and FOLLOW sets, LL(1) check <span class="note" style="font-weight:400;margin-left:auto">computed from the grammar above</span></div><div class="bb">
    <p class="note" style="margin-top:0">${conflicts.length ? `${conflicts.length} LL(1) table cells have two rules. The parser settles each one with a second token of lookahead (or, for <code>else</code>, by taking it greedily), so it never backtracks:` : "No cell of the LL(1) table has two rules: the grammar is LL(1)."}</p>
    ${conflicts.length ? `<ul class="note">${conflicts.map((c) => `<li><code>${esc(c.A)}</code> on <code>${esc(c.t)}</code>: rules ${c.rs.join(" and ")}</li>`).join("")}</ul>` : ""}
    <div class="scroll" style="max-height:300px"><table class="t"><thead><tr><th>Non-terminal</th><th>FIRST</th><th>FOLLOW</th></tr></thead><tbody>
    ${[...NT].map((n) => `<tr><td><code>${esc(n)}</code></td><td class="m">${fmt(first[n])}</td><td class="m">${fmt(follow[n])}</td></tr>`).join("")}</tbody></table></div></div></div>`;
}
function viewStates(body) {
  const G = S.grammar || { states: {} };
  const ids = Object.keys(G.states).map(Number).sort((a, b) => a - b);
  body.innerHTML = `<div class="stats">${stat(ids.length, "LALR(1) states")}${stat(G.rules.length - 1, "grammar rules")}${stat(S.grammar?.conflicts ?? "—", "conflicts")}</div>
    <div class="lr-ctl"><label>State <input type="number" id="stIn" min="0" max="${ids.length - 1}" value="${Math.max(0, S.lr.sel)}" style="width:80px;background:var(--ink);border:1px solid var(--line);border-radius:6px;padding:4px 8px"></label><span class="note">Items show where the parser is inside each rule (the dot). Actions say what to do on each lookahead.</span></div>
    <div class="box"><div class="bb items" id="stView"></div></div>`;
  const show = () => { const n = +$("#stIn").value; S.lr.sel = n; $("#stView").innerHTML = stateHtml(n); };
  $("#stIn").addEventListener("input", show);
  show();
}
function stepperHtml(n, i, idp) {
  return `<div class="lr-ctl">
      <button class="btn" id="${idp}First" data-tip="First step">|◀</button>
      <button class="btn" id="${idp}Prev" data-tip="Previous step">◀</button>
      <button class="btn ${S.lr.timer ? "on" : ""}" id="${idp}Play" style="--h:var(--p-parse)">${S.lr.timer ? "Pause" : "Play"}</button>
      <button class="btn" id="${idp}Next" data-tip="Next step">▶</button>
      <button class="btn" id="${idp}Last" data-tip="Last step">▶|</button>
      <input type="range" id="${idp}Range" min="0" max="${n - 1}" value="${i}" aria-label="Step">
      <select id="${idp}Speed" aria-label="Speed"><option value="400">Slow</option><option value="120">Normal</option><option value="30">Fast</option></select>
      <span class="count">${i + 1} / ${n}</span></div>`;
}
function bindStepper(idp, n, i, jumpBtn) {
  const go = (k) => { S.lr.i = Math.max(0, Math.min(n - 1, k)); S.lr.sel = -1; renderPhase(); };
  $(`#${idp}Speed`).value = String(S.lr.speed);
  $(`#${idp}First`).onclick = () => go(0);
  $(`#${idp}Prev`).onclick = () => go(i - 1);
  $(`#${idp}Next`).onclick = () => go(i + 1);
  $(`#${idp}Last`).onclick = () => go(n - 1);
  $(`#${idp}Range`).oninput = (e) => go(+e.target.value);
  $(`#${idp}Speed`).onchange = (e) => { S.lr.speed = +e.target.value; if (S.lr.timer) { stopLR(); play(); } };
  const play = () => {
    if (S.lr.i >= n - 1) S.lr.i = 0;
    S.lr.timer = setInterval(() => {
      if (S.lr.i >= n - 1 || S.phase !== "parse") { stopLR(); renderPhase(); return; }
      S.lr.i++; S.lr.sel = -1; renderPhase();
    }, S.lr.speed);
    renderPhase();
  };
  $(`#${idp}Play`).onclick = () => { if (S.lr.timer) { stopLR(); renderPhase(); } else play(); };
  return go;
}
function tapeHtml(r, pos) {
  const toks = r.tokens.filter((t) => t.cls !== "directive");
  let h = `<div class="tape" id="tape">`;
  toks.forEach((t, j) => { h += `<span class="${j < pos ? "done" : j === pos ? "cur" : ""}" data-l="${t.line}">${esc(t.lex)}</span>`; });
  return h + `<span class="${pos >= toks.length ? "cur" : ""}">$</span></div>`;
}
function scrollTape() {
  const tc = $("#tape .cur");
  if (tc) { const t = $("#tape"); t.scrollLeft = tc.offsetLeft - t.clientWidth / 2; if (tc.dataset.l) markSource(+tc.dataset.l); }
}
function viewRDTrace(body, r, statsHtml) {
  const steps = r.parse.steps;
  if (!steps.length) { body.innerHTML = statsHtml + `<div class="empty"><strong>No trace recorded</strong></div>`; return; }
  const i = Math.min(S.lr.i, steps.length - 1);
  const s = steps[i];
  const rules = grammarOf("rd");
  const top = s.stack[s.stack.length - 1];
  let h = statsHtml + stepperHtml(steps.length, i, "rd");
  const actName = { call: "call", apply: "choose", match: "match", return: "return", error: "error", recover: "recover" }[s.act] || s.act;
  h += `<div class="act-banner"><span class="a ${s.act === "error" || s.act === "recover" ? "pop" : s.act === "match" ? "" : "reduce"}">${actName}</span><span class="d">${esc(s.detail)}</span><span class="la">lookahead <code>${esc(s.la)}</code></span></div>`;
  h += `<div class="h3">Call stack <span class="note">(the grammar rules being parsed right now; the deepest one is on the right)</span></div><div class="stack">`;
  s.stack.forEach((sym, j) => { h += `<span class="cell nt ${j === s.stack.length - 1 ? "new" : ""}"><span class="y">${esc(sym)}</span><span class="s">${j}</span></span>`; });
  h += `</div><div class="h3">Input</div>${tapeHtml(r, s.pos)}`;
  h += `<div class="grid2" style="margin-top:14px;grid-template-columns:0.8fr 1.2fr"><div class="box"><div class="bh">Rules of <code>${esc(top || "")}</code></div><div class="bb rules">${rules.filter((x) => x.lhs === top).map((x) => `<div class="r ${s.act === "apply" && s.detail.startsWith(x.n + ":") ? "cur" : ""}"><span class="n">${x.n}</span><span>${esc(ruleText(x))}</span><span></span></div>`).join("")}</div></div>
    <div class="box"><div class="bh">Now running: the function for <code>${esc(top || "")}</code></div><pre class="code" style="max-height:330px">${codeHtml((S.grammar.rdCode || {})[top] || "")}</pre></div></div>`;
  if (r.parse.truncated) h += `<p class="note">The trace is long, so only the first ${steps.length} steps are shown.</p>`;
  body.innerHTML = h;
  bindStepper("rd", steps.length, i);
  scrollTape();
}
function viewLRTrace(body, r, statsHtml) {
  const P = r.parse, G = S.grammar || { rules: [], states: {} };
  const steps = P.steps;
  if (!steps.length) { body.innerHTML = statsHtml + `<div class="empty"><strong>No trace recorded</strong></div>`; return; }
  const i = Math.min(S.lr.i, steps.length - 1);
  const s = steps[i];
  const ruleCounts = {};
  for (let j = 0; j <= i; j++) if (steps[j].act === "reduce") ruleCounts[steps[j].rule] = (ruleCounts[steps[j].rule] || 0) + 1;
  const prevLen = i > 0 ? steps[i - 1].syms.length : 0;
  const top = s.states[s.states.length - 1];
  const selState = S.lr.sel >= 0 && s.states.includes(S.lr.sel) ? S.lr.sel : top;
  let h = statsHtml + stepperHtml(steps.length, i, "lr");
  const actName = { shift: "shift", reduce: "reduce", pop: "pop", discard: "discard", accept: "accept", recovered: "done" }[s.act] || s.act;
  h += `<div class="act-banner"><span class="a ${s.act}">${actName}</span><span class="d">${esc(s.detail)}</span>
      <span class="la">${s.la ? `lookahead <code>${esc(s.la)}</code>` : "default reduction, no lookahead needed"}</span></div>`;
  h += `<div class="h3">Parse stack <span class="note">(bottom on the left; the small number is the LR state)</span></div><div class="stack">`;
  s.syms.forEach((sym, j) => {
    const st = s.states[j + 1];
    const nt = /^[a-z_]+$/.test(sym);
    const fresh = j >= prevLen - 100 && j === s.syms.length - 1 && (s.act === "shift" || s.act === "reduce");
    h += `<span class="cell ${nt ? "nt" : ""} ${fresh ? "new" : ""} ${st === selState ? "sel" : ""}" data-st="${st}"><span class="y">${esc(sym)}</span><span class="s">${st ?? ""}</span></span>`;
  });
  if (!s.syms.length) h += `<span class="cell" data-st="0"><span class="y">$</span><span class="s">0</span></span>`;
  h += `</div><div class="h3">Input</div>${tapeHtml(r, s.pos || 0)}`;
  const yrules = grammarOf("yacc");
  const cur = s.act === "reduce" ? yrules[s.rule - 1] : null;
  h += `<div class="grid2" style="margin-top:14px">
      <div class="box"><div class="bh">${cur ? `Reducing by rule ${cur.n}: its action runs` : "Grammar rules used so far"}</div>${cur ? `<pre class="code">${esc(cur.lhs)} : ${esc(cur.rhs.join(" ") || "%empty")}\n    ${codeHtml(cur.action || "")}</pre>` : ""}<div class="bb rules scroll" id="rulesBox" style="max-height:${cur ? 200 : 330}px">`;
  for (const ru of G.rules) {
    if (ru.n === 0) continue;
    const used = ruleCounts[ru.n];
    h += `<div class="r ${s.act === "reduce" && s.rule === ru.n ? "cur" : used ? "hit" : ""}" data-r="${ru.n}"><span class="n">${ru.n}</span><span><span class="lhs">${esc(ru.lhs)}</span> → ${esc(ru.rhs.replace("%empty", "ε"))}</span><span class="u">${used ? "×" + used : ""}</span></div>`;
  }
  h += `</div></div><div class="box"><div class="bh">State ${selState} <span class="note" style="font-weight:400">click any stack cell</span></div><div class="bb items scroll">${stateHtml(selState)}</div></div></div>`;
  if (P.truncated) h += `<p class="note">The trace is long, so only the first ${steps.length} steps are shown.</p>`;
  body.innerHTML = h;
  bindStepper("lr", steps.length, i);
  body.querySelectorAll(".stack .cell").forEach((c) => c.addEventListener("click", () => { S.lr.sel = +c.dataset.st; renderPhase(); }));
  const rc = $("#rulesBox .r.cur");
  if (rc) { const b = $("#rulesBox"); b.scrollTop = rc.offsetTop - b.clientHeight / 2; }
  scrollTape();
}

function stateHtml(n) {
  const st = S.grammar?.states?.[n];
  if (!st) return `<span class="note">State details are not available.</span>`;
  const items = st.items.map((x) => esc(x).replace(/ \. /g, ' <span class="dotpos">•</span> ').replace(/ \.$/, ' <span class="dotpos">•</span>')).join("\n");
  return `${items}\n\n<span class="ac">${st.actions.map(esc).join("\n")}</span>`;
}

/* ---------- 3. AST ---------- */
const KIND_COLOR = (k) => {
  if (/^(FuncDef|FuncProto|VarDecl|Var|Param|Params|Type|Program)$/.test(k)) return "--p-ast";
  if (/^(Block|If|While|For|Return|Break|Continue|ExprStmt|Empty)$/.test(k)) return "--p-parse";
  if (/Lit$/.test(k)) return "--p-opt";
  if (k === "Cast") return "--p-sem";
  return "--p-lex";
};
function viewAst(p, body, r) {
  head(p, `<button class="btn" id="astFit">Fit to view</button><button class="btn" id="astExpand">Expand all</button><button class="btn" id="astFold">Fold statements</button>`);
  const built = r.mode === "yacc" ? `${r.kpi.reductions} reductions` : `${r.kpi.calls} rule calls`;
  body.innerHTML = `<div class="stats">${stat(r.astStats.nodes, "nodes")}${stat(r.astStats.depth, "levels deep")}${stat(built, "built it")}${stat(r.stoppedAt === "lexical" || r.stoppedAt === "syntax" ? "partial" : "annotated", "tree")}</div>
    <div class="legend" style="margin-bottom:10px"><span style="--c:var(--p-ast)">declarations</span><span style="--c:var(--p-parse)">statements</span><span style="--c:var(--p-lex)">expressions</span><span style="--c:var(--p-opt)">literals</span><span style="--c:var(--p-sem)">implicit casts inserted by the type checker</span></div>
    <div class="tree-wrap" id="treeWrap" style="height:calc(100% - 120px)"></div>`;
  S.astColl = S.astColl || new Set();
  const tv = drawTree($("#treeWrap"), r.ast, {
    key: "ast", coll: S.astColl, kids: (n) => n.c || [],
    label: (n) => ({ top: n.k, main: n.t || "", extra: n.ty ? ": " + n.ty : "" }),
    color: (n) => KIND_COLOR(n.k), cls: (n) => (n.k === "Cast" ? "cast" : ""),
    tip: (n) => `${n.k}${n.t ? " '" + n.t + "'" : ""}${n.ty ? ", type " + n.ty : ""}${n.l ? ", line " + n.l : ""}${n.note ? ". " + n.note : ""}`,
    onHover: (n) => n.l && markSource(n.l),
  });
  $("#astFit").onclick = tv.fit;
  $("#astExpand").onclick = () => { S.astColl.clear(); S.treeT.ast = null; renderPhase(); };
  $("#astFold").onclick = () => {
    tv.nodes.forEach((n) => { if (/^(VarDecl|ExprStmt|Return|Params)$/.test(n.k) && n.c?.length) S.astColl.add(n._id); });
    S.treeT.ast = null; renderPhase();
  };
}

/* ---------- 4. semantic ---------- */
function djb2Steps(name) {
  let h = 5381n;
  for (const ch of name) h = (h * 33n + BigInt(ch.charCodeAt(0))) & 0xffffffffffffffffn;
  return { h, b: Number(h % 31n) };
}
function viewSem(p, body, r) {
  head(p);
  const sy = r.symbols;
  if (!sy) { body.innerHTML = `<div class="empty"><strong>No symbol table</strong></div>`; return; }
  const list = sy.list;
  const scopes = [...new Set(list.map((s) => s.scope))];
  if (!scopes.includes(S.symScope)) S.symScope = "global";
  const inScope = list.filter((s) => s.scope === S.symScope);
  const buckets = Array.from({ length: sy.buckets }, () => []);
  inScope.forEach((s) => { if (s.bucket >= 0) buckets[s.bucket].unshift(s); });   // insertion at the head of the chain
  const kindPill = (s) => s.builtin ? `<span class="pill bi">built-in</span>` : `<span class="pill ${s.kind === "function" ? "fn" : s.kind === "parameter" ? "par" : "var"}">${s.kind}</span>`;
  const semDiags = (r.diagnostics || []).filter((d) => d.phase === "semantic");
  let h = `<div class="stats">${stat(list.length, "symbols")}${stat(scopes.length, "scopes")}${stat(sy.lookups, "lookups")}${stat((+sy.avgProbes).toFixed(2), "probes per lookup")}${stat(sy.checks, "type checks")}${stat(sy.casts, "implicit casts")}</div>`;
  h += `<div class="h3">Scope</div>${seg("scope", scopes.map((s) => [s, s]), S.symScope)}`;
  h += `<div class="grid2" style="margin-top:14px;grid-template-columns:minmax(260px,0.9fr) 1.1fr">
    <div class="box"><div class="bh">Hash table for <code>${esc(S.symScope)}</code><span class="note" style="font-weight:400;margin-left:auto">31 buckets, chaining</span></div><div class="bb buckets">`;
  buckets.forEach((b, i) => {
    h += `<div class="bk ${b.length ? "used" : ""}"><span class="i">${i}</span><span class="slot"></span>${b.map((s, j) => `${j ? '<span class="arrow">→</span>' : ""}<span class="sym" data-n="${esc(s.name)}">${esc(s.name)} <small>${esc(s.type)}</small></span>`).join("")}</div>`;
  });
  h += `</div></div><div>`;
  const pick = S.symPick || inScope[0]?.name;
  if (pick) {
    const { h: hv, b } = djb2Steps(pick);
    h += `<div class="box" style="margin-bottom:14px"><div class="bh">Where does <code>${esc(pick)}</code> go?</div><div class="bb mono" style="font-size:12.5px;line-height:1.7">
      h = 5381; for each character c: h = h × 33 + c<br>djb2("${esc(pick)}") = ${hv.toString()}<br>${hv.toString()} mod 31 = <b style="color:var(--p-sem)">bucket ${b}</b></div></div>`;
  }
  h += `<div class="box scroll"><table class="t"><thead><tr><th>Name</th><th>Kind</th><th>Type</th><th>Scope</th><th>Level</th><th>Line</th><th>Uses</th><th>IR name</th></tr></thead><tbody>`;
  list.forEach((s) => {
    const t = s.kind === "function" ? `${s.type} (${s.params.join(", ")})` : s.type;
    h += `<tr data-l="${s.line}" data-n="${esc(s.name)}" data-sc="${esc(s.scope)}"><td><code>${esc(s.name)}</code></td><td>${kindPill(s)}</td><td class="m">${esc(t)}</td><td class="m">${esc(s.scope)}</td><td class="m">${s.level}</td><td class="m">${s.line || "—"}</td><td class="m">${s.uses}</td><td class="m">${esc(s.ir)}</td></tr>`;
  });
  h += `</tbody></table></div></div></div>`;
  if ((sy.records || []).length) {
    h += `<div class="h3">Struct and union layouts</div><div class="grid2" style="grid-template-columns:repeat(auto-fill,minmax(260px,1fr))">`;
    sy.records.forEach((rc) => {
      h += `<div class="box" data-l="${rc.line}"><div class="bh"><code>${esc(rc.name)}</code><span class="note" style="font-weight:400;margin-left:auto">${rc.size} bytes, align ${rc.align}</span></div><div class="bb"><div class="layout">`;
      rc.fields.forEach((f) => { h += `<div class="lf" style="flex:${Math.max(1, f.size)}" data-tip="${esc(f.type)} ${esc(f.name)}: offset ${f.offset}, ${f.size} bytes"><b>${esc(f.name)}</b><small>+${f.offset}</small></div>`; });
      h += `</div><table class="t" style="margin-top:8px"><tbody>${rc.fields.map((f) => `<tr><td><code>${esc(f.name)}</code></td><td class="m">${esc(f.type)}</td><td class="m">offset ${f.offset}</td><td class="m">${f.size} B</td></tr>`).join("")}</tbody></table></div></div>`;
    });
    h += `</div>`;
  }
  h += `<div class="h3">What the semantic analyser checked</div>`;
  h += semDiags.length
    ? `<div class="box">${semDiags.map((d) => `<div class="d-item ${d.severity}" data-l="${d.line}" style="grid-template-columns:70px 54px 1fr"><span class="ph-tag">${d.severity}</span><span class="loc">${d.line ? d.line + ":" + d.col : "—"}</span><span>${esc(d.msg)}</span></div>`).join("")}</div>`
    : `<p class="note">Every identifier was declared before use, every call matched its function's parameters, and every operator received compatible types.${sy.casts ? ` The type checker inserted ${plural(sy.casts, "implicit conversion")} as Cast nodes.` : ""}</p>`;
  body.innerHTML = h;
  bindSeg(body, "scope", (v) => { S.symScope = v; S.symPick = null; renderPhase(); });
  body.querySelectorAll(".sym").forEach((el) => el.addEventListener("click", () => { S.symPick = el.dataset.n; renderPhase(); }));
  body.querySelectorAll("tr[data-l], .d-item[data-l]").forEach((el) => {
    el.addEventListener("mouseenter", () => +el.dataset.l && markSource(+el.dataset.l));
    if (el.dataset.sc) el.addEventListener("click", () => { S.symScope = el.dataset.sc; S.symPick = el.dataset.n; renderPhase(); });
  });
}

/* ---------- 0. Preprocessor ---------- */
function viewPre(p, body, r) {
  head(p);
  const P = r.preprocess || { macros: [] };
  const user = P.macros.filter((m) => !m.builtin), used = P.macros.filter((m) => m.builtin);
  const pd = (r.diagnostics || []).filter((d) => d.phase === "preprocessor");
  let h = `<div class="stats">${stat(user.length, "macros defined")}${stat(P.expansions || 0, "expansions")}${stat(P.includes || 0, "#include")}${stat(P.conditionals || 0, "#if blocks")}</div>`;
  if (pd.length) h += `<div class="box" style="margin-bottom:14px">${pd.map((d) => `<div class="d-item ${d.severity}" data-l="${d.line}" style="grid-template-columns:70px 54px 1fr"><span class="ph-tag">${d.severity}</span><span class="loc">${d.line || "—"}</span><span>${esc(d.msg)}</span></div>`).join("")}</div>`;
  const mrow = (m) => `<tr data-l="${m.line}"><td><code>${esc(m.name)}${m.func ? "(" + esc(m.params.join(", ")) + ")" : ""}</code></td><td class="m">${esc(m.body)}</td><td class="m">${m.builtin ? "built in" : m.line}</td><td class="m">${m.uses}</td></tr>`;
  h += `<div class="h3">Macro table</div>`;
  h += user.length || used.length ? `<div class="box scroll"><table class="t"><thead><tr><th>Macro</th><th>Replacement</th><th>Line</th><th>Uses</th></tr></thead><tbody>${[...user, ...used].map(mrow).join("")}</tbody></table></div>`
    : `<p class="note">This program defines no macros. NULL, EOF, true / false, INT_MAX, RAND_MAX and M_PI are always available.</p>`;
  const src = curFile().source.split("\n"), out = (P.text || "").split("\n");
  if (P.changed && P.text) {
    const rows = [];
    src.forEach((l, i) => { if (out[i] !== undefined && out[i] !== l) rows.push([i + 1, l, out[i]]); });
    h += `<div class="h3">Lines changed by the preprocessor</div><p class="note" style="margin-top:0">Same line numbers before and after: an error found later still points at your line.</p><div class="box scroll"><table class="t"><thead><tr><th>Line</th><th>You wrote</th><th>The lexer reads</th></tr></thead><tbody>${rows.slice(0, 300).map(([n, a, b]) => `<tr data-l="${n}"><td class="m">${n}</td><td class="m">${esc(a)}</td><td class="m">${esc(b) || '<span class="note">(switched off by #if)</span>'}</td></tr>`).join("")}</tbody></table></div>`;
  } else h += `<p class="note">No line was changed: the lexer reads the program exactly as written.</p>`;
  body.innerHTML = h;
  body.querySelectorAll("[data-l]").forEach((el) => el.addEventListener("mouseenter", () => +el.dataset.l && markSource(+el.dataset.l)));
}

/* ---------- 5. IR ---------- */
function tacHtml(t) {
  return esc(t).replace(/\b(t\d+)\b/g, '<span class="tmp">$1</span>').replace(/(^|[\s,(])(-?\d+(?:\.\d+)?)\b/g, '$1<span class="num">$2</span>');
}
function irListing(fns, opts = {}) {
  let h = `<div class="listing">`;
  for (const f of fns) {
    h += `<div class="ln fn"><span class="no"></span><span class="tx">${esc(f.name)}(${f.params.join(", ")}) : ${esc(f.ret)}</span><span></span></div>`;
    f.code.forEach((c, i) => {
      const cls = c.op === "label" ? "lab" : c.op === "goto" || c.op === "iffalse" ? "jmp" : c.op === "call" || c.op === "param" ? "call" : "";
      h += `<div class="ln ${cls}" data-l="${c.line}"><span class="no">${i}</span><span class="tx">${c.op === "label" ? esc(c.text) : "    " + tacHtml(c.text)}</span><span class="src">${c.line ? "line " + c.line : ""}</span></div>`;
    });
  }
  return h + `</div>`;
}
function viewIR(p, body, r) {
  head(p, seg("irv", [["before", "As generated"], ["after", "After optimisation"]], S.irView));
  bindSeg($("#phaseHead"), "irv", (v) => { S.irView = v; renderPhase(); });
  const ir = S.irView === "after" && r.irOpt ? r.irOpt : r.ir;
  const temps = ir.functions.reduce((a, f) => a + f.temps, 0), labels = ir.functions.reduce((a, f) => a + f.labels, 0);
  let h = `<div class="stats">${stat(ir.count, "instructions")}${stat(ir.functions.length, "functions")}${stat(temps, "temporaries")}${stat(labels, "labels")}${stat(ir.globals.length, "globals")}${stat(ir.strings.length, "string constants")}</div>`;
  h += `<p class="note" style="margin-top:-4px">Hover an instruction to see the source line it came from.</p>`;
  h += irListing(ir.functions);
  if (ir.globals.length || ir.strings.length) {
    h += `<div class="h3">Data</div><div class="listing">${ir.globals.map((g) => `<div class="ln"><span class="no"></span><span class="tx">${esc(g.name)} = ${tacHtml(g.init)}   <span class="src">global</span></span><span></span></div>`).join("")}${ir.strings.map((s, i) => `<div class="ln"><span class="no"></span><span class="tx">.str${i} = ${esc(JSON.stringify(s))}</span><span></span></div>`).join("")}</div>`;
  }
  body.innerHTML = h;
  body.querySelectorAll(".ln[data-l]").forEach((el) => el.addEventListener("mouseenter", () => +el.dataset.l && markSource(+el.dataset.l)));
}

/* ---------- 6. CFG ---------- */
function fnTabs(names, key) {
  if (!S.fn[key] || !names.includes(S.fn[key])) S.fn[key] = names.includes("main") ? "main" : names[0];
  return `<div class="fn-tabs">${seg("fn-" + key, names.map((n) => [n, n + "()"]), S.fn[key])}</div>`;
}
function viewCFG(p, body, r) {
  head(p, seg("cfgv", [["before", "Before optimisation"], ["after", "After optimisation"]], S.cfgView));
  bindSeg($("#phaseHead"), "cfgv", (v) => { S.cfgView = v; S.cfgSel = 0; renderPhase(); });
  const cfg = S.cfgView === "after" && r.cfgOpt ? r.cfgOpt : r.cfg;
  const names = cfg.map((f) => f.name);
  let h = fnTabs(names, "cfg");
  const f = cfg.find((x) => x.name === S.fn.cfg);
  const B = f.blocks;
  const CW = 6.9, LH = 16;
  const bw = Math.max(170, ...B.map((b) => Math.max(...b.instrs.map((s) => s.length), 10) * CW + 24));
  let y = 16;
  const pos = B.map((b) => { const hgt = 28 + b.instrs.length * LH + 6; const o = { y, h: hgt }; y += hgt + 34; return o; });
  const left = 70, total = y;
  let lanesR = 0, lanesL = 0, edges = "";
  B.forEach((b, i) => {
    b.succ.forEach((j) => {
      const a = pos[i], c = pos[j];
      if (j === i + 1) {
        edges += `<path class="e-fall" d="M${left + bw / 2},${a.y + a.h} L${left + bw / 2},${c.y - 2}" marker-end="url(#arF)"/>`;
      } else if (j > i) {
        const lx = left + bw + 16 + 14 * lanesR++;
        edges += `<path class="e-jump" fill="none" d="M${left + bw},${a.y + a.h - 10} C${lx},${a.y + a.h - 10} ${lx},${a.y + a.h - 10} ${lx},${a.y + a.h + 6} L${lx},${c.y + 4} C${lx},${c.y + 14} ${lx},${c.y + 14} ${left + bw + 2},${c.y + 14}" marker-end="url(#arJ)"/>`;
      } else {
        const lx = left - 16 - 14 * lanesL++;
        edges += `<path class="e-back" fill="none" d="M${left},${a.y + a.h - 10} C${lx},${a.y + a.h - 10} ${lx},${a.y + a.h - 10} ${lx},${a.y + a.h - 24} L${lx},${c.y + 26} C${lx},${c.y + 14} ${lx},${c.y + 14} ${left - 2},${c.y + 14}" marker-end="url(#arB)"/>`;
      }
    });
  });
  const W = left + bw + 40 + 14 * lanesR;
  let nodes = "";
  B.forEach((b, i) => {
    const o = pos[i];
    nodes += `<g class="bb-node ${i === S.cfgSel ? "sel" : ""}" data-b="${i}"><rect class="b" x="${left}" y="${o.y}" width="${bw}" height="${o.h}" rx="8"/>
      <text class="hd" x="${left + 10}" y="${o.y + 18}">B${b.id}${b.label ? "  " + esc(b.label) : i === 0 ? "  entry" : ""}</text>
      ${b.instrs.map((s, k) => `<text class="ins" x="${left + 12}" y="${o.y + 36 + k * LH}">${esc(s)}</text>`).join("")}</g>`;
  });
  const mk = (id, c) => `<marker id="${id}" viewBox="0 0 10 10" refX="9" refY="5" markerWidth="7" markerHeight="7" orient="auto-start-reverse"><path d="M0,0 L10,5 L0,10 z" fill="${c}"/></marker>`;
  const svg = `<svg width="${W}" height="${total}" viewBox="0 0 ${W} ${total}" style="stroke-width:1.6"><defs>${mk("arF", cssv("--line-2"))}${mk("arJ", cssv("--p-cfg"))}${mk("arB", cssv("--p-opt"))}</defs>${edges}${nodes}</svg>`;
  const sb = B[S.cfgSel] || B[0];
  const set = (a) => (a.length ? a.map(esc).join(", ") : "∅");
  h = `<div class="stats">${stat(B.length, "basic blocks")}${stat(f.edges, "edges")}${stat(B.filter((b) => b.back.length).length, "loop back edges")}${stat(f.iterations, "liveness iterations")}</div>` + h;
  h += `<div class="cfg-wrap"><div class="cfg-svg">${svg}</div><div class="cfg-side box"><div class="bh">Block B${sb.id}</div><div class="bb">
      <div class="k">Predecessors</div><div class="kv">${sb.pred.length ? sb.pred.map((x) => "B" + x).join(", ") : "none (entry)"}</div>
      <div class="k">Successors</div><div class="kv">${sb.succ.length ? sb.succ.map((x) => "B" + x).join(", ") : "none (exit)"}</div>
      <div class="k">use: read before written</div><div class="kv">${set(sb.use)}</div>
      <div class="k">def: written here</div><div class="kv">${set(sb.def)}</div>
      <div class="k">live in = use ∪ (out − def)</div><div class="kv" style="color:var(--p-cfg)">${set(sb.in)}</div>
      <div class="k">live out = ∪ in[successors]</div><div class="kv" style="color:var(--p-cfg)">${set(sb.out)}</div>
      <div class="legend" style="margin-top:12px;flex-direction:column"><span style="--c:var(--line-2)">falls through</span><span style="--c:var(--p-cfg)">jump</span><span style="--c:var(--p-opt)">back edge (loop)</span></div></div></div></div>`;
  body.innerHTML = h;
  bindSeg(body, "fn-cfg", (v) => { S.fn.cfg = v; S.cfgSel = 0; renderPhase(); });
  body.querySelectorAll(".bb-node").forEach((el) => el.addEventListener("click", () => { S.cfgSel = +el.dataset.b; renderPhase(); }));
}

/* ---------- 7. optimiser ---------- */
function lcsDiff(a, b) {
  const n = a.length, m = b.length;
  const dp = Array.from({ length: n + 1 }, () => new Array(m + 1).fill(0));
  for (let i = n - 1; i >= 0; i--) for (let j = m - 1; j >= 0; j--) dp[i][j] = a[i] === b[j] ? dp[i + 1][j + 1] + 1 : Math.max(dp[i + 1][j], dp[i][j + 1]);
  const out = [];
  let i = 0, j = 0;
  while (i < n && j < m) {
    if (a[i] === b[j]) { out.push({ t: "=", s: a[i] }); i++; j++; }
    else if (dp[i + 1][j] >= dp[i][j + 1]) out.push({ t: "-", s: a[i++] });
    else out.push({ t: "+", s: b[j++] });
  }
  while (i < n) out.push({ t: "-", s: a[i++] });
  while (j < m) out.push({ t: "+", s: b[j++] });
  return out;
}
const PASS_NAMES = { "constant-folding": "Constant folding", propagation: "Constant and copy propagation", algebraic: "Algebraic simplification", "branch-simplification": "Branch simplification", "dead-code-elimination": "Dead-code elimination" };
function viewOpt(p, body, r) {
  head(p, `<label class="toggle" data-tip="Turn the optimiser off to see the unoptimised code all the way to RISC-V"><input type="checkbox" id="optChk" ${S.optimise ? "checked" : ""}><span>Optimiser on</span></label>`);
  $("#optChk").onchange = (e) => { S.optimise = e.target.checked; compile(); };
  const k = r.kpi, o = r.opt;
  if (!o) { body.innerHTML = `<div class="empty"><strong>Optimiser switched off</strong></div>`; return; }
  const passes = o.passes;
  let h = `<div class="stats">${stat(`${k.irBefore} → ${k.irAfter}`, "TAC instructions")}${stat(`${(k.irReduction || 0).toFixed(1)}%`, "smaller")}${stat(passes.length, "passes that changed code")}${stat(o.rounds, "rounds to a fixed point")}${stat(`${k.vmStepsUnoptimised} → ${k.vmSteps}`, "TAC instructions executed")}</div>`;
  const vmRed = k.vmStepsUnoptimised ? (100 * (k.vmStepsUnoptimised - k.vmSteps)) / k.vmStepsUnoptimised : 0;
  h += `<div class="compare"><span class="note" style="width:150px">Code size after</span><div class="meter"><i style="width:${(100 * k.irAfter) / Math.max(1, k.irBefore)}%"></i></div><span class="mono note">${k.irAfter}/${k.irBefore}</span></div>`;
  h += `<div class="compare" style="margin-top:-8px"><span class="note" style="width:150px">Run time after</span><div class="meter"><i style="width:${100 - vmRed}%"></i></div><span class="mono note">${(100 - vmRed).toFixed(0)}%</span></div>`;
  if (!passes.length) { body.innerHTML = h + `<div class="empty"><strong>Nothing to improve</strong>The generated code was already as small as these passes can make it.</div>`; return; }
  S.passIdx = Math.min(S.passIdx, passes.length - 1);
  const cur = passes[S.passIdx];
  h += `<div class="opt-wrap"><div class="passes">`;
  passes.forEach((x, i) => {
    h += `<button class="pass ${i === S.passIdx ? "on" : ""}" data-i="${i}"><span class="pn">${PASS_NAMES[x.pass] || x.pass}</span><span class="pc">${plural(x.changes, "change")}</span><span class="pw">round ${x.round}, in ${esc(x.function)}()</span></button>`;
  });
  const diff = lcsDiff(cur.before, cur.after);
  h += `</div><div><div class="box" style="margin-bottom:10px"><div class="bb"><b>${PASS_NAMES[cur.pass] || cur.pass}</b><div class="note">${esc(cur.what)}</div></div></div>
    <div class="listing">${diff.map((d, i) => `<div class="ln ${d.t === "-" ? "del" : d.t === "+" ? "add" : ""}"><span class="no">${d.t === "=" ? "" : d.t === "-" ? "−" : "+"}</span><span class="tx">${/:$/.test(d.s) ? esc(d.s) : "    " + tacHtml(d.s)}</span><span></span></div>`).join("")}</div></div></div>`;
  body.innerHTML = h;
  body.querySelectorAll(".pass").forEach((b) => b.addEventListener("click", () => { S.passIdx = +b.dataset.i; renderPhase(); }));
}

/* ---------- 8. RISC-V code generation ---------- */
const REG_COLORS = ["--p-gen", "--p-cfg", "--p-ir", "--p-sem", "--p-lex", "--p-opt", "--p-ast", "--p-run", "--p-parse"];
const RV_MN = /^(\s*)([a-z][a-z0-9.]*)(?=\s|$)/;
const RV_REG = /\b(zero|ra|sp|gp|tp|fp|s0|s1|s2|s3|s4|s5|s6|s7|s8|s9|s10|s11|t[0-6]|a[0-7]|ft(?:[0-9]|1[01])|fs(?:[0-9]|1[01])|fa[0-7]|x[0-9]{1,2})\b/g;
function asmHtml(l) {
  const t = l.trimStart();
  if (!t) return " ";
  if (t.startsWith("#")) return `<span style="color:var(--faint)">${esc(l)}</span>`;
  if (/:$/.test(t)) return `<span style="color:var(--p-ir);font-weight:700">${esc(l)}</span>`;
  if (t.startsWith(".")) return `<span style="color:var(--p-sem)">${esc(l)}</span>`;
  return esc(l).replace(RV_MN, '$1<span class="mn">$2</span>').replace(RV_REG, '<span class="reg">$1</span>').replace(/([\s,(])(-?\d+)(?=[\s,(]|$)/g, '$1<span class="num">$2</span>');
}
const FORMAT_FIELDS = {
  R: [["funct7", 31, 25], ["rs2", 24, 20], ["rs1", 19, 15], ["funct3", 14, 12], ["rd", 11, 7], ["opcode", 6, 0]],
  I: [["imm[11:0]", 31, 20], ["rs1", 19, 15], ["funct3", 14, 12], ["rd", 11, 7], ["opcode", 6, 0]],
  S: [["imm[11:5]", 31, 25], ["rs2", 24, 20], ["rs1", 19, 15], ["funct3", 14, 12], ["imm[4:0]", 11, 7], ["opcode", 6, 0]],
  B: [["imm[12|10:5]", 31, 25], ["rs2", 24, 20], ["rs1", 19, 15], ["funct3", 14, 12], ["imm[4:1|11]", 11, 7], ["opcode", 6, 0]],
  U: [["imm[31:12]", 31, 12], ["rd", 11, 7], ["opcode", 6, 0]],
  J: [["imm[20|10:1|11|19:12]", 31, 12], ["rd", 11, 7], ["opcode", 6, 0]],
};
function bitFields(hex, fmt) {
  const w = parseInt(hex, 16) >>> 0;
  const bits = w.toString(2).padStart(32, "0");
  const fields = FORMAT_FIELDS[fmt] || FORMAT_FIELDS.R;
  return `<div class="bitf">${fields.map(([n, hi, lo]) => {
    const b = bits.slice(31 - hi, 32 - lo);
    return `<div class="bf" style="flex:${hi - lo + 1}"><code>${b}</code><span>${n}</span><small>${hi === lo ? hi : hi + "–" + lo}</small></div>`;
  }).join("")}</div>`;
}
function viewGen(p, body, r) {
  head(p, `<div class="k-ctl"><label for="kIn">Registers K</label><input type="range" id="kIn" min="2" max="11" value="${Math.min(S.K, 11)}"><b class="mono" id="kOut">${S.K}</b></div>` +
    seg("alloc", [["gc", "Graph colouring"], ["ls", "Linear scan"]], S.alloc) +
    seg("genv", [["fn", "Assembly"], ["graph", "Interference graph"], ["all", `${esc(baseName(r.fileName))}.s file`]], S.genView));
  bindSeg($("#phaseHead"), "genv", (v) => { S.genView = v; renderPhase(); });
  bindSeg($("#phaseHead"), "alloc", (v) => { S.alloc = v; saveSettings(); compile(); });
  $("#kIn").oninput = (e) => { $("#kOut").textContent = e.target.value; };
  $("#kIn").onchange = (e) => { S.K = +e.target.value; compile(); };
  const A = r.asm;
  if (S.genView === "mc") S.genView = "fn";
  const asmCount = A.functions.reduce((a, f) => a + f.instructions, 0);
  let h = `<div class="stats">${stat(asmCount, "assembly instructions")}${stat(A.functions.length, A.functions.length === 1 ? "function" : "functions")}${stat(A.K, "registers per class")}${stat(A.spills, "values spilled")}${stat(A.functions.reduce((a, f) => a + f.spillLoads + f.spillStores, 0), "spill loads and stores")}${stat(fmtMs(r.timing.codegen), "codegen time")}</div>`;
  if (A.error) h += `<div class="fatal" style="margin-bottom:12px">${esc(A.error)}</div>`;
  if (!A.functions.length && S.genView !== "all") S.genView = "all";
  if (S.genView === "graph") {
    h += fnTabs(A.functions.map((f) => f.name), "gen");
    const f = A.functions.find((x) => x.name === S.fn.gen);
    h += interferenceHtml(f, A.K);
    body.innerHTML = h;
    bindSeg(body, "fn-gen", (v) => { S.fn.gen = v; renderPhase(); });
    bindInterference(body);
    return;
  }
  if (S.genView === "all") {
    h += `<p class="note" style="margin-top:0">This is the complete output of the compiler for <code>${esc(r.fileName)}</code>: a text file with directives (<code>.text</code>, <code>.data</code>, <code>.globl</code>) and symbolic instructions. The CPU cannot run it yet: <b>stage 2</b> assembles it into machine code, links it with the other object files and the C library, and loads it into memory.</p>`;
    h += `<div class="listing" style="padding:8px 14px">${A.text.split("\n").map((l) => `<div style="white-space:pre">${asmHtml(l)}</div>`).join("")}</div>`;
    body.innerHTML = h;
    return;
  }
  h += fnTabs(A.functions.map((f) => f.name), "gen");
  const f = A.functions.find((x) => x.name === S.fn.gen);
  const maxEnd = Math.max(1, ...f.alloc.map((a) => a.end + 1));
  h += `<div class="grid2" style="grid-template-columns:1.1fr 0.9fr"><div class="listing" style="padding:8px 14px">${f.asm.map((l) => `<div style="white-space:pre">${asmHtml(l)}</div>`).join("")}</div>
    <div><div class="box"><div class="bh">Live intervals and registers <span class="note" style="font-weight:400;margin-left:auto">${f.registersUsed} used, ${f.spills} spilled</span></div><div class="bb gantt">`;
  const sorted = [...f.alloc].sort((a, b) => a.start - b.start);
  sorted.forEach((a) => {
    const reg = /^f?s(\d+)$/.exec(a.where);
    const c = reg ? `var(${REG_COLORS[+reg[1] % REG_COLORS.length]})` : "var(--err)";
    const x0 = (100 * (a.start + 1)) / (maxEnd + 1), x1 = (100 * (a.end + 2)) / (maxEnd + 1);
    h += `<div class="row" data-tip="${esc(a.name)} (${a.cls}) is live from instruction ${a.start < 0 ? "entry" : a.start} to ${a.end}; ${a.spilled ? "spilled to the stack slot " + a.where : "kept in " + a.where}"><span class="nm">${esc(a.name)}</span><span class="track"><span class="bar ${a.spilled ? "sp" : ""}" style="left:${x0}%;width:${Math.max(1.5, x1 - x0)}%;--c:${c}"></span></span><span class="wh">${esc(a.where)}</span></div>`;
  });
  h += `</div></div>
    <div class="box" style="margin-top:12px"><div class="bh">RISC-V register convention used</div><div class="bb kpi" style="border:0;margin:0;padding-top:0">
      <div><code>s1–s11</code>, <code>fs0–fs11</code></div><div>program values (callee-saved)</div>
      <div><code>a0–a7</code>, <code>fa0–fa7</code></div><div>arguments, return value</div>
      <div><code>t0–t2</code>, <code>ft0–ft1</code></div><div>scratch for spills and constants</div>
      <div><code>sp</code>, <code>s0</code>, <code>ra</code></div><div>stack, frame pointer, return address</div>
      <div>Saved by ${esc(f.name)}()</div><div>${f.saved.length ? f.saved.join(", ") : "none"}</div></div></div>
    <p class="note">Values are kept in callee-saved registers, so they survive calls; each function saves the ones it uses in its prologue. Lower K and striped bars appear: those values live in stack slots and cost an <code>lw</code> or <code>sw</code> each time they are used.</p></div></div>`;
  body.innerHTML = h;
  bindSeg(body, "fn-gen", (v) => { S.fn.gen = v; renderPhase(); });
}

function interferenceHtml(f, K) {
  const G = f.graph || {};
  if (!G.nodes) return `<div class="empty"><strong>Linear scan builds no interference graph</strong>Switch the allocator to graph colouring to see the graph.</div>`;
  const nodes = G.nodes, edges = G.edges || [];
  const n = nodes.length;
  if (!n) return `<div class="empty"><strong>Nothing to allocate</strong>This function has no values that need a register.</div>`;
  const size = Math.max(380, Math.min(640, 160 + n * 26));
  const cx = size / 2, cy = size / 2, R = size / 2 - 46;
  const pos = {};
  nodes.forEach((v, i) => { const a = -Math.PI / 2 + (2 * Math.PI * i) / n; pos[v.name] = [cx + R * Math.cos(a), cy + R * Math.sin(a)]; });
  const regName = (v) => (v.spilled ? "spilled" : (v.cls === "float" ? "fs" + v.colour : "s" + (v.colour + 1)));
  let svg = `<svg viewBox="0 0 ${size} ${size}" width="${size}" height="${size}" class="ig">`;
  edges.forEach(([a, b]) => { const p1 = pos[a], p2 = pos[b]; if (p1 && p2) svg += `<line class="ige" data-a="${esc(a)}" data-b="${esc(b)}" x1="${p1[0]}" y1="${p1[1]}" x2="${p2[0]}" y2="${p2[1]}"/>`; });
  nodes.forEach((v) => {
    const [x, y] = pos[v.name];
    const col = v.spilled ? "var(--ink)" : `var(${REG_COLORS[v.colour % REG_COLORS.length]})`;
    svg += `<g class="ign ${v.spilled ? "sp" : ""}" data-n="${esc(v.name)}" transform="translate(${x},${y})"><circle r="19" style="fill:${col}"/><text y="4" class="ign-n">${esc(v.name.length > 6 ? v.name.slice(0, 5) + "…" : v.name)}</text><text y="33" class="ign-r">${esc(regName(v))}</text></g>`;
  });
  svg += `</svg>`;
  const order = G.order || [];
  const potential = nodes.filter((v) => v.potentialSpill).map((v) => v.name);
  const spilled = nodes.filter((v) => v.spilled).map((v) => v.name);
  let h = `<div class="ig-wrap"><div class="box ig-box">${svg}</div><div>
    <div class="box"><div class="bh">Chaitin-Briggs graph colouring, K = ${K}</div><div class="bb ig-steps">
      <p><b>1. Build.</b> ${n} values, ${edges.length} interference edges. Two values are joined when one is defined while the other is still live, so they can never share a register.</p>
      <p><b>2. Simplify.</b> Repeatedly remove a value with fewer than K neighbours and push it on a stack: it can always be coloured later.</p>
      <div class="chips">${order.map((x, i) => `<span class="chip ${potential.includes(x) ? "warn" : ""}" data-n="${esc(x)}">${i + 1}. ${esc(x)}</span>`).join("")}</div>
      <p><b>3. Spill.</b> ${potential.length ? `Stuck with every value at K or more neighbours, so the cheapest one (spill cost ÷ degree) was pushed optimistically: <code>${potential.map(esc).join(", ")}</code>.` : "Never needed: simplify always found a value with fewer than K neighbours."}</p>
      <p><b>4. Select.</b> Pop in reverse order and give each value the lowest register its neighbours do not use. ${spilled.length ? `No register was free for <code>${spilled.map(esc).join(", ")}</code>, so ${spilled.length === 1 ? "it lives" : "they live"} in a stack slot.` : "Every value got a register."} ${f.movesEliminated ? `${plural(f.movesEliminated, "copy")} disappeared because both sides got the same register.` : ""}</p>
    </div></div>
    <div class="box" style="margin-top:12px"><div class="bh">Values</div><div class="scroll" style="max-height:260px"><table class="t"><thead><tr><th>Value</th><th>Class</th><th>Neighbours</th><th>Spill cost</th><th>Result</th></tr></thead><tbody>
      ${nodes.map((v) => `<tr data-n="${esc(v.name)}"><td><code>${esc(v.name)}</code></td><td>${v.cls}</td><td class="m">${v.degree}</td><td class="m">${Math.round(v.cost)}</td><td class="m" style="color:${v.spilled ? "var(--err)" : "inherit"}">${esc(regName(v))}</td></tr>`).join("")}
    </tbody></table></div></div>
    <p class="note">Spill cost counts every use and definition, multiplied by 10 for each loop around it, so loop counters keep their registers. Hover a value to see its neighbours.</p></div></div>`;
  return h;
}
function bindInterference(body) {
  const hi = (name) => {
    body.querySelectorAll(".ige").forEach((e) => e.classList.toggle("on", !!name && (e.dataset.a === name || e.dataset.b === name)));
    body.querySelectorAll(".ign").forEach((g) => g.classList.toggle("dim", !!name && g.dataset.n !== name && ![...body.querySelectorAll(".ige.on")].some((e) => e.dataset.a === g.dataset.n || e.dataset.b === g.dataset.n)));
  };
  body.querySelectorAll("[data-n]").forEach((el) => { el.addEventListener("mouseenter", () => hi(el.dataset.n)); el.addEventListener("mouseleave", () => hi(null)); });
}

/* ====================== stage 2: assembler, linker, loader ====================== */
const h8 = (v) => ((v >>> 0).toString(16)).padStart(8, "0");
const hx = (v, w = 4) => "0x" + ((v >>> 0).toString(16)).padStart(w, "0");
const REL_FMT = { R_RISCV_JAL: "J", R_RISCV_BRANCH: "B", R_RISCV_PCREL_HI20: "U", R_RISCV_PCREL_LO12_I: "I" };
const REL_MEANING = {
  R_RISCV_JAL: "jal / call: the 20-bit PC-relative offset to the symbol, S + A − P, goes into the J-type immediate",
  R_RISCV_BRANCH: "branch: the 12-bit PC-relative offset S + A − P goes into the B-type immediate",
  R_RISCV_PCREL_HI20: "auipc: the upper 20 bits of the distance S + A − P (rounded so that the low part fits in 12 signed bits)",
  R_RISCV_PCREL_LO12_I: "addi / lw after an auipc: the low 12 bits of the same distance; the symbol is the label of that auipc",
  R_RISCV_32: ".word: the absolute 32-bit address S + A",
};
const OPC_NAME = { 0x33: "OP", 0x13: "OP-IMM", 0x03: "LOAD", 0x23: "STORE", 0x63: "BRANCH", 0x6f: "JAL", 0x67: "JALR", 0x37: "LUI", 0x17: "AUIPC", 0x73: "SYSTEM", 0x53: "OP-FP", 0x07: "LOAD-FP", 0x27: "STORE-FP" };
// the bit fields of a word; marks the immediate as a hole (assembler) or the bits that changed (linker)
function bitFieldsX(hex, fmt, opt = {}) {
  const w = parseInt(hex, 16) >>> 0;
  const bits = w.toString(2).padStart(32, "0");
  const old = opt.before != null ? (parseInt(opt.before, 16) >>> 0).toString(2).padStart(32, "0") : null;
  const fields = FORMAT_FIELDS[fmt] || FORMAT_FIELDS.R;
  return `<div class="bitf">${fields.map(([n, hi, lo]) => {
    const b = bits.slice(31 - hi, 32 - lo);
    const isImm = /^imm/.test(n);
    let code = b, cls = "";
    if (old) {
      const o = old.slice(31 - hi, 32 - lo);
      if (o !== b) { cls = "chg"; code = [...b].map((c, i) => (c !== o[i] ? `<i>${c}</i>` : c)).join(""); }
    } else if (opt.hole && isImm) cls = "hole";
    return `<div class="bf ${cls}" style="flex:${hi - lo + 1}" ${cls === "hole" ? 'data-tip="A hole: these bits stay 0 until the linker knows the address"' : ""}><code>${code}</code><span>${n}</span><small>${hi === lo ? hi : hi + "–" + lo}</small></div>`;
  }).join("")}</div>`;
}
function signExt(v, bits) { return (v << (32 - bits)) >> (32 - bits); }
function decodeWord(hex, fmt) {
  const w = parseInt(hex, 16) >>> 0;
  const f = { opcode: w & 0x7f, rd: (w >>> 7) & 31, funct3: (w >>> 12) & 7, rs1: (w >>> 15) & 31, rs2: (w >>> 20) & 31, funct7: w >>> 25 };
  let imm = null;
  if (fmt === "I") imm = signExt(w >>> 20, 12);
  else if (fmt === "S") imm = signExt(((w >>> 25) << 5) | ((w >>> 7) & 31), 12);
  else if (fmt === "B") imm = signExt((((w >>> 31) & 1) << 12) | (((w >>> 7) & 1) << 11) | (((w >>> 25) & 63) << 5) | (((w >>> 8) & 15) << 1), 13);
  else if (fmt === "U") imm = w >>> 12;
  else if (fmt === "J") imm = signExt((((w >>> 31) & 1) << 20) | (((w >>> 12) & 255) << 12) | (((w >>> 20) & 1) << 11) | (((w >>> 21) & 1023) << 1), 21);
  const keep = { R: ["opcode", "rd", "funct3", "rs1", "rs2", "funct7"], I: ["opcode", "rd", "funct3", "rs1"], S: ["opcode", "funct3", "rs1", "rs2"], B: ["opcode", "funct3", "rs1", "rs2"], U: ["opcode", "rd"], J: ["opcode", "rd"] }[fmt] || [];
  const out = keep.map((k) => [k, k === "opcode" ? `${hx(f.opcode, 2)} ${OPC_NAME[f.opcode] || ""}` : k.startsWith("r") ? `x${f[k]}` : String(f[k])]);
  if (imm != null) out.push(["imm", fmt === "U" ? hx(imm, 5) : String(imm)]);
  return out;
}
const OBJ_HUES = ["--p-gen", "--p-cfg", "--p-ir", "--p-lex", "--p-opt", "--p-parse"];
const LIB_HUES = ["--p-link", "--p-sem", "--p-ast", "--p-run"];
function objColor(name, r) {
  if (/^crt0/.test(name)) return "var(--p-load)";
  const L = r.link || {};
  const ins = (L.inputs || []).map((x) => x.name);
  const lib = ins.filter((x) => x.startsWith("libc"));
  if (name.startsWith("libc")) { const i = lib.indexOf(name); return `var(${LIB_HUES[(i < 0 ? 0 : i) % LIB_HUES.length]})`; }
  const user = ins.length ? ins.filter((x) => !x.startsWith("libc") && !/^crt0/.test(x)) : (r.objects || []).map((o) => o.name);
  const i = user.indexOf(name);
  return `var(${OBJ_HUES[(i < 0 ? 0 : i) % OBJ_HUES.length]})`;
}
function stepsStrip(steps, onKeys, hue) {
  return `<div class="steps-strip" style="--h:var(${hue})">${steps.map((s, i) => `<div class="ss ${onKeys.includes(s.step) ? "on" : ""}" data-step="${esc(s.step)}"><b><span class="n">${i + 1}</span>${esc(s.step)}</b><span data-tip="${esc(s.msg)}">${esc(s.msg)}</span></div>`).join("")}</div>`;
}
// colour regions of an ELF file (offset ranges) for the file-layout bar and the hex dump
function elfRegions(E) {
  const R = [{ name: "ELF header", off: 0, size: 52, c: "--faint" }];
  if (E.phnum) R.push({ name: "program headers", off: E.phoff, size: 32 * E.phnum, c: "--p-load" });
  const SC = { ".text": "--p-asm", ".rodata": "--p-ir", ".data": "--p-cfg", ".rela.text": "--p-link", ".symtab": "--p-sem", ".strtab": "--p-parse", ".shstrtab": "--p-ast" };
  for (const s of E.sections || []) if (s.i && s.size && s.type !== "NOBITS") R.push({ name: s.name, off: s.off, size: s.size, c: SC[s.name] || "--p-opt" });
  R.push({ name: "section headers", off: E.shoff, size: 40 * E.shnum, c: "--p-lex" });
  R.sort((a, b) => a.off - b.off);
  return R;
}
function fileBar(E, total) {
  const R = elfRegions(E);
  let html = "", pos = 0;
  for (const g of R) {
    if (g.off > pos) html += `<div style="flex:${g.off - pos};background:transparent" data-tip="padding ${g.off - pos} B (alignment)"></div>`;
    html += `<div style="flex:${Math.max(g.size, total / 120)};background:var(${g.c})" data-tip="${esc(g.name)}: offset ${hx(g.off)}, ${g.size} bytes">${g.size > total / 9 ? esc(g.name) : ""}</div>`;
    pos = Math.max(pos, g.off + g.size);
  }
  return `<div class="fbar">${html}</div><div class="fleg">${R.map((g) => `<span><i style="background:var(${g.c})"></i>${esc(g.name)} ${g.size} B</span>`).join("")}</div>`;
}
function hexDump(hex, regions, maxRows = 160) {
  const n = hex.length / 2;
  const regAt = (o) => regions.find((g) => o >= g.off && o < g.off + g.size);
  let h = `<div class="hexd">`;
  const rows = Math.min(Math.ceil(n / 16), maxRows);
  for (let r = 0; r < rows; r++) {
    let hb = "", ch = "";
    for (let i = 0; i < 16; i++) {
      const o = r * 16 + i;
      if (o >= n) { hb += "   "; continue; }
      const b = hex.substr(2 * o, 2), v = parseInt(b, 16);
      const g = regAt(o);
      hb += `<span style="${g ? `background:color-mix(in srgb, var(${g.c}) 26%, transparent)` : ""}">${b}</span>` + (i === 7 ? "  " : " ");
      ch += v >= 32 && v < 127 ? esc(String.fromCharCode(v)) : ".";
    }
    h += `<div class="hr"><span class="ha">${hx(r * 16)}</span><span class="hb">${hb}</span><span class="hc">${ch}</span></div>`;
  }
  if (Math.ceil(n / 16) > rows) h += `<div class="note">… ${n - rows * 16} more bytes</div>`;
  return h + `</div>`;
}

/* ---------- 9. assembler ---------- */
function viewAsm(p, body, r) {
  const objs = r.objects || [], rt = r.runtime || [];
  const all = [...objs, ...rt];
  let o = all.find((x) => x.name === S.asmObj) || curObject(r) || all[0];
  const rtLabel = (x) => (x.name === "crt0.o" ? "crt0.o  (start-up code, crt0.s)" : `libc.a(${x.name})  (${x.source})`);
  const opts = objs.map((x) => `<option value="${esc(x.name)}" ${x === o ? "selected" : ""}>${esc(x.name)}  ←  ${esc(x.source)}</option>`).join("") +
    (rt.length ? `<optgroup label="Run-time library, assembled the same way">${rt.map((x) => `<option value="${esc(x.name)}" ${x === o ? "selected" : ""}>${esc(rtLabel(x))}</option>`).join("")}</optgroup>` : "");
  head(p, (all.length ? `<select id="objSel" data-tip="Object file to inspect">${opts}</select>` : "") +
    seg("asmv", [["pass", "Two passes"], ["mc", "Machine code"], ["sym", "Symbols & relocations"], ["elf", "ELF file"]], S.asmView));
  bindSeg($("#phaseHead"), "asmv", (v) => { S.asmView = v; renderPhase(); });
  if ($("#objSel")) $("#objSel").onchange = (e) => { S.asmObj = e.target.value; S.mcSel = 0; renderPhase(); renderRail(false); };
  let h = "";
  const errs = (r.allDiagnostics || []).filter((d) => d.phase === "assembler");
  if (errs.length) h += `<div class="fatal" style="margin-bottom:12px">${errs.map((d) => esc((d.file ? d.file + ": " : "") + d.msg)).join("<br>")}</div>`;
  if (!o) { body.innerHTML = h || `<div class="empty"><strong>No object file</strong></div>`; return; }
  const st = o.stats || {}, sz = o.sizes || {};
  const isUser = objs.includes(o);
  h += `<div class="stats">${stat(sz[".text"] + " B", ".text (code)")}${stat(sz[".rodata"] + " B", ".rodata (strings, constants)")}${stat(sz[".data"] + " B", ".data (globals)")}${stat(st.instructions, "machine words")}${stat(st.relocations, "relocations")}${stat(st.undefined, "undefined symbols")}${stat(o.elfBytes + " B", esc(o.name) + " file")}</div>`;
  if (!isUser) h += `<p class="note" style="margin-top:-6px">${o.name === "crt0.o" ? "<b>crt0.o</b> is the C run-time start-up code: every program begins at its <code>_start</code>, which sets up <code>gp</code>, calls <code>main</code> and passes main's return value to the exit system call." : `<b>${esc(o.name)}</b> is one member of the archive <b>libc.a</b>, the C library. It is assembled once, like your files; the linker copies it into the program only if something calls it.`}</p>`;
  const sym = o.symbols || [], rel = o.relocs || [];
  const relAt = {};
  rel.filter((x) => x.sec === ".text").forEach((x) => (relAt[x.off] = x));
  if (S.asmView === "pass") {
    h += `<div class="grid2" style="grid-template-columns:minmax(0,1.3fr) minmax(0,.7fr);align-items:start"><div class="box"><div class="bh">Pass 1: lay out the sections <span class="note" style="font-weight:400;margin-left:auto">a location counter (LC) per section</span></div><div class="scroll" style="max-height:520px"><table class="t"><thead><tr><th>Line</th><th>Section</th><th>LC</th><th>Size</th><th>Assembly</th></tr></thead><tbody>`;
    for (const x of o.pass1 || []) {
      if (x.label) h += `<tr><td class="m note">${x.l}</td><td class="m">${esc(x.sec)}</td><td class="m">${hx(x.lc)}</td><td></td><td class="m" style="color:var(--p-ir);font-weight:700">${esc(x.label)}: <span class="note" style="font-weight:400">→ symbol table, value ${hx(x.lc)}</span></td></tr>`;
      else h += `<tr><td class="m note">${x.l}</td><td class="m">${esc(x.sec)}</td><td class="m">${hx(x.lc)}</td><td class="m">${x.size ? x.size + " B" : ""}</td><td class="m">${asmHtml(x.src)}${x.size === 8 && /^(la|li|call|tail)\b/.test(x.src.trim()) ? ' <span class="note">(2 words)</span>' : ""}</td></tr>`;
    }
    h += `</tbody></table></div></div><div><div class="box"><div class="bh">Symbol table after pass 1</div><div class="scroll" style="max-height:300px"><table class="t"><thead><tr><th>Label</th><th>Section</th><th>Value</th><th>Line</th></tr></thead><tbody>${(o.pass1Symbols || []).map((x) => `<tr><td><code>${esc(x.name)}</code></td><td class="m">${esc(x.sec)}</td><td class="m">${hx(x.value)}</td><td class="m note">${x.line}</td></tr>`).join("")}</tbody></table></div></div>`;
    const ext = [...new Set(rel.filter((x) => x.external).map((x) => x.sym))];
    h += `<div class="box" style="margin-top:12px"><div class="bh">Pass 2: encode</div><div class="bb ig-steps">
      <p>Each line is read again, now that every label of this file has a value. ${plural(st.pseudo || 0, "pseudo-instruction")} (<code>li</code>, <code>la</code>, <code>mv</code>, <code>call</code>, <code>ret</code>, …) are expanded into real RV72 instructions, and each instruction is encoded into one 32-bit word.</p>
      <p><b>${st.resolvedLocally || 0}</b> branch and jump targets are in this file's own <code>.text</code>, so the PC-relative offset is known now and filled in.</p>
      <p><b>${st.relocations || 0}</b> places cannot be finished: the address of data in another section, or of a function in another file, is only known after linking. The assembler leaves the bits 0 and writes a <b>relocation entry</b> for the linker.</p>
      ${ext.length ? `<p>Undefined here, the linker must find: ${ext.map((x) => `<span class="rel-chip">${esc(x)}</span>`).join(" ")}</p>` : ""}
    </div></div></div></div>`;
    body.innerHTML = h;
    return;
  }
  if (S.asmView === "mc") {
    const text = o.text || [];
    S.mcSel = Math.min(S.mcSel || 0, Math.max(0, text.length - 1));
    const sel = text[S.mcSel];
    const labs = {};
    sym.filter((x) => x.sec === ".text" && !/^\.Lpcrel/.test(x.name) && x.type !== "FILE").forEach((x) => (labs[x.value] = (labs[x.value] ? labs[x.value] + ", " : "") + x.name));
    if (sel) {
      const rl = relAt[sel.off];
      h += `<div class="box" style="margin-bottom:12px"><div class="bh"><code>${esc(sel.t)}</code><span class="note" style="font-weight:400;margin-left:auto">${sel.f}-type · 0x${sel.h} · .text+${hx(sel.off)} · line ${sel.l}</span></div><div class="bb">${bitFieldsX(sel.h, sel.f, { hole: !!rl })}
        ${rl ? `<p class="note" style="margin:8px 0 0"><span class="rel-chip">${esc(rl.type)}</span> against <code>${esc(rl.sym)}</code>: ${rl.external ? `<code>${esc(rl.sym)}</code> is not defined in this file, so the assembler cannot know where it is.` : `the final address of <code>${esc(rl.sym)}</code> depends on where the linker places the sections.`} The immediate bits stay 0; the linker will patch them (${REL_MEANING[rl.type] || ""}).</p>` : `<p class="note" style="margin:8px 0 0">Complete: this word needs no change by the linker.</p>`}</div></div>`;
    }
    h += `<div class="box scroll" style="max-height:470px"><table class="t mc"><thead><tr><th>Offset</th><th>Machine code</th><th>Fmt</th><th>Instruction</th><th>Assembly source</th><th>Relocation</th></tr></thead><tbody>`;
    text.forEach((x, i) => {
      if (labs[x.off] != null) h += `<tr class="labrow"><td colspan="6">${esc(labs[x.off])}:</td></tr>`;
      const rl = relAt[x.off];
      h += `<tr class="${i === S.mcSel ? "on" : ""} ${rl ? "hole" : ""}" data-i="${i}"><td class="m">${hx(x.off)}</td><td class="m hx">${x.h}</td><td class="m">${x.f}</td><td class="m">${asmHtml(x.t)}</td><td class="m note">${esc(x.src || "")}</td><td>${rl ? `<span class="rel-chip">${esc(rl.type.replace("R_RISCV_", ""))} ${esc(rl.sym)}</span>` : ""}</td></tr>`;
    });
    h += `</tbody></table></div>`;
    const dat = [...(o.rodata || []).map((x) => ({ ...x, sec: ".rodata" })), ...(o.data || []).map((x) => ({ ...x, sec: ".data" }))];
    if (dat.length) h += `<div class="box" style="margin-top:12px"><div class="bh">.rodata and .data</div><div class="scroll" style="max-height:220px"><table class="t"><thead><tr><th>Section</th><th>Offset</th><th>Label</th><th>Directive</th><th>Value</th><th>Bytes</th></tr></thead><tbody>${dat.map((x) => `<tr><td class="m">${x.sec}</td><td class="m">${hx(x.off)}</td><td><code>${esc(x.label || "")}</code></td><td class="m">.${esc(x.kind)}</td><td class="m">${esc(String(x.v).slice(0, 60))}</td><td class="m">${x.h || (x.size != null ? x.size + " B" : "4 B")}</td></tr>`).join("")}</tbody></table></div></div>`;
    h += `<p class="note">Offsets start at 0 in every object file: the code does not have its final address yet. Highlighted words contain a hole that the linker patches. Click a row to see its bit fields.</p>`;
    body.innerHTML = h;
    body.querySelectorAll("tr[data-i]").forEach((tr) => tr.addEventListener("click", () => { S.mcSel = +tr.dataset.i; renderPhase(); }));
    return;
  }
  if (S.asmView === "sym") {
    h += `<div class="box"><div class="bh">Symbol table (.symtab) of ${esc(o.name)}</div><div class="scroll" style="max-height:330px"><table class="t"><thead><tr><th>Num</th><th>Value</th><th>Size</th><th>Type</th><th>Bind</th><th>Section</th><th>Name</th></tr></thead><tbody>${sym.map((x) => {
      const cls = x.sec === "UND" ? "und" : x.bind === "GLOBAL" ? "glob" : "";
      return `<tr><td class="m note">${x.i}</td><td class="m">${h8(x.value)}</td><td class="m">${x.size}</td><td class="m">${x.type}</td><td class="m">${x.bind}</td><td class="m ${x.sec === "UND" ? "und" : ""}">${x.sec}</td><td><code class="${cls}">${esc(x.name)}</code></td></tr>`;
    }).join("")}</tbody></table></div></div>
      <div class="grid2" style="margin-top:10px"><p class="note" style="margin:0"><b class="glob">GLOBAL</b> symbols (functions and globals, marked <code>.globl</code> by the code generator) are visible to the linker and to other files. <b>LOCAL</b> symbols (strings <code>.str0</code>, float constants <code>.LC0</code>, branch labels) stay inside this file.</p>
      <p class="note" style="margin:0"><b class="und">UND</b> means undefined: this file uses the name but does not define it. Each of these is a promise that the linker must keep by finding exactly one definition in another object file or in libc.a.</p></div>`;
    h += `<div class="box" style="margin-top:14px"><div class="bh">Relocation table (.rela.text): ${rel.length} entries</div><div class="scroll" style="max-height:330px"><table class="t"><thead><tr><th>Offset</th><th>Type</th><th>Symbol</th><th>Addend</th><th>Line</th><th>What the linker will do</th></tr></thead><tbody>${rel.map((x) => `<tr><td class="m">${hx(x.off)}</td><td><span class="rel-chip">${esc(x.type)}</span></td><td><code class="${x.external ? "und" : ""}">${esc(x.sym)}</code></td><td class="m">${x.addend}</td><td class="m note">${x.l}</td><td class="note">${esc(REL_MEANING[x.type] || "")}</td></tr>`).join("") || `<tr><td colspan="6" class="note">No relocations: this object file is complete as it is.</td></tr>`}</tbody></table></div></div>
      <p class="note">Why a pair for <code>la</code>? An address needs 32 bits but one instruction holds at most 20: <code>auipc</code> adds the upper 20 bits of the distance to the pc, and the following <code>addi</code> adds the lower 12. The LO12 entry points at the label of its <code>auipc</code> (<code>.Lpcrel_hi…</code>) so the linker can use the same distance.</p>`;
    body.innerHTML = h;
    return;
  }
  // ELF file
  const E = o.elf || {};
  h += `<div class="box"><div class="bh">${esc(o.name)}: ${E.bytes} bytes on disk</div><div class="bb">${fileBar(E, E.bytes)}</div></div>`;
  h += `<div class="grid2" style="margin-top:12px;align-items:start"><div class="box"><div class="bh">ELF header</div><div class="bb kv">
      <div>Magic</div><div><code>${esc(E.magic)}</code></div><div>Class</div><div>${esc(E.class)}</div><div>Data</div><div>${esc(E.data)}</div>
      <div>Type</div><div>${esc(E.type)}</div><div>Machine</div><div>${esc(E.machine)}</div><div>Flags</div><div>${esc(E.flags)}</div>
      <div>Entry point</div><div><code>${esc(E.entry)}</code> (none: not runnable yet)</div><div>Section headers</div><div>${E.shnum} at offset ${hx(E.shoff)}</div><div>Program headers</div><div>${E.phnum} (only executables have them)</div></div></div>
    <div class="box"><div class="bh">Section headers</div><div class="scroll"><table class="t"><thead><tr><th>Nr</th><th>Name</th><th>Type</th><th>Offset</th><th>Size</th><th>Flags</th></tr></thead><tbody>${(E.sections || []).map((x) => `<tr><td class="m note">${x.i}</td><td><code>${esc(x.name || "")}</code></td><td class="m">${x.type}</td><td class="m">${hx(x.off)}</td><td class="m">${x.size}</td><td class="m">${x.flags}</td></tr>`).join("")}</tbody></table></div></div></div>`;
  h += `<div class="box" style="margin-top:12px"><div class="bh">The bytes of ${esc(o.name)} <span class="note" style="font-weight:400;margin-left:auto">coloured by region, same colours as the bar above</span></div>${hexDump(o.elfHex || "", elfRegions(E))}</div>`;
  h += `<p class="note">This is a real ELF32 RISC-V relocatable file (<code>e_machine</code> 243). After <code>minic -c ${esc(o.source || "main.c")}</code> you can inspect it with standard tools, for example <code>readelf -a ${esc(o.name)}</code> or <code>llvm-objdump -d -r ${esc(o.name)}</code>.</p>`;
  body.innerHTML = h;
}

/* ---------- 10. linker ---------- */
function depGraphHtml(r) {
  const L = r.link;
  const names = (L.inputs || []).map((x) => x.name);
  const n = names.length;
  if (n < 2) return "";
  const W = Math.max(620, n * 150), colW = W / n;
  const X = (i) => colW * (i + 0.5);
  const pairs = {};
  for (const s of L.symbols || []) for (const ref of s.refs || []) {
    const a = names.indexOf(ref), b = names.indexOf(s.obj);
    if (a < 0 || b < 0 || a === b) continue;
    const k = a + ">" + b;
    (pairs[k] = pairs[k] || { a, b, syms: [] }).syms.push(s.name);
  }
  const edges = Object.values(pairs);
  const maxD = Math.max(1, ...edges.map((e) => Math.abs(e.a - e.b)));
  const H = 44 + 14 + 22 * maxD + 34, base = H - 44;
  let svg = `<svg viewBox="0 0 ${W} ${H}" width="${W}" height="${H}">`;
  edges.sort((p, q) => Math.abs(q.a - q.b) - Math.abs(p.a - p.b)).forEach((e) => {
    const d = Math.abs(e.a - e.b), up = e.a < e.b;   // forward references above, backward below would collide: offset ends instead
    const x1 = X(e.a) + (up ? 14 : -14), x2 = X(e.b) + (up ? -14 : 14), y = base - 2;
    const cy = y - 44 * d - 18;
    const col = objColor(names[e.b], r);
    // tangent at the end of the quadratic: (end - control)
    const cx = (x1 + x2) / 2, dx = x2 - cx, dy = y - cy, len = Math.hypot(dx, dy) || 1;
    const ux = dx / len, uy = dy / len;
    const ax = x2 - ux * 9, ay = y - uy * 9;
    svg += `<path class="de" d="M${x1},${y} Q${cx},${cy} ${x2},${y}" style="stroke:${col}"/>`;
    svg += `<polygon points="${x2},${y} ${ax - uy * 4.5},${ay + ux * 4.5} ${ax + uy * 4.5},${ay - ux * 4.5}" style="fill:${col}"/>`;
    const lbl = e.syms.join(", ");
    const t = lbl.length > 30 ? lbl.slice(0, 29) + "…" : lbl;
    const ly = (y + cy) / 2 - 2;
    svg += `<rect class="dl-bg" x="${cx - t.length * 3.4 - 4}" y="${ly - 11}" width="${t.length * 6.8 + 8}" height="15" rx="3"/><text class="dl" x="${cx}" y="${ly}" style="fill:${col}"><title>${esc(lbl)}</title>${esc(t)}</text>`;
  });
  names.forEach((nm, i) => {
    const col = objColor(nm, r);
    const w = Math.min(colW - 12, 140);
    svg += `<g class="dn"><rect x="${X(i) - w / 2}" y="${base}" width="${w}" height="32" rx="6" style="stroke:${col}"/><text x="${X(i)}" y="${base + 20}">${esc(nm.length > 18 ? nm.replace("libc.a(", "libc(") : nm)}</text></g>`;
  });
  return `<div class="box dep" style="margin-top:12px"><div class="bh">Who needs whom <span class="note" style="font-weight:400;margin-left:auto">an arrow goes from the file that uses a symbol to the file that defines it</span></div><div class="bb" style="overflow-x:auto">${svg}</svg></div></div>`;
}
function viewLink(p, body, r) {
  const L = r.link || {};
  head(p, seg("linkv", [["resolve", "Symbol resolution"], ["merge", "Section merging"], ["reloc", "Relocation"], ["exe", "Executable a.out"]], S.linkView));
  bindSeg($("#phaseHead"), "linkv", (v) => { S.linkView = v; renderPhase(); });
  const st = L.stats || {};
  let h = `<div class="stats">${stat((L.inputs || []).length, "input object files")}${stat(st.globals ?? 0, "global symbols")}${stat(st.relocations ?? 0, "relocations patched")}${stat((st.textBytes ?? 0) + " B", ".text")}${stat((st.rodataBytes ?? 0) + " B", ".rodata")}${stat((st.dataBytes ?? 0) + " B", ".data")}${stat(L.ok ? (L.exeBytes || 0) + " B" : "—", "a.out")}${stat(fmtMs(r.timing.link), "link time")}</div>`;
  const onKeys = { resolve: ["read", "resolve"], merge: ["merge"], reloc: ["relocate"], exe: ["write"] }[S.linkView] || [];
  if (L.steps && L.steps.length) h += stepsStrip(L.steps, onKeys, "--p-link");
  if ((L.errors || []).length) {
    h += `<div class="fatal" style="margin-bottom:14px"><b>Link failed: no executable was written.</b><br>${L.errors.map((e) => esc(e.msg)).join("<br>")}
      <p class="note" style="margin:8px 0 0;color:var(--muted)">Every file compiled and assembled without errors: these problems only show up when the files are put together. Every symbol that is used must have <b>exactly one</b> definition in the whole program: none gives <i>undefined reference</i>, two give <i>multiple definition</i>.</p></div>`;
  }
  if (S.linkView === "resolve") {
    const syms = L.symbols || [];
    h += `<div class="h3">Inputs, in link order</div><div class="obj-grid">`;
    for (const inp of L.inputs || []) {
      const defs = syms.filter((s) => s.obj === inp.name).map((s) => s.name);
      const needs = syms.filter((s) => (s.refs || []).includes(inp.name)).map((s) => s.name);
      h += `<div class="obj-card" style="--c:${objColor(inp.name, r)}"><b>${esc(inp.name)}</b><span class="note">${esc(inp.kind)}${inp.from ? " · from " + esc(inp.from) : ""}</span>
        <span class="note">defines: ${defs.length ? defs.map((x) => `<code class="glob">${esc(x)}</code>`).join(" ") : "—"}</span><span class="note">uses: ${needs.length ? needs.map((x) => `<code>${esc(x)}</code>`).join(" ") : "—"}</span>${inp.reason ? `<span class="note">${esc(inp.reason)}</span>` : ""}</div>`;
    }
    for (const m of (L.archive?.members || []).filter((x) => !x.taken)) h += `<div class="obj-card off" style="--c:var(--line-2)"><b>libc.a(${esc(m.name)})</b><span class="note">archive member, defines ${m.defines.map((x) => `<code>${esc(x)}</code>`).join(" ")}</span><span class="note">${esc(m.reason)}: not copied</span></div>`;
    h += `</div>`;
    h += depGraphHtml(r);
    h += `<div class="box" style="margin-top:12px"><div class="bh">Global symbol table of the program</div><div class="scroll" style="max-height:340px"><table class="t"><thead><tr><th>Symbol</th><th>Defined in</th><th>Section</th><th>Value in .o</th><th>Final address</th><th>Used by</th></tr></thead><tbody>${syms.map((s) => `<tr><td><code class="glob">${esc(s.name)}</code></td><td><span style="color:${objColor(s.obj, r)};font-weight:700">${esc(s.obj)}</span></td><td class="m">${esc(s.sec)}</td><td class="m">${hx(s.value)}</td><td class="m">${hx(s.addr, 8)}</td><td class="m note">${(s.refs || []).map(esc).join(", ") || "—"}</td></tr>`).join("")}</tbody></table></div></div>
      <p class="note">The linker first reads the symbol tables of crt0.o and your object files. Every <b>UND</b> entry must be matched by a <b>GLOBAL</b> definition. Names still missing are looked up in the archive libc.a, and only the members that define them are added (smart linking: unused library code is left out).</p>`;
    body.innerHTML = h;
    bindStrip(body);
    return;
  }
  if (S.linkView === "merge") {
    const lay = L.layout || [];
    const syms = L.symbols || [];
    const maxSz = Math.max(1, ...lay.flatMap((s) => (s.pieces || []).map((x) => x.size)));
    for (const sec of lay) {
      h += `<div class="box" style="margin-bottom:12px"><div class="bh"><code>${esc(sec.name)}</code> at ${hx(sec.addr, 8)}, ${sec.size} B <span class="note" style="font-weight:400;margin-left:auto">goes into the ${esc(sec.segment || "")} segment</span></div><div class="bb secmap">`;
      if (!(sec.pieces || []).length) h += `<div class="note">empty: no input file has a ${esc(sec.name)} section</div>`;
      for (const pc of sec.pieces || []) {
        h += `<div class="pc"><span style="color:${objColor(pc.obj, r)};font-weight:700">${esc(pc.obj)}</span><span class="ad">${hx(pc.addr, 8)} – ${hx(pc.addr + pc.size, 8)}</span><span><span class="bar" style="display:block;width:${Math.max(1, (100 * pc.size) / maxSz)}%;--c:${objColor(pc.obj, r)}"></span></span><span class="m note">${pc.size} B</span></div>`;
        for (const s of syms.filter((x) => x.obj === pc.obj && x.sec === sec.name)) h += `<div class="sy"><span></span><span class="nmx">${esc(s.name)}</span><span>${hx(s.value)} in the .o + ${hx(pc.addr, 8)} = <b style="color:var(--text)">${hx(s.addr, 8)}</b></span></div>`;
      }
      h += `</div></div>`;
    }
    h += `<p class="note">Sections with the same name are concatenated in link order: first all <code>.text</code>, then <code>.rodata</code> right after it (both read-only, in the text segment), and <code>.data</code> at 0x10010000 in a separate read-write segment. A symbol's final address is the address where its file's piece was placed plus its offset inside that piece.</p>`;
    if (L.map) h += `<div class="box" style="margin-top:12px"><div class="bh">Link map (like <code>ld -Map</code>)</div><pre class="mapbox">${esc(L.map)}</pre></div>`;
    body.innerHTML = h;
    bindStrip(body);
    return;
  }
  if (S.linkView === "reloc") {
    const R = L.relocs || [];
    if (!R.length) { h += `<div class="empty"><strong>No relocations</strong>${L.ok ? "" : "The linker stopped before patching."}</div>`; body.innerHTML = h; bindStrip(body); return; }
    S.relSel = Math.min(S.relSel || 0, R.length - 1);
    const x = R[S.relSel];
    const fmt = REL_FMT[x.type] || "I";
    h += `<div class="box" style="margin-bottom:12px;--h:var(--p-link)"><div class="bh">Relocation ${S.relSel + 1} of ${R.length}: <span class="rel-chip">${esc(x.type)}</span> <code>${esc(x.sym)}</code><span class="note" style="font-weight:400">in ${esc(x.obj)}${x.fn ? ", function " + esc(x.fn) + "()" : ""}, ${esc(x.sec)}+${hx(x.off)}</span>
        <span style="margin-left:auto;display:flex;gap:4px"><button class="btn" id="rlPrev">◀</button><button class="btn" id="rlNext">▶</button></span></div><div class="bb">
      <div class="kv" style="margin-bottom:10px"><div>P, address of the hole</div><div><code>${hx(x.P, 8)}</code> (${esc(x.obj)} was placed so that ${esc(x.sec)}+${hx(x.off)} lands here)</div>
        <div>S, final address of <code>${esc(x.sym)}</code></div><div><code>${hx(x.S, 8)}</code></div><div>A, addend</div><div><code>${x.A}</code></div>
        <div>Computation</div><div><code>${esc(x.formula)}</code></div></div>
      <div class="grid2"><div><div class="note" style="margin-bottom:4px">In the object file: <code>${esc(x.textBefore)}</code> = 0x${x.before}</div>${bitFieldsX(x.before, fmt, { hole: true })}</div>
        <div><div class="note" style="margin-bottom:4px">In a.out: <code>${esc(x.textAfter)}</code> = 0x${x.after}</div>${bitFieldsX(x.after, fmt, { before: x.before })}</div></div>
      <p class="note" style="margin:8px 0 0">${esc(REL_MEANING[x.type] || "")}. Only the immediate bits change; opcode and registers were already right.</p></div></div>`;
    h += `<div class="box scroll" style="max-height:400px"><table class="t mc"><thead><tr><th>P</th><th>File</th><th>Function</th><th>Type</th><th>Symbol</th><th>Value</th><th>Before → after</th></tr></thead><tbody>${R.map((y, i) => `<tr class="${i === S.relSel ? "on" : ""}" data-i="${i}"><td class="m">${hx(y.P, 8)}</td><td><span style="color:${objColor(y.obj, r)};font-weight:700">${esc(y.obj)}</span></td><td class="m">${esc(y.fn || "")}</td><td><span class="rel-chip">${esc(y.type.replace("R_RISCV_", ""))}</span></td><td><code>${esc(y.sym)}</code></td><td class="m">${y.value}</td><td class="m">${y.before} → <b>${y.after}</b></td></tr>`).join("")}</tbody></table></div>`;
    body.innerHTML = h;
    bindStrip(body);
    const go = (k) => { S.relSel = Math.max(0, Math.min(R.length - 1, k)); renderPhase(); };
    $("#rlPrev").onclick = () => go(S.relSel - 1);
    $("#rlNext").onclick = () => go(S.relSel + 1);
    body.querySelectorAll("tr[data-i]").forEach((tr) => tr.addEventListener("click", () => go(+tr.dataset.i)));
    return;
  }
  // executable
  if (!L.ok) { h += `<div class="empty"><strong>No a.out</strong>The linker writes the executable only when there are no errors.</div>`; body.innerHTML = h; bindStrip(body); return; }
  const E = L.exe || {};
  h += `<div class="box"><div class="bh">a.out: ${E.bytes} bytes on disk</div><div class="bb">${fileBar(E, E.bytes)}</div></div>`;
  h += `<div class="box" style="margin-top:12px"><div class="bh">ELF header and program headers, byte by byte <span class="note" style="font-weight:400;margin-left:auto">the loader reads exactly these</span></div><div class="scroll" style="max-height:420px">${elfHeadTable(L.exeHead || "")}</div></div>`;
  h += `<div class="grid2" style="margin-top:12px;align-items:start"><div class="box"><div class="bh">Program headers (segments)</div><div class="scroll"><table class="t"><thead><tr><th>Type</th><th>Offset</th><th>VirtAddr</th><th>FileSiz</th><th>MemSiz</th><th>Flags</th></tr></thead><tbody>${(E.segments || []).map((g) => `<tr><td class="m">${esc(g.type || "LOAD")}</td><td class="m">${hx(g.off ?? g.offset ?? 0)}</td><td class="m">${hx(g.vaddr ?? 0, 8)}</td><td class="m">${g.filesz}</td><td class="m">${g.memsz}</td><td class="m">${esc(g.flags || "")}</td></tr>`).join("")}</tbody></table></div></div>
    <div class="box"><div class="bh">Section headers</div><div class="scroll"><table class="t"><thead><tr><th>Name</th><th>Type</th><th>Address</th><th>Offset</th><th>Size</th></tr></thead><tbody>${(E.sections || []).filter((x) => x.i).map((x) => `<tr><td><code>${esc(x.name)}</code></td><td class="m">${x.type}</td><td class="m">${hx(x.addr, 8)}</td><td class="m">${hx(x.off)}</td><td class="m">${x.size}</td></tr>`).join("")}</tbody></table></div></div></div>`;
  h += `<p class="note">Unlike the object files, a.out has an entry point (<code>${esc(E.entry)}</code>, the address of <code>_start</code>), final addresses everywhere, no relocation table, and <b>program headers</b>: the list of segments the loader must copy into memory. Run it again later with <code>minic --exec a.out</code>.</p>`;
  body.innerHTML = h;
  bindStrip(body);
}
function bindStrip(body) {
  const map = { read: "resolve", resolve: "resolve", merge: "merge", relocate: "reloc", write: "exe" };
  body.querySelectorAll(".steps-strip .ss").forEach((el) => el.addEventListener("click", () => { if (map[el.dataset.step]) { S.linkView = map[el.dataset.step]; renderPhase(); } }));
}
function elfHeadTable(hex) {
  const b = (o) => parseInt(hex.substr(2 * o, 2), 16);
  const u16 = (o) => b(o) | (b(o + 1) << 8);
  const u32 = (o) => (b(o) | (b(o + 1) << 8) | (b(o + 2) << 16) | (b(o + 3) << 24)) >>> 0;
  const bytes = (o, n) => hex.substr(2 * o, 2 * n).replace(/(..)/g, "$1 ").trim();
  const rows = [];
  const F = (o, n, name, val, what, grp) => rows.push({ o, n, name, val, what, grp });
  F(0, 4, "e_ident[0..3]", '"\\x7fELF"', "magic number: this is an ELF file", "ELF header");
  F(4, 1, "EI_CLASS", b(4) === 1 ? "1 = ELF32" : b(4), "32-bit addresses", "ELF header");
  F(5, 1, "EI_DATA", b(5) === 1 ? "1 = little endian" : b(5), "byte order of all numbers below", "ELF header");
  F(6, 1, "EI_VERSION", b(6), "", "ELF header");
  F(7, 9, "padding", "", "", "ELF header");
  F(16, 2, "e_type", u16(16) === 2 ? "2 = EXEC" : u16(16), "an executable (object files have 1 = REL)", "ELF header");
  F(18, 2, "e_machine", u16(18) === 243 ? "243 = RISC-V" : u16(18), "the target processor", "ELF header");
  F(20, 4, "e_version", u32(20), "", "ELF header");
  F(24, 4, "e_entry", hx(u32(24), 8), "entry point: the loader sets pc here (_start)", "ELF header");
  F(28, 4, "e_phoff", u32(28), "where the program headers start", "ELF header");
  F(32, 4, "e_shoff", u32(32), "where the section headers start", "ELF header");
  F(36, 4, "e_flags", hx(u32(36)), "float ABI: single", "ELF header");
  F(40, 2, "e_ehsize", u16(40), "size of this header", "ELF header");
  F(42, 2, "e_phentsize", u16(42), "size of one program header", "ELF header");
  F(44, 2, "e_phnum", u16(44), "number of segments", "ELF header");
  F(46, 2, "e_shentsize", u16(46), "", "ELF header");
  F(48, 2, "e_shnum", u16(48), "number of sections", "ELF header");
  F(50, 2, "e_shstrndx", u16(50), "section with the section names", "ELF header");
  const nph = Math.min(u16(44), Math.floor((hex.length / 2 - 52) / 32));
  for (let k = 0; k < nph; k++) {
    const o = 52 + 32 * k, g = `Program header ${k}`;
    const fl = u32(o + 24);
    F(o, 4, "p_type", u32(o) === 1 ? "1 = PT_LOAD" : u32(o), "a segment to load", g);
    F(o + 4, 4, "p_offset", hx(u32(o + 4)), "where its bytes are in the file", g);
    F(o + 8, 4, "p_vaddr", hx(u32(o + 8), 8), "where they go in memory", g);
    F(o + 12, 4, "p_paddr", hx(u32(o + 12), 8), "", g);
    F(o + 16, 4, "p_filesz", u32(o + 16), "bytes to copy", g);
    F(o + 20, 4, "p_memsz", u32(o + 20), "bytes in memory (extra is zeroed)", g);
    F(o + 24, 4, "p_flags", `${fl} = ${fl & 4 ? "R" : "-"}${fl & 2 ? "W" : "-"}${fl & 1 ? "X" : "-"}`, "permissions", g);
    F(o + 28, 4, "p_align", hx(u32(o + 28)), "", g);
  }
  let h = `<table class="t"><thead><tr><th>Offset</th><th>Bytes</th><th>Field</th><th>Value</th><th>Meaning</th></tr></thead><tbody>`;
  let grp = "";
  for (const x of rows) {
    if (x.grp !== grp) { grp = x.grp; h += `<tr class="labrow"><td colspan="5" style="color:${grp.startsWith("Program") ? "var(--p-load)" : "var(--muted)"};font:700 12px var(--mono);padding-top:8px">${grp}</td></tr>`; }
    h += `<tr><td class="m note">${x.o}</td><td class="m">${bytes(x.o, x.n)}</td><td class="m">${x.name}</td><td class="m">${esc(String(x.val))}</td><td class="note">${esc(x.what)}</td></tr>`;
  }
  return h + `</tbody></table>`;
}

/* ---------- 11. loader ---------- */
function viewLoad(p, body, r) {
  const D = r.load || {};
  head(p, seg("loadv", [["steps", "Loading, step by step"], ["mem", "Memory image"]], S.loadView));
  bindSeg($("#phaseHead"), "loadv", (v) => { S.loadView = v; renderPhase(); });
  const segs = D.segments || [];
  const sg = (n) => segs.find((x) => x.name === n) || {};
  let h = `<div class="stats">${stat((D.fileBytes || 0) + " B", "a.out read")}${stat(segs.length, "segments mapped")}${stat((sg("text").size || 0) + " B", "text (R-X)")}${stat((sg("data").size || 0) + " B", "data (RW-)")}${stat(Math.round((sg("stack").size || 0) / 1024) + " KB", "stack (RW-)")}${stat(hx(D.entry || 0, 8), "entry point")}${stat(fmtMs(r.timing.load), "load time")}</div>`;
  if (!D.ok) h += `<div class="fatal" style="margin-bottom:12px">${esc(D.error || "The loader refused the file.")}</div>`;
  if (S.loadView === "mem") {
    const syms = (D.symbols || []).slice().sort((a, b) => a.a - b.a);
    for (const dm of D.dump || []) {
      const sgx = sg(dm.name);
      h += `<div class="box" style="margin-bottom:12px"><div class="bh">${esc(dm.name)} segment at ${hx(dm.base, 8)} <span class="pill">${esc(sgx.perm || "")}</span><span class="note" style="font-weight:400;margin-left:auto">${dm.size} bytes, copied from a.out offset ${hx(sgx.fileOff ?? 0)}</span></div><div class="hexd" style="max-height:440px">`;
      for (const row of dm.rows) {
        for (const s of syms.filter((x) => x.a >= row.a && x.a < row.a + 16)) h += `<div class="hr"><span class="hsym">${esc(s.name)}: ${hx(s.a, 8)}</span></div>`;
        h += `<div class="hr"><span class="ha">${h8(row.a)}</span><span class="hb">${row.h.replace(/(..)/g, "$1 ").replace(/^((?:.. ){8})/, "$1 ")}</span><span class="hc">${esc(row.c)}</span></div>`;
      }
      if (dm.more) h += `<div class="note">… ${dm.more} more bytes</div>`;
      h += `</div></div>`;
    }
    h += `<p class="note">Instructions are stored little endian: the word <code>0x00c000ef</code> appears as the bytes <code>ef 00 c0 00</code>. The stack (${Math.round((sg("stack").size || 0) / 1024)} KB at ${hx(sg("stack").vaddr || 0, 8)}) starts out as zeros and is not shown.</p>`;
    body.innerHTML = h;
    return;
  }
  const steps = D.steps || [];
  const n = steps.length;
  S.loadStep = Math.max(0, Math.min(S.loadStep || 0, n - 1));
  const i = S.loadStep, cur = steps[i] || {};
  // which segment does step i copy?
  let segK = -1, k = -1;
  steps.forEach((s, j) => { if (s.step === "segment") { k++; if (j === i) segK = k; } });
  const fileSegs = segs.filter((x) => x.fileOff >= 0 && x.name !== "stack");
  h += `<div class="lr-ctl"><button class="btn" id="ldPrev">◀</button><button class="btn" id="ldNext">▶</button><span class="note">Step ${i + 1} of ${n}</span></div>`;
  h += `<div class="act-banner" style="--h:var(--p-load)"><span class="a">${esc(cur.step || "")}</span><span class="d" style="font-size:13.5px;font-family:var(--sans)">${esc(cur.msg || "")}</span></div>`;
  h += `<div class="grid2" style="grid-template-columns:minmax(0,.8fr) minmax(0,1.2fr);align-items:start"><div><div class="box"><div class="bh">What the loader does</div>${steps.map((s, j) => `<div class="lstep ${j < i ? "done" : j === i ? "on" : "todo"} ${s.ok === false ? "bad" : ""}" data-j="${j}"><span class="n">${j + 1}</span><span><b>${esc(s.step)}</b><br><span class="note">${esc(s.msg)}</span></span></div>`).join("")}</div>`;
  const regsOn = cur.step === "registers" || i === n - 1;
  h += `<div class="box" style="margin-top:12px"><div class="bh">Registers when the CPU starts</div><div class="bb"><div class="regfile">
      <div class="rg ${regsOn ? "chg" : ""}"><span>pc</span><code>${hx(D.entry || 0, 8)}</code></div><div class="rg ${regsOn ? "chg" : ""}"><span>sp</span><code>${hx(D.sp || 0, 8)}</code></div>
      <div class="rg z"><span>gp</span><code>0</code></div><div class="rg z"><span>ra</span><code>0</code></div><div class="rg z"><span>a0</span><code>0</code></div><div class="rg z"><span>others</span><code>0</code></div></div>
      <p class="note" style="margin:8px 0 0">pc = the entry point from the ELF header. <code>gp</code> is set by the program itself: the first instructions of crt0.o load <code>__global_pointer$</code>, a symbol the linker defined.</p></div></div></div>`;
  // memory picture: file on the left, address space on the right
  const L = r.link || {}, E = L.exe || {};
  const notLoaded = (E.sections || []).filter((x) => x.i && !x.addr).map((x) => x.name).join(", ");
  const onFile = (key) => (cur.step === "header" && key === "hdr") || (segK >= 0 && key === "seg" + segK);
  let fileCol = `<div class="mm-col"><h5>a.out on disk</h5>
    <div class="mm-r ${onFile("hdr") ? "on" : ""}" style="--c:var(--p-load)" data-f="hdr"><b>ELF header + program headers</b><span>offset 0x0000, ${52 + 32 * (E.phnum || 0)} B</span></div>`;
  fileSegs.forEach((g, j) => { fileCol += `<div class="mm-r ${onFile("seg" + j) ? "on" : ""}" style="--c:var(${g.name === "text" ? "--p-asm" : "--p-cfg"})" data-f="seg${j}"><b>${g.name === "text" ? ".text + .rodata" : ".data"}</b><span>offset ${hx(g.fileOff)}, ${g.filesz} B → ${g.name} segment</span></div>`; });
  fileCol += `<div class="mm-r gap"><b>${esc(notLoaded || "section headers")}</b><span>not loaded: only for tools and debuggers</span></div></div>`;
  const onMem = (name) => (segK >= 0 && fileSegs[segK]?.name === name) || (cur.step === "stack" && name === "stack");
  const ptr = (name) => (regsOn && name === "text" ? `<span class="ptr">← pc = _start</span>` : regsOn && name === "stack" ? `<span class="ptr">← sp = ${hx(D.sp || 0, 8)}</span>` : "");
  const stepOfMem = {};
  { let kk = -1; steps.forEach((s, j) => { if (s.step === "segment") { kk++; if (fileSegs[kk]) stepOfMem[fileSegs[kk].name] = j; } if (s.step === "stack") stepOfMem.stack = j; }); }
  const shown = (name) => stepOfMem[name] == null || i >= stepOfMem[name];
  const memR = (name, label, sub, c) => `<div class="mm-r ${onMem(name) ? "on" : ""}" style="--c:var(${c});${shown(name) ? "" : "opacity:.35"}" data-m="${name}"><b>${label}</b><span>${sub}</span>${ptr(name)}</div>`;
  let memCol = `<div class="mm-col"><h5>process memory (high addresses on top)</h5>`;
  memCol += memR("stack", `stack ${esc(sg("stack").perm || "RW-")}`, `${hx((sg("stack").vaddr || 0) + (sg("stack").size || 0), 8)} downwards, ${Math.round((sg("stack").size || 0) / 1024)} KB`, "--p-run");
  memCol += `<div class="mm-r gap"><b>unmapped</b><span>an access here is a segmentation fault</span></div>`;
  memCol += memR("data", `data ${esc(sg("data").perm || "RW-")}`, `${hx(sg("data").vaddr || 0, 8)}, ${sg("data").size || 0} B: global variables`, "--p-cfg");
  memCol += `<div class="mm-r gap"><b>unmapped</b><span></span></div>`;
  memCol += memR("text", `text ${esc(sg("text").perm || "R-X")}`, `${hx(sg("text").vaddr || 0, 8)}, ${sg("text").size || 0} B: code + read-only data`, "--p-asm");
  memCol += `<div class="mm-r gap"><b>0x00000000 …</b><span>never mapped, so a null pointer traps</span></div></div>`;
  h += `<div class="box"><div class="bh">From the file into memory</div><div class="bb"><div class="mm-wrap" id="mmWrap">${fileCol}<div class="mm-arrows"><svg id="mmSvg"></svg></div>${memCol}</div>
    <p class="note" style="margin:10px 0 0">Each segment keeps its permissions: writing into the text segment or executing the data segment stops the program. Nothing is relocated now: the linker already gave everything its final address.</p></div></div></div>`;
  body.innerHTML = h;
  const go = (j) => { S.loadStep = Math.max(0, Math.min(n - 1, j)); renderPhase(); };
  $("#ldPrev").onclick = () => go(i - 1);
  $("#ldNext").onclick = () => go(i + 1);
  body.querySelectorAll(".lstep").forEach((el) => el.addEventListener("click", () => go(+el.dataset.j)));
  // arrows from file regions to memory regions
  requestAnimationFrame(() => {
    const svg = $("#mmSvg"); if (!svg) return;
    const box = svg.parentElement.getBoundingClientRect();
    let paths = "";
    fileSegs.forEach((g, j) => {
      const f = body.querySelector(`[data-f="seg${j}"]`), m = body.querySelector(`[data-m="${g.name}"]`);
      if (!f || !m) return;
      const a = f.getBoundingClientRect(), b = m.getBoundingClientRect();
      const y1 = a.top + a.height / 2 - box.top, y2 = b.top + b.height / 2 - box.top, w = box.width;
      const on = segK === j;
      const col = g.name === "text" ? "var(--p-asm)" : "var(--p-cfg)";
      paths += `<path d="M0,${y1} C${w / 2},${y1} ${w / 2},${y2} ${w - 6},${y2}" style="fill:none;stroke:${col};stroke-width:${on ? 3 : 1.5};opacity:${on ? 1 : i > j ? 0.7 : 0.25}"/><polygon points="${w},${y2} ${w - 8},${y2 - 4} ${w - 8},${y2 + 4}" style="fill:${col};opacity:${on ? 1 : i > j ? 0.7 : 0.25}"/>`;
    });
    svg.innerHTML = paths;
  });
}

/* ---------- 12. execution: the CPU ---------- */
const XN = ["zero", "ra", "sp", "gp", "tp", "t0", "t1", "t2", "s0", "s1", "a0", "a1", "a2", "a3", "a4", "a5", "a6", "a7", "s2", "s3", "s4", "s5", "s6", "s7", "s8", "s9", "s10", "s11", "t3", "t4", "t5", "t6"];
const FNM = ["ft0", "ft1", "ft2", "ft3", "ft4", "ft5", "ft6", "ft7", "fs0", "fs1", "fa0", "fa1", "fa2", "fa3", "fa4", "fa5", "fa6", "fa7", "fs2", "fs3", "fs4", "fs5", "fs6", "fs7", "fs8", "fs9", "fs10", "fs11", "ft8", "ft9", "ft10", "ft11"];
const hex32 = (v) => "0x" + ((v >>> 0).toString(16)).padStart(8, "0");
function simState(RV, upto) {
  const x = new Array(32).fill(0), f = new Array(32).fill(0);
  x[2] = RV.stackTop;   // the loader sets sp; gp is set by crt0's first instructions
  const tr = RV.trace;
  for (let i = 0; i <= upto && i < tr.length; i++) {
    const [, w, v] = tr[i];
    if (w > 0 && w < 32) x[w] = v | 0; else if (w >= 32) f[w - 32] = v;
  }
  return { x, f };
}
function viewRun(p, body, r) {
  const RV = r.riscv, R = r.run;
  head(p, `<label class="note" for="stepSel">Limits</label><select id="stepSel" data-tip="Instruction limit"><option value="10000">10 k instructions</option><option value="200000">200 k instructions</option><option value="2000000">2 M instructions</option><option value="50000000">50 M instructions</option></select>` +
    `<select id="timeSel" data-tip="Time limit"><option value="200">0.2 s</option><option value="1000">1 s</option><option value="5000">5 s</option></select>` +
    `<select id="stackSel" data-tip="Memory limit for the stack"><option value="16">16 KB stack</option><option value="64">64 KB stack</option><option value="1024">1 MB stack</option><option value="8192">8 MB stack</option></select>` +
    seg("simv", [["step", "Step through"], ["out", "Output and limits"]], S.simView || "step"));
  $("#stepSel").value = String(S.steps);
  $("#timeSel").value = String(S.timeMs);
  $("#stackSel").value = String(S.stackKB);
  $("#stepSel").onchange = (e) => { S.steps = +e.target.value; compile(); };
  $("#timeSel").onchange = (e) => { S.timeMs = +e.target.value; compile(); };
  $("#stackSel").onchange = (e) => { S.stackKB = +e.target.value; compile(); };
  bindSeg($("#phaseHead"), "simv", (v) => { S.simView = v; stopSim(); renderPhase(); });
  if (!RV || !RV.program) { body.innerHTML = `<div class="fatal">${esc(R?.error || "The simulator did not run.")}</div>`; return; }
  const stats = `<div class="stats">${stat(RV.steps.toLocaleString(), "instructions retired")}${stat(RV.cycles.toLocaleString(), "clock cycles")}${stat((+RV.cpi).toFixed(2), "CPI")}${stat(RV.stalls.toLocaleString(), "load-use stalls")}${stat(RV.flushes.toLocaleString(), "flushed slots")}${stat(R.error ? "stopped" : R.exit, R.error ? "result" : "exit code")}</div>`;
  const consoleHtml = `<div class="console"><span class="prompt">$ ./a.out</span>\n${esc(R.output)}${R.error ? `\n<span class="rerr">runtime error: ${esc(R.error)}</span>` : `\n<span class="exit">[exited with code ${R.exit} after ${RV.steps.toLocaleString()} instructions, ${RV.cycles.toLocaleString()} cycles]</span>`}</div>`;
  if ((S.simView || "step") === "out") {
    const mix = RV.mix, tot = Math.max(1, Object.values(mix).reduce((a, b) => a + b, 0));
    const mixC = { alu: "--p-gen", "mul/div": "--p-sem", load: "--p-cfg", store: "--p-ir", branch: "--p-opt", jump: "--p-parse", float: "--p-lex", system: "--faint" };
    let h = stats + consoleHtml;
    h += `<div class="grid2" style="margin-top:14px"><div class="box"><div class="bh">Instruction mix</div><div class="bb">${Object.entries(mix).filter(([, v]) => v).map(([k, v]) => `<div class="tbar"><span>${k}</span><span class="tr"><i style="width:${(100 * v) / tot}%;background:var(${mixC[k]})"></i></span><span class="v">${v.toLocaleString()}</span></div>`).join("")}</div></div>
      <div class="box"><div class="bh">Checks</div><div class="bb">${R.error ? `<b style="color:var(--warn)">Run stopped.</b> ${esc(R.error)}` : R.outputMatches ? `<b style="color:var(--ok)">Code generation verified.</b> The RISC-V program printed exactly the same output and exit code as the three-address code it was generated from.` : `<b style="color:var(--err)">Different behaviour.</b> The RISC-V program and the three-address code disagree.`}
        </div></div></div>`;
    const M = RV.memory || {}, Lm = RV.limits || {};
    const hit = R.limitHit;
    const lim = (name, label, value, used) => `<div class="${hit === name ? "lim-hit" : ""}">${label}</div><div class="${hit === name ? "lim-hit" : ""}">${used ? used + " / " : ""}${value}</div>`;
    h += `<div class="grid2" style="margin-top:14px"><div class="box"><div class="bh">Memory used by the program</div><div class="bb kpi" style="border:0;margin:0;padding-top:0">
        <div>Code (.text)</div><div>${(M.codeBytes || 0).toLocaleString()} B</div><div>Data (.data)</div><div>${(M.dataBytes || 0).toLocaleString()} B</div>
        <div>Peak stack</div><div>${(M.stackPeakBytes || 0).toLocaleString()} B</div></div></div>
      <div class="box"><div class="bh">Limits of this run ${hit ? `<span class="pill" style="margin-left:auto;color:var(--err)">stopped by the ${hit} limit</span>` : ""}</div><div class="bb kpi" style="border:0;margin:0;padding-top:0">
        ${lim("instructions", "Instructions", (Lm.instructions || R.limit).toLocaleString(), RV.steps.toLocaleString())}
        ${lim("time", "Time", (Lm.timeMs || 0) + " ms", Math.round(RV.ms || 0) + " ms")}
        ${lim("memory", "Stack memory", (Lm.stackKB || 0) + " KB", Math.round((M.stackPeakBytes || 0) / 102.4) / 10 + " KB")}
        <div>Output</div><div>64 KB</div><div>Compiler process</div><div>${r.process ? r.process.timeout + " s, separate process" : "separate process"}</div><div>Division by zero</div><div>trapped</div></div></div></div>`;
    body.innerHTML = h;
    return;
  }
  const tr = RV.trace, n = tr.length;
  if (!n) { body.innerHTML = stats + consoleHtml; return; }
  S.simI = Math.min(S.simI || 0, n - 1);
  const i = S.simI;
  const [idx, w, v, mem] = tr[i];
  const ins = RV.program[idx];
  const st = simState(RV, i), prev = simState(RV, i - 1);
  let eff = "";
  if (w > 0 && w < 32) eff = `${XN[w]} ← ${v | 0}${Math.abs(v) > 4096 ? " (" + hex32(v) + ")" : ""}`;
  else if (w >= 32) eff = `${FNM[w - 32]} ← ${(+v).toPrecision(7).replace(/\.?0+$/, "")}`;
  else if (mem >= 0) eff = `mem[${hex32(mem)}] ← ${typeof v === "number" ? v : ""}`;
  else if (/^(beq|bne|blt|bge)/.test(ins.t)) eff = RV.pipe[i][2] ? "branch taken" : "branch not taken";
  let h = stats;
  h += `<div class="lr-ctl">
      <button class="btn" id="smFirst" data-tip="First instruction">|◀</button><button class="btn" id="smPrev" data-tip="Previous instruction">◀</button>
      <button class="btn ${S.simTimer ? "on" : ""}" id="smPlay" style="--h:var(--p-run)">${S.simTimer ? "Pause" : "Run"}</button>
      <button class="btn" id="smNext" data-tip="Next instruction">▶</button><button class="btn" id="smLast" data-tip="Last recorded instruction">▶|</button>
      <button class="btn" id="smCall" data-tip="Jump to the next call or return">Next call/ret</button>
      <input type="range" id="smRange" min="0" max="${n - 1}" value="${i}" aria-label="Instruction">
      <select id="smSpeed" aria-label="Speed"><option value="400">Slow</option><option value="120">Normal</option><option value="20">Fast</option></select>
      <span class="count">${(i + 1).toLocaleString()} / ${n.toLocaleString()}${RV.truncated ? "+" : ""}</span></div>`;
  h += `<div class="act-banner" style="--h:var(--p-run)"><span class="a">${hex32(ins.a)}</span><span class="d">${asmHtml(ins.t)}</span><span class="la">${esc(eff)}</span></div>`;
  const dec = decodeWord(ins.h, ins.f);
  h += `<div class="fde" style="grid-template-columns:minmax(0,.7fr) minmax(0,1.6fr) minmax(0,.8fr)">
      <div class="box" style="--h:var(--p-lex)"><div class="bh"><span class="n">IF</span> Fetch</div><div class="bb"><div class="note">pc = ${hex32(ins.a)}</div><div class="big">${ins.h}</div><div class="note">the 32-bit word at pc in the text segment${ins.obj ? ` (from ${esc(ins.obj)})` : ""}; then pc + 4</div></div></div>
      <div class="box" style="--h:var(--p-parse)"><div class="bh"><span class="n">ID</span> Decode: the opcode says ${ins.f}-type</div><div class="bb">${bitFields(ins.h, ins.f)}<div class="dec">${dec.map(([k, v]) => `<span>${k} <b>${esc(v)}</b></span>`).join("")}</div></div></div>
      <div class="box" style="--h:var(--p-ir)"><div class="bh"><span class="n">EX</span> Execute</div><div class="bb"><div style="font:700 13.5px var(--mono)">${asmHtml(ins.t)}</div><div class="note" style="margin-top:6px">${esc(eff || "no register or memory change")}</div></div></div></div>`;
  // program listing around the pc
  const lo = Math.max(0, idx - 7), hi = Math.min(RV.program.length, lo + 16);
  let list = `<div class="listing sim-list">`;
  for (let j = lo; j < hi; j++) {
    const x = RV.program[j];
    if (x.obj && (j === lo || RV.program[j - 1].obj !== x.obj)) list += `<div class="ln objh"><span class="no"></span><span class="tx">── ${esc(x.obj)}</span><span></span></div>`;
    if (x.lab) list += `<div class="ln lab"><span class="no"></span><span class="tx">${esc(x.lab)}:</span><span></span></div>`;
    list += `<div class="ln ${j === idx ? "pc" : ""}"><span class="no">${x.a.toString(16).slice(-4)}</span><span class="tx">${asmHtml("  " + x.t)}</span><span class="src">${x.h}</span></div>`;
  }
  list += `</div>`;
  // register file
  let regs = `<div class="regfile">`;
  for (let k = 0; k < 32; k++) {
    const changed = st.x[k] !== prev.x[k];
    regs += `<div class="rg ${changed ? "chg" : ""} ${st.x[k] ? "" : "z"}" data-tip="x${k} (${XN[k]}) = ${st.x[k]} = ${hex32(st.x[k])}"><span>${XN[k]}</span><code>${Math.abs(st.x[k]) >= 100000 ? hex32(st.x[k]) : st.x[k]}</code></div>`;
  }
  regs += `</div>`;
  const usedF = st.f.map((val, k) => [k, val]).filter(([k, val]) => val !== 0 || prev.f[k] !== 0);
  if (usedF.length) regs += `<div class="regfile" style="margin-top:6px">${usedF.map(([k, val]) => `<div class="rg ${st.f[k] !== prev.f[k] ? "chg" : ""}"><span>${FNM[k]}</span><code>${(+val).toPrecision(6).replace(/\.?0+$/, "")}</code></div>`).join("")}</div>`;
  h += `<div class="grid2" style="grid-template-columns:minmax(0,1fr) minmax(0,1fr)"><div class="box"><div class="bh">Text segment <span class="note" style="font-weight:400;margin-left:auto">as loaded from a.out</span></div>${list}</div>
        <div class="box"><div class="bh">Register file <span class="note" style="font-weight:400;margin-left:auto">after this instruction</span></div><div class="bb">${regs}</div></div></div>`;
  // pipeline
  const P = RV.pipe;
  const w0 = Math.max(0, i - 7), w1 = Math.min(n - 1, w0 + 9);
  const c0 = P[w0][0], c1 = P[w1][0] + 4 + P[w1][1];
  let pipe = `<div class="pipe" style="grid-template-columns:minmax(150px,220px) repeat(${c1 - c0 + 1}, minmax(34px,1fr))"><div class="ph-h">Instruction</div>`;
  for (let c = c0; c <= c1; c++) pipe += `<div class="ph-h c">${c + 1}</div>`;
  for (let j = w0; j <= w1; j++) {
    const [ifc, stall, taken] = P[j];
    const x = RV.program[tr[j][0]];
    pipe += `<div class="pi ${j === i ? "cur" : ""}">${esc(x.t.replace(/\s+/g, " "))}${taken ? ' <span class="tk-b">taken</span>' : ""}</div>`;
    const stages = ["IF", "ID"];
    if (stall) stages.push("stall");
    stages.push("EX", "MEM", "WB");
    for (let c = c0; c <= c1; c++) {
      const k = c - ifc;
      const sname = k >= 0 && k < stages.length ? stages[k] : "";
      pipe += `<div class="pc-cell ${sname ? "s-" + sname.toLowerCase() : ""}">${sname === "stall" ? "·" : sname}</div>`;
    }
  }
  pipe += `</div>`;
  h += `<div class="box" style="margin-top:14px"><div class="bh">5-stage pipeline</div><div class="bb" style="overflow-x:auto"><p class="note" style="margin:0 0 8px">IF fetch, ID decode, EX execute, MEM memory access, WB write back. Results are forwarded between stages; a load followed by an instruction that uses the loaded value costs 1 stall (striped), and a taken branch or jump flushes the 2 instructions fetched after it.</p>${pipe}</div></div>`;
  h += `<div style="margin-top:14px">${consoleHtml}</div>`;
  if (RV.truncated) h += `<p class="note">The first ${n.toLocaleString()} instructions are recorded for stepping; the program ran ${RV.steps.toLocaleString()} in total.</p>`;
  body.innerHTML = h;
  $("#smSpeed").value = String(S.simSpeed || 120);
  const go = (k) => { S.simI = Math.max(0, Math.min(n - 1, k)); renderPhase(); };
  $("#smFirst").onclick = () => go(0);
  $("#smPrev").onclick = () => go(i - 1);
  $("#smNext").onclick = () => go(i + 1);
  $("#smLast").onclick = () => go(n - 1);
  $("#smCall").onclick = () => { let k = i + 1; while (k < n && !/^(jal|jalr)\b/.test(RV.program[tr[k][0]].t)) k++; go(k); };
  $("#smRange").oninput = (e) => go(+e.target.value);
  $("#smSpeed").onchange = (e) => { S.simSpeed = +e.target.value; if (S.simTimer) { stopSim(); playSim(n); } };
  $("#smPlay").onclick = () => { if (S.simTimer) { stopSim(); renderPhase(); } else playSim(n); };
}
function stopSim() { if (S.simTimer) { clearInterval(S.simTimer); S.simTimer = null; } }
function playSim(n) {
  if ((S.simI || 0) >= n - 1) S.simI = 0;
  S.simTimer = setInterval(() => {
    if (S.simI >= n - 1 || S.phase !== "run") { stopSim(); renderPhase(); return; }
    S.simI++; renderPhase();
  }, S.simSpeed || 120);
  renderPhase();
}

/* ---------- 10. report ---------- */
function viewReport(p, body, r) {
  head(p);
  const k = r.kpi || {}, t = r.timing || {};
  const G = S.grammar || { rules: [], states: {} };
  const ran = PHASES.filter((x) => x.id !== "rep" && phaseStatus(x.id) === "done").length;
  const L = r.link || {}, LS = L.stats || {};
  const liveIt = (r.cfg || []).reduce((a, f) => a + f.iterations, 0);
  const diag = (ph, sev = "error") => (r.allDiagnostics || []).filter((d) => d.phase === ph && d.severity === sev).length;
  const row = (a, b) => `<div>${a}</div><div>${b}</div>`;
  const tokPerMs = t.lex ? (k.tokens / t.lex).toFixed(0) : "—";
  const eng = (name, h, sub, rows) => `<div class="engine" style="--h:var(${h})"><h4>${name}</h4><p>${sub}</p><div class="kpi">${rows}</div></div>`;
  const P = r.preprocess || {};
  const objB = (r.objects || []).reduce((a, o) => a + (o.elfBytes || 0), 0);
  let h = `<div class="engine-grid">`;
  h += eng("1 · Front End", "--p-sem", "Preprocessor, lexer, parser, AST, semantic analysis and intermediate code",
    row("Macros / expansions", `${(P.macros || []).filter((m) => !m.builtin).length} / ${P.expansions || 0}`) + row("Tokens", k.tokens) + row("Scanner throughput", `${tokPerMs} tokens/ms`) +
    row("Front end", r.mode === "yacc" ? "Flex + Bison LALR(1)" : "hand-written DFA + recursive descent") +
    row(r.mode === "yacc" ? "Grammar rules / LALR(1) states" : "LL rules / rule calls", r.mode === "yacc" ? `${G.rules.length - 1} / ${Object.keys(G.states).length}` : `${(G.rd?.rules || []).length || "—"} / ${k.calls ?? "—"}`) +
    row("AST nodes", k.astNodes) + row("Symbols / hash probes per lookup", `${k.symbols ?? "—"} / ${k.avgProbes != null ? (+k.avgProbes).toFixed(2) : "—"}`) +
    row("Type checks / implicit casts", `${k.typeChecks ?? "—"} / ${k.implicitCasts ?? "—"}`) + row("TAC instructions", k.irBefore ?? "—"));
  h += eng("2 · Optimizer", "--p-opt", "Control-flow graph, liveness and the optimisation passes",
    row("Basic blocks", r.cfg ? r.cfg.reduce((a, f) => a + f.blocks.length, 0) : "—") + row("Liveness iterations to converge", r.cfg ? liveIt : "—") +
    row("Optimiser rounds", r.opt ? r.opt.rounds : "—") + row("TAC before → after", k.irBefore ? `${k.irBefore} → ${k.irAfter}` : "—") +
    row("Code size reduction", k.irBefore ? `${(+k.irReduction).toFixed(1)}%` : "—") + row("Behaviour preserved", r.run ? (r.run.optimiserPreserved ? "yes (checked by running both)" : "NO") : "—"));
  h += eng("3 · Code Generation", "--p-gen", "Register allocation, RISC-V instruction selection and the assembler",
    row("Register allocator", r.asm ? r.asm.allocator : "—") + row(`Spills with K = ${r.K}`, k.spills ?? "—") +
    row("Assembly instructions", k.asmInstructions ?? "—") + row("Object files / bytes", r.objects ? `${r.objects.length} / ${objB.toLocaleString()} B` : "—"));
  h += eng("4 · Linker · Loader · Execution", "--p-link", "Linking with crt0.o and libc.a, loading into memory, running on the RV72IMF CPU",
    row("Objects linked / relocations", L.ok ? `${(L.inputs || []).length} / ${LS.relocations}` : "—") + row("Executable a.out", L.ok ? `${L.exeBytes} B, entry ${hx(L.entry || 0, 8)}` : "—") +
    row("Retired / cycles / CPI", k.rvRetired != null ? `${k.rvRetired.toLocaleString()} / ${k.rvCycles.toLocaleString()} / ${(+k.cpi).toFixed(2)}` : "—") +
    row("Pipeline stalls / flushed slots", k.stalls != null ? `${k.stalls} / ${k.flushes}` : "—") +
    row("RISC-V output = TAC output", r.run ? (r.run.outputMatches ? "yes" : "no") : "—") +
    row("Guard triggered", r.run ? (r.run.error ? "yes, run stopped safely" : "no") : "—"));
  h += eng("Diagnostics (all engines)", "--p-rep", "Every error and warning, by phase",
    row("Preprocessor / lexical / syntax", `${diag("preprocessor")} / ${diag("lexical")} / ${diag("syntax")}`) + row("Semantic errors", diag("semantic")) +
    row("Assembler / linker / loader errors", `${diag("assembler")} / ${diag("linker")} / ${diag("loader")}`) +
    row("Runtime errors", diag("runtime")) + row("Warnings", k.warnings) + row("Stopped at", r.progStop ? r.progStop + " stage" : "completed"));
  h += `</div><div class="h3" style="margin-top:20px">Time per phase</div>`;
  const tp = [["preprocess", "Preprocessor", "--p-pre"], ["lex", "Lexer", "--p-lex"], ["parse", "Parser", "--p-parse"], ["semantic", "Semantic", "--p-sem"], ["ir", "IR", "--p-ir"], ["cfg", "CFG", "--p-cfg"], ["opt", "Optimiser", "--p-opt"], ["codegen", "RISC-V codegen", "--p-gen"], ["assemble", "Assembler", "--p-asm"], ["link", "Linker", "--p-link"], ["load", "Loader", "--p-load"], ["run", "Execution", "--p-run"]];
  const mx = Math.max(0.001, ...tp.map(([key]) => t[key] || 0));
  tp.forEach(([key, nm, c]) => { if (t[key] != null) h += `<div class="tbar"><span>${nm}</span><span class="tr"><i style="width:${(100 * t[key]) / mx}%;background:var(${c})"></i></span><span class="v">${fmtMs(t[key])}</span></div>`; });
  h += `<p class="note">Total inside the compiler: ${fmtMs(t.total)}.${S.files.length > 1 ? ` Compiler phases are shown for ${esc(r.fileName)}; assembler time covers every object file.` : ""} Parser time includes recording the trace shown in the Parser view.</p>`;
  // ---- KPI benchmark and batch compilation (run on demand) ----
  h += `<div class="h3" style="margin-top:22px">Requirement KPIs (NFR-01 to NFR-08, FR-09, FR-15 to FR-17)</div>
    <p class="note" style="margin-top:0">Runs the benchmark suite inside the compiler: scaling, a 1,000-line program, optimisation on the examples, runaway programs, parallel batch compilation, diagnostics, both front ends compared, separate compilation with linking, 30 real C programs checked against gcc, and 120 deliberately broken programs that must never crash the compiler.</p>
    <button class="btn primary" id="kpiBtn" ${S.busy ? "disabled" : ""}>${S.busy === "kpi" ? "Running…" : "Run KPI benchmark"}</button>`;
  if (S.kpi) {
    if (S.kpi.fatal) h += `<div class="fatal" style="margin-top:10px">${esc(S.kpi.fatal)}</div>`;
    else h += `<div class="box" style="margin-top:12px"><table class="t"><thead><tr><th>ID</th><th>Requirement</th><th>Target</th><th>Measured</th><th></th></tr></thead><tbody>${S.kpi.rows.map((x) => `<tr><td class="m">${esc(x.id)}</td><td>${esc(x.what)}</td><td>${esc(x.target)}</td><td class="note">${esc(x.measured)}</td><td><span class="pill" style="color:var(${x.pass ? "--ok" : "--err"})">${x.pass ? "pass" : "fail"}</span></td></tr>`).join("")}</tbody></table></div>`;
  }
  h += `<div class="h3" style="margin-top:22px">Parallel batch compilation (FR-12)</div>
    <p class="note" style="margin-top:0">Compiles every example with a pool of 1, 2 and 4 worker threads. Workers take files from a shared queue protected by a mutex and a condition variable; each compilation has its own state, and the Lex/Yacc part is a critical section because Flex and Bison use global variables.</p>
    <button class="btn primary" id="batchBtn" ${S.busy ? "disabled" : ""}>${S.busy === "batch" ? "Running…" : `Run batch (${S.mode === "yacc" ? "Lex/Yacc" : "hand-written"} front end)`}</button>`;
  if (S.batch) {
    if (S.batch.fatal) h += `<div class="fatal" style="margin-top:10px">${esc(S.batch.fatal)}</div>`;
    else {
      const runs = S.batch.runs, mx2 = Math.max(...runs.map((x) => x.wallMs));
      h += `<div class="box" style="margin-top:12px"><div class="bb">${runs.map((x) => `<div class="tbar"><span>${x.jobs} worker${x.jobs > 1 ? "s" : ""}</span><span class="tr"><i style="width:${(100 * x.wallMs) / mx2}%;background:var(--p-run)"></i></span><span class="v">${fmtMs(x.wallMs)}</span></div>`).join("")}
        <div class="kpi"><div>Files</div><div>${runs[0].files} (${runs[0].ok} ran cleanly)</div>${runs.map((x) => `<div>Speed-up with ${x.jobs}</div><div>${(+x.speedup).toFixed(2)}x  (${(+x.throughput).toFixed(1)} files/s)</div>`).join("")}<div>Hardware threads on this machine</div><div>${S.batch.hardwareThreads}</div></div></div></div>`;
    }
  }
  body.innerHTML = h;
  const run = async (kind) => {
    S.busy = kind; renderPhase();
    try { S[kind] = await api(kind === "kpi" ? "/api/kpi" : "/api/batch", { mode: S.mode, alloc: S.alloc, K: S.K, jobs: [1, 2, 4] }); }
    catch (e) { S[kind] = { fatal: "No answer from the compiler server." }; }
    S.busy = ""; if (S.phase === "rep") renderPhase();
  };
  $("#kpiBtn").onclick = () => run("kpi");
  $("#batchBtn").onclick = () => run("batch");
}

/* ============================== tooltips, theme, boot ============================== */
const tip = $("#tip");
document.addEventListener("mouseover", (e) => {
  const el = e.target.closest("[data-tip]");
  if (!el) { tip.classList.remove("show"); return; }
  tip.textContent = el.dataset.tip;
  tip.classList.add("show");
});
document.addEventListener("mousemove", (e) => {
  if (!tip.classList.contains("show")) return;
  const x = Math.min(window.innerWidth - tip.offsetWidth - 10, e.clientX + 14);
  const y = e.clientY + 18 + tip.offsetHeight > window.innerHeight ? e.clientY - tip.offsetHeight - 10 : e.clientY + 18;
  tip.style.left = x + "px"; tip.style.top = y + "px";
});
$("#phaseBody").addEventListener("mouseleave", () => markSource(0));

function setTheme(t) {
  document.documentElement.dataset.theme = t;
  try { localStorage.setItem("cs-theme", t); } catch (e) {}
  if (S.res) renderPhase();
}
$("#themeBtn").onclick = () => setTheme(document.documentElement.dataset.theme === "light" ? "dark" : "light");
{
  let t = null;
  try { t = localStorage.getItem("cs-theme"); } catch (e) {}
  if (!t) t = "dark";
  document.documentElement.dataset.theme = t;
}

$("#compileBtn").onclick = compile;
function updateStdinLabel() {
  const n = S.input ? S.input.split("\n").filter((x) => x.length).length : 0;
  $("#stdinInfo").textContent = n ? `${n} line${n > 1 ? "s" : ""}` : "empty";
}
$("#stdin").addEventListener("input", (e) => { S.input = e.target.value; updateStdinLabel(); scheduleCompile(); });
function loadExample(ex) {
  S.files = (ex.files && ex.files.length ? ex.files : [{ name: "main.c", source: ex.source }]).map((f) => ({ name: f.name, source: f.source }));
  S.fileIdx = 0; S.asmObj = "";
  S.input = ex.input || "";
  const si = $("#stdin"); if (si) { si.value = S.input; $("#stdinBox").open = !!S.input; updateStdinLabel(); }
  showFile();
}
$("#exampleSel").onchange = (e) => {
  const ex = S.examples[+e.target.value];
  if (ex) { loadExample(ex); compile(); }
};

function renderModeSeg() {
  const el = $("#modeSeg");
  el.innerHTML = [["rd", "Hand-written"], ["yacc", "Lex / Yacc"]].map(([v, l]) => `<button data-v="${v}" class="${S.mode === v ? "on" : ""}" data-tip="${v === "rd" ? "Our DFA lexer and recursive-descent parser (LL grammar)" : "Flex scanner and Bison LALR(1) parser (LR grammar)"}">${l}</button>`).join("");
  el.querySelectorAll("button").forEach((b) => b.addEventListener("click", () => {
    if (S.mode === b.dataset.v) return;
    S.mode = b.dataset.v; saveSettings(); renderModeSeg(); compile();
  }));
}

(async function boot() {
  loadSettings();
  renderModeSeg();
  renderRail(false);
  try {
    [S.grammar, S.examples] = await Promise.all([api("/api/grammar"), api("/api/examples")]);
  } catch (e) { S.examples = []; }
  $("#exampleSel").innerHTML = S.examples.map((x, i) => `<option value="${i}">${x.files && x.files.length > 1 ? "[" + x.files.length + " files] " : ""}${esc(x.title)}</option>`).join("");
  if (S.examples[0]) loadExample(S.examples[0]);
  else { S.files = [{ name: "main.c", source: "int main() {\n    printf(\"hello\\n\");\n    return 0;\n}\n" }]; showFile(); }
  compile();
})();
