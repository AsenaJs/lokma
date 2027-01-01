"""night.py <engine core/first> <folder for the results> [--seconds=3600] [--seed=N] [--lists=a.txt,b.txt] [--round=<seed of one round>] [--stop=1] [--known=kinds.tsv]: rounds of random programs of the lists in random settings, judged by the interpreter of the same binary. Needs python3 alone, so it runs on GitHub's machines too.
One round is one seed: --round=<seed> does exactly that one again (but for the moments of threads). A fault has a kind: the place of an assertion, or the program of a wrong answer. At the first fault of a kind the night stands still and looks for the fewest settings that still show it, for that program alone; later ones of the kind are only counted. --stop=1 ends there.
wrong.tsv: a row for each fault: seed, settings, kind, wanted, got, program. table.md: the table for the morning, written anew behind each round. kinds.tsv beside the lists: kinds that are known, with their holder.
Ends with 1 if there is a kind that is not known, or if a round of the FTL entered no code."""
import hashlib, os, random, re, signal, subprocess, sys, time
from pathlib import Path

words = [a for a in sys.argv[1:] if not a.startswith("--")]
option = {a[2:].split("=")[0]: a.split("=", 1)[1] for a in sys.argv[1:] if a.startswith("--")}
engine, out, here = str(Path(words[0]).resolve()), Path(words[1]), Path(__file__).resolve().parent
out.mkdir(parents=True, exist_ok=True)
lists = option.get("lists", "../../tests/jsc/programs/repaired.txt,../../tests/jsc/programs/stress.txt,../../tests/jsc/programs/nodes.txt,../../tests/jsc/programs/throws.txt,../../tests/jsc/programs/random.txt").split(",")
programs = [line.split("\t", 1)[1].split("\t")[0] for name in lists if (here / name).exists() for line in (here / name).read_text().split("\n") if "\t" in line and "\t@" not in line]
OFF = ["useAccessInlining", "usePolymorphicCallInlining", "usePutStackSinking", "useMovHintRemoval", "useObjectAllocationSinking", "useValueRepElimination", "createPreHeaders", "useLoopUnrolling", "useOSREntryToDFG", "useOSREntryToFTL"]
ABORTED = re.compile(r"(assert|abort|assertion of the generator|DFG:|Validate:|B3) ")
known_file = Path(option.get("known", here / "kinds.tsv"))
known = dict(line.split("\t")[:2] for line in known_file.read_text().split("\n") if "\t" in line) if known_file.exists() else {}


def start(command, env, seconds):
    """GitHub's machines have no `limited`, and Macs no `timeout`: there the whole group of processes ends by this. Anywhere else nothing starts without `limited`."""
    if os.environ.get("GITHUB_ACTIONS") != "true":
        done = subprocess.run(["limited", "run", *command], env=env, capture_output=True, stdin=subprocess.DEVNULL)
        return done.stdout, done.returncode
    child = subprocess.Popen(command, env=env, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, start_new_session=True)
    try:
        return child.communicate(timeout=int(seconds))[0], child.returncode
    except subprocess.TimeoutExpired:
        os.killpg(child.pid, signal.SIGKILL)
        return child.communicate()[0], "its time was over"


