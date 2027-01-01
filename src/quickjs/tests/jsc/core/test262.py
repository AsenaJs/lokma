"""test262.py rows <test262> <test262.conf> <folder of tests>...: a row for each test that quickjs-ng's own list runs, for `engine test262` (test262.c).
test262.py table <rows> <said.tsv> <test262_errors.txt> <core-doors.tsv> <programs.tsv> [suite]: by folder how many are right, wrong, stopped at a door or crashed; then what stops or breaks most, with its owner. """
import collections
import re
import sys
from pathlib import Path


def rows(suite, conf, folders):
    text = Path(conf).read_text()
    skipped = set(re.findall(r"^([\w.-]+)=skip", text, re.M))
    left = text[text.index("[exclude]"):]
    left = [l.removeprefix("test262/test/") for l in re.findall(r"^(test262/test/\S+)", left, re.M)]
    for folder in folders:
        for f in sorted((suite / "test" / folder).rglob("*.js")):
            name = str(f.relative_to(suite / "test"))
            if "_FIXTURE" in name or any(name.startswith(l) for l in left):
                continue
            source = f.read_text(errors="replace")
            meta = re.search(r"/\*---(.*?)---\*/", source, re.S)
            meta = meta[1] if meta else ""

            def names(key):
                found = re.search(rf"^{key}:\s*\[(.*?)\]", meta, re.S | re.M) or re.search(rf"^{key}:\s*\n((?:\s+- .*\n?)+)", meta, re.M)
                return [n for n in re.split(r"[\s,]+", re.sub(r"^\s*-", " ", found[1], flags=re.M)) if n] if found else []

            if skipped & set(names("features")):
                continue
            flags = names("flags")
            wanted = re.search(r"^negative:.*?type:\s*(\w+)", meta, re.S | re.M)
            letters = ("s" if "onlyStrict" in flags else "") + ("m" if "module" in flags else "") + ("a" if "async" in flags else "") + ("r" if "raw" in flags else "") + ("n" if "CanBlockIsFalse" in flags else "")
            phase = re.search(r"^negative:.*?phase:\s*(\w+)", meta, re.S | re.M)
            if phase:
                letters += {"parse": "p", "early": "p", "runtime": "t", "resolution": "l"}.get(phase[1], "u")
            includes = names("includes") + (["doneprintHandle.js"] if "async" in flags else [])
            print(letters or ".", wanted[1] if wanted else "-", ",".join(includes), f, sep="\t")


def folder_of(name):
    parts = name.split("/")
    return "/".join(parts[:3] if len(parts) > 1 and parts[1] in ("expressions", "statements") and len(parts) > 3 else parts[:2])


def table(rows_file, said_file, errors_file, doors, programs, suite=None):
    owners = {row[0]: row[3] for line in Path(doors).read_text().splitlines()[1:] if len(row := line.split("\t")) >= 4}
    tests = [l.split("\t") for l in Path(rows_file).read_text().split("\n") if l]
    said = {int(r[0]): (r[1], "\t".join(r[2:])) for r in (l.split("\t") for l in Path(said_file).read_text().split("\n") if l)}
    known = set(re.findall(r"^test262/test/([^:]+):", Path(errors_file).read_text(), re.M))
    by_folder, causes, kept = collections.defaultdict(collections.Counter), collections.defaultdict(list), []
    for i, (_, _, _, path) in enumerate(tests, 1):
        if suite:
            root = Path(suite).resolve() / "test"
        else:
            candidates = [parent for parent in reversed(Path(path).parents) if parent.name == "test"]
            root = next((parent for parent in candidates if parent.parent.name == "test262"), candidates[0])
        name = str(Path(path).relative_to(root))
        how, text = said.get(i, ("not run", ""))
        if how == "ran":
            how = "right" if text == "ok" else "WRONG"
        kind = {"right": "right", "WRONG": "wrong", "door": "stops", "crash": "crashes", "slow": "slow"}.get(how, "not run")
        by_folder[folder_of(name)][kind] += 1
        if kind != "right":
            text = re.sub(r"==\d+==|0x[0-9a-f]+", "", text)
            kept.append((name, kind, text[:200], "wrong today too" if name in known else ""))
            causes[kind, re.sub(r"[«»].*?[«»]|\"[^\"]*\"|'[^']*'|\b\d+\b", "…", text)[:110]].append(name)
    kinds = ["right", "wrong", "stops", "crashes", "slow", "not run"]
    print("folder\ttests\t" + "\t".join(kinds))
    whole = sum(by_folder.values(), collections.Counter())
    for name, count in [("ALL", whole), *sorted(by_folder.items())]:
        print(name, sum(count.values()), *(count[k] for k in kinds), sep="\t")
    print("\ntests\tkind\tcause\twhose\tone of them")
    for (kind, text), names in sorted(causes.items(), key=lambda c: -len(c[1])):
        print(len(names), kind, text, owners.get(re.split(r"[: ]", text)[0], "") if kind == "stops" else "", names[0], sep="\t")
    Path(said_file).with_name("tests.tsv").write_text("".join("\t".join(k) + "\n" for k in kept))


if sys.argv[1] == "rows":
    rows(Path(sys.argv[2]).resolve(), sys.argv[3], sys.argv[4:])
else:
    table(*sys.argv[2:8])
