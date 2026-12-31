"""numbers.py <core/first of a build for numbers> <folder> [part of a name]: ten small loads in the interpreter, Baseline, DFG and the stock bun, on one core (CORE=, 5). Each load runs with TURNS and with three times as many
turns; what is said is the difference divided by the turns, so start and compiles fall away. ROUNDS= times (5), the smallest counts. All four have to say the same. Thresholds and compiler threads are JavaScriptCore's."""
import os, re, subprocess, sys
from pathlib import Path
here, engine, out = Path(__file__).resolve().parent, str(Path(sys.argv[1]).resolve()), Path(sys.argv[2]).resolve()
only, core, rounds = sys.argv[3] if len(sys.argv) > 3 else "", os.environ.get("CORE", "5"), int(os.environ.get("ROUNDS", "5"))
out.mkdir(parents=True, exist_ok=True)
subprocess.run(["limited", "free", "clang", "-O2", "-o", str(out / "count"), str(here / "count.c")], check=True)
TIERS = {"interpreter": {}, "bun, interpreter": {"BUN_JSC_useJIT": "0"}, "Baseline": {"TIERUP": "1"}, "bun, Baseline": {"BUN_JSC_useDFGJIT": "0"}, "DFG": {"TIERUP": "1", "DFG": "own", "THREADS": "1"},
         "bun, DFG": {"BUN_JSC_useFTLJIT": "0"}, "bun": {}}
TURNS = {"interpreter": 150, "bun, interpreter": 300, "Baseline": 600, "bun, Baseline": 600, "DFG": 6000, "bun, DFG": 6000, "bun": 6000}


def measure(tier, source, turns):
    more = TIERS[tier]
    env = {k: v for k, v in os.environ.items() if k not in ("BASELINE", "DFG", "TIERUP", "THREADS", "DFGNOTES")} | more | {"COUNT": str(out / "counted"), "LIMIT_SECONDS": "30"}
    text = source.replace("TURNS", str(turns))
    if tier.startswith("bun"):
        file = out / "load.js"
        file.write_text(text + "console.log(out)\n")
        command = ["bun", str(file)]
    else:
        command = [engine, "whole", text]
    done = subprocess.run(["limited", "run", "taskset", "-c", core, str(out / "count"), *command], capture_output=True, text=True, env=env)
    a, b, ms = (out / "counted").read_text().split()
    return done.stdout.strip().split("\n")[0], int(a), int(b), float(ms)


print("load                 " + "".join(f"{t:>19}" for t in TIERS) + "     instructions and cycles for one turn")
for load in sorted((here / "loads").glob("*.js")):
    if only not in load.name:
        continue
    cells, answers = [], {}
    for tier in TIERS:
        n, best = TURNS[tier], {}
        for turns in (n, 3 * n):
            rows = [measure(tier, load.read_text(), turns) for _ in range(rounds)]
            best[turns] = [min(r[i] for r in rows) for i in (1, 2, 3)]
        answers[tier] = measure(tier, load.read_text(), 777)[0]
        cells.append([(best[3 * n][i] - best[n][i]) / (2 * n) for i in range(3)])
    print(f"{load.stem:21}" + "".join(f"{c[0]:>10,.0f}{c[1]:>9,.0f}" for c in cells) + ("" if len(set(answers.values())) == 1 else f"  ANSWERS DIFFER {answers}"), flush=True)
    with open(out / "numbers.tsv", "a") as to:
        to.write("\t".join([load.stem, *(f"{x:.1f}" for c in cells for x in c)]) + "\n")
