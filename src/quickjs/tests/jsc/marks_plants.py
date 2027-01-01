"""marks_plants.py <folder with src/quickjs, borders> <build command> <run command>: one planted mistake after the other; each has to be found by the poison or by the list of the marks."""
import subprocess
import sys
from pathlib import Path

top = Path(sys.argv[1]) / "src/quickjs/jsc"
E, F, B, C = "lost edge", "finalizer reads a neighbour", "barrier left out", "memory of C"
PLANTS = [
    (E, "setter of a pair", "runtime/GetterSetter.c", "    SlotVisitor_appendCell(v, pair->setter);\n", ""),
    (E, "description of a symbol", "runtime/Symbol.c", "SlotVisitor_appendCell(v, s->description);", ";"),
    (E, "value of an Exception", "runtime/VMTraps.c", "    SlotVisitor_appendBarrier(v, &e->value);\n", ""),
    (E, "arguments of a bound function", "runtime/JSBoundFunction.c", "SlotVisitor_append(v, f->boundArgs[i]);", ";"),
    (E, "storage of a Map", "runtime/JSOrderedHashTable.c", "SlotVisitor_appendCell(v, storage);", ";"),
    (E, "lastIndex of a RegExp", "runtime/RegExpObject.c", "    SlotVisitor_append(v, (JSValue)o->lastIndex);\n", ""),
    (E, "handler of a Proxy", "runtime/ProxyObject.c", "    SlotVisitor_append(v, p->internalFields[ProxyObject_Handler]);\n", ""),
    (E, "prototype in the rare data of a function", "runtime/JSFunction.c", "r->objectAllocationProfile.structure, r->objectAllocationProfile.prototype, r->executable", "r->objectAllocationProfile.structure, r->executable"),
    (E, "names of a for-in", "runtime/JSPropertyNameEnumerator.c", "SlotVisitor_appendCell(v, e->cachedPropertyNamesVector[i]);", ";"),
    (F, "a CodeBlock its function", "bytecode/CodeBlock.c", "    CodeBlock *code = (CodeBlock *)cell;\n    if (code->metadata) {\n", "    CodeBlock *code = (CodeBlock *)cell;\n    if (code->ownerExecutable->cell.type == 255)\n        return;\n    if (code->metadata) {\n"),
    (F, "a function its text", "runtime/Executable.c", "void FunctionExecutable_destroy(VM *vm, JSCell *cell)\n{\n    FunctionExecutable *e = (FunctionExecutable *)cell;\n", "void FunctionExecutable_destroy(VM *vm, JSCell *cell)\n{\n    FunctionExecutable *e = (FunctionExecutable *)cell;\n    if (e->realm && *(uint8_t *)((char *)e->realm + 5) == 255)\n        return;\n"),
    (B, "rare data of a function", "runtime/JSFunction.c", "__ATOMIC_RELEASE);\n    Heap_writeBarrierOwner(vm, &f->object.cell);\n", "__ATOMIC_RELEASE);\n"),
    (B, "code of a function", "runtime/Executable.c", "        CodeBlock_unlinkOrUpgradeIncomingCalls(vm, old, code);\n    Heap_writeBarrierOwner(vm, &e->cell);\n", "        CodeBlock_unlinkOrUpgradeIncomingCalls(vm, old, code);\n"),
    (C, "watchpoint of rare data stays in its set", "runtime/JSFunction.c", "        Watchpoint_destroy(&r->allocationProfileClearingWatchpoint->base);\n", ""),
    (C, "caches of a CodeBlock are not emptied", "bytecode/CodeBlockEndOfCollection.c", "        CodeBlock_reconcileLLIntPropertyCachesAtGCEnd(vm, code);\n", ""),
]
found = 0
for family, name, file, old, new in PLANTS:
    path = top / file
    if not path.is_file():
        print(f"{family}\t{name}\tNOT PLANTED: missing {file}", flush=True)
        continue
    text = path.read_text()
    if text.count(old) != 1:
        print(f"{family}\t{name}\tNOT PLANTED: {text.count(old)} places", flush=True)
        continue
    try:
        path.write_text(text.replace(old, new))
        built = subprocess.run(sys.argv[2], shell=True, capture_output=True, text=True)
        said = subprocess.run(sys.argv[3], shell=True, capture_output=True, text=True).stdout.strip() if built.returncode == 0 and "linked, with" in built.stdout else "does not build: " + built.stdout[-200:]
    finally:
        path.write_text(text)
    found += said.startswith("found")
    print(f"{family}\t{name}\t{said}", flush=True)
print(f"{found} of {len(PLANTS)} found")
sys.exit(found != len(PLANTS))
