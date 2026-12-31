"""plants.py <core folder of link.py> <list of hot programs,another list> <own folder> [part of a name]: each likely mistake is put into a copy of one file of the joined tree, compiled and linked beside the other objects; the hot programs
have to notice it, by a wrong answer, or by fewer codes entered or fewer kinds of exits taken than the clean build. First the clean build has to pass."""
import concurrent.futures, json, os, re, subprocess, sys
from pathlib import Path

core, programs, out = Path(sys.argv[1]), sys.argv[2], Path(sys.argv[3])
only = sys.argv[4] if len(sys.argv) > 4 else ""
jsc = core.parent / "src/quickjs/jsc"
out.mkdir(parents=True, exist_ok=True)
built = json.loads((core / "link.json").read_text())
lines = [l.split("\t")[1] for each in programs.split(",") for l in Path(each).read_text().split("\n") if "\t" in l]
(out / "list").write_text("\n".join(lines) + "\n")
wraps = sorted(set(re.findall(r"-Wl,--wrap=\w+", (jsc.parent / "tests/jsc/core/link.py").read_text())))
PLANTS = [
    ("repair out: a list that was never made has no kind at an exit (reader-7-1)", "ftl/FTLLowerDFGToB3.c", "    object->indexing = DFGNode_hasIndexingType(a.node) ? DFGNode_indexingType(a.node) : 0;\n", ""),
    ("repair out: a spread at an exit reads ArrayStorage as plain elements (reader-7-2)", "ftl/FTLOperations.c", "JSObject_indexingShape(array) >= ArrayStorageShape ? Butterfly_arrayStorage(array->butterfly)->vector[i] : Butterfly_valueOfSlot(", "Butterfly_valueOfSlot("),
    ("repair out: the catch around a merged tail call is passed by (speed-unwind)", "jit/JITExceptions.c", "        StackVisitor_unwindToMachineCodeBlockFrame(&visitor);\n", "        if (visitor.inlineCallFrame)\n            continue;\n"),
    ("repair out: a folded text is no atom (reader-4-1-ftl)", "ftl/FTLLowerStrings.c", "*text = atom ? atom : made;", "*text = made;"),
    ("into a loop: each local gets the one below it (the entries of the FTL)", "ftl/FTLOSREntry.c", "&recoveries[counts.arguments + local]", "&recoveries[counts.arguments + (local ? local - 1 : 0)]"),
    ("forwarded arguments of a merged frame: one place too far (the lowering of calls)", "ftl/FTLLowerCalls.c", "source.countRegister = inlined->argumentCountRegister;", "source.countRegister = inlined->argumentCountRegister - 1;"),
    ("rest of a merged function from the wrong place (the lowering of lists)", "ftl/FTLLowerNewArrays.c", "frame->argumentsWithFixup[1].source.virtualReg", "frame->argumentsWithFixup[1].source.virtualReg + 1"),
    ("a name handed over as its text (the lowering of numbers)", "ftl/FTLLowerControl.c", "offsetof(StringImpl, atom)", "offsetof(StringImpl, length)"),
    ("into a loop: nobody goes in (the entries of the FTL)", "ftl/FTLOSREntry.c", "    FTLGate_loop();\n", "    return NULL;\n"),
    ("DFG to SSA: every phi of a block gets the value of the first (the SSA phases)", "dfg/DFGSSAConversionPhase.c", "bitsOf(phis[i]->value)", "bitsOf(phis[0]->value)"),
    ("availability: no exit reads a register, all hints go (the SSA phases)", "dfg/DFGMovHintRemovalPhase.c", "{ *liveOperand(data, o) = Liveness_Observed; }", "{ (void)data, (void)o; }"),
    ("lowering, numbers: a difference is a sum (the lowering of numbers)", "ftl/FTLLowerNumbers.c", "FTL_NODE(ArithSub) { addOrSub(l, node, true); }", "FTL_NODE(ArithSub) { addOrSub(l, node, false); }"),
    ("lowering, numbers: an overflow does not leave (the lowering of numbers)", "ftl/FTLLowerNumbers.c", "case ArithMode_CheckOverflow: case ArithMode_CheckOverflowAndNegativeZero: return true;", "case ArithMode_CheckOverflow: case ArithMode_CheckOverflowAndNegativeZero: return false;"),
    ("lowering, numbers: minus zero does not leave (the lowering of numbers)", "ftl/FTLLowerNumbers.c", "return arithMode(node) == ArithMode_CheckOverflowAndNegativeZero;", "return false;"),
    ("lowering, comparing: less is less or equal (the lowering of comparisons)", "ftl/FTLLowerCompare.c", "COMPARE(Less, lessThan, doubleLessThan)", "COMPARE(Less, lessThanOrEqual, doubleLessThanOrEqual)"),
    ("the frame: a structure is not checked (the lowering's frame)", "ftl/FTLLowerDFGToB3.c", "FTLLowerDFGToB3_speculate(l, kind, value, NULL, FTLOutput_notEqual(o, id, FTLLowerDFGToB3_weakStructureID(l, set[0])));", "(void)id;"),
    ("lowering, lists: a place behind the end does not leave (the lowering of lists)", "ftl/FTLLowerArrays.c", "EXIT_IF(OutOfBounds, OUT(aboveOrEqual)(&l->out, LOW(Int32)(l, FTL_CHILD1), LOW(Int32)(l, FTL_CHILD2)));", "(void)LOW(Int32)(l, FTL_CHILD1), (void)LOW(Int32)(l, FTL_CHILD2);"),
    ("exit: each register gets its neighbour's value (the exits of the FTL)", "ftl/FTLOSRExitCompiler.c", "loadWord(jit, &scratch[i], regT0);\n        store64_rm(jit, regT0, addressFor(placeInFrame(counts, i)));", "loadWord(jit, &scratch[i ? i - 1 : 0], regT0);\n        store64_rm(jit, regT0, addressFor(placeInFrame(counts, i)));"),
    ("publication: the code is not installed (the entries of the FTL)", "dfg/DFGToFTLDeferredCompilationCallback.c", "        ScriptExecutable_installCode(codeBlock);\n", ""),
    ("unwinding: the saved registers of an FTL frame are read one word off (gate)", "jit/BaselineJITCode.c", "(const char *)frame + registers[i].offset", "(const char *)frame + registers[i].offset - 8"),
    ("B3, level 2: x times 2^k is one place too far (the strength reduction of B3)", "b3/B3ReduceInteger.c", "B3ReduceStrength_insertInt32(r, __builtin_ctzll((uint64_t)factor))", "B3ReduceStrength_insertInt32(r, __builtin_ctzll((uint64_t)factor) + 1)"),
    ("B3 to Air: a difference is a sum (the lowering to Air)", "b3/B3LowerToAir.c", "    case B3_Sub:\n        lowerSub(l, left, right);", "    case B3_Sub:\n        lowerAdd(l, left, right);"),
    ("Air: the registers of the caller are not saved (Air)", "b3/air/AirHandleCalleeSaves.c", "RegisterSet_filter(usedCalleeSaves, RegisterSet_calleeSaveRegisters())", "(RegisterSet){ 0 }"),
]


