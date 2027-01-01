"""judge.py <engine> <empty or own folder> <list of programs, kind and tab in front>...: each program in the interpreter, in Baseline and with DFG on top; all have to say the same.
Rows of DFGNOTES say which compile was whole and what stopped the others: table.tsv, with the part that owes it (owners.tsv beside this file). VALIDATE=1 asks the validator behind each phase. EVERY=n collects.
The last line: programs that are right, functions compiled whole, compiles stopped."""
import collections, hashlib, json, os, re, subprocess, sys
from pathlib import Path

engine, out = sys.argv[1], Path(sys.argv[2])
out.mkdir(parents=True, exist_ok=True)
programs = [line.split("\t")[1] for each in sys.argv[3:] for line in Path(each).read_text().split("\n") if "\t" in line and not line.split("\t")[1].startswith("@")]
only = os.environ.get("ONLY")
if only:
    programs = [p for p in programs if re.search(only, p)]
(out / "list").write_text("\n".join(programs) + "\n")
notes = out / "notes.tsv"
notes.unlink(missing_ok=True)


def run(name, more):
    env = os.environ | {"ASAN_OPTIONS": "detect_stack_use_after_return=0:symbolize=0:detect_leaks=0", "LIMIT_SECONDS": os.environ.get("LIMIT_SECONDS", "100")} | more
    for each in {"BASELINE", "DFG", "DFGNOTES", "SAY"} - more.keys():
        env.pop(each, None)
    done = subprocess.run(["limited", "run", engine, "batch", "whole", str(out / "list")], capture_output=True, text=True, errors="replace", env=env)
    (out / (name + ".raw")).write_text(done.stdout + "\n--\n" + done.stderr)
    if done.returncode:
        print(name, "ended with", done.returncode, done.stderr[-300:])
    answers = {}
    for line in done.stdout.split("\n"):
        parts = line.split("\t", 2)
        if len(parts) == 3 and parts[0].isdigit() and parts[0] != "0":
            answers[int(parts[0])] = (parts[1], parts[2])
    return answers


def belowDFG():
    """What the two lower tiers are made of: every object but those of the DFG, and the list. None if nobody knows, or something else than the program's own switches is set."""
    linked = Path(engine).with_name("link.json")
    if not linked.exists() or os.environ.get("ANEW"):
        return None
    objects = [o for o in json.loads(linked.read_text())["objects"] if not re.match(r"(DFG|FTL)", Path(o).name)]
    switches = sorted(f"{k}={v}" for k, v in os.environ.items() if k in ("EVERY", "THREADS", "DEADLINE") or k.startswith("LOKMA_"))
    return hashlib.sha256("\n".join([*map(lambda o: Path(o).name, objects), *switches, *programs]).encode()).hexdigest()[:24]


def kept(name, more):
    """The answers of a lower tier are the same as long as nothing below the DFG has changed."""
    key = belowDFG()
    at = Path(engine).parent.parent / "answers" / f"{name}-{key}.json"
    if key and at.exists():
        return {int(i): tuple(a) for i, a in json.loads(at.read_text()).items()}
    answers = run(name, more)
    if key and len(answers) == len(programs):
        at.parent.mkdir(exist_ok=True)
        at.write_text(json.dumps(answers))
    return answers


at = os.environ.get("DFG", "1")
interpreter = kept("interpreter", {})
baseline = kept("baseline", {"BASELINE": "0"})
dfg = run("dfg", {"BASELINE": "0", "DFG": at, "DFGNOTES": str(notes)})
count, wrong = collections.Counter(), []
for i, program in enumerate(programs, 1):
    a, b, c = interpreter.get(i), baseline.get(i), dfg.get(i)
    if a is None or a[0] == "door":
        count["no answer in the interpreter"] += 1
    elif a != b:
        count["wrong in Baseline already"] += 1
    elif a == c:
        count["right"] += 1
    else:
        count["WRONG"] += 1
        wrong.append(f"{i}\t{program[:300]}\t{a[1][:90]}\t{c and c[0]} {c and c[1][:200]}")
(out / "wrong.tsv").write_text("\n".join(wrong) + "\n")
whole, stopped, functions = 0, collections.Counter(), collections.Counter()
for line in notes.read_text().split("\n") if notes.exists() else []:
    row = line.split("\t")
    if len(row) >= 5:
        functions["whole" if row[0] == "successful" else row[0]] += 1
        if row[4]:
            stopped[row[4]] += 1
owners = [line.split("\t") for line in Path(__file__).with_name("owners.tsv").read_text().split("\n") if "\t" in line]
rows = [(n, what, next((o for pattern, o in owners if re.search(pattern, what)), "?")) for what, n in stopped.most_common()]
(out / "table.tsv").write_text("".join(f"{n}\t{what}\t{owner}\n" for n, what, owner in rows))
for w in wrong[:int(os.environ.get("SHOW", "8"))]:
    print("WRONG", w[:260])
for n, what, owner in rows[:int(os.environ.get("ROWS", "25"))]:
    print(f"{n:6} {what[:110]} [{owner}]")
print(", ".join(f"{n} {what}" for what, n in count.most_common()), "| compiles:", ", ".join(f"{n} {what}" for what, n in functions.most_common()))
sys.exit(1 if count["WRONG"] else 0)
