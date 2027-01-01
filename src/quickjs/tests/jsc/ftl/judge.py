"""judge.py <engine> <own folder> <list of programs, kind and tab in front>...: each program in the interpreter, with Baseline and DFG, and with the FTL from the third call; all have to say the same.
Rows of DFGNOTES say which compile of the FTL was whole, which code of it was entered, which exits were taken and what stopped the others: table.tsv, with the part that owes it (owners.tsv beside this file).
VALIDATE=1 asks the validator behind each phase, B3LEVEL=0|1|2, EVERY=n collects. The last line is the one that counts."""
import collections, hashlib, json, os, re, subprocess, sys
from pathlib import Path

engine, out = sys.argv[1], Path(sys.argv[2])
out.mkdir(parents=True, exist_ok=True)
only = os.environ.get("ONLY")
rows = [line.split("\t", 2) for each in sys.argv[3:] for line in Path(each).read_text().split("\n") if "\t" in line]
rows = [row for row in rows if not row[1].startswith("@") and (not only or re.search(only, row[1]))]
if not rows:
    sys.exit("no programs selected")
programs = [row[1] for row in rows]
(out / "list").write_text("\n".join(programs) + "\n")
notes = out / "notes.tsv"
notes.unlink(missing_ok=True)
failed = []


def run(name, more):
    env = os.environ | {"ASAN_OPTIONS": "detect_stack_use_after_return=0:symbolize=0:detect_leaks=0", "LIMIT_SECONDS": os.environ.get("LIMIT_SECONDS", "100")} | more
    for each in {"BASELINE", "DFG", "FTL", "DFGNOTES", "SAY", "TIERUP"} - more.keys():
        env.pop(each, None)
    done = subprocess.run(["limited", "run", engine, "batch", "whole", str(out / "list")], capture_output=True, text=True, errors="replace", env=env)
    (out / (name + ".raw")).write_text(done.stdout + "\n--\n" + done.stderr)
    if done.returncode:
        failed.append(name)
        print(name, "ended with", done.returncode, done.stderr[-300:])
    answers = {}
    for line in done.stdout.split("\n"):
        parts = line.split("\t", 2)
        if len(parts) == 3 and parts[0].isdigit() and parts[0] != "0":
            index = int(parts[0])
            if not 1 <= index <= len(programs) or index in answers:
                sys.exit(f"{name}: unexpected result index {index}")
            answers[index] = (parts[1], parts[2])
    return answers


def kept():
    """The interpreter's answers, asked again as soon as a file outside of the DFG, the FTL and B3 has changed, or with another list or EVERY=. ANEW=1 asks in any case."""
    tree = Path(os.environ.get("TREE") or Path(engine).resolve().parent.parent) / "src/quickjs"
    if not tree.is_dir() or os.environ.get("ANEW"):
        return run("interpreter", {})
    said = hashlib.sha256((os.environ.get("EVERY", "") + "\n" + "\n".join(programs)).encode())
    for f in sorted(tree.rglob("*.[ch]")):
        if not re.search(r"/jsc/(dfg|ftl|b3)/", str(f)):
            said.update(str(f.relative_to(tree)).encode() + f.read_bytes())
    for f in sorted((tree.parent.parent / "borders").glob("*.h")):
        said.update(f.read_bytes())
    at = out / "interpreter.kept"
    old = json.loads(at.read_text()) if at.exists() else {}
    if old.get("key") == said.hexdigest():
        return {int(k): tuple(v) for k, v in old["answers"].items()}
    answers = run("interpreter", {})
    if not failed and len(answers) == len(programs):
        at.write_text(json.dumps({"key": said.hexdigest(), "answers": answers}))
    return answers


