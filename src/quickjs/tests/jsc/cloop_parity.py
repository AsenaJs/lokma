import os
from pathlib import Path
import subprocess
import sys

here = Path(__file__).resolve().parent
out, fast = map(Path, sys.argv[1:])
limited = Path(os.environ["LOKMA"]) / "tools/limited"
env = {k: v for k, v in os.environ.items() if k not in ("BASELINE", "DFG", "FTL", "TIERUP", "REGEXP_CODE")}
env["ASAN_OPTIONS"] = "detect_stack_use_after_return=0:allocator_may_return_null=1"
env["LIMIT_SECONDS"] = "300"


def run(engine, path, count):
    result = subprocess.run([limited, "run", engine, "batch", "whole", path], env=env, check=True, stdout=subprocess.PIPE)
    (engine.parent / (path.name + ".out")).write_bytes(result.stdout)
    rows = {}
    for line in result.stdout.split(b"\n"):
        if not line or line.startswith(b"0\tcounted\t"):
            continue
        number, status, answer = line.split(b"\t", 2)
        if int(number) in rows:
            raise ValueError(line)
        rows[int(number)] = status, answer
    if set(rows) != set(range(1, count + 1)):
        raise ValueError(f"incomplete batch {path}")
    return rows


failures = compared = 0
for file in sorted((here / "programs").glob("*.txt")):
    programs = [line.split(b"\t")[1] for line in file.read_bytes().split(b"\n") if b"\t" in line]
    path = out / file.name
    path.write_bytes(b"\n".join(programs) + b"\n")
    expected = run(fast, path, len(programs))
    actual = run(out / "first", path, len(programs))
    matched = skipped = 0
    for i, answer in sorted(expected.items()):
        if answer[0] != b"ran":
            skipped += 1
        elif actual[i] == answer:
            matched += 1
        else:
            print(file.name, i, answer[0], answer[1][:160], actual[i][0], actual[i][1][:160])
            failures += 1
    compared += len(programs) - skipped
    print(file.name, matched, "matched,", skipped, "without LLInt answer,", len(programs), "total", flush=True)
if not compared:
    sys.exit("no programs compared against LLInt")
sys.exit(bool(failures))
