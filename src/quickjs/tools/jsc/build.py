#!/usr/bin/env python3
"""The test engine: the core of JavaScriptCore with all its tiers, and the driver tests/jsc/core/main.c. Nothing of it is in a program that a user has.

    build.py <folder> [--arch=x64|arm64] [--kind=test|fast|full|tsan] [--renew] [--jobs=4] [--go-on]

test: address sanitizer. full: with undefined behaviour too. tsan: threads. fast: without, -O2, for numbers. The engine is <folder>/first.

Parser, library and operators are the files of today's engine (engine/quickjs.c names them), read with LOKMA_CORE. What of them the new core has for itself stands in jsc/engine.tsv:

    open     a static function that files of jsc/ ask for
    given    a function with a body in jsc/
    stops    a function that reaches into a layout that is gone and that nobody has written anew: it says its name and ends the process
    out      a declaration that the new core has in another form

A function that does not compile and has no row there ends the build. --renew tries which rows are needed and writes the list anew. --go-on links without the files that do not compile. Names that no file has become stand-ins that stop (<folder>/missing.txt).
"""
import concurrent.futures, hashlib, json, os, re, shutil, subprocess, sys
from pathlib import Path

quickjs = Path(__file__).resolve().parents[2]
words = dict((a[2:].split("=", 1) + ["yes"])[:2] for a in sys.argv[1:] if a.startswith("--"))
out = Path(next(a for a in sys.argv[1:] if not a.startswith("--"))).resolve()
if out == quickjs or (out / "engine").resolve() == quickjs / "engine":
    sys.exit("choose a build directory separate from engine sources")
arch, kind, jobs = words.get("arch", "x64"), words.get("kind", "test"), int(words.get("jobs", 4))
limited = os.environ.get("LIMITED") or shutil.which("limited") or sys.exit("limited is not in the path: source tools/env.sh")
rows = quickjs / "jsc/engine.tsv"
OWN = ("core/names.c", "core/texts.c", "core/texts_make.c", "core/bigint.c")
LAYOUTS = """JSMallocState JSRuntime JSContext JSObject JSString JSStringRope JSShape JSShapeProperty JSProperty JSVarRef JSStackFrame JSFunctionBytecode JSAtomStruct JSClass JSGCObjectHeader JSRefCountHeader
JSFreeShape JSStringSlice JSStringUpdate JSMallocBlockHeader JSBigInt""".split()
TYPES = "JSMallocBlockHeader JSFunctionBytecode JSVarRef JSStackFrame JSShapeProperty JSProperty JSShape JSGCObjectHeader JSStringRope JSRefCountHeader JSClass JSAsyncFunctionData".split()
FOLDERS = "jsc/borders . engine jsc jsc/runtime jsc/heap jsc/bytecode jsc/interpreter jsc/llint jsc/jit jsc/assembler jsc/dfg jsc/wtf/graph jsc/ftl jsc/b3 jsc/b3/air".split()
SANITIZERS = {"test": ["-fsanitize=address"], "full": ["-fsanitize=address,undefined", "-fno-sanitize-recover=undefined"], "tsan": ["-fsanitize=thread"], "fast": []}[kind]
INLINE = r"\b(inline|no_inline|force_inline|always_inline|js_force_inline)\b ?"


def run(*command, **more):
    return subprocess.run([limited, "free", "nice", *map(str, command)], capture_output=True, text=True, cwd=quickjs, **more)


def headers_of_arm64():
    at = Path(re.search(r'lib_dir[^"]*"([^"]+)"', subprocess.run(["zig", "env"], capture_output=True, text=True).stdout)[1]) / "libc/include"
    return ["--target=aarch64-unknown-linux-gnu", "-nostdlibinc", "-D__GLIBC_MINOR__=36", *(w for n in ("aarch64-linux-gnu", "generic-glibc", "aarch64-linux-any", "any-linux-any") for w in ("-isystem", at / n))]


target = headers_of_arm64() if arch == "arm64" else []
FLAGS = [*target, "-std=gnu23", "-DLOKMA_CORE=1", "-DLOKMA_JSVALUE64", "-DLOKMA_REGISTERS",
         "-DLOKMA_JIT", "-DLOKMA_DFG", "-DLOKMA_FTL", "-DLOKMA_JIT_TESTS",
         "-D_GNU_SOURCE", "-funsigned-char", "-mno-implicit-float" if kind == "fast" else "-w", "-w",
         f"-I{out}", "-Ijsc/borders", f"-I{out}/engine", *(f"-I{f}" for f in FOLDERS)]


