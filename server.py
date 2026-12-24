#!/usr/bin/env python3
"""
Compiler Studio - local web server
-----------------------------------
Serves the front end (web/) and runs the Lex/Yacc compiler (compiler/minic)
for every request.  Only the Python standard library is used.

    python server.py            ->  http://localhost:8000
    python server.py 9000       ->  another port

OSPP Engine: each compilation runs as a separate child process with a
wall-clock timeout (and, on Linux/macOS, CPU-time and memory limits), so a
bad program can never hang or crash the server.
"""
import json
import os
import re
import subprocess
import sys
import tempfile
import time
import webbrowser
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer

ROOT = os.path.dirname(os.path.abspath(__file__))
WEB = os.path.join(ROOT, "web")
COMP = os.path.join(ROOT, "compiler")
EXAMPLES = os.path.join(ROOT, "examples")
BIN = os.path.join(COMP, "minic.exe" if os.name == "nt" else "minic")
TIMEOUT = 10  # seconds per compilation

try:
    import resource  # not available on Windows

    def limits():
        resource.setrlimit(resource.RLIMIT_CPU, (8, 8))
        # Darwin rejects this address-space cap. Keep CPU and wall limits.
        if sys.platform.startswith("linux"):
            resource.setrlimit(resource.RLIMIT_AS, (1 << 30, 1 << 30))
except ImportError:  # pragma: no cover
    limits = None


def read(path):
    with open(path, encoding="utf-8", errors="replace") as f:
        return f.read()


# ---------------------------------------------------------------- grammar info
def yacc_rules(text):
    """Split the rules section of parser.y into productions, in Bison's numbering
    order (rule 1 is the first alternative written; rule 0 is Bison's $accept)."""
    text = re.sub(r"/\*.*?\*/", lambda m: " " * len(m.group(0)), text, flags=re.S)
    rules, i, n = [], 0, len(text)
    lhs, rhs, action = None, [], ""

    def flush():
        if lhs is not None:
            rules.append({"lhs": lhs, "rhs": " ".join(rhs) or "%empty", "action": action.strip()})

    while i < n:
        c = text[i]
        if c.isspace():
            i += 1
            continue
        if c == "{":
            depth, j = 0, i
            while j < n:
                ch = text[j]
                if ch in "\"'":
                    q = ch
                    j += 1
                    while j < n and text[j] != q:
                        j += 2 if text[j] == "\\" else 1
                elif ch == "{":
                    depth += 1
                elif ch == "}":
                    depth -= 1
                    if depth == 0:
                        break
                j += 1
            action = text[i:j + 1]
            i = j + 1
            continue
        if c == "'":
            j = text.index("'", i + 1)
            rhs.append(text[i:j + 1])
            i = j + 1
            continue
        if c == "|":
            flush()
            rhs, action = [], ""
            i += 1
            continue
        if c == ";":
            flush()
            lhs, rhs, action = None, [], ""
            i += 1
            continue
        m = re.match(r"%?[A-Za-z_][A-Za-z0-9_]*", text[i:])
        if m:
            word = m.group(0)
            j = i + len(word)
            k = j
            while k < n and text[k] in " \t\r\n":
                k += 1
            if k < n and text[k] == ":" and lhs is None:
                lhs, rhs, action = word, [], ""
                i = k + 1
                continue
            if word == "%prec":
                m2 = re.match(r"\s*\S+", text[j:])
                i = j + len(m2.group(0))
                continue
            if word != "%empty":
                rhs.append(word)
            i = j
            continue
        i += 1
    for k, r in enumerate(rules):
        r["n"] = k + 1
    return rules


def marked_blocks(path, tag):
    """Code between  //@<tag> name  and  //@end  markers, keyed by name."""
    code = read(path)
    out = {}
    for m in re.finditer(r"[ \t]*//@" + tag + r" (\S+)\n(.*?)[ \t]*//@end", code, re.S):
        lines = m.group(2).rstrip("\n").split("\n")
        indent = min((len(l) - len(l.lstrip()) for l in lines if l.strip()), default=0)
        out[m.group(1)] = "\n".join(l[indent:] for l in lines)
    return out


_grammar_cache = None


