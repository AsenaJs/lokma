"""throw.py <engine core/first> <folder> [--tier=DFG|FTL|both] [--each=3] [--seed=1] [--part=1/2] [--only=<operation>]: every operation that code of the DFG and FTL calls throws once, at its k-th call, in programs of nodes.txt and throws.txt; the judge is the same exception behind the same instruction in Baseline.
1. Each program in each shape once with `operations`: who calls what, how often. 2. For each operation and tier `each` places, first, last and any call, spread over shapes and programs, with `throws=`. 3. The same with `replay=` in the words of THREW.
Shapes: `same` catches in the function itself, `merged` in the caller that it is merged into, `caller` in the caller without merging, `finally` on the way through. Rows: <folder>/throw.tsv. Ends with 1 if an answer differs. `not comparable`: the judge never came to that instruction in that turn, or the instruction jumps."""
import os, random, re, signal, subprocess, sys
from collections import Counter, defaultdict
from pathlib import Path

here = Path(__file__).resolve().parent
option = {a[2:].split("=")[0]: a.split("=", 1)[1] for a in sys.argv[1:] if a.startswith("--")}

engine, out = str(Path(sys.argv[1]).resolve()), Path(sys.argv[2])
out.mkdir(parents=True, exist_ok=True)
each, seed = int(option.get("each", 3)), int(option.get("seed", 1))
part, parts = map(int, option.get("part", "1/1").split("/"))
TIERS = {"DFG": {"BASELINE": "2", "DFG": "4"}, "FTL": {"BASELINE": "2", "DFG": "4", "FTL": "6"}}
tiers = [t for t in TIERS if option.get("tier", "both") in (t, "both")]
APART = ";".join(f"set:maximumFunctionFor{kind}InlineCandidateBytecodeCostFor{tier}=0" for kind in ("Call", "ClosureCall", "Construct") for tier in ("DFG", "FTL"))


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


