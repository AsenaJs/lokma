"""tiers.py, after Baseline's core's judge.py. tiers.py <engine> <folder for the results> <programs with kind and tab>...: every program in the interpreter and with every function in Baseline at its first call. The two have to say the same.
A program that stops at a door in the interpreter is left out. TIERUP=1: the thresholds of JavaScriptCore and threads of their own instead of the first call. EVERY=n collects in front of every n-th birth, REFERENCE=<folder of another run of this engine>: its answers of the interpreter count, they are not asked for again. PROFILING=1 lets Baseline write profiles. table.tsv: the instructions that kept a text in the interpreter."""
import collections, os, subprocess, sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

engine, out = sys.argv[1], Path(sys.argv[2])
out.mkdir(parents=True, exist_ok=True)
programs = [line.split("\t")[1] for each in sys.argv[3:] for line in Path(each).read_text().split("\n") if "\t" in line and not line.split("\t")[1].startswith("@")]
(out / "list").write_text("\n".join(programs) + "\n")


def run(name, more):
    env = os.environ | {"ASAN_OPTIONS": "detect_stack_use_after_return=0:symbolize=0", "LIMIT_SECONDS": "100", "SAY": str(out / (name + ".say"))} | more
    if name == "interpreter":
        env.pop("BASELINE", None), env.pop("TIERUP", None), env.pop("SAY")
    (out / (name + ".say")).unlink(missing_ok=True)
    done = subprocess.run(["limited", "run", engine, "batch", "whole", str(out / "list")], capture_output=True, text=True, env=env)
    (out / (name + ".raw")).write_text(done.stdout + "\n--\n" + done.stderr)
    if done.returncode:
        print(name, "ended with", done.returncode, done.stderr[-300:])
    answers = {}
    for line in done.stdout.split("\n"):
        parts = line.split("\t", 2)
        if len(parts) == 3 and parts[0].isdigit() and parts[0] != "0":
            answers[int(parts[0])] = (parts[1], parts[2])
        elif parts[0] == "0":
            print(name + ":", parts[2])
    return answers


def remembered(folder):
    old = {p: i for i, p in enumerate((folder / "list").read_text().split("\n"), 1)}
    rows = dict((int(n), (kind, text)) for n, kind, text in (l.split("\t", 2) for l in (folder / "interpreter.raw").read_text().split("\n--\n")[0].split("\n") if l.count("\t") > 1 and l.split("\t")[0].isdigit()))
    return {i: rows[old[p]] for i, p in enumerate(programs, 1) if old.get(p) in rows}


reference = os.environ.get("REFERENCE")
if reference and (Path(reference) / "interpreter.raw").stat().st_mtime < Path(engine).stat().st_mtime:
    sys.exit("the answers of " + reference + " are older than the engine")
interpreter = remembered(Path(reference)) if reference else run("interpreter", {})
baseline = run("baseline", {} if os.environ.get("TIERUP") else {"BASELINE": os.environ.get("BASELINE", "0")})
count = collections.Counter()
for i, program in enumerate(programs, 1):
    a, b = interpreter.get(i), baseline.get(i)
    if a is None or a[0] == "door":
        count["no answer in the interpreter"] += 1
    elif a == b:
        count["the same"] += 1
    else:
        count["DIFFERENT"] += 1
        print(f"DIFFERENT\t{program[:170]}\t{a[1][:90]}\t{b and b[0]} {b and b[1][:160]}")
compiled = refused = size = 0
missing = collections.Counter()
for line in (out / "baseline.say").read_text().split("\n"):
    words = line.split()
    if words[:1] == ["BASELINE"]:
        compiled, refused, size = compiled + int(words[2]), refused + int(words[4]), size + int(words[6])
    elif words[:1] == ["MISSING"]:
        missing[words[1]] += int(words[2])
(out / "table.tsv").write_text("".join(f"{name}\t{n}\n" for name, n in missing.most_common()))
print(", ".join(f"{n} {what}" for what, n in count.most_common()), f"| {compiled} texts compiled, {size} bytes, {refused} refused:", " ".join(f"{name} {n}" for name, n in missing.most_common(12)))
sys.exit(1 if count["DIFFERENT"] else 0)