def grammar_info():
    """Both front ends: the Yacc grammar (rules, actions, LALR states, Lex rules)
    and the hand-written LL grammar (rules and the C++ function of each rule)."""
    global _grammar_cache
    if _grammar_cache:
        return _grammar_cache
    out = {"rules": [], "states": {}, "lex": [], "yacc": "", "lexSpec": "", "yaccRules": [], "rd": None, "rdCode": {}, "scanCode": {}}
    rep_path = os.path.join(COMP, "build", "parser.output")
    if os.path.exists(rep_path):
        rep = read(rep_path)
        conflicts = re.findall(r"^State \d+ conflicts: (.*)$", rep, re.M)
        out["conflicts"] = sum(int(n) for line in conflicts for n in re.findall(r"\d+", line))
        gram = rep.split("\n\nTerminals")[0]
        lhs = None
        for line in gram.splitlines():
            m = re.match(r"\s*(\d+)\s+(\S+):\s*(.*)$", line)
            m2 = re.match(r"\s*(\d+)\s+\|\s*(.*)$", line)
            if m:
                lhs = m.group(2)
                out["rules"].append({"n": int(m.group(1)), "lhs": lhs, "rhs": m.group(3).strip()})
            elif m2 and lhs:
                out["rules"].append({"n": int(m2.group(1)), "lhs": lhs, "rhs": m2.group(2).strip()})
        for block in re.split(r"\n(?=State \d+\n)", rep):
            m = re.match(r"State (\d+)\n", block)
            if not m:
                continue
            items, actions = [], []
            for line in block.splitlines()[1:]:
                s = line.strip()
                if not s:
                    continue
                if re.match(r"^\d+ ", s) or s.startswith("|"):
                    items.append(s)
                else:
                    actions.append(re.sub(r"\s+", " ", s))
            out["states"][m.group(1)] = {"items": items, "actions": actions}
    y = read(os.path.join(COMP, "src", "parser.y"))
    parts = y.split("%%")
    out["yacc"] = parts[1].strip() if len(parts) > 1 else y
    out["yaccRules"] = yacc_rules(parts[1]) if len(parts) > 1 else []
    l = read(os.path.join(COMP, "src", "lexer.l"))
    lparts = l.split("%%")
    out["lexSpec"] = lparts[1].strip() if len(lparts) > 1 else l
    spec_lines = out["lexSpec"].splitlines()
    for idx, line in enumerate(spec_lines):
        m = re.match(r"^(\S.*?)\s{2,}\{\s*(.*?)\s*\}?\s*$", line)
        if m and not line.startswith(" "):
            act = m.group(2)
            if act.startswith("/*"):            # a multi-line action: take the following lines
                act = " ".join(x.strip() for x in spec_lines[idx + 1:idx + 7]).split("}  ")[0]
            t = re.search(r'tok\([^,]+,\s*"(\w+)",\s*"(\w+)"\)', act)
            if "intTok" in act or "floatTok" in act:
                t = None
                out["lex"].append({"re": m.group(1), "token": "INT_LITERAL" if "intTok" in act else "FLOAT_LITERAL", "cls": "literal", "action": act.strip()})
                continue
            token = t.group(2) if t else ("error" if "Error" in act else ("skip" if act.strip() in ("", "}") else ""))
            if "keywordTable" in act:
                token = "keyword or IDENTIFIER"
            out["lex"].append({"re": m.group(1), "token": token, "cls": t.group(1) if t else "", "action": act.strip()})
    out["rdCode"] = marked_blocks(os.path.join(COMP, "src", "hand_parser.cpp"), "rule")
    out["scanCode"] = marked_blocks(os.path.join(COMP, "src", "hand_lexer.cpp"), "scan")
    if ensure_binary() is None:
        try:
            p = subprocess.run([BIN, "--grammar", "--json"], capture_output=True, timeout=20)
            out["rd"] = json.loads(p.stdout.decode("utf-8", errors="replace"))
        except Exception:
            out["rd"] = None
    _grammar_cache = out
    return out


def first_comment(src, default):
    first = src.splitlines()[0] if src else ""
    return first[2:].strip() if first.startswith("//") else default


