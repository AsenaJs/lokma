"""Compares what the cut keeps on two systems, program by program.

    systems.py <runtime> <its names> <runtime of Linux x64> <its names> --tool <kept> [--lokma <binary>] [--words <folder>]
               [--limited <command>] [--plant <name>]

The locks of the cut prove that every address leads where the tables say. They do not see tables that name the wrong part,
such as the neighbour of a language. Another system reads its references in another way, so both have to keep the same:

- The parts of the data of languages have the same names on every system, and each program keeps the same ones.
- A function that is left out here although something that stays refers to it, and that Linux x64 keeps in the same program,
  is a fault of the tables of one of them. Functions are compared when their name stands for one of them on both sides.
- A function that is left out here and called by code that stays, although Linux x64 has no such call in the same program,
  either as a function that stands alone only here or as a call that only this link has. On x64 its code lies in its caller
  and stays with it, so a condition that names it takes away here what stays there. `conditions.txt` gives it to its caller
  by an exception, or it stands in `calls.tsv` with the reason why nobody comes to it. That is asked for the parts that no
  program has (`never:`), where no `--keep` helps.
- A tag of tasks, timers or polls that a program can make on Linux x64 and not here is a fault as well, unless it is one of
  `JUDGED`. More tags than there are shown and are none: a linker that folds equal functions keeps one for all of them.

The names are what `nm` prints, packed with gzip or not. `kept` is `src/lokma/cut/examples/kept.rs`. `--lokma` writes the words
of all programs into the folder first; it has to be a build for the system that this runs on. Exit code 1 when something
differs. `--plant` says of a part that it goes here in every program, to see the comparison fail."""

import argparse
import collections
import gzip
import os
import re
import shlex
import shutil
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

SHOWN = 100
FEWEST_PROGRAMS = 500
FEWEST_FUNCTIONS = 1000
JUDGED = {
    "task:19": "only `ConcurrentTask::create` makes FetchTaskletDeinitHop, which x64 keeps for others that are folded with it",
}


