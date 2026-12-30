"""Runs the cases of the cut set against a Lokma binary, see README.md beside this file.

    . $LOKMA/tools/env.sh
    python3 src/lokma/cut/programs/run.py <lokma binary> [--part A] [--only <name>] [--mark | --tell] [--minify]
        [--also=<options>] [--tsv <file>]

The tables and the programs of a part are read once, at the start, and each case runs on a copy of that in
/tmp/lokma-read/cut-set/. Every program goes through `tools/limited run`. A case is compared with the stock `bun` by
standard output and exit code:

    same        both alike, and the built program names no limit as it fails
    error       the built program names a limit and the stock `bun` does not, and it ends with another code than 0 or
                its output is not that of the stock `bun`; a limit is named by "was left out of this executable",
                "--trim removed the feature it needs", "it isn't in this executable", "it doesn't include the Bun
                command line", `ERR_FEATURE_REMOVED` or `ERR_MODULE_NOT_FOUND`, in an error that ends the program or in
                what it prints of one that it caught
    ends        the same, but the program could not catch it: native code came to the part and ended it with 134
    refused     the build ends because the program needs the command line of Bun, or has an option built in that needs the whole runtime;
                right only where the table says so. Without `--mark` or `--tell` the build says "so the executable is only
                trimmed", and the program has to do what it does with the stock `bun`
    differs     anything else

A failed build and a program that does not end within ten seconds are always wrong, whatever the case expects. So is a case
in which the stock `bun` fails or prints nothing: it measures nothing. Where it ends with another code on purpose, the table
says so, as in `same=3`.

No program can reach a database of this computer: each runs in a network of its own (`LIMIT_NET=0`), has
`DATABASE_URL` and `REDIS_URL` set to a port where nothing listens, and no other variable with an address of a
database.

A warning names each program whose file name holds a word that the conditions of the cut ask for and that the program
itself does not hold: the bundle carries the file name, so that word keeps a part which the case may be meant to miss.

With `--tell` a program writes each error about a missing part to a file, whoever makes it. Those whose sentence stands
nowhere in what the program printed are listed as `unseen`, with the functions that ran: somebody caught the error and said
nothing. `unseen.tsv` beside this file has those that somebody has judged: the case, how the message
begins, and who caught it.

With `--planted` it runs the programs in `planted/` instead, each of which swallows such an error, and one that says it aloud:
the search is worth something only if it finds exactly the first ones.

With `--minify` every program is built that way too. Two cases expect something else then, see `MINIFIED`: the minifier
gives a class that the program prints another name, and joins the parts of a module's name, so that the build sees it.

Exit code 1 when a case is wrong, or an unseen error is not judged.
"""

import argparse
import concurrent.futures
import dataclasses
import os
import re
import shlex
import shutil
import subprocess
import sys
import threading
import time
from pathlib import Path

SET = Path(__file__).resolve().parent
OUT = Path("/tmp/lokma-read/cut-set")
LIMITS = (
    "was left out of this executable",
    "--trim removed the feature it needs",
    "it isn't in this executable",
    "it doesn't include the Bun command line",
    "ERR_FEATURE_REMOVED",
    "ERR_MODULE_NOT_FOUND",
)
NO_DATABASE = {"DATABASE_URL": "postgres://u:p@127.0.0.1:1/d", "REDIS_URL": "redis://127.0.0.1:1"}
ADDRESS_VARIABLES = re.compile(r"PG|MYSQL|(TLS_)?(POSTGRES|DATABASE|REDIS|VALKEY)\w*URL")
FOLDER_PREFIX = "lokma-cut-"
REFUSALS = ("which needs the command line of Bun", "in --compile-exec-argv needs the whole runtime")
MINIFIED = {("B", "module-by-computed-name-only-named"): "same", ("D", "inspect"): "differs"}
NEEDS_SEALED = {"--only-named-modules", "--no-cut"}
FALLS_BACK = "so the executable is only trimmed"
EXPECTED = ("same", "error", "ends", "refused", "red:same", "red:error")
ENDED_BY_CUT = 134
AT_ONCE = 4
RUN_SECONDS = 10
BUILD_SECONDS = 60
TABLES = ("cases.tsv", "cases-with-flags.tsv")
RESULTS = ("as expected", "repaired", "still red", "wrong")


