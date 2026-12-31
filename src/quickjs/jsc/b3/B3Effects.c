/// JavaScriptCore: b3/B3Effects.cpp, B3Effects.h, B3Value.cpp (effects) (BSD, two clauses). What a value reads and writes, written anew in C.
#include "B3Internal.h"

B3Effects B3Effects_forCall(void)
{
    return (B3Effects){ .exitsSideways = true, .controlDependent = true, .writes = B3_HEAP_TOP, .reads = B3_HEAP_TOP, .readsPinned = true, .writesPinned = true, .fence = true };
}

B3Effects B3Effects_forCheck(void)
{
    return (B3Effects){ .exitsSideways = true, .reads = B3_HEAP_TOP };
}

static bool hasRange(B3HeapRange r) { return r.begin != r.end; }

static bool interferesWithTerminal(const B3Effects *terminal, const B3Effects *other)
{
    return terminal->terminal && (other->terminal || other->controlDependent || other->writesLocalState || hasRange(other->writes) || other->writesPinned);
}

static bool interferesWithExitSideways(const B3Effects *exits, const B3Effects *other)
{
    return exits->exitsSideways && (other->controlDependent || hasRange(other->writes) || other->writesPinned);
}

static bool interferesWithWritesLocalState(const B3Effects *writes, const B3Effects *other)
{
    return writes->writesLocalState && (other->writesLocalState || other->readsLocalState);
}

static bool interferesWithWritesPinned(const B3Effects *writes, const B3Effects *other)
{
    return writes->writesPinned && (other->writesPinned || other->readsPinned);
}

bool B3Effects_interferes(const B3Effects *a, const B3Effects *b)
{
    return interferesWithTerminal(a, b) || interferesWithTerminal(b, a)
        || interferesWithExitSideways(a, b) || interferesWithExitSideways(b, a)
        || interferesWithWritesLocalState(a, b) || interferesWithWritesLocalState(b, a)
        || interferesWithWritesPinned(a, b) || interferesWithWritesPinned(b, a)
        || Range_overlaps(a->writes, b->writes)
        || Range_overlaps(a->writes, b->reads)
        || Range_overlaps(a->reads, b->writes)
        || (a->fence && b->fence);
}

static B3HeapRange unite(B3HeapRange a, B3HeapRange b)
{
    if (!hasRange(a))
        return b;
    if (!hasRange(b))
        return a;
    return (B3HeapRange){ a.begin < b.begin ? a.begin : b.begin, a.end > b.end ? a.end : b.end };
}

B3Effects B3Value_effects(const B3Value *v)
{
    B3Effects result = { 0 };
    switch ((B3Opcode)v->kind.opcode) {
    B3_CASES_LOAD: {
        const B3MemoryValue *m = (const B3MemoryValue *)v;
        result.reads = m->range;
        if (hasRange(m->fenceRange)) {
            result.writes = m->fenceRange;
            result.fence = true;
        }
        result.controlDependent = m->controlDependent;
        result.readsImmutable = m->isImmutable;
        break;
    }
    B3_CASES_STORE: {
        const B3MemoryValue *m = (const B3MemoryValue *)v;
        result.writes = m->range;
        if (hasRange(m->fenceRange)) {
            result.reads = m->fenceRange;
            result.fence = true;
        }
        result.controlDependent = m->controlDependent;
        break;
    }
    case B3_MemoryMove: {
        const B3BulkMemoryValue *m = (const B3BulkMemoryValue *)v;
        result.reads = m->readRange;
        result.writes = m->writeRange;
        result.controlDependent = true;
        break;
    }
    B3_CASES_MEMORY_FILL:
        result.writes = ((const B3BulkMemoryValue *)v)->writeRange;
        result.controlDependent = true;
        break;
    B3_CASES_ATOMIC: {
        const B3MemoryValue *m = (const B3MemoryValue *)v;
        result.reads = unite(m->range, m->fenceRange);
        result.writes = unite(m->range, m->fenceRange);
        if (hasRange(m->fenceRange))
            result.fence = true;
        result.controlDependent = true;
        break;
    }
    case B3_Fence: {
        const B3FenceValue *f = (const B3FenceValue *)v;
        result.reads = f->read;
        result.writes = f->write;
        result.fence = true;
        break;
    }
    case B3_CCall:
        result = ((const B3CCallValue *)v)->effects;
        break;
    case B3_Patchpoint:
        result = ((const B3PatchpointValue *)v)->effects;
        break;
    case B3_WasmBoundsCheck:
        if (!((const B3WasmBoundsCheckValue *)v)->isMaximum)
            result.readsPinned = true;
        result.exitsSideways = true;
        result.reads = B3_HEAP_TOP;
        break;
    B3_CASES_DIVISION:
        result.controlDependent = true;
        break;
    case B3_WasmAddress:
        result.readsPinned = true;
        break;
    B3_CASES_CHECK_MATH:
    case B3_Check:
        result = B3Effects_forCheck();
        break;
    case B3_Upsilon:
    case B3_Set:
        result.writesLocalState = true;
        break;
    case B3_Phi:
    case B3_Get:
        result.readsLocalState = true;
        break;
    B3_CASES_TERMINAL:
        result.terminal = true;
        break;
    B3_CASES_CONSTANT:
    B3_CASES_UNARY:
    B3_CASES_CONVERSION:
    B3_CASES_BINARY:
    B3_CASES_COMPARE:
    B3_CASES_VECTOR:
    case B3_Nop:
    case B3_BottomTuple:
    case B3_SlotBase:
    case B3_ArgumentReg:
    case B3_FramePointer:
    case B3_Select:
    case B3_Extract:
        break;
    case B3_NumOpcodes:
        B3_unreachable("B3Value_effects");
    }
    if (v->kind.traps) {
        result.exitsSideways = true;
        result.reads = B3_HEAP_TOP;
    }
    return result;
}

bool B3Effects_isAnything(const B3Effects *e)
{
    return e->terminal || e->exitsSideways || e->controlDependent || e->readsImmutable || e->writesLocalState || e->readsLocalState || e->readsPinned || e->writesPinned || e->fence
        || hasRange(e->writes) || hasRange(e->reads);
}

#ifdef LOKMA_JIT_TESTS
void B3Effects_dump(const B3Effects *e, const B3Printer *out)
{
    const char *comma = "";
#define FLAG(condition, name) \
    if (condition) { \
        B3Printer_format(out, "%s%s", comma, name); \
        comma = "|"; \
    }
    FLAG(e->terminal, "Terminal")
    FLAG(e->exitsSideways, "ExitsSideways")
    FLAG(e->controlDependent, "ControlDependent")
    FLAG(e->readsImmutable, "ReadsImmutable")
    FLAG(e->writesLocalState, "WritesLocalState")
    FLAG(e->readsLocalState, "ReadsLocalState")
    FLAG(e->writesPinned, "WritesPinned")
    FLAG(e->readsPinned, "ReadsPinned")
    FLAG(e->fence, "Fence")
#undef FLAG
    if (hasRange(e->writes)) {
        B3Printer_format(out, "%sWrites:", comma);
        comma = "|";
        B3Printer_putRange(out, e->writes);
    }
    if (hasRange(e->reads)) {
        B3Printer_format(out, "%sReads:", comma);
        B3Printer_putRange(out, e->reads);
    }
}
#endif
