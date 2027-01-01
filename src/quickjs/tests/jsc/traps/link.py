"""link.py <core folder of tests/jsc/core/link.py> <test.c> <result> [plant.c=object ...]: links a test with the objects of the joined core, without its main.c."""
import json, os, re, subprocess, sys
from pathlib import Path
core, test, result = map(Path, sys.argv[1:4])
how = json.loads((core / "link.json").read_text())
objects = [o for o in how["objects"] if not Path(o).name.startswith("main-")]
for each in sys.argv[4:]:
    stem, object = each.split("=")
    objects = [object if Path(o).name.startswith(stem + "-") else o for o in objects]
wraps = [f"-Wl,--wrap={n}" for n in sorted(set(re.findall(r"--wrap=(\w+)", (core.parent / "src/quickjs/tests/jsc/core/link.py").read_text())))]
flags = how["flags"] + wraps + [f"-I{Path(__file__).resolve().parent}", f"-I{core.parent}/src/quickjs/tests/jsc/core", f"-I{core.parent}/src/quickjs/engine"]
sys.exit(subprocess.run(["limited", "free", "nice", "clang", *flags, "-fuse-ld=lld", "-o", str(result), str(test), *objects, str(core / "standins.o"), "-lm", "-lpthread"]).returncode)
