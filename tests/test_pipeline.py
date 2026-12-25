"""Cross-file and diagnostic checks beyond the single-file reference suite."""
import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
BIN = ROOT / "compiler" / ("minic.exe" if os.name == "nt" else "minic")
EXAMPLES = ROOT / "examples"


def invoke(*args, cwd=None):
    result = subprocess.run([BIN, *args], cwd=cwd, capture_output=True,
                            text=True, timeout=30)
    if result.returncode != 0:
        raise AssertionError((args, result.returncode, result.stderr, result.stdout[:500]))
    return result.stdout


class PipelineTests(unittest.TestCase):
    def test_stops(self):
        for mode in ("rd", "yacc"):
            for pattern, phase in (("10*.c", "lexical"), ("11*.c", "syntax"),
                                   ("12*.c", "semantic"), ("14*.c", "runtime"),
                                   ("15*/*.c", "linker"), ("25*.c", "semantic")):
                with self.subTest(mode=mode, phase=phase, pattern=pattern):
                    data = json.loads(invoke("--json", "--mode", mode,
                                             *sorted(EXAMPLES.glob(pattern))))
                    self.assertEqual(data["stoppedAt"], phase)
                    self.assertTrue(any(d["phase"] == phase and d["severity"] == "error"
                                        for d in data["diagnostics"]))

    def test_separate_compilation(self):
        sources = sorted((EXAMPLES / "08_separate_compilation").glob("*.c"))
        for mode in ("rd", "yacc"):
            with self.subTest(mode=mode), tempfile.TemporaryDirectory() as work:
                run = json.loads(invoke("--json", "--mode", mode, *sources))["run"]
                self.assertTrue(run["outputMatches"])
                self.assertIn("sum of squares = 55", run["output"])
                invoke("--mode", mode, "-c", *sources, cwd=work)
                invoke("main.o", "mathlib.o", "-o", "prog", cwd=work)
                for name, kind in (("main.o", 1), ("mathlib.o", 1), ("prog", 2)):
                    header = (Path(work) / name).read_bytes()[:20]
                    self.assertEqual(header[:6], b"\x7fELF\x01\x01")
                    self.assertEqual(header[16:], bytes([kind, 0, 243, 0]))
                self.assertIn(run["output"].strip(), invoke("--exec", "prog", cwd=work))


if __name__ == "__main__":
    unittest.main()