at = os.environ.get("DFG", "1")
interpreter = kept()
baseline = run("baseline", {"BASELINE": "0"})
dfg = run("dfg", {"BASELINE": "0", "DFG": at})
ftl = run("ftl", {"BASELINE": "0", "DFG": at, "FTL": os.environ.get("FTL", "1"), "DFGNOTES": str(notes)})
count, wrong = collections.Counter(), []
tiers = {"interpreter": interpreter, "baseline": baseline, "dfg": dfg, "ftl": ftl}
for i, row in enumerate(rows, 1):
    expected = ("ran", row[2]) if len(row) == 3 else interpreter.get(i)
    mismatches = []
    for name, answers in tiers.items():
        answer = answers.get(i)
        if not answer or answer[0] != "ran" or answer != expected:
            mismatches.append(f"{name} {str(answer)[:160]}")
    if mismatches:
        count["WRONG"] += 1
        wrong.append(f"{i}\t{', '.join(mismatches)}\texpected {str(expected)[:160]}\t{row[1][:300]}")
    else:
        count["right"] += 1
(out / "wrong.tsv").write_text("\n".join(wrong) + "\n")
levels, rules = collections.Counter(), collections.Counter()
stopped, functions, exits, merged, entered, ran, saved, loops = collections.Counter(), collections.Counter(), collections.Counter(), collections.Counter(), 0, 0, 0, 0
for line in notes.read_text().split("\n") if notes.exists() else []:
    row = line.split("\t")
    if len(row) < 5 or not row[0].startswith("FTL"):
        continue
    if row[0] == "FTL exit":
        exits[row[1]] += int(row[2])
    elif row[0] == "FTL rule":
        rules[row[1]] += int(row[2])
    elif row[0] == "FTL merged":
        merged[row[1].split()[0]] += int(row[2])
    elif row[0] == "FTL into a loop":
        loops += int(row[2])
    elif row[0] == "FTL saved":
        saved += int(row[2])
    elif row[0] == "FTL level":
        levels[row[1]] += int(row[2])
    elif row[0] == "FTL entered":
        entered, ran = entered + 1, ran + int(row[2])
    elif row[0] != "FTL never entered":
        functions[row[0][4:]] += 1
        if row[0] not in ("FTL successful", "FTL loop successful"):
            stopped[row[4] or "no reason said"] += 1
owners = [line.split("\t") for line in Path(__file__).with_name("owners.tsv").read_text().split("\n") if "\t" in line]
rows = [(n, what, next((o for pattern, o in owners if re.search(pattern, what)), "?")) for what, n in stopped.most_common()]
(out / "rules.tsv").write_text("".join(f"{n}\t{r}\n" for r, n in rules.most_common()))
(out / "table.tsv").write_text("".join(f"{n}\t{what}\t{owner}\n" for n, what, owner in rows))
for w in wrong[:int(os.environ.get("SHOW", "8"))]:
    print("WRONG", w[:260])
for n, what, owner in rows[:int(os.environ.get("ROWS", "25"))]:
    print(f"{n:6} {what[:110]} [{owner}]")
print(", ".join(f"{n} {what}" for what, n in count.most_common()), "| compiles of the FTL:", ", ".join(f"{n} {what}" for what, n in functions.most_common()), "by level:", ", ".join(f"{n} at {l}" for l, n in sorted(levels.items())), f"| {entered} codes entered {ran} times, {loops} loops entered, {len(rules)} rules of reduceStrength, {saved} registers saved, merged: {merged['program']} functions of the program, {merged['library']} of the library | exits compiled:", ", ".join(f"{n} {what}" for what, n in exits.most_common()))
floor = re.findall(r"(\d+) (\w+)", os.environ.get("FLOOR", ""))
have = {"whole": functions["successful"] + functions["loop successful"], "entered": entered, "exits": len(exits), "rules": len(rules), "loops": loops}
low = [f"{have[what]} {what}, {n} before" for n, what in floor if have[what] < int(n)]
if low:
    print("LESS THAN BEFORE:", "; ".join(low))
sys.exit(1 if failed or count["WRONG"] or low else 0)