def as_core(source):
    """The lines that a build with LOKMA_CORE reads."""
    lines, stack = [], []
    for line in source.split("\n"):
        word = re.match(r"\s*#\s*(ifdef|ifndef|if|else|elif|endif)\b\s*(.*)", line)
        kept = all(s[1] for s in stack)
        if word and word[1] in ("ifdef", "ifndef", "if"):
            ours = word[1] != "if" and word[2].strip() == "LOKMA_CORE"
            stack.append([ours, word[1] == "ifdef" if ours else True])
            line = None if ours else line
        elif word and stack and stack[-1][0]:
            if word[1] == "endif":
                stack.pop()
            else:
                stack[-1][1] = not stack[-1][1]
            line = None
        elif word and word[1] == "endif":
            stack.pop()
        if line is not None and kept and all(s[1] for s in stack):
            while line.startswith("{") and lines and not lines[-1].strip():
                lines.pop()
            lines.append(line)
    return lines


def functions(lines):
    """(first line of the body, last line, name) of each function: its braces stand in the first column."""
    found, i = [], 0
    while i < len(lines):
        inline = re.match(r"(?!struct|typedef|union|enum|#|//|\*|/\*)[A-Za-z_][^;={]*?\b(\w+)\([^={]*\)\s*\{", lines[i])
        if inline:
            end = i if re.search(r"\}\s*$", lines[i]) else next(k for k in range(i, len(lines)) if lines[k].startswith("}"))
            found.append((i, end, inline[1]))
            i = end
        elif lines[i].startswith("{"):
            end = i if lines[i].rstrip().endswith("}") else next(k for k in range(i, len(lines)) if lines[k].startswith("}"))
            head, k = [], i - 1
            while k >= 0 and lines[k].strip() and not lines[k].startswith(("}", "//", "#else", "#if")) and not lines[k].rstrip().endswith((";", "*/", "}")):
                if not lines[k].startswith("#"):
                    head.insert(0, lines[k])
                k -= 1
            name = re.search(r"(\w+)\s*\(", re.sub(r"__attribute__\s*\(\(.*?\)\)|JS_PRINTF_FORMAT_ATTR\(.*?\)", "", " ".join(head)))
            found.append((i, end, name[1] if name else "?"))
            i = end
        i += 1
    return found


def declaration_at(lines, line):
    a = line
    while a > 0 and lines[a - 1].strip() and not re.match(r"[}#]|///|.*;\s*$", lines[a - 1]):
        a -= 1
    depth, b = 0, a
    while b < len(lines) - 1:
        code = re.sub(r'"(\\.|[^"\\])*"|\'(\\.|[^\'\\])*\'|/\*.*?\*/|//.*', "", lines[b])
        depth += code.count("{") - code.count("}")
        if b >= line and not depth and re.search(r"[;}]\s*$", code):
            break
        b += 1
    return a, b


files = [f for f in re.findall(r'^#include "((?:core|shared|operators|arguments|interpreter|calls|parser|image|library)/\w+\.c)"', (quickjs / "engine/quickjs.c").read_text(), re.M) if f not in ("core/weak_keys.c", "core/weak_dead.c")]
files.insert(files.index("operators/bigint.c"), "core/bigint.c")
text = {f: as_core((quickjs / ("jsc" if f in OWN else "engine") / f).read_text()) for f in files}
text["shared/api.h"] = as_core((quickjs / "engine/shared/api.h").read_text())


def layouts():
    head = text["core/head.c"]
    for name in LAYOUTS:
        at = next((i for i, l in enumerate(head) if re.match(rf"(typedef )?(struct|union) {name}( {{|$)", l) and "{" in l), None)
        if at is not None:
            blank(head, at, next(k for k in range(at, len(head)) if head[k].startswith("}")))
    at = next(i for i, l in enumerate(head) if re.match(r"\s*JS_CLASS_OBJECT = 1", l))
    blank(head, next(i for i in range(at, 0, -1) if "enum" in head[i]), next(i for i in range(at, len(head)) if head[i].startswith("}")))
    objects = text["core/objects.c"]
    at = next(i for i, l in enumerate(objects) if l.startswith("typedef struct JSWalk {"))
    blank(objects, at, next(i for i in range(at, len(objects)) if objects[i].startswith("}")))
    for f, lines in text.items():
        for i, l in enumerate(lines):
            if '#include "../shared/api.h"' in l:
                lines[i] = '#include "engine/shared/api.h"'
            elif '#include "../write_barrier.h"' in l:
                lines[i] = '#include "heap.h"'
            elif '#include "../doors.h"' in l:
                lines[i] = '#include "jsc/borders/doors.h"'
            elif re.match(r'#include "\.\./doors_\w+_today\.h"', l):
                lines[i] = ""


