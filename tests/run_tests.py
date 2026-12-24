#!/usr/bin/env python3
"""FR-16: every program in tests/ must produce exactly the output gcc's program produces,
with both front ends, both register allocators, few registers and no optimisation."""
import json, os, subprocess, sys, tempfile
HERE = os.path.dirname(os.path.abspath(__file__))
MINIC = os.path.join(HERE, '..', 'compiler', 'minic')
CONFIGS = [('rd', []), ('yacc', ['--mode', 'yacc']), ('linear-scan', ['--alloc', 'ls']), ('K=3', ['-K', '3']), ('-O0', ['-O0'])]

def gcc_run(src, inp):
    exe = os.path.join(tempfile.gettempdir(), 'minic_ref_' + os.path.basename(src)[:-2])
    r = subprocess.run(['gcc', '-w', '-Wno-parentheses', '-O0', '-fsigned-char', '-o', exe, src, '-lm'], capture_output=True, text=True)
    if r.returncode: return None, 'gcc failed: ' + r.stderr
    p = subprocess.run([exe], input=inp, capture_output=True, text=True, timeout=10)
    return (p.stdout, p.returncode & 0xff), None

def minic_run(src, args):
    p = subprocess.run([MINIC, '--json', *args, src], capture_output=True, text=True, timeout=60)
    j = json.loads(p.stdout)
    errs = [d for d in j.get('diagnostics', []) if d.get('severity') == 'error']
    run = j.get('run') or {}
    return j, errs, run

def main():
    only = sys.argv[1:]
    files = sorted(f for f in os.listdir(HERE) if f.endswith('.c') and (not only or any(o in f for o in only)))
    fails = 0; total = 0
    for f in files:
        src = os.path.join(HERE, f)
        inp = open(src[:-2] + '.in').read() if os.path.exists(src[:-2] + '.in') else ''
        ref, err = gcc_run(src, inp)
        if err: print('FAIL', f, err); return 1
        for name, args in CONFIGS:
            total += 1
            j, errs, run = minic_run(src, args)
            got = (run.get('output'), (run.get('exit', -1)) & 0xff)
            ok = not errs and not run.get('error') and got == ref and run.get('outputMatches')
            if not ok:
                fails += 1
                print('FAIL %-28s %-12s' % (f, name), (errs[:2] if errs else run.get('error') or run.get('irError') or ('vm differs' if got == ref else 'output differs')))
                if got != ref and not errs:
                    import difflib
                    for l in list(difflib.unified_diff(ref[0].splitlines(), (got[0] or '').splitlines(), 'gcc', 'minic', lineterm=''))[:12]: print('      ', l)
                    if got[1] != ref[1]: print('       exit', ref[1], 'vs', got[1])
    print('%d / %d runs match gcc' % (total - fails, total))
    return 1 if fails else 0

if __name__ == '__main__':
    sys.exit(main())
