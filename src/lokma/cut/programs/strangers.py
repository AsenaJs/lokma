"""Compares programs of an ordinary kind, written without a look at the conditions, with what the whole runtime does.

Each file in `strangers/` has many: a line `=== <name>.ts`, the text, and a line `--- run` for each way to start it, with its
arguments, `NAME=value` in front of them for the environment, or `< text` for what it reads. The name is only for people: the
program is built from a file that is called by its number alone, because the name of a file counts as words of the program.

A program is built cut and with `--no-cut`, and both have to end the same with the same output. `strangers/known.tsv` has the
runs that differ on purpose, each with a text that the cut program has to print.

With `--plain` it is the build without `--sealed` that is compared, with the stock Bun: output and exit code, for the two print
their errors with other places. `strangers/plain.tsv` has what differs there on purpose."""

import argparse
import concurrent.futures
import os
import re
import shlex
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
FOLDER = HERE / "strangers"
LIMITED = Path(os.environ["LOKMA"]) / "tools/limited"
VOLATILE = re.compile(
    r"\(node:\d+\)|\bAPP \d+|localhost:\d+|blob:[\w-]+|((?:node|bun|internal)[:/][\w/]+):\d+:\d+|/(?:cut|whole)/program"
)


def read_programs():
    programs, files = {}, {}
    for part in sorted(FOLDER.glob("*.txt")):
        for block in re.split(r"^=== ", part.read_text(), flags=re.M)[1:]:
            name, body = block.split("\n", 1)
            lines = body.rstrip("\n").split("\n")
            runs = [line[7:].strip() for line in lines if line.startswith("--- run")]
            text = "\n".join(line for line in lines if not line.startswith("--- run")) + "\n"
            files[file_of(name)] = text
            if runs:
                programs[name] = runs
    return programs, files


def file_of(name):
    """`a13-optional-builtin-in-try.ts` is `a13.ts` to the build."""
    return re.sub(r"^(\w+?\d+)-.*(\.\w+)$", r"\1\2", name)


def read_known(name):
    rows = (FOLDER / name).read_text().splitlines()[1:]
    return {(name, run): (text, reason) for name, run, text, reason in (row.split("\t") for row in rows if row)}


def split(run):
    given = ""
    if run.startswith("< "):
        run, given = "", run[2:].replace("\\n", "\n")
    words = shlex.split(run) if run.startswith('"') or ' "' in run else run.split()
    env = {}
    while words and re.match(r"[A-Za-z_]+=", words[0]):
        key, value = words.pop(0).split("=", 1)
        env[key] = value
    return words, env, given


def limited(command, cwd, seconds, env=None, given=""):
    env = dict(os.environ, LIMIT_NET="0", LIMIT_SECONDS=str(seconds), **(env or {}))
    done = subprocess.run([str(LIMITED), "run", *map(str, command)], cwd=cwd, env=env, input=given.encode(), capture_output=True)
    err = "\n".join(line for line in done.stderr.decode(errors="replace").split("\n") if not line.startswith("limited:"))
    return done.returncode, done.stdout.decode(errors="replace"), err


def plain(answer):
    code, out, err = (VOLATILE.sub(lambda found: found[1] or "", str(part)) for part in answer)
    return code, sorted(out.split("\n")), sorted(line for line in err.split("\n") if not line.startswith("lokma: "))


def compare(name, runs, files, known, lokma, more, is_plain):
    wrong, seen = [], []
    with tempfile.TemporaryDirectory(prefix="lokma-strangers-") as room:
        room = Path(room)
        source = room / "source"
        source.mkdir()
        for file, text in files.items():
            if file.startswith(file_of(name).split(".")[0]):
                (source / file).write_text(text)
        subprocess.run(
            ["openssl", "req", "-x509", "-newkey", "ec", "-pkeyopt", "ec_paramgen_curve:prime256v1", "-nodes", "-days", "3650", "-subj", "/CN=localhost", "-addext", "subjectAltName=DNS:localhost", "-keyout", room / "key.pem", "-out", room / "cert.pem"],
            capture_output=True,
            check=True,
        ) if any("@cert" in run for run in runs) else None
        sizes = {}
        forms = (("cut", []),) if is_plain else (("cut", ["--sealed"]), ("whole", ["--sealed", "--no-cut"]))
        for kind, flags in forms:
            (room / kind).mkdir()
            program = room / kind / "program"
            build = limited([lokma, "build", "--compile", *more, *flags, "--outfile", program, "./" + file_of(name)], source, 60)
            if build[0] or not program.exists():
                return name, [f"{name}: the {kind} build fails: {' '.join(build[2].split())[:300]}"], [], {}
            sizes[kind] = program.stat().st_size
        empty = room / "empty"
        empty.mkdir()
        for run in runs:
            words, env, given = split(run)
            words = [str(room / (word[1:] + ".pem")) if word in ("@cert", "@key") else word for word in words]
            cut = limited([room / "cut/program", *words], empty, 10, env, given)
            other = ["bun", "--no-install", source / file_of(name)] if is_plain else [room / "whole/program"]
            whole = limited([*other, *words], empty, 10, env, given)
            if is_plain:
                cut, whole = (*cut[:2], ""), (*whole[:2], "")
            expected = known.get((name, run))
            if expected is not None:
                seen.append((name, run))
                if more and plain(cut) == plain(whole):
                    continue
                if expected[0] not in cut[1] + cut[2]:
                    wrong.append(f"{name} [{run}]: does not say {expected[0]!r}: {cut}"[:900])
                elif plain(cut) == plain(whole):
                    wrong.append(f"{name} [{run}]: is the same now, so its line in the table can go")
            elif plain(cut) != plain(whole):
                wrong.append(f"{name} [{run}]:\n  cut   {cut}\n  whole {whole}"[:1800])
    return name, wrong, seen, sizes


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("lokma", type=Path)
    parser.add_argument("--only", action="append", default=[], help="only the programs whose name begins with this")
    parser.add_argument("--also", action="append", default=[], help="more options for every build, such as --also=--minify")
    parser.add_argument("--sizes", type=Path, help="write the size of each program to this file")
    parser.add_argument("--plain", action="store_true", help="the build without --sealed, compared with the stock Bun")
    args = parser.parse_args()
    programs, files = read_programs()
    known = read_known("plain.tsv" if args.plain else "known.tsv")
    chosen = {name: runs for name, runs in programs.items() if not args.only or name.startswith(tuple(args.only))}
    with concurrent.futures.ThreadPoolExecutor(5) as pool:
        tasks = [pool.submit(compare, name, runs, files, known, args.lokma.resolve(), args.also, args.plain) for name, runs in chosen.items()]
        results = [task.result() for task in tasks]
    wrong = [line for _, lines, _, _ in results for line in lines]
    print("\n".join(wrong))
    unknown = [key for key in known if key[0] not in programs or key[1] not in programs[key[0]]]
    for name, run in unknown:
        print(f"the table of known runs has {name} [{run}], and there is no such run")
    if args.sizes:
        args.sizes.write_text("".join(f"{name}\t{sizes.get('cut')}\t{sizes.get('whole')}\n" for name, _, _, sizes in results))
    runs = sum(len(runs) for runs in chosen.values())
    print(f"{len(chosen)} programs, {runs} runs: {len(wrong)} wrong, {sum(len(seen) for _, _, seen, _ in results)} differ on purpose")
    return bool(wrong or unknown)


if __name__ == "__main__":
    sys.exit(main())
