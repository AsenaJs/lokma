import contextlib
import io
import os
from pathlib import Path
import runpy
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch


class TierChecks(unittest.TestCase):
    def check(self, outputs, status, code=0):
        with tempfile.TemporaryDirectory() as work:
            inputs = Path(work) / "inputs"
            inputs.write_text("constant\t1\t1\nother\t2\n")
            seen = []

            def launch(args, env, **kwargs):
                tier = next((t for t in ("FTL", "DFG", "BASELINE") if t in env), "interpreter")
                seen.append(tier)
                result = outputs.get(tier, "1\tran\t1\n2\tran\t2\n")
                return subprocess.CompletedProcess(args, code if tier == "FTL" else 0, result, "")

            script = Path(__file__).with_name("judge.py")
            with patch.object(sys, "argv", [str(script), "engine", work, str(inputs)]), patch.dict(os.environ, {"ANEW": "1"}, clear=True), patch.object(subprocess, "run", launch), contextlib.redirect_stdout(io.StringIO()), self.assertRaises(SystemExit) as ended:
                runpy.run_path(str(script))
            self.assertEqual(ended.exception.code, status)
            self.assertEqual(seen, ["interpreter", "BASELINE", "DFG", "FTL"])

    def test_complete(self):
        self.check({}, 0)

    def test_failed_process_after_last_result(self):
        self.check({}, 1, 124)

    def test_one_bad_tier(self):
        for tier in ("interpreter", "BASELINE", "DFG", "FTL"):
            with self.subTest(tier=tier):
                self.check({tier: "1\tran\t1\n2\tran\t3\n"}, 1)
                self.check({tier: "1\tran\t1\n"}, 1)

    def test_unanimous_failure(self):
        for line in ("1\tran\t0", "1\tcrash\tsignal 11", "1\tdoor\tmissing", "1\tslow\tno end"):
            with self.subTest(line=line):
                self.check(dict.fromkeys(("interpreter", "BASELINE", "DFG", "FTL"), line + "\n2\tran\t2\n"), 1)


if __name__ == "__main__":
    unittest.main()