@dataclasses.dataclass(frozen=True)
class Case:
    part: str
    name: str
    program: str
    driver: str
    line: str
    expected: str
    finding: str
    flags: str


@dataclasses.dataclass(frozen=True)
class Answer:
    code: int
    out: bytes
    err: str
    no_end: bool
    told: str = ""


@dataclasses.dataclass
class Outcome:
    case: Case
    result: str
    came: str
    code: str = "-"
    stock_code: str = "-"
    error: str = ""
    unseen: tuple = ()


def read_cases(parts):
    cases = []
    for part in parts:
        for table in TABLES:
            path = SET / part / table
            if not path.exists():
                continue
            rows = [line.split("\t") for line in path.read_text().splitlines() if line.strip()]
            for row in rows:
                if row[:2] == ["name", "program"]:
                    continue
                if len(row) < 6:
                    sys.exit(f"{part}/{table}: a line with {len(row)} columns: {row}")
                if row[4].partition("=")[0] not in EXPECTED:
                    sys.exit(f"{part}/{table}: {row[0]} expects {row[4]}, not one of {', '.join(EXPECTED)}")
                cases.append(Case(part, *row[:6], row[6] if len(row) > 6 else ""))
    return cases


class Runner:
    def __init__(self, lokma, bun, cut, minify, also, root, is_plain=False):
        self.lokma = lokma
        self.bun = bun
        self.cut = cut
        self.minify = minify
        self.also = also
        self.root = root
        self.is_plain = is_plain
        self.stock_answers = {}
        self.folders_lock = threading.Lock()
        self.deleted = []
        self.kept = []

    def limited(self, command, cwd, seconds, extra):
        env = {name: value for name, value in os.environ.items() if not ADDRESS_VARIABLES.match(name)}
        env.update(NO_DATABASE, LIMIT_SECONDS=str(seconds), LIMIT_NET="0", **extra)
        if "LOKMA_CUT" not in extra:
            env.pop("LOKMA_CUT", None)
        started = time.monotonic()
        done = subprocess.run(
            [str(Path(os.environ["LOKMA"]) / "tools/limited"), "run", *command],
            cwd=cwd,
            env=env,
            stdin=subprocess.DEVNULL,
            capture_output=True,
        )
        long = time.monotonic() - started >= seconds - 0.2
        err = "\n".join(
            line for line in done.stderr.decode(errors="replace").splitlines() if not line.startswith("limited:")
        )
        return Answer(done.returncode, done.stdout, err, long and done.returncode in (124, 137, -9))

    def fresh_copy(self, case, folder):
        source = folder / "src"
        shutil.rmtree(source, ignore_errors=True)
        shutil.copytree(self.root / "parts" / case.part, source)
        return source

    def build_and_run(self, case, folder):
        source = self.fresh_copy(case, folder)
        program = folder / "program"
        extra = {"TMPDIR": str(folder / "tmp")}
        build = self.limited(
            [
                str(self.lokma),
                "build",
                "--compile",
                *([] if self.is_plain else ["--sealed"]),
                *(["--minify"] if self.minify else []),
                *self.also,
                *[word for word in shlex.split(case.flags) if not word.startswith("./")],
                "./" + case.program,
                *[word for word in shlex.split(case.flags) if word.startswith("./")],
                "--outfile",
                str(program),
            ],
            source,
            BUILD_SECONDS,
            dict(extra, LOKMA_CUT=self.cut) if self.cut else extra,
        )
        if build.code != 0 or not program.exists():
            return build, None
        command = [str(program)] if case.driver == "-" else [self.bun, "--no-install", "./" + case.driver, str(program)]
        told = folder / "told"
        try:
            answer = self.limited(command, source, RUN_SECONDS, dict(extra, LOKMA_CUT_TOLD=str(told)))
            if told.exists():
                answer = dataclasses.replace(answer, told=told.read_text(errors="replace"))
            return build, answer
        finally:
            program.unlink(missing_ok=True)

    def stock(self, case, folder):
        key = (case.part, case.program, case.driver, case.flags)
        if key not in self.stock_answers:
            source = self.fresh_copy(case, folder)
            prefix = "--compile-exec-argv="
            options = [word.removeprefix(prefix) for word in shlex.split(case.flags) if word.startswith(prefix)]
            given = [word for option in options for word in shlex.split(option)]
            command = [self.bun, "--no-install", *given, "./" + case.program]
            if case.driver != "-":
                command = [self.bun, "--no-install", "./" + case.driver, *self.started_by(source, case, given)]
            self.stock_answers[key] = self.limited(command, source, RUN_SECONDS, {"TMPDIR": str(folder / "tmp")})
        return self.stock_answers[key]

    def started_by(self, source, case, given):
        """What the driver is given to start the source with. One that passes all its arguments on to `spawn` gets a
        whole command, with the options that the case gives the built program. The others get the one path, and see by its
        ending that it is not a built program."""
        program = str(source / case.program)
        if "argv.slice(2)" in (source / case.driver).read_text(errors="replace"):
            return [self.bun, "--no-install", *given, "run", program]
        return [program]

    def answers(self, case, folder):
        build, cut = self.build_and_run(case, folder)
        if cut is None:
            return build, None, None
        return build, cut, self.stock(case, folder)

    def hears_stderr(self, case):
        return case.driver == "-" or 'stderr: "ignore"' not in (self.root / "parts" / case.part / case.driver).read_text()

    def removing_its_folders(self, case, folder):
        """Cases that make folders under /tmp run one after the other, so that a new one is known to be theirs."""
        source = self.root / "parts" / case.part / case.program
        text = source.read_text(errors="replace") if source.exists() else ""
        if FOLDER_PREFIX not in text:
            return self.answers(case, folder)
        own = set(re.findall(r"""["'`]/?([\w.-]+)""", text))
        own |= {name for quoted in re.findall(r"""["'`](/[\w./-]+)""", text) for name in quoted.split("/")}
        with self.folders_lock:
            before = set(Path("/tmp").glob(FOLDER_PREFIX + "*"))
            try:
                return self.answers(case, folder)
            finally:
                for new in set(Path("/tmp").glob(FOLDER_PREFIX + "*")) - before:
                    self.remove_folder(new, own, case)

    def remove_folder(self, path, own, case):
        label = f"{path} ({case.part}/{case.name})"
        try:
            entries = [entry.name for entry in path.rglob("*")]
            if path.is_symlink() or path.stat().st_uid != os.getuid() or not set(entries) <= own:
                self.kept.append(label)
                return
            shutil.rmtree(path)
            self.deleted.append(label)
        except OSError:
            self.kept.append(label)

    def run(self, case, number):
        folder = self.root / f"case-{number}"
        (folder / "tmp").mkdir(parents=True)
        try:
            if not (self.root / "parts" / case.part / case.program).exists():
                return Outcome(case, "wrong", "no program", error="the file of the table is not in the folder")
            build, cut, stock = self.removing_its_folders(case, folder)
            outcome = judge(case, build, cut, stock)
            return outcome if cut is None else dataclasses.replace(outcome, unseen=unseen_errors(cut, self.hears_stderr(case)))
        except Exception as failure:
            return Outcome(case, "wrong", "runner failed", error=repr(failure))
        finally:
            shutil.rmtree(folder, ignore_errors=True)