def blank(lines, a, b):
    lines[a:b + 1] = [""] * (b - a + 1)


def open_up(name):
    for lines in text.values():
        for i, line in enumerate(lines):
            if re.match(rf"static\b.*\b{name}\(", line):
                lines[i] = re.sub(rf"^static |\b(__maybe_unused|JS_DOOR) |{INLINE}", "", line)
            elif re.match(rf"{name}\(", line) and lines[i - 1].startswith("static"):
                lines[i - 1] = re.sub(rf"^static |{INLINE}", "", lines[i - 1])


def give(f, a, b):
    """The body goes, the declaration stays."""
    lines = text[f]
    if a == b and not lines[a].startswith("{") or lines[a].endswith("{") and not lines[a].startswith("{"):
        lines[a] = re.sub(INLINE, "", lines[a][:lines[a].index("{")]).rstrip() + ";"
        blank(lines, a + 1, b) if b > a else None
        return
    k = a - 1
    while k >= 0 and lines[k].strip() and not lines[k].startswith(("}", "//")) and not lines[k].rstrip().endswith((";", "*/", "}")):
        lines[k] = re.sub(INLINE, "", lines[k])
        k -= 1
    lines[next(i for i in range(a - 1, -1, -1) if not lines[i].startswith("#"))] += ";"
    blank(lines, a, b)


def stop(f, a, b, name):
    text[f][a:b + 1] = [text[f][a].split("{")[0] + f'{{ core_door("{name}"); }}'] + [""] * (b - a)


def leave_out(f, a, b):
    name = re.match(r"(?:typedef )?struct (\w+)", text[f][a])
    blank(text[f], a, b)
    if name and b > a:
        text[f][a] = f"typedef struct {name[1]} {name[1]};"


def place(f, name):
    return next(((a, b) for a, b, n in functions(text[f]) if n == name), None)


def omit_unused_magic(objects, unit):
    name = "js_call_c_function_data_magic"
    if len(re.findall(rf"\b{name}\b", unit)) != 1 or not re.search(rf"\bstatic\s+JSValue\s+{name}\s*\(", unit):
        return
    lines = objects.read_text().split("\n")
    for first, last, function in functions(lines):
        if function == name:
            start = first
            while start and lines[start - 1].strip() and not lines[start].startswith("static JSValue " + name + "("):
                start -= 1
            if not lines[start].startswith("static JSValue " + name + "("):
                return
            blank(lines, start, last)
            objects.write_text("\n".join(lines))
            return


def write():
    """Files that did not change keep their time."""
    numbers = "".join(sorted(set(re.findall(r"#define (?:JS_THROW_|OP_DEFINE_METHOD_)\w+ +\d+\n", (quickjs / "engine/interpreter/interpreter.c").read_text()))))
    neighbours = [quickjs / "jsc/runtime/JSAPIProperties.c", *sorted((quickjs / "jsc/doors").glob("*.c"))]
    made = {f"engine/{f}": "\n".join(lines) for f, lines in text.items()}
    made["before.h"] = '#include "JSGlobalObject.h"\n#include "JSWalk.h"\n_Noreturn void core_door(const char *name);\nJSValue js_exception_get(const VM *vm);\n' + numbers + "".join(f"typedef struct {t} {t};\n" for t in TYPES)
    made["engine.c"] = '#include "before.h"\n' + "".join(f'#include "engine/{f}"\n' for f in files) + "".join(f'#include "{f}"\n' for f in [quickjs / "jsc/runtime/JSAPI.c", *neighbours]) + f'#undef malloc\n#undef free\n#undef realloc\n#include "{quickjs}/jsc/bytecompiler/UnlinkedCode.c"\n'
    for path, body in made.items():
        to = out / path
        if to.resolve() != to or (to.exists() and to.stat().st_nlink > 1):
            sys.exit(f"unsafe generated path: {to}")
        to.parent.mkdir(parents=True, exist_ok=True)
        if not to.exists() or to.read_text() != body:
            to.write_text(body)
    for f in quickjs.glob("engine/*.h"):
        to = out / "engine" / f.name
        if not to.is_symlink() or to.resolve() != f:
            to.unlink(missing_ok=True)
            to.symlink_to(f)
    unit = run("clang", *FLAGS, "-E", "-P", out / "engine.c")
    if unit.returncode:
        sys.exit(unit.stderr or f"preprocessing failed with status {unit.returncode}")
    omit_unused_magic(out / "engine/core/objects.c", unit.stdout)


