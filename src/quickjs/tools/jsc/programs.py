#!/usr/bin/env python3
"""Runs the programs of tests/jsc/programs in all tiers: interpreter, Baseline, DFG and FTL of one engine have to say the same.

    programs.py <folder of build.py> [quick | all | <list>...]     quick: core, hot, loops, found, below a minute

Two lists run beside each other (JOBS=1: one). EVERY=n: a collection at every nth birth. THREADS=1 WAIT=1: with compiler threads. VALIDATE=0: without the validators of the graphs.
"""
import concurrent.futures, os, re, subprocess, sys
from pathlib import Path

here = Path(__file__).resolve().parents[2] / "tests/jsc"
folder, asked = Path(sys.argv[1]).resolve(), sys.argv[2:] or ["quick"]
lists = sorted(f.stem for f in (here / "programs").glob("*.txt"))
wanted = [l for l in lists if "all" in asked or l in asked or "quick" in asked and l in ("core", "hot", "loops", "found")]
wanted or sys.exit(f"lists: {' '.join(lists)}")


PART = int(os.environ.get("PART", 100))
"""So many programs run in one start: a longer list would reach the limit of time, and its last rows would look wrong."""


def parts(name):
    rows = (here / "programs" / f"{name}.txt").read_text().rstrip("\n").split("\n")
    if len(rows) <= PART:
        return [(name, here / "programs" / f"{name}.txt", 0)]
    made = []
    for n in range(0, len(rows), PART):
        file = folder / "parts" / f"{name}-{n // PART}.txt"
        file.parent.mkdir(exist_ok=True)
        file.write_text("\n".join(rows[n:n + PART]) + "\n")
        made.append((f"{name}-{n // PART}", file, n))
    return made


def judge(part):
    name, rows, first = part
    env = {"VALIDATE": "1", "ROWS": "0", "SHOW": "5", "LIMIT_SECONDS": "100"} | os.environ
    done = subprocess.run([sys.executable, str(here / "ftl/judge.py"), str(folder / "first"), str(folder / "programs" / name), str(rows)], capture_output=True, text=True, env=env)
    said = done.stdout.strip().split("\n")
    right = re.match(r"(\d+) right", said[-1])
    return f"{name} (from row {first + 1})" if first else name, right and " WRONG" not in said[-1] and not done.returncode, said


wrong = False
with concurrent.futures.ThreadPoolExecutor(int(os.environ.get("JOBS", 2))) as pool:
    for name, good, said in pool.map(judge, [p for l in wanted for p in parts(l)]):
        wrong |= not good
        print(f"{'ok    ' if good else 'WRONG '} {name}: {said[-1][:160]}", flush=True)
        if not good:
            print("\n".join(l[:300] for l in said[:-1][-6:]))
sys.exit(wrong)