def names_a_limit(line):
    return any(limit in line for limit in LIMITS)


def unseen_errors(cut, hears_stderr=True):
    """The errors about a missing part that the program made and did not print, each with the functions that ran. The line that
    the runtime writes by itself (`error_say_missing_part` in `src/quickjs/glue/error.c`) does not count as the program's, and
    one that is missing is told as `NOT SAID`, unless the driver of the case does not listen to it."""
    said = re.compile(r"\blokma: .*")
    text = cut.err + "\n" + cut.out.decode(errors="replace")
    by_itself = " ".join(said.findall(text))
    printed = " ".join(said.sub("", text).split())
    found = []
    for line in cut.told.splitlines():
        _, message, functions = [*line.split("\t"), "", ""][:3]
        message = " ".join(message.split())
        sentence = message.split(". ")[0]
        keep = re.search(r"--keep=\S+", message)
        if hears_stderr and " left out of this executable" in message and (keep[0] if keep else sentence) not in by_itself:
            message = "NOT SAID: " + message
        elif sentence in printed:
            continue
        if (message, functions) not in found:
            found.append((message, functions))
    return tuple(found)


def judged_errors():
    """For each case, the beginnings of the messages that somebody has judged."""
    path = SET / "unseen.tsv"
    judged = {}
    for line in path.read_text().splitlines()[1:] if path.exists() else []:
        if line:
            case, message, _ = line.split("\t")
            judged.setdefault(case, []).append(message)
    return judged