def run(engine):
    notes = out / "notes.tsv"
    notes.unlink(missing_ok=True)
    env = os.environ | {"ASAN_OPTIONS": "detect_stack_use_after_return=0:symbolize=0:detect_leaks=0", "LIMIT_SECONDS": "20", "SECONDS_EACH": "3", "BASELINE": "0", "DFG": "1", "FTL": "1", "DFGNOTES": str(notes)}
    done = subprocess.run(["limited", "run", str(engine), "batch", "whole", str(out / "list")], capture_output=True, text=True, errors="replace", env=env)
    answers = {p[0]: (p[1], p[2]) for p in (l.split("\t", 2) for l in done.stdout.split("\n")) if len(p) == 3 and p[0].isdigit() and p[0] != "0"}
    rows = [l.split("\t") for l in notes.read_text().split("\n") if l.count("\t") >= 4] if notes.exists() else []
    return answers, sum(r[0] == "FTL entered" for r in rows) + sum(int(r[2]) for r in rows if r[0] == "FTL into a loop"), {r[1] for r in rows if r[0] == "FTL exit"}


clean = run(core / "first")
if len(clean[0]) != len(lines) or any(a[0] != "ran" for a in clean[0].values()) or not clean[1]:
    sys.exit(f"the clean build does not pass: {[i for i, a in clean[0].items() if a[0] != 'ran']}, {clean[1]} codes and loops entered")


def build(plant):
    """The planted engine, or why there is none. Two of them are built beside the run of an earlier one; only one program runs at a time."""
    number, (name, file, old, new) = plant
    text = (jsc / file).read_text()
    if old not in text:
        return None, f"{name}: {file} has changed, the mistake has no place any more"
    stem, at = Path(file).stem, out / f"plant{number % 4}"
    at.mkdir(exist_ok=True)
    copy, made = at / f"{stem}.c", at / "planted.o"
    copy.write_text(text.replace(old, new))
    more = ["-include", str(jsc / "dfg/DFGGate.h")] if file.split("/")[0] in ("dfg", "ftl", "b3") else []
    if re.match(r"(DFG|FTL|JIT)Operations", stem):
        more += ["-ffixed-r12", "-ffixed-r13", "-ffixed-r14", "-ffixed-r15", "-fno-omit-frame-pointer"]
    done = subprocess.run(["limited", "free", "nice", "clang", *built["flags"], *more, "-iquote", str((jsc / file).parent), "-O0", "-c", "-o", str(made), str(copy)], capture_output=True, text=True)
    copy.unlink()
    if done.returncode:
        return None, f"{name}: does not compile: {done.stderr[:300]}"
    objects = [str(made) if re.fullmatch(re.escape(stem) + r"-[0-9a-f]{20}\.o", Path(o).name) else o for o in built["objects"]]
    if str(made) not in objects:
        return None, f"{name}: no object of {file} in the build"
    done = subprocess.run(["limited", "free", "nice", "clang", *built["sanitizers"], "-fuse-ld=lld", *wraps, "-o", str(at / "planted"), *objects, str(core / "standins.o"), "-lm", "-lpthread"], capture_output=True, text=True)
    return (at / "planted", "") if not done.returncode else (None, f"{name}: does not link: {done.stderr[:300]}")


found = missed = 0
wanted = [each for each in enumerate(p for p in PLANTS if only in p[0])]
with concurrent.futures.ThreadPoolExecutor(2) as builders:
    waiting = [builders.submit(build, each) for each in wanted[:3]]
    for i, (number, (name, *_)) in enumerate(wanted):
        engine, fault = waiting.pop(0).result()
        if fault:
            sys.exit(fault)
        answers, entered, exits = run(engine)
        if i + 3 < len(wanted):
            waiting.append(builders.submit(build, wanted[i + 3]))
        wrong = [i for i in clean[0] if answers.get(i) != clean[0][i]]
        why = f"{len(wrong)} answers, first program {wrong[0]}" if wrong else f"{entered} codes and loops entered instead of {clean[1]}" if entered < clean[1] else "no exit " + " ".join(clean[2] - exits) if clean[2] - exits else ""
        found, missed = found + bool(why), missed + (not why)
        print(("found   " if why else "MISSED  ") + name + (": " + why if why else ""), flush=True)
print(f"{found + missed} planted, {found} found")
sys.exit(1 if missed else 0)
