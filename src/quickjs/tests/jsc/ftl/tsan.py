"""tsan.py <engine> <folder> <known.tsv> [how many]: the reports of the thread sanitizer in the folder, sorted by kind and by the functions of both ways; the first one of each kind whole, in <folder>/kinds.txt.
known.tsv: a pattern, a tab, and why JavaScriptCore has the same race and what makes it harmless; such reports are only counted."""
import collections, re, subprocess, sys
from pathlib import Path

engine, folder, most = sys.argv[1], Path(sys.argv[2]), int(sys.argv[4]) if len(sys.argv) > 4 else 25
text = "\n".join(f.read_text(errors="replace") for f in folder.glob("report*"))
places = sorted(set(re.findall(r"\(first\+(0x[0-9a-f]+)\)", text)))
said = subprocess.run(["llvm-symbolizer", "-f", "-s", "-i", "-e", engine], input="\n".join(places), capture_output=True, text=True).stdout.strip().split("\n\n")
names = {p: " < ".join(f"{a}({b.rsplit(':', 1)[0]})" for a, b in zip(*[iter(s.split("\n"))] * 2)) for p, s in zip(places, said)}
text = re.sub(r"<null> <null> \(first\+(0x[0-9a-f]+)\)(?: \(BuildId: \w+\))?", lambda m: names.get(m[1], m[1]), text)
kinds, first = collections.Counter(), {}
for r in re.split(r"={18}", text):
    kind = re.search(r"ThreadSanitizer: (.*?) \(", r)
    if not kind:
        continue
    ways = [" < ".join([x for line in re.findall(r"#\d+ (.*)", b) for x in line.split(" < ")][:4]) for b in re.split(r"\n\s*\n", r) if "#0 " in b][:2]
    ways = [re.sub(r"\(BuildId[^)]*\)|\s+$", "", w) for w in ways]
    key = f"{kind[1]}: " + " || ".join(ways)
    kinds[key] += 1
    first.setdefault(key, r)
(folder / "kinds.txt").write_text("\n".join(f"### {kinds[k]} x\n{first[k]}" for k, _ in kinds.most_common()))
known = [line.split("\t") for line in Path(sys.argv[3]).read_text().split("\n") if "\t" in line]
left = [(k, n) for k, n in kinds.most_common() if not any(re.search(p, k) or re.search(p, " || ".join(reversed(k.split(" || ")))) for p, _ in known)]
print(sum(kinds.values()), "reports,", len(kinds), "kinds;", sum(n for _, n in left), "of them,", len(left), "kinds, not known")
for k, n in left[:most]:
    print(n, k)
