#!/usr/bin/env python3
"""FR-17: robustness. Random mutations of the test programs (deleted, inserted and
swapped characters, cut-off files, duplicated lines) must never crash the compiler:
every run ends with a normal exit code and valid JSON listing the errors."""
import json, os, random, subprocess, sys
HERE = os.path.dirname(os.path.abspath(__file__))
MINIC = os.path.join(HERE, '..', 'compiler', 'minic')
random.seed(int(sys.argv[1]) if len(sys.argv) > 1 else 2026)
N = int(sys.argv[2]) if len(sys.argv) > 2 else 200
srcs = [open(os.path.join(HERE, f)).read() for f in sorted(os.listdir(HERE)) if f.endswith('.c')]
noise = list("{}()[];,+-*/%&|^~!<>=?:.'\"#\\@$ \n") + ['int ', 'struct ', '->', '++', 'if', 'else', 'while', 'for', 'return', 'case', '0x', '1e', '/*', '*/', '"', "'"]
def mutate(s):
    s = list(s)
    for _ in range(random.randint(1, 6)):
        if not s: break
        k = random.randrange(len(s)); op = random.random()
        if op < 0.3: del s[k]
        elif op < 0.6: s.insert(k, random.choice(noise))
        elif op < 0.75: j = random.randrange(len(s)); s[k], s[j] = s[j], s[k]
        elif op < 0.85: s = s[:k]
        else:
            t = ''.join(s).split('\n'); i = random.randrange(len(t)); t.insert(i, t[i]); s = list('\n'.join(t))
    return ''.join(s)
bad = 0; stats = {'ok': 0, 'errors': 0}
for i in range(N):
    m = mutate(random.choice(srcs))
    mode = ['rd', 'yacc'][i % 2]
    try:
        p = subprocess.run([MINIC, '--json', '--mode', mode, '--steps', '200000'], input=m, capture_output=True, text=True, timeout=30)
        j = json.loads(p.stdout)
        if p.returncode not in (0, 1): raise RuntimeError('exit code %d' % p.returncode)
        stats['errors' if any(d['severity'] == 'error' for d in j['diagnostics']) else 'ok'] += 1
    except Exception as e:
        bad += 1
        open(os.path.join('/tmp', 'fuzz_crash_%d.c' % i), 'w').write(m)
        print('CRASH', i, mode, e)
print('%d mutants, %d crashes (%d compiled cleanly, %d reported errors)' % (N, bad, stats['ok'], stats['errors']))
sys.exit(1 if bad else 0)