def in_the_plain_form(expected):
    """A plain build leaves out nothing that a program can ask for, so all is as on the stock Bun."""
    kind, _, ends_with = expected.partition("=")
    return "same" + (f"={ends_with}" if kind == "same" and ends_with else "")


def known_in_the_plain_form():
    path = SET / "plain.tsv"
    rows = [line.split("\t") for line in path.read_text().splitlines()[1:] if line] if path.exists() else []
    return {case: came for case, came, _ in rows}


def first_error(err, out):
    lines = err.strip().splitlines()
    for index, line in enumerate(lines):
        if re.match(r"(error|lokma|panic|[A-Za-z]*Error)\b", line) or names_a_limit(line):
            lines = lines[index:]
            break
    text = "\n".join(lines) or "stdout: " + out.decode(errors="replace").strip()
    return " ".join(text.split())[:200]


def judge(case, build, cut, stock):
    expected, _, ends_with = case.expected.partition("=")
    if cut is None:
        came = "refused" if any(reason in build.err for reason in REFUSALS) else "build failed"
        code, stock_code = str(build.code), "-"
        error = first_error(build.err, build.out)
    else:
        code, stock_code = str(cut.code), str(stock.code)
        alike = cut.code == stock.code and cut.out == stock.out
        text = cut.err + "\n" + cut.out.decode(errors="replace")
        of_stock = stock.err + "\n" + stock.out.decode(errors="replace")
        said = [limit for limit in LIMITS if limit in text and limit not in of_stock]
        error = first_error(cut.err, cut.out)
        if stock.no_end:
            came, error = "no end on the stock bun", first_error(stock.err, stock.out)
        elif stock.code != int(ends_with or 0):
            came, error = f"no measure: the stock bun ends with {stock.code}", first_error(stock.err, stock.out)
        elif not stock.out.strip():
            came, error = "no measure: the stock bun prints nothing", ""
        elif cut.no_end:
            came = "no end"
        elif said and (cut.code != 0 or cut.out != stock.out):
            came = "ends" if cut.code == ENDED_BY_CUT else "error"
            if not any(limit in error for limit in said):
                line = next(line for line in text.splitlines() if any(limit in line for limit in said))
                error = first_error(line, b"")
        elif alike:
            falls_back = expected == "refused" and FALLS_BACK in build.err + "\n" + build.out.decode(errors="replace")
            came = "refused" if falls_back else "same"
        else:
            came = "differs"
    if came not in ("same", "error", "ends", "differs") and came != expected:
        result = "wrong"
    elif expected.startswith("red:"):
        result = "repaired" if came == expected.removeprefix("red:") else "still red"
    else:
        result = "as expected" if came == expected else "wrong"
    return Outcome(case, result, came, code, stock_code, error)


