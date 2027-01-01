"""tiers.py, after Baseline's core's judge.py. tiers.py <engine> <folder for the results> <programs with kind and tab>...: every program in the interpreter and with every function in Baseline at its first call. The two have to say the same.
A program that stops at a door in the interpreter is left out. TIERUP=1: the thresholds of JavaScriptCore and threads of their own instead of the first call. EVERY=n collects in front of every n-th birth, REFERENCE=<folder of another run of this engine>: its answers of the interpreter count, they are not asked for again. PROFILING=1 lets Baseline write profiles. table.tsv: the instructions that kept a text in the interpreter."""
import collections, os, subprocess, sys
from pathlib import Path

engine, out = sys.argv[1], Path(sys.argv[2])
out.mkdir(parents=True, exist_ok=True)
strict = sys.argv[3:4] == ["--strict"]
inputs = sys.argv[4:] if strict else sys.argv[3:]
programs = []
for each in inputs:
    source = Path(each)
    for number, line in enumerate(source.read_text().split("\n"), 1):
        if not line:
            continue
        kind, tab, program = line.partition("\t")
        if not kind or not tab or not program:
            if strict:
                sys.exit(f"{each}:{number}: malformed program")
            continue
        if program.startswith("@"):
            path = source.parent / program[1:]
            if not path.is_file():
                sys.exit(f"{each}:{number}: missing program {path}")
            program = "@" + os.path.relpath(path, out)
        programs.append(program)
if not programs:
    sys.exit("no programs to compare")
if os.environ.get("REFERENCE") and Path(os.environ["REFERENCE"]).resolve() == out.resolve():
    sys.exit("the reference must be a different directory")
(out / "interpreter.raw").unlink(missing_ok=True)
(out / "list").write_text("\n".join(programs) + "\n")


def answers(name, output, total):
    rows = {}
    for line in output.split("\n"):
        if not line:
            continue
        parts = line.split("\t", 2)
        if len(parts) != 3 or not parts[0].isdecimal():
            sys.exit(f"{name}: malformed result {line!r}")
        index = int(parts[0])
        if index == 0 and parts[1] == "counted":
            print(name + ":", parts[2])
            continue
        if not 1 <= index <= total or index in rows:
            sys.exit(f"{name}: unexpected row {index}")
        if parts[1] not in ("ran", "threw", "door"):
            sys.exit(f"{name}: row {index} ended with {parts[1]} {parts[2]}")
        rows[index] = tuple(parts[1:])
    if len(rows) != total:
        sys.exit(f"{name}: got {len(rows)} of {total} results")
    return rows


def run(name, more):
    env = os.environ | {"ASAN_OPTIONS": "detect_stack_use_after_return=0:symbolize=0", "LIMIT_SECONDS": "100", "SAY": str(out / (name + ".say"))} | more
    if name == "interpreter":
        env.pop("BASELINE", None), env.pop("TIERUP", None), env.pop("SAY")
    (out / (name + ".say")).unlink(missing_ok=True)
    done = subprocess.run(["limited", "run", engine, "batch", "whole", str(out / "list")], capture_output=True, text=True, env=env)
    raw = out / (name + ".raw")
    raw.unlink(missing_ok=True)
    if done.returncode:
        sys.exit(f"{name} ended with {done.returncode}: {done.stderr[-300:]}")
    rows = answers(name, done.stdout, len(programs))
    raw.write_text(done.stdout + "\n--\n" + done.stderr)
    return rows


def remembered(folder):
    old = (folder / "list").read_text().splitlines()
    output = (folder / "interpreter.raw").read_text().partition("\n--\n")[0]
    rows = answers("reference", output, len(old))
    by_program = {p: rows[i] for i, p in enumerate(old, 1)}
    if any(p not in by_program for p in programs):
        sys.exit("missing program in reference")
    return {i: by_program[p] for i, p in enumerate(programs, 1)}


reference = os.environ.get("REFERENCE")
if reference and (Path(reference) / "interpreter.raw").stat().st_mtime < Path(engine).stat().st_mtime:
    sys.exit("the answers of " + reference + " are older than the engine")
interpreter = remembered(Path(reference)) if reference else run("interpreter", {})
baseline = run("baseline", {} if os.environ.get("TIERUP") else {"BASELINE": os.environ.get("BASELINE", "0")})
count = collections.Counter()
for i, program in enumerate(programs, 1):
    a, b = interpreter[i], baseline[i]
    if a[0] == "door":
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
if strict and count["the same"] != len(programs):
    sys.exit("not every program was compared")
sys.exit(1 if count["DIFFERENT"] or not count["the same"] or not compiled else 0)