def ask(texts, env, folder, each):
    (folder / "list").write_text("\n".join(texts) + "\n")
    (folder / "notes").write_text("")
    (folder / "say").write_text("")
    seconds = str(min(900, 30 + len(texts) * each // 2))
    clean = {k: v for k, v in os.environ.items() if not re.match(r"(WAIT|BASELINE|TIERUP|DFG|FTL|THREADS|VALIDATE|EVERY|SAY|B3LEVEL|DFGNOTES|LOKMA_\w+)$", k)}
    clean |= {"ASAN_OPTIONS": "detect_stack_use_after_return=0:symbolize=0:detect_leaks=0", "SECONDS_EACH": str(each), "LIMIT_SECONDS": seconds, **env}
    if "DFG" in env:
        clean |= {"DFGNOTES": str(folder / "notes"), "SAY": str(folder / "say")}
    out, code = start([engine, "batch", "whole", str(folder / "list")], clean, seconds)
    answers = [("lost", f"the batch ended with {code}")] * len(texts)
    for line in out.decode("utf-8", "replace").split("\n"):
        cells = line.split("\t", 2)
        if len(cells) == 3 and cells[0].isdigit() and 0 < int(cells[0]) <= len(texts):
            answers[int(cells[0]) - 1] = (cells[1], cells[2])
    return answers


def settings(r, seed):
    env, points, kind = {}, [f"seed={seed}"], r.choice(["DFG", "FTL", "FTL", "FTL"])
    env["BASELINE"], env["DFG"] = r.choice(["0", "1", "10", "100"]), r.choice(["1", "2", "5", "20"])
    if kind == "FTL":
        env["FTL"], env["B3LEVEL"] = r.choice(["1", "3", "5", "20"]), r.choice("012")
    if r.random() < .35:
        env["THREADS"] = "1"
        if r.random() < .8:
            env["WAIT"] = str(r.randrange(1, 1000))
        points.append(f"PlanReady:p={r.choice(['0.1', '0.5', '1'])}")
    elif r.random() < .5:
        env["VALIDATE"] = "1"
    if r.random() < .4:
        env["EVERY"] = r.choice(["1", "7", "61"])
        if r.random() < .4:
            env["LOKMA_forceCodeBlockToJettisonDueToOldAge"] = "1"
    if r.random() < .4:
        points += [f"jettison={r.choice(['0.01', '0.05', '0.3'])}", f"fire={r.choice(['0.01', '0.05', '0.3'])}"]
    if r.random() < .3:
        points.append(f"profiles={r.choice(['0.1', '0.5', '1'])}")
    if r.random() < .15:
        points.append("ExecutableAllocation:p=0.1")
    if r.random() < .3:
        env[f"LOKMA_{r.choice(OFF)}"] = "0"
    if len(points) > 1:
        env["LOKMA_FUZZ"] = ";".join(points)
    return env


def kind_of(program, got):
    """A crash is its assertion; without one, and for a wrong answer, it is the program."""
    key = hashlib.sha256(program.encode()).hexdigest()[:10]
    if got[0] == "ran":
        return f"wrong answer of {key}"
    place = re.search(r"([\w-]+\.[ch]):(\d+):? ?(?:\w+: )?([^\n\t]*)", got[1])
    text = f"{place[1]}:{place[2]} {place[3].strip()[:90]}" if place else f"{re.sub(r'0x[0-9a-f]+|==[0-9]+==', '', got[1]).strip()[:40]} of {key}"
    return f"{got[0]}: {text}"


def fewest(program, wanted, kind, env, folder):
    """The settings without which it does not show, by leaving out one after the other. With threads an answer may be right by chance, so each trial runs three times."""
    def shows(some):
        return "BASELINE" in some and any(w == wanted and g != w and g[0] != "slow" and kind_of(program, g) == kind for w, g in zip([wanted] * 3, ask([program] * 3, some, folder, 20)))
    if not shows(env):
        return None
    now, points = dict(env), env.get("LOKMA_FUZZ", "").split(";")
    for name in [k for k in env if k != "LOKMA_FUZZ"]:
        trial = {k: v for k, v in now.items() if k != name}
        if shows(trial):
            now = trial
    for point in points[1:]:
        less = [p for p in points if p != point]
        trial = {k: v for k, v in now.items() if k != "LOKMA_FUZZ"} | ({"LOKMA_FUZZ": ";".join(less)} if len(less) > 1 else {})
        if shows(trial):
            now, points = trial, less
    return now


said = lambda env: " ".join(f"{k}={v}" for k, v in env.items())
kinds = {}


def found(kind, seed, env, program, wanted, got, folder, isAlone=True):
    """Counts it. The first of a kind is looked into."""
    if kind in kinds:
        kinds[kind]["times"] += 1
        return
    small = fewest(program, wanted, kind, env, folder) if isAlone and kind not in known else env
    kinds[kind] = {"times": 1, "seed": seed, "settings": said(small) if small else f"not by itself; with the whole round: {said(env)}", "program": program, "wanted": wanted[1][-160:], "got": got[1][-160:]}
    print(f"   {'KNOWN' if kind in known else 'NEW'}  {kind}  | seed {seed} | {kinds[kind]['settings']}\n         {program[:300]}", flush=True)


def one(seed):
    r, folder = random.Random(seed), out / "round"
    folder.mkdir(exist_ok=True)
    env = settings(r, seed)
    count = 25 if env.get("EVERY") == "1" else 60 if "EVERY" in env else 150
    texts = r.sample(programs, min(count, len(programs)))
    wanted, got = ask(texts, {}, folder, 10), ask(texts, env, folder, 30 if "EVERY" in env else 10)
    notes = (folder / "notes").read_text()
    entered, whole = notes.count("FTL entered"), len(re.findall(r"^(?:FTL )?(?:loop )?successful", notes, re.M))
    aborted = [(row[4], (row + [""])[6]) for row in (line.split("\t") for line in notes.split("\n")) if len(row) > 5 and ABORTED.match(row[4])]
    thrown = sum(int(a) + int(b) for a, b in re.findall(r"^JETTISONED \d+ (\d+) (\d+)", (folder / "say").read_text(), re.M))
    bad = [(t, w, g) for t, w, g in zip(texts, wanted, got) if w[0] == "ran" and w != g and g[0] != "slow"]
    slow = sum(w[0] == "ran" and g[0] == "slow" for w, g in zip(wanted, got))
    if bad:
        again = ask([t for t, _, _ in bad], {}, folder, 10)
        bad = [b for b, a in zip(bad, again) if a == b[1]]
    print(f"seed {seed}: {len(texts)} programs, {len(bad)} wrong, {slow} slow, {whole} compiles, {len(aborted)} aborted, {entered} FTL codes entered, {thrown} thrown away or fired | {said(env)}", flush=True)
    with open(out / "wrong.tsv", "a") as f:
        for t, w, g in bad:
            f.write("\t".join([str(seed), said(env), kind_of(t, g), w[1][-160:], re.sub(r"0x[0-9a-f]+|==\d+==", "", g[1])[-160:], t]) + "\n")
    for t, w, g in bad:
        found(kind_of(t, g), seed, env, t, w, g, folder)
    for why, number in aborted:
        program = texts[int(number) - 1] if number.isdigit() and 0 < int(number) <= len(texts) else ""
        found(f"a compile aborted: {why}", seed, env, program, ("", ""), ("", why), folder, False)
    return len(texts), not whole or ("FTL" in env and ("THREADS" not in env or "WAIT" in env) and not entered), whole, entered, thrown


def table(first, rounds, sums, empty, seconds):
    cell = lambda text: "`" + text.replace("|", "\\|").replace("`", "'")[:400] + "`" if text else ""
    rows = [f"| {'known: ' + known[k] if k in known else '**NEW**'} | {k.replace('|', chr(92) + '|')} | {v['times']} | {v['seed']} | {cell(v['settings'])} | {cell(v['program'])} | {cell(v['wanted'][-60:])} | {cell(v['got'][-60:])} |" for k, v in sorted(kinds.items(), key=lambda each: each[0] in known)]
    text = f"{rounds} rounds from seed {first} in {seconds / 60:.0f} minutes: {sums[0]} runs of programs, {sums[1]} compiles, {sums[2]} FTL codes entered, {sums[3]} thrown away or fired, {sum(k not in known for k in kinds)} new kinds of faults, {len(kinds)} in all, {empty} rounds that proved nothing\n"
    (out / "table.md").write_text(text + ("\n| | kind | times | first seed | fewest settings | program | wanted | got |\n|---|---|---:|---:|---|---|---|---|\n" + "\n".join(rows) + "\n" if rows else ""))
    return text


if "round" in option:
    one(int(option["round"]))
    sys.exit(1 if kinds else 0)
seed, began = int(option.get("seed", time.time_ns() % 10**9)), time.time()
end, rounds, empty, sums = began + int(option.get("seconds", 3600)), 0, 0, [0, 0, 0, 0]
while time.time() < end:
    n, nothing, *more = one(seed + rounds)
    rounds, empty, sums = rounds + 1, empty + nothing, [a + b for a, b in zip(sums, [n, *more])]
    text = table(seed, rounds, sums, empty, time.time() - began)
    if "stop" in option and any(k not in known for k in kinds):
        break
print(text, end="")
sys.exit(1 if empty or any(k not in known for k in kinds) else 0)