def examples():
    """Single-file examples (x.c) and multi-file programs (a folder of .c files)."""
    res = []
    if os.path.isdir(EXAMPLES):
        for name in sorted(os.listdir(EXAMPLES)):
            path = os.path.join(EXAMPLES, name)
            if name.endswith(".c"):
                src = read(path)
                inp = os.path.join(EXAMPLES, name[:-2] + ".in")
                res.append({"file": name, "title": first_comment(src, name), "source": src,
                            "input": read(inp) if os.path.exists(inp) else "",
                            "files": [{"name": "main.c" if name[0].isdigit() else name, "source": src}]})
            elif os.path.isdir(path):
                cs = sorted(f for f in os.listdir(path) if f.endswith(".c"))
                cs.sort(key=lambda f: (f != "main.c", f))          # main.c first
                if not cs:
                    continue
                files = [{"name": f, "source": read(os.path.join(path, f))} for f in cs]
                res.append({"file": name + "/", "title": first_comment(files[0]["source"], name), "source": files[0]["source"],
                            "files": files})
    return res


SOURCES = ["build/parser.cpp", "build/lexer.cpp", "src/preprocess.cpp", "src/hand_lexer.cpp", "src/hand_parser.cpp", "src/grammar.cpp",
           "src/semantic.cpp", "src/irgen.cpp", "src/analysis.cpp", "src/codegen.cpp", "src/vm.cpp",
           "src/isa.cpp", "src/assembler.cpp", "src/elf.cpp", "src/linker.cpp", "src/loader.cpp", "src/cpu.cpp",
           "src/compile.cpp", "src/threads_win32.cpp", "src/main.cpp"]


def ensure_binary():
    """Build the compiler with g++ if the executable is missing. Returns an error message or None."""
    if os.path.exists(BIN):
        return None
    import shutil
    gpp = shutil.which("g++") or shutil.which("clang++")
    if not gpp:
        if os.name == "nt":
            return ("compiler\\minic.exe is missing. Install MinGW g++ "
                    "and run build.bat.")
        return "The compiler is not built and g++ was not found. Install g++ and run:  cd compiler && make"
    print("Building the compiler with %s ..." % gpp)
    cmd = [gpp, "-std=gnu++17", "-O2", "-Isrc", "-Ibuild", "-o", BIN] + SOURCES + ["-pthread"]
    p = subprocess.run(cmd, cwd=COMP, capture_output=True, text=True)
    if p.returncode != 0:
        return "Building the compiler failed:\n" + (p.stderr or p.stdout)[-1500:]
    print("Built", BIN)
    return None


def run_minic(args, timeout=TIMEOUT):
    """Run the compiler as a separate child process (OSPP: isolation + time limit)."""
    err = ensure_binary()
    if err:
        return {"fatal": err}
    t0 = time.time()
    try:
        kw = {"preexec_fn": limits} if limits and os.name != "nt" else {}
        p = subprocess.run([BIN] + args, capture_output=True, timeout=timeout, **kw)
        wall = (time.time() - t0) * 1000
        if p.returncode not in (0, 1) and not p.stdout:
            return {"fatal": "The compiler process stopped unexpectedly (exit code %d). %s" % (p.returncode, p.stderr.decode(errors="replace")[:400])}
        data = json.loads(p.stdout.decode("utf-8", errors="replace"))
        data["process"] = {"wallMs": round(wall, 2), "exit": p.returncode, "timeout": timeout}
        return data
    except subprocess.TimeoutExpired:
        return {"fatal": "The compiler was stopped after %d seconds (time limit)." % timeout}
    except PermissionError:
        return {"fatal": "Permission denied starting %s. Check file permissions and rebuild locally." % BIN}
    except OSError as e:
        return {"fatal": "Could not start the compiler (%s). Check that compiler\\minic.exe exists and is not blocked by an antivirus." % e}
    except json.JSONDecodeError as e:
        return {"fatal": "The compiler produced output that is not valid JSON: %s" % e}


def option_args(req):
    args = ["--json", "--mode", "yacc" if req.get("mode") == "yacc" else "rd",
            "-K", str(int(req.get("K", 6))), "--alloc", "ls" if req.get("alloc") == "ls" else "gc",
            "--steps", str(int(req.get("steps", 2000000))), "--time", str(int(req.get("timeMs", 5000))),
            "--stack", str(int(req.get("stackKB", 1024)))]
    if req.get("optimise") is False:
        args.append("-O0")
    return args