def errors():
    done = run("clang", *FLAGS, "-fsyntax-only", "-ferror-limit=0", "-fno-caret-diagnostics", out / "engine.c")
    diagnostics = re.findall(rf"^(?:{re.escape(str(out))}/)?(?:engine/)?(\S+?):(\d+):\d+: (?:fatal )?error: (.*)$", done.stderr, re.M)
    if done.returncode and (not diagnostics or done.returncode < 0):
        sys.exit(done.stderr or f"clang failed with status {done.returncode}")
    return diagnostics


def renew():
    """Which rows are needed today: names with a body in jsc/, and whatever the compiler refuses."""
    list_, given = [], set()
    asked = [r.split("\t")[2] for r in rows.read_text().splitlines()[1:] if r.startswith("open\t")]
    for name in asked:
        open_up(name)
        list_.append(("open", "", name, ""))
    for f in [*(quickjs / "jsc").rglob("*.c")]:
        if "standin" not in f.parts:
            body = f.read_text()
            given |= {n for _, _, n in functions(body.split("\n"))} | set(re.findall(r"^(?!static)[A-Za-z][\w \*]*?\b(\w+)\([^;]*\) \{ .*\}$", body, re.M))
    for f in files:
        for name in [n for _, _, n in functions(text[f]) if f not in OWN and n in given and n != "?"]:
            give(f, *place(f, name))
            list_.append(("given", f, name, ""))
    for turn in range(30):
        write()
        inside, outside, unresolved = {}, [], []
        extents = {f: functions(lines) for f, lines in text.items()}
        for file, line, message in errors():
            f, line = file.removeprefix("engine/"), int(line) - 1
            if f not in text:
                clash = re.search(r"(?:conflicting types for|declaration of) '(\w+)'", message)
                hit = next(((g, a) for g, found in extents.items() for a, _, n in found if clash and n == clash[1]), None)
                if not hit:
                    unresolved.append(f"{file}:{line + 1}: {message}")
                    continue
                outside.append((*hit, message))
            elif each := next(((a, b, n) for a, b, n in extents[f] if a <= line <= b), None):
                inside.setdefault((f, *each), message)
            else:
                outside.append((f, line, message))
        print(f"turn {turn}: {len(inside)} bodies refused, {len(outside)} declarations", flush=True)
        if not inside and not outside:
            if unresolved:
                sys.exit("\n".join(unresolved))
            break
        for (f, a, b, name), message in inside.items():
            if name == "js_call_c_function_data_magic":
                sys.exit(f"{f}: {name} still referenced: {message}")
            stop(f, a, b, name)
            list_.append(("stops", f, name, re.sub(r" \(aka .*", "", message)))
        for f, line, message in outside if not inside else []:
            if text[f][line].strip():
                a, b = declaration_at(text[f], line)
                list_.append(("out", f, text[f][a].strip(), re.sub(r" \(aka .*", "", message)))
                leave_out(f, a, b)
    else:
        sys.exit("still refused")
    run("clang", *FLAGS, "-fsyntax-only", out / "engine.c", check=True)
    order = ["open", "given", "stops", "out"]
    rows.write_text("what\tfile\tname\twhy\n" + "".join("\t".join(r) + "\n" for r in sorted(set(list_), key=lambda r: (order.index(r[0]), r[1:]))))


def choose():
    for what, f, name, _ in (r.split("\t") for r in rows.read_text().splitlines()[1:]):
        if what == "open":
            open_up(name)
        elif what == "out":
            at = [i for i, l in enumerate(text[f]) if l.strip() == name]
            len(at) == 1 or sys.exit(f"jsc/engine.tsv: {len(at)} lines of engine/{f} are: {name}. --renew writes the list anew")
            leave_out(f, *declaration_at(text[f], at[0]))
        else:
            at = place(f, name) or sys.exit(f"jsc/engine.tsv: engine/{f} has no function {name}. --renew writes the list anew")
            give(f, *at) if what == "given" else stop(f, *at, name)
    write()