def run_planted(lokma, bun, root):
    """Whether the search for unseen errors finds each one that a program of `planted/` swallows, and no other."""
    folder = SET / "planted"
    rows = [line.split("\t") for line in (folder / "planted.tsv").read_text().splitlines()[1:] if line]
    (root / "parts").mkdir(parents=True)
    shutil.copytree(folder, root / "parts" / "planted")
    runner = Runner(lokma, bun, "tell", False, ["--only-named-modules"], root)
    failed = False
    for number, (program, wanted) in enumerate(rows):
        case = Case("planted", program, program, "-", "-", "same", "", "")
        build, cut = runner.build_and_run(case, root / f"case-{number}")
        found = [message for message, _ in unseen_errors(cut)] if cut else [first_error(build.err, build.out)]
        is_right = cut is not None and (found == [] if wanted == "-" else any(wanted in message for message in found))
        failed |= not is_right
        print(f"{'found' if is_right else 'WRONG'}: {program}: {' | '.join(found) or 'nothing unseen'}")
    return failed


def condition_words():
    words = set()
    for line in (SET.parent / "conditions.txt").read_text().splitlines():
        condition = line.split("\t")[0]
        if line.startswith("#") or condition in ("always", "never"):
            continue
        for token in condition.split():
            words.update(re.findall(r"[\w$]+", token.split(":", 1)[-1]))
    return words


def name_warnings(cases, root):
    asked = condition_words()
    warnings = {}
    for case in cases:
        source = root / "parts" / case.part / case.program
        if not source.exists():
            continue
        held = set(re.findall(r"[\w$]+", source.read_text(errors="replace")))
        added = [
            word
            for word in re.findall(r"[A-Za-z]+", Path(case.program).stem)
            if len(word) >= 4 and word in asked and word not in held
        ]
        if added:
            warnings[f"{case.part}/{case.program}"] = added
    return warnings


def table(outcomes, parts):
    lines = ["part  cases  " + "  ".join(RESULTS)]
    for part in [*parts, "all"]:
        of_part = [o for o in outcomes if part in (o.case.part, "all")]
        counts = [str(sum(o.result == result for o in of_part)).rjust(len(result)) for result in RESULTS]
        lines.append(f"{part:<4}  {len(of_part):>5}  " + "  ".join(counts))
    return "\n".join(lines)


def write_tsv(path, outcomes):
    head = "part name program driver line expected finding flags result came exit stock-exit error".split()
    rows = [head]
    for o in outcomes:
        error = "" if o.result == "as expected" and o.came == "same" else o.error
        rows.append([*dataclasses.astuple(o.case), o.result, o.came, o.code, o.stock_code, error])
    Path(path).write_text("".join("\t".join(row) + "\n" for row in rows))