SAFE = re.compile(r"^[A-Za-z_][A-Za-z0-9_]{0,40}\.c$")


def compile_files(files, **req):
    """Compile a program made of one or more C files. Each file is compiled and
    assembled separately; the compiler then links the object files together."""
    if not files:
        files = [{"name": "main.c", "source": ""}]
    if len(files) > 8:
        return {"fatal": "At most 8 source files."}
    names = set()
    for f in files:
        n = str(f.get("name", ""))
        if not SAFE.match(n):
            return {"fatal": "File name '%s' is not allowed: use letters, digits and _ and end with .c" % n}
        if n in names:
            return {"fatal": "Two files are called '%s'." % n}
        names.add(n)
    d = tempfile.mkdtemp(prefix="minic_")
    try:
        paths = []
        for f in files:
            p = os.path.join(d, f["name"])
            with open(p, "w", encoding="utf-8") as fh:
                fh.write(str(f.get("source", "")))
            paths.append(p)
        extra = []
        if req.get("input"):
            ip = os.path.join(d, "stdin.txt")
            with open(ip, "w", encoding="utf-8") as fh:
                fh.write(str(req["input"])[:100000])
            extra = ["--input-file", ip]
        else:
            extra = ["--input", ""]                     # no input: do not pick up a stray x.in
        return run_minic(option_args(req) + extra + paths)
    finally:
        import shutil
        shutil.rmtree(d, ignore_errors=True)


def compile_source(source, **req):
    return compile_files([{"name": "main.c", "source": source}], **req)


class Handler(SimpleHTTPRequestHandler):
    def __init__(self, *a, **kw):
        super().__init__(*a, directory=WEB, **kw)

    def log_message(self, fmt, *args):
        sys.stderr.write("  %s  %s\n" % (time.strftime("%H:%M:%S"), fmt % args))

    def send_json(self, obj, code=200):
        body = json.dumps(obj).encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        if self.path == "/api/grammar":
            return self.send_json(grammar_info())
        if self.path == "/api/examples":
            return self.send_json(examples())
        return super().do_GET()

    def do_POST(self):
        if self.path not in ("/api/compile", "/api/batch", "/api/kpi"):
            return self.send_json({"fatal": "unknown endpoint"}, 404)
        n = int(self.headers.get("Content-Length", 0))
        if n > 400000:
            return self.send_json({"fatal": "Source file is too large (limit 200 KB)."}, 413)
        try:
            req = json.loads(self.rfile.read(n) or b"{}")
        except json.JSONDecodeError:
            return self.send_json({"fatal": "Request body is not valid JSON."}, 400)
        try:
            if self.path == "/api/batch":
                jobs = ",".join(str(int(j)) for j in req.get("jobs", [1, 2, 4]))
                res = run_minic(option_args(req) + ["--batch", EXAMPLES, "--jobs", jobs], timeout=180)
            elif self.path == "/api/kpi":
                res = run_minic(option_args(req) + ["--kpi", EXAMPLES], timeout=300)
            else:
                opts = {k: v for k, v in req.items() if k not in ("source", "files")}
                if isinstance(req.get("files"), list):
                    res = compile_files(req["files"], **opts)
                else:
                    res = compile_source(req.get("source", ""), **opts)
        except Exception as e:  # report instead of dropping the connection
            res = {"fatal": "The server hit an unexpected error: %r. See the terminal window for details." % e}
            import traceback; traceback.print_exc()
        self.send_json(res)


def main():
    nums = [a for a in sys.argv[1:] if a.isdigit()]
    port = int(nums[0]) if nums else 8000
    srv = ThreadingHTTPServer(("127.0.0.1", port), Handler)
    err = ensure_binary()
    if err:
        print("WARNING:", err)
    else:
        test = compile_source("int main() { return 0; }")
        if test.get("fatal"):
            print("WARNING: the compiler could not run:\n  " + test["fatal"])
        else:
            print("Compiler check passed (%s)" % os.path.basename(BIN))
    url = "http://localhost:%d" % port
    print("Compiler Studio running at %s   (Ctrl+C to stop)" % url)
    if "--no-browser" not in sys.argv:
        try:
            webbrowser.open(url)
        except Exception:
            pass
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        print("\nstopped")


if __name__ == "__main__":
    main()
