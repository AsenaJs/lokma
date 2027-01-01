#!/usr/bin/env python3
"""Which test of JavaScriptCore's testb3_1.cpp to testb3_8.cpp has a counterpart in testb3.c, and at which level it passes.

testb3_table.py SOURCE STATUS > testb3.tsv
SOURCE is the folder with JavaScriptCore's b3/testb3_*.cpp, STATUS the output of `STATUS=1 testb3` (one name and five numbers a line). Only names are read out of the source."""
import collections, glob, re, sys
LEFT_OUT = [
    (r"Vector|SIMD|Swizzle|^MulByElement|Shuffle.*(I8|128)|128|^ExtMul|AndNot.*V|Bitwise.*V|^(Unary|Binary)Swizzle|Dup|Lane|Pairwise|Narrow.*(Sat|I)", "vectors"),
    (r"Wasm|WebAssembly|^FastTLS|^StoreAfterClobber.*Wasm", "WebAssembly"),
    (r"Interpreter|PCOriginMap|PCToOriginMap|ProcedureName|ComputeDivisionMagic|PrologueGenerator|OptionalJump", "asks the C++ classes of JavaScriptCore, not an answer of code"),
]
status = collections.defaultdict(lambda: [1] * 5)
rows = collections.Counter()
for line in open(sys.argv[2]):
    name, *levels = line.rstrip("\n").split("\t")
    if len(levels) == 5:
        base = name.split("#")[0]
        rows[base] += 1
        status[base] = [max(a, int(b)) if int(b) else 0 for a, b in zip(status[base], levels)]
print("file\ttest\trows\tinterpreter\tphases\tlevel0\tlevel1\tlevel2\twhy_not")
count = collections.Counter()
seen = set()
for file in sorted(glob.glob(sys.argv[1] + "/testb3_[1-8].cpp")):
    for name in re.findall(r"^(?:static |inline )*void (test\w+)\(", open(file).read(), re.M):
        if name in seen:
            continue
        seen.add(name)
        short = file.split("/")[-1]
        if name in rows:
            words = ["passes" if x == 1 else "FAILS" if x else "not run" for x in status[name]]
            count["counterpart"] += 1
            for level, word in enumerate(words):
                count[f"{level} {word}"] += 1
            print(short, name, rows[name], *words, "", sep="\t")
        else:
            why = next((w for p, w in LEFT_OUT if re.search(p, name[4:])), "NOT YET")
            count[why] += 1
            print(short, name, 0, *["-"] * 5, why, sep="\t")
print(f"{len(seen)} tests of JavaScriptCore; {sum(rows.values())} rows of ours, {sum(1 for r in rows if r not in seen)} names only ours", file=sys.stderr)
for key, value in sorted(count.items()):
    print(f"  {value:5} {key}", file=sys.stderr)