def main():
    parser = argparse.ArgumentParser(description="Runs the cases of the cut set against a Lokma binary.")
    parser.add_argument("lokma")
    parser.add_argument("--part", action="append", help="only this part, may be given more than once")
    parser.add_argument("--only", help="only the cases with this name")
    parser.add_argument("--mark", action="store_true", help="build with LOKMA_CUT=mark")
    parser.add_argument("--tell", action="store_true", help="build with LOKMA_CUT=tell, and list the errors that nobody saw")
    parser.add_argument("--planted", action="store_true", help="see that --tell finds errors that were swallowed on purpose")
    parser.add_argument("--minify", action="store_true", help="build with --minify")
    parser.add_argument("--plain", action="store_true", help="build without --sealed, as nearly everybody does")
    parser.add_argument("--also", default="", help="more options for every build, such as --also=--no-compile-autoload-dotenv")
    parser.add_argument("--tsv", help="write all results to this file")
    args = parser.parse_args()

    if "LOKMA" not in os.environ:
        sys.exit("start this from a shell that has sourced tools/env.sh")
    lokma = Path(args.lokma).resolve()
    if not lokma.is_file():
        sys.exit(f"no such binary: {args.lokma}")
    bun = shutil.which("bun")
    if not bun:
        sys.exit("no stock bun in PATH")

    parts = args.part or sorted(p.name for p in SET.iterdir() if p.is_dir() and (p / "cases.tsv").exists())
    root = OUT / f"run-{os.getpid()}"
    started = time.monotonic()
    folders_before = set(Path("/tmp").glob(FOLDER_PREFIX + "*"))
    shutil.rmtree(root, ignore_errors=True)
    if args.planted:
        try:
            sys.exit(1 if run_planted(lokma, bun, root) else 0)
        finally:
            shutil.rmtree(root, ignore_errors=True)
    (root / "parts").mkdir(parents=True)
    try:
        for part in parts:
            if not (SET / part).is_dir():
                sys.exit(f"no such part: {part}")
            shutil.copytree(SET / part, root / "parts" / part)
        cases = [c for c in read_cases(parts) if args.only in (None, c.name)]
        if args.plain:
            known = known_in_the_plain_form()
            cases = [c for c in cases if not NEEDS_SEALED.intersection(c.flags.split())]
            cases = [dataclasses.replace(c, expected=known.get(f"{c.part}/{c.name}") or in_the_plain_form(c.expected)) for c in cases]
        if args.minify and not args.plain:
            cases = [dataclasses.replace(c, expected=MINIFIED.get((c.part, c.name), c.expected)) for c in cases]
        if not cases:
            sys.exit("no case")
        runner = Runner(lokma, bun, "tell" if args.tell else "mark" if args.mark else None, args.minify, shlex.split(args.also), root, args.plain)
        outcomes = []
        pool = concurrent.futures.ThreadPoolExecutor(AT_ONCE)
        try:
            for outcome in pool.map(runner.run, cases, range(len(cases))):
                outcomes.append(outcome)
                case = outcome.case
                if outcome.result in ("repaired", "wrong"):
                    print(
                        f"{outcome.result}: {case.part}/{case.name}, line {case.line}: came {outcome.came}"
                        f" (exit {outcome.code}, stock {outcome.stock_code}), expected {case.expected}:"
                        f" {outcome.error}",
                        flush=True,
                    )
        finally:
            pool.shutdown(cancel_futures=True)
        warnings = name_warnings(cases, root)
    finally:
        shutil.rmtree(root, ignore_errors=True)

    print(table(outcomes, parts))
    came = [o.came for o in outcomes if o.result == "as expected"]
    print(f"as expected: {came.count('same')} same, {came.count('error')} error")
    for program, words in warnings.items():
        print(f"warning: the file name of {program} adds what its source does not hold: {', '.join(words)}")
    for label in runner.deleted:
        print(f"deleted folder: {label}")
    named = {label.split(" ")[0] for label in runner.deleted + runner.kept}
    for label in runner.kept:
        if Path(label.split(" ")[0]).exists():
            print(f"folder left, holds what its program does not name: {label}")
    for path in sorted(set(Path("/tmp").glob(FOLDER_PREFIX + "*")) - folders_before):
        if str(path) not in named:
            print(f"folder new during this run, not known to be of a case, left: {path}")
    if args.tsv:
        write_tsv(args.tsv, outcomes)
    judged = judged_errors()
    open_errors = {}
    for outcome in outcomes:
        for message, functions in outcome.unseen:
            case = f"{outcome.case.part}/{outcome.case.name}"
            if not any(message.startswith(begin) for begin in judged.get(case, [])):
                open_errors.setdefault((message, functions), []).append(case)
    for (message, functions), names in open_errors.items():
        print(f"unseen: {message}\t{functions}\tin {', '.join(names)}")
    print(f"{time.monotonic() - started:.0f} s")
    sys.exit(1 if open_errors or any(o.result == "wrong" for o in outcomes) else 0)


if __name__ == "__main__":
    main()
