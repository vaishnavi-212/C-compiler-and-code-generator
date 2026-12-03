"""Build a single self-contained HTML preview of Compiler Studio with precomputed results.
   python tools/build_demo.py   ->  dist/compiler-studio-preview.html"""
import json, os, sys
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, ROOT)
import server

grammar = server.grammar_info()
examples = server.examples()
FRONT = ("parse", "cst", "tokens", "tokenClasses", "lexStore", "ast", "astStats", "symbols")
results = []
for ex in examples:
    Ks = range(2, 12) if ex["file"].startswith("05") else [6]
    for mode in ("rd", "yacc"):
        for alloc in ("gc", "ls"):
            for K in Ks:
                r = server.compile_source(ex["source"], mode=mode, alloc=alloc, K=K)
                P = r.get("parse")
                if isinstance(P, dict) and len(P.get("steps", [])) > 400:
                    P["steps"] = P["steps"][:400]; P["truncated"] = True
                if not (K == 6 and alloc == "gc"):   # the front end does not depend on K or alloc: keep it once
                    for key in FRONT:
                        r.pop(key, None)
                    r["sharedFront"] = True
                results.append({"source": ex["source"], "mode": mode, "alloc": alloc, "K": K, "result": r})
batch = {}
for mode in ("rd", "yacc"):
    batch[mode] = server.run_minic(server.option_args({"mode": mode}) + ["--batch", server.EXAMPLES, "--jobs", "1,2,4"], timeout=180)
kpi = server.run_minic(server.option_args({}) + ["--kpi", server.EXAMPLES], timeout=300)
demo = {"grammar": grammar, "examples": examples, "results": results, "batch": batch, "kpi": kpi}
web = os.path.join(ROOT, "web")
html = open(os.path.join(web, "index.html"), encoding="utf-8").read()
css = open(os.path.join(web, "app.css"), encoding="utf-8").read()
js = open(os.path.join(web, "app.js"), encoding="utf-8").read()
data = json.dumps(demo, separators=(",", ":")).replace("</", "<\\/")
import re
light = re.search(r':root\[data-theme="light"\] \{(.*?)\n\}', css, re.S).group(1)
css += "\n@media (prefers-color-scheme: light) { :root:not([data-theme=\"dark\"]) {" + light + "\n} }\n"
html = html.replace('<link rel="stylesheet" href="app.css">', "<style>\n" + css + "\n</style>")
html = html.replace('<script src="app.js"></script>', "<script>window.DEMO=" + data + ";</script>\n<script>\n" + js + "\n</script>")
# the artifact host adds its own document skeleton: keep only head content + body content
art = re.sub(r"<!doctype html>\s*<html[^>]*>\s*<head>\s*", "", html)
art = art.replace("</head>\n<body>", "").replace("</body>\n</html>", "")
art = re.sub(r'<meta charset="utf-8">\s*<meta name="viewport"[^>]*>\s*', "", art)
os.makedirs(os.path.join(ROOT, "dist"), exist_ok=True)
open(os.path.join(ROOT, "dist", "artifact.html"), "w", encoding="utf-8").write(art)
out = os.path.join(ROOT, "dist", "compiler-studio-preview.html")
open(out, "w", encoding="utf-8").write(html)
print(out, len(html) // 1024, "KB")