out.mkdir(parents=True, exist_ok=True)
layouts()
renew() if "renew" in words else choose()
store = out / "objects"
store.mkdir(exist_ok=True)
listed = subprocess.run([limited, "run", "bun", "tools/jsc-files.ts", arch, "tests"], capture_output=True, text=True, cwd=quickjs)
listed.returncode and sys.exit(listed.stderr)
common = [*FLAGS, "-ffunction-sections", "-g1", *SANITIZERS, "-fno-omit-frame-pointer"]
sources = [(quickjs / p, ([] if kind == "fast" else ["-O1"]) + [f for f in flags.split() if kind == "fast" or f != "-Os"] + (["-fno-sanitize=all"] if p.startswith("jsc/llint/") else [])) for p, _, flags in (l.split("\t") for l in listed.stdout.splitlines())]
plain = ["-O2"] if kind == "fast" else ["-O1"]
sources += [(quickjs / f, plain) for f in ("engine/libunicode.c", "engine/dtoa.c", *(f"tests/jsc/core/{n}.c" for n in ("main", "baseline_standins", "cache_judge")))]
sources.append((out / "engine.c", ["-O0"] if kind in ("test", "tsan") else plain))


def digest(paths):
    return hashlib.sha256(b"".join(hashlib.sha256(Path(p).read_bytes()).digest() for p in paths)).hexdigest()


def compiled(each):
    source, more = each
    command = [*common, *more, "-c", str(source)]
    at = store / f"{source.stem}-{hashlib.sha256(' '.join(map(str, command)).encode()).hexdigest()[:16]}.o"
    known = at.with_suffix(".json")
    if at.exists() and known.exists():
        was = json.loads(known.read_text())
        if all((quickjs / p).exists() for p in was["reads"]) and digest([quickjs / p for p in was["reads"]]) == was["digest"]:
            return source, at, ""
    done = run("clang", *command, "-MMD", "-MF", at.with_suffix(".d"), "-o", at)
    if done.returncode:
        return source, at, done.stderr or f"exit {done.returncode}"
    reads = at.with_suffix(".d").read_text().replace("\\\n", " ").split(":", 1)[1].split()
    known.write_text(json.dumps({"reads": reads, "digest": digest([quickjs / p for p in reads])}))
    return source, at, ""


with concurrent.futures.ThreadPoolExecutor(jobs) as pool:
    done = list(pool.map(compiled, sources))
for source, _, said in done:
    if said:
        print(f"{source.relative_to(quickjs) if source.is_relative_to(quickjs) else source.name}: " + "; ".join(re.findall(r"error: (.*)", said)[:3] or [said[:200]]))
if any(said for *_, said in done) and "go-on" not in words:
    sys.exit(f"{sum(1 for *_, s in done if s)} of {len(done)} files do not compile")
objects = [str(at) for _, at, said in done if not said]
(out / "link.json").write_text(json.dumps({"flags": list(map(str, common)), "sanitizers": SANITIZERS, "objects": objects}))
linker = ["zig", "cc", "-target", "aarch64-linux-gnu"] if arch == "arm64" else ["clang", "-fuse-ld=lld", "-Wl,--error-limit=0"]


def link(more):
    return run(*linker, *SANITIZERS, "-Wl,--wrap=JIT_finalizeOnMainThread", "-Wl,--wrap=llint_loop_osr", "-o", out / "first", *objects, *more, "-lm", "-lpthread")


tried = link([])
twice = sorted(set(re.findall(r"duplicate symbol: (\w+)", tried.stderr)))
twice and sys.exit("two bodies: " + " ".join(twice))
missing = sorted({n for n in re.findall(r"undefined symbol: (\w+)", tried.stderr)} - {"core_door", "linkStandIns"})
(out / "missing.txt").write_text("\n".join(missing) + "\n")
(out / "standins.c").write_text("_Noreturn void core_door(const char *name);\n" + "".join(f'void {n}(void) {{ core_door("{n}"); }}\n' for n in missing) + "const struct { const void *address; const char *name; } linkStandIns[] = {\n" + "".join(f'    {{ (const void *){n}, "{n}" }},\n' for n in missing) + "    { 0, 0 } };\n")
run("clang", *target, "-w", "-c", "-o", out / "standins.o", out / "standins.c", check=True)
last = link([out / "standins.o"])
print(last.stderr[-1500:] if last.returncode else f"{arch}, {kind}: {len(objects)} objects, linked, {len(missing)} names that no file has")
sys.exit(last.returncode)
