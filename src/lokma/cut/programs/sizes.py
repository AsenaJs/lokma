"""Builds some small programs with a Lokma binary and prints how large they are, beside the sizes of the build before.

    . $LOKMA/tools/env.sh
    python3 src/lokma/cut/programs/sizes.py <lokma binary> [--before <lokma binary or table>] [--tsv <file>]

The programs are in `sizes/`, with an option of the build in the last column of a line that has one. Each is built with
`--compile --sealed` and `LOKMA_CUT=mark`, so that a binary that does not cut by itself can be compared and one that cannot
cut fails, one after the other, and is deleted at once. `--tsv` writes a table that the next build takes as `--before`. A
binary of the build before does as well, then both are measured.

Exit code 1 when a program does not build, or has grown by more than `JUMP` bytes. The rules of the cut are shared, so one
that brings too much shows here in the programs that it is about, and not in `hello`.
"""

import argparse
import os
import shutil
import subprocess
import sys
from pathlib import Path

PROGRAMS = Path(__file__).resolve().parent / "sizes"
OUT = Path("/tmp/lokma-read/cut-sizes")
JUMP = 50_000


def rows_of(path):
    return [line.split("\t") for line in path.read_text().splitlines() if line.strip()]


def is_binary(path):
    with open(path, "rb") as file:
        return file.read(4) == b"\x7fELF"


def size_of(lokma, program, flags, folder):
    built = folder / "program"
    env = dict(os.environ, TMPDIR=str(folder), LIMIT_SECONDS="60", LOKMA_CUT="mark")
    command = [str(lokma), "build", "--compile", "--sealed", *flags, "./" + program, "--outfile", str(built)]
    limited = str(Path(os.environ["LOKMA"]) / "tools/limited")
    done = subprocess.run([limited, "run", *command], cwd=PROGRAMS, env=env, stdin=subprocess.DEVNULL, capture_output=True)
    if done.returncode != 0 or not built.exists():
        print(f"{program} does not build: {done.stderr.decode(errors='replace')[-300:]}", file=sys.stderr)
        return None
    size = built.stat().st_size
    built.unlink()
    return size


def measure(lokma):
    folder = OUT / f"run-{os.getpid()}"
    folder.mkdir(parents=True)
    try:
        rows = rows_of(PROGRAMS / "programs.tsv")
        return {name: size_of(lokma, program, flags, folder) for name, program, *flags in rows}
    finally:
        shutil.rmtree(folder, ignore_errors=True)


def main():
    parser = argparse.ArgumentParser(description="Prints the sizes of some small programs.")
    parser.add_argument("lokma", type=Path)
    parser.add_argument("--before", type=Path, help="the binary of the build before, or its table")
    parser.add_argument("--tsv", type=Path, help="write the sizes to this file")
    args = parser.parse_args()
    if "LOKMA" not in os.environ:
        sys.exit("start this from a shell that has sourced tools/env.sh")

    sizes = measure(args.lokma.resolve())
    before = {}
    if args.before is not None:
        of_table = lambda path: {name: int(size) for name, size in rows_of(path)}
        before = measure(args.before.resolve()) if is_binary(args.before) else of_table(args.before)
    if args.tsv is not None:
        args.tsv.write_text("".join(f"{name}\t{size}\n" for name, size in sizes.items() if size is not None))

    failed = False
    print("| Program | Before | Now | Difference | |\n|---|---|---|---|---|")
    for name, size in sizes.items():
        old = before.get(name)
        known = size is not None and old is not None
        verdict = "does not build" if size is None else "**jump**" if known and size - old > JUMP else ""
        failed |= verdict != ""
        shown = [f"{value:,}" if value is not None else "-" for value in (old, size)]
        print(f"| {name} | {shown[0]} | {shown[1]} | {f'{size - old:+,}' if known else '-'} | {verdict} |")
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