def ask(lines, env, name):
    folder = out / name
    folder.mkdir(exist_ok=True)
    (folder / "list").write_text("\n".join(lines) + "\n")
    for file in ("say", "notes"):
        (folder / file).write_text("")
    seconds = str(60 + len(lines) // 4)
    clean = {k: v for k, v in os.environ.items() if not re.match(r"(WAIT|BASELINE|TIERUP|DFG|FTL|THREADS|VALIDATE|EVERY|SAY|B3LEVEL|DFGNOTES|LOKMA_\w+)$", k)}
    clean |= {"ASAN_OPTIONS": "detect_stack_use_after_return=0:symbolize=0:detect_leaks=0", "SECONDS_EACH": "10", "LIMIT_SECONDS": seconds, "SAY": str(folder / "say"), "DFGNOTES": str(folder / "notes"), **env}
    stdout, code = start([engine, "batch", "whole", str(folder / "list")], clean, seconds)
    answers = [("lost", f"the batch ended with {code}")] * len(lines)
    for line in stdout.decode("utf-8", "replace").split("\n"):
        cells = line.split("\t", 2)
        if len(cells) == 3 and cells[0].isdigit() and 0 < int(cells[0]) <= len(lines):
            answers[int(cells[0]) - 1] = (cells[1], cells[2])
    said = defaultdict(list)
    for line in (folder / "say").read_text(errors="replace").split("\n"):
        words = line.split(" ")
        if words[0] in ("OPERATION", "THREW", "REPLAYED"):
            said[int(words[1]) - 1].append(words)
    return answers, said


def apart(a, b):
    """Both texts around the first letter that differs."""
    i = next((i for i, (x, y) in enumerate(zip(a, b)) if x != y), 0)
    return a[max(0, i - 60):i + 100], b[max(0, i - 60):i + 100]


def programs():
    """(shape, settings, text) out of nodes.txt: the body of f, what it is called with, what stands in front."""
    found = []
    for line in (here / "nodes.txt").read_text().split("\n"):
        m = re.search(r"\t(const S=.*?)function f\(a,b,c\)\{(.*)\} let r=\[\],I=\[(.*?)\];for\(let i=0;i<\d+;i\+\+\)\{const t=I", line)
        if not m or "'use strict'" in m[2]:
            continue
        before, body, args = m[1], m[2], m[3]
        turn = "for(let i=0;i<60;i++){{T++;const t=I[i%I.length];r.push({})}}r.slice(-54).join()"
        before = before.replace("const S=v=>{try", "const S=v=>{T++;try", 1)
        head = f"var T=0;{before}"
        live = "let z=b,o={b,c},k=c+1;"
        see = "S(z)+S(o)+S(k)"
        for shape in ("same", "merged", "caller", "finally"):
            if shape == "same":
                text = f"{head}function f(a,b,c){{T++;{live}try{{{body}}}catch(e){{return 'c'+e.name+{see}+S(a)}}}} let r=[],I=[{args}];" + turn.format("S(f(t[0],t[1],t[2]))")
            elif shape == "finally":
                text = f"{head}function f(a,b,c){{T++;{live}let n=0;try{{{body}}}finally{{n++;r.push({see}+n)}}}} let r=[],I=[{args}];" + turn.format("(()=>{try{return S(f(t[0],t[1],t[2]))}catch(e){return 'o'+e.name}})()")
            else:
                text = f"{head}function f(a,b,c){{T++;{body}}}function g(a,b,c){{T++;{live}try{{z=f(a,b,c);k++}}catch(e){{z='c'+e.name}}return {see}+S(a)}} let r=[],I=[{args}];" + turn.format("g(t[0],t[1],t[2])")
            found.append((shape, APART + ";" if shape == "caller" else "", text))
    for line in (here / "throws.txt").read_text().split("\n"):
        kind, _, text = line.partition("\t")
        if text and kind != "nobody":
            text = re.sub(r"if\(i==90\).*?if\(i==110\)K=n\+4;", "", text).replace("let r=[];for(let i=0;i<120;i++){", "var T=0;let r=[];for(let i=0;i<60;i++){T++;").replace("function f(b,i){", "function f(b,i){T++;").replace("function h(b,i){", "function h(b,i){T++;").replace("r.slice(-34)", "r.slice(-54)")
            found.append(("bomb " + kind, "", text))
    return found


r = random.Random(seed)
every = programs()
r.shuffle(every)
every = [p for i, p in enumerate(every) if i % parts == part - 1]
wanted, _ = ask([p[2] for p in every], {}, f"first{part}")
rows, bad, seen = [], 0, {}
plain = [i for i, w in enumerate(wanted) if w[0] == "ran"]
for tier in tiers:
    answers, said = ask([f"\x01{every[i][1]}operations\x01{every[i][2]}" for i in plain], TIERS[tier], f"count{part}")
    places = defaultdict(list)
    for at, words in said.items():
        if answers[at] != wanted[plain[at]]:
            continue
        for w in words:
            if w[2] == tier:
                places[w[3]].append((plain[at], int(w[4])))
    for at, i in enumerate(plain):
        if answers[at] != wanted[i] and answers[at][0] != "slow":
            rows.append([tier, "no exception", every[i][0], "", "", answers[at][0], *apart(wanted[i][1], answers[at][1]), every[i][1] + "|" + every[i][2]])
    tried = []
    for operation, where in sorted(places.items()):
        if option.get("only") not in (None, operation):
            continue
        shapes = defaultdict(list)
        for i, n in where:
            shapes[every[i][0]].append((i, n))
        order = [shapes[s][j] for j in range(each) for s in sorted(shapes) if j < len(shapes[s])]
        for turn, (i, n) in enumerate(order[: each * 4]):
            tried.append((operation, i, (1, n, r.randint(1, n))[turn % 3]))
    got, threw = ask([f"\x01{every[i][1]}throws={op}:{k}:{tier}\x01{every[i][2]}" for op, i, k in tried], TIERS[tier], f"throw{part}")
    told = [next((w for w in threw[at] if w[0] == "THREW"), None) for at in range(len(tried))]
    judged, replayed = ask([f"\x01replay={w[4]}:{w[5]}:{w[6]}\x01{every[i][2]}" if w else "0" for (op, i, k), w in zip(tried, told)], {"BASELINE": "0"}, f"judge{part}")
    later = {at: 0 for at, w in enumerate(told) if w and replayed[at] and got[at][0] == "ran" and got[at] != judged[at]}
    asked = [(at, n) for at in later for n in range(2, 9)]
    if asked:
        again, _ = ask([f"\x01replay={':'.join(told[at][4:7])}:{n}\x01{every[tried[at][1]][2]}" for at, n in asked], {"BASELINE": "0"}, f"again{part}")
        for (at, n), answer in zip(asked, again):
            later[at] = later[at] or n * (answer == got[at])
    count = Counter()
    for at, (operation, i, k) in enumerate(tried):
        w = told[at]
        jumps = bool(w) and bool(re.match(r"j|loop_hint|switch", w[7]))
        if got[at][0] not in ("ran", "slow"):
            verdict = "crash"
        elif not w:
            verdict = "never threw"
        elif not replayed[at] or jumps:
            verdict = "not comparable"
        else:
            verdict = "right" if got[at] == judged[at] else "right in a later pass" if later.get(at) else "slow" if "slow" in (got[at][0], judged[at][0]) else "WRONG"
        count[verdict] += 1
        seen.setdefault((tier, operation), Counter())[verdict] += 1
        rows.append([tier, verdict, every[i][0], f"{operation}:{k}", " ".join(w[4:]) if w else "", got[at][0], *apart(judged[at][1], got[at][1]), every[i][1] + "|" + every[i][2]])
    print(f"{tier}: {len(plain)} programs call {len(places)} operations; {len(tried)} exceptions: " + ", ".join(f"{n} {v}" for v, n in count.most_common()), flush=True)
clean = lambda s: re.sub(r"0x[0-9a-f]+|==\d+==", "", s).replace("\t", " ").replace("\n", " ")
(out / f"throw{part}.tsv").write_text("\n".join("\t".join(map(clean, row)) for row in rows) + "\n")
bad = [row for row in rows if row[1] in ("WRONG", "crash", "no exception")]
print(f"{len(bad)} rows to look at; operations with no comparable exception: " + " ".join(f"{t}/{o}" for (t, o), c in sorted(seen.items()) if not c["right"] and not c["right in a later pass"] and not c["WRONG"] and not c["crash"])[:1500])
sys.exit(1 if bad else 0)