def arguments():
    parser = argparse.ArgumentParser(description="Compares what the cut keeps on two systems.")
    for name in ("runtime", "names", "witness", "witness_names"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--tool", type=Path, required=True)
    parser.add_argument("--words", type=Path, required=True)
    parser.add_argument("--lokma", type=Path)
    parser.add_argument("--limited", default="", help="stands in front of every program that is started")
    parser.add_argument("--plant", default="")
    parser.add_argument("--all-calls", action="store_true", help="shows the new calls that say a word as well")
    return parser.parse_args()


ARGS = arguments()
LIMITED = shlex.split(ARGS.limited)


class Names:
    def __init__(self, path):
        with (gzip.open if path.suffix == ".gz" else open)(path, "rt", errors="replace") as file:
            rows = [line.split(maxsplit=2) for line in file]
        rows = [(int(row[0], 16), row[1], row[2].rstrip("\n")) for row in rows if len(row) == 3 and not row[2].startswith("$")]
        is_macho = any(name == "__mh_execute_header" for _, _, name in rows)
        if is_macho:
            rows = [(address, kind, name.removeprefix("_")) for address, kind, name in rows]
        rows = [row for row in rows if not row[2].startswith("OUTLINED_FUNCTION_")]
        items = {address for address, kind, name in rows if name.startswith("lokma_icu_") and kind not in "tT"}
        self.languages = {name: address for address, _, name in rows if address in items}
        code = [(address, name) for address, kind, name in rows if kind in "tTwWvV" and address not in items]
        done = subprocess.run(["llvm-cxxfilt"], input="\n".join(name for _, name in code), capture_output=True, text=True, check=True)
        self.functions = collections.defaultdict(set)
        self.addresses = collections.defaultdict(set)
        for (address, _), name in zip(code, done.stdout.split("\n")):
            name = re.sub(r" \(\.llvm\.\d+\)$|\.llvm\.\d+$", "", name)
            self.functions[address].add(name)
            self.addresses[name].add(address)


def write_words():
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    here, given, sys.argv = Path(__file__).resolve().parent, sys.argv, sys.argv[:1]
    import run
    import strangers

    sys.argv = given
    ARGS.words.mkdir(parents=True, exist_ok=True)
    lokma, words = ARGS.lokma.resolve(), ARGS.words.resolve()

    def write(job):
        name, folder, flags, program = job
        settings = [word for word in flags if not word.startswith("./")]
        files = [word for word in flags if word.startswith("./")]
        target = words / (name.replace("/", "~") + ".words")
        with tempfile.TemporaryDirectory() as room:
            command = [*LIMITED, str(lokma), "build", "--compile", "--sealed", *settings, f"./{program}", *files, "--outfile", f"{room}/program"]
            environment = {**os.environ, "LOKMA_CUT": f"words={target}"}
            done = subprocess.run(command, cwd=folder, env=environment, stdin=subprocess.DEVNULL, capture_output=True, text=True, errors="replace")
        return name, target.exists(), " ".join(done.stderr.split())[-200:]

    with tempfile.TemporaryDirectory() as room:
        room = Path(room)
        parts = sorted(path.name for path in here.iterdir() if (path / "cases.tsv").exists())
        for part in parts:
            shutil.copytree(here / part, room / part)
        jobs = [
            (f"{case.part}/{case.name}", room / case.part, [word for word in shlex.split(case.flags) if word != "--no-cut"], case.program)
            for case in run.read_cases(parts)
        ]
        programs, files = strangers.read_programs()
        (room / "strangers").mkdir()
        for file, text in files.items():
            (room / "strangers" / file).write_text(text)
        jobs += [(name, room / "strangers", [], strangers.file_of(name)) for name in programs]
        with ThreadPoolExecutor(3) as pool:
            for name, is_there, said in pool.map(write, jobs):
                if not is_there:
                    print(f"no words of {name}: {said}")


def ask(runtime, addresses=None):
    with tempfile.TemporaryDirectory() as room:
        output, asked = Path(room) / "output", Path(room) / "addresses"
        command = [*LIMITED, str(ARGS.tool.resolve()), str(runtime.resolve()), str(ARGS.words.resolve()), str(output)]
        if addresses is not None:
            asked.write_text(" ".join(f"{address:x}" for address in sorted(addresses)))
            command.append(str(asked))
        subprocess.run(command, check=True)
        return {line.split()[0]: line.split()[1:] for line in output.read_text().splitlines()}


def show(title, lines):
    print(f"{title}: {len(lines)}")
    for line in lines[:SHOWN]:
        print("  " + line)
    return bool(lines)


def languages(ours, theirs):
    missing = [f"{name} is only {place}" for name, place in
               [(name, "here") for name in sorted(ours.languages.keys() - theirs.languages.keys())]
               + [(name, "on x64") for name in sorted(theirs.languages.keys() - ours.languages.keys())]]
    is_wrong = show("parts of languages that one system does not have", missing)
    kept = []
    for runtime, names in ((ARGS.runtime, ours), (ARGS.witness, theirs)):
        of_address = collections.defaultdict(set)
        for name, address in names.languages.items():
            of_address[address].add(name)
        answer = ask(runtime, of_address.keys())
        kept.append({program: {name for address in list_ for name in of_address[int(address, 16)]} for program, list_ in answer.items()})
    here, there = kept
    for program in here:
        here[program].discard(ARGS.plant)
    lines = []
    for program in sorted(here):
        less, more = there[program] - here[program], here[program] - there[program]
        if less or more:
            lines.append(f"{program}: {len(less)} gone here and kept on x64 {sorted(less)[:4]}, {len(more)} the other way {sorted(more)[:4]}")
    some = sum(map(bool, here.values()))
    print(f"{len(ours.languages)} parts of languages, {some} programs keep some, {sum(map(len, here.values()))} here and {sum(map(len, there.values()))} on x64")
    is_wrong |= show("programs that keep other languages than on x64", lines)
    if some == 0:
        print("no program keeps a language: nothing was compared")
    return is_wrong or some == 0


def conditions():
    text = (Path(__file__).resolve().parent.parent / "conditions.txt").read_text()
    rows = [line.split("\t", 1) for line in text.splitlines() if "\t" in line and not line.startswith("#")]
    return [(words, re.compile(pattern)) for words, pattern in rows if not pattern.startswith(("obj:", "mod:"))]


def new_calls(ours, theirs, here, there):
    """Functions that are left out here and called, and for which x64 has no such call in the same program."""
    rules = conditions()
    rows = (Path(__file__).resolve().parent / "calls.tsv").read_text().splitlines()[1:]
    judged = [re.compile(row.split("\t")[0]) for row in rows]
    known = {}
    for program, list_ in there.items():
        known[program] = {name for word in list_ if "=" in word for name in theirs.functions.get(int(word.split("=")[0], 16), ())}
    count, example = collections.Counter(), {}
    for program, list_ in here.items():
        for word in list_:
            if "=" not in word:
                continue
            target, source = (int(address, 16) for address in word.split("="))
            names = sorted(ours.functions.get(target, {"?"}))
            if known[program].isdisjoint(names):
                count[names[0]] += 1
                example.setdefault(names[0], (program, sorted(ours.functions.get(source, {"?"}))[0]))
    lines, others, read, structure = [], collections.Counter(), 0, 0
    for name in sorted(count):
        condition = next((words for words, pattern in rules if pattern.search(name)), "no condition")
        kind = "alone only here" if name not in theirs.addresses else "called only here"
        line = f"{condition[:60]} | {kind} | {name[:170]} <- {example[name][1][:110]} | {count[name]} programs, as {example[name][0]}"
        if condition in ("always", "no condition"):
            structure += 1
            if ARGS.all_calls:
                print("no word: " + line)
        elif condition.startswith("never:"):
            if any(pattern.search(name) for pattern in judged):
                read += 1
            else:
                lines.append(line)
        else:
            others[condition[:60]] += 1
            if ARGS.all_calls:
                print("word: " + line)
    print(
        f"{len(count)} functions are called here and not on x64: {sum(others.values())} say a word that --keep takes, "
        f"{structure} go by a tag, a table or a virtual call and not by their name, {read} are judged in calls.tsv"
    )
    return show("calls into parts that no program has, only here, and that nobody has judged", lines)


def functions(ours, theirs):
    here, there = ask(ARGS.runtime), ask(ARGS.witness)
    left_out = {program: [tuple(int(address, 16) for address in word.split("=")) for word in list_ if "=" in word] for program, list_ in here.items()}
    if ARGS.plant in ours.addresses:
        address = next(iter(ours.addresses[ARGS.plant]))
        for list_ in left_out.values():
            list_.append((address, address))
    twins = {}
    for target in {target for list_ in left_out.values() for target, _ in list_}:
        names = ours.functions.get(target, ())
        twins[target] = {name for name in names if len(ours.addresses[name]) == 1 and len(theirs.addresses.get(name, ())) == 1}
    their = {name: next(iter(theirs.addresses[name])) for names in twins.values() for name in names}
    kept = {program: {int(address, 16) for address in list_} for program, list_ in ask(ARGS.witness, set(their.values())).items()}
    hits, example = collections.Counter(), {}
    for program, list_ in left_out.items():
        for target, source in list_:
            names = sorted(twins[target])
            if names and all(their[name] in kept[program] for name in names):
                hits[names[0]] += 1
                example.setdefault(names[0], (program, sorted(ours.functions.get(source, ["?"]))[0]))
    compared = sum(map(bool, twins.values()))
    print(f"{len(here)} programs, {len(twins)} functions are left out and referred to, {compared} of them compared")
    lines = [f"{name[:140]}, in {count} programs, as {example[name][0]}, called by {example[name][1][:90]}" for name, count in hits.most_common()]
    is_wrong = show("functions left out here and kept on x64", lines)
    is_wrong |= new_calls(ours, theirs, here, there)
    tags = [{program: {word for word in list_ if "=" not in word} for program, list_ in answer.items()} for answer in (here, there)]
    less, more = collections.defaultdict(list), collections.defaultdict(list)
    for program in sorted(here):
        for tag in tags[1][program] - tags[0][program]:
            less[tag].append(program)
        for tag in tags[0][program] - tags[1][program]:
            more[tag].append(program)
    for tag in sorted(more):
        print(f"{tag} is made only here in {len(more[tag])} programs, as {more[tag][0]}")
    for tag in sorted(less.keys() & JUDGED.keys()):
        print(f"{tag} is made only on x64 in {len(less[tag])} programs, as {less[tag][0]}, judged: {JUDGED[tag]}")
    lines = [f"{tag}, in {len(less[tag])} programs, as {less[tag][0]}" for tag in sorted(less.keys() - JUDGED.keys())]
    is_wrong |= show("tasks, timers or polls that only x64 makes", lines)
    if len(here) < FEWEST_PROGRAMS or compared < FEWEST_FUNCTIONS:
        print(f"too little was compared: fewer than {FEWEST_PROGRAMS} programs or {FEWEST_FUNCTIONS} functions")
        return True
    return is_wrong


def main():
    if ARGS.lokma:
        write_words()
    with ThreadPoolExecutor(2) as pool:
        ours, theirs = pool.map(Names, (ARGS.names, ARGS.witness_names))
    if ARGS.plant and ARGS.plant not in ours.languages and ARGS.plant not in ours.addresses:
        sys.exit(f"nothing is named {ARGS.plant}")
    is_wrong = languages(ours, theirs)
    is_wrong |= functions(ours, theirs)
    print("WRONG: the two systems do not keep the same" if is_wrong else "ok: both systems keep the same")
    return 1 if is_wrong else 0


sys.exit(main())
