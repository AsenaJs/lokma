/// JavaScriptCore: ftl/FTLOutput.cpp, FTLOutput.h, FTLCommonValues.cpp, FTLWeight.h, FTLWeightedTarget.h, FTLSwitchCase.h (BSD, two clauses). How the lowering writes B3, written anew in C.
/// Left out: probeDebugPrint (there is no Probe) and the counts of SuperSampler (departure 3 of block 2).
#include "../b3/B3Internal.h"
#include "ftl.h"
#include "dfg_phases.h"
#include "operations.h"

static LValue put(FTLOutput *o, LValue v)
{
    B3BasicBlock_append(o->proc, o->block, v);
    return v;
}

static LValue make(FTLOutput *o, B3Kind kind, B3Type type, uint32_t count, const LValue *children)
{
    return put(o, B3Procedure_add(o->proc, kind, type, o->origin, count, children));
}

static LValue unary(FTLOutput *o, B3Opcode opcode, LValue v)
{
    return make(o, B3Kind_make(opcode), B3Value_typeFor(B3Kind_make(opcode), &v, 1), 1, &v);
}

static LValue binaryOfKind(FTLOutput *o, B3Kind kind, LValue a, LValue b)
{
    LValue children[] = { a, b };
    return make(o, kind, B3Value_typeFor(kind, children, 2), 2, children);
}

static LValue binary(FTLOutput *o, B3Opcode opcode, LValue a, LValue b)
{
    return binaryOfKind(o, B3Kind_make(opcode), a, b);
}

static LValue terminal(FTLOutput *o, B3Opcode opcode, uint32_t count, const LValue *children)
{
    return make(o, B3Kind_make(opcode), B3_Void, count, children);
}

static bool hasInt(LValue v)
{
    return v->kind.opcode == B3_Const32 || v->kind.opcode == B3_Const64;
}

static int64_t asInt(LValue v)
{
    B3_check(hasInt(v), "asInt of a value that is no whole constant");
    return v->kind.opcode == B3_Const32 ? ((const B3ConstValue *)v)->i32 : ((const B3ConstValue *)v)->i64;
}

static B3FrequentedBlock normal(LBasicBlock block)
{
    return (B3FrequentedBlock){ block, FrequencyClass_Normal };
}

void FTLOutput_init(FTLOutput *o, B3Procedure *proc, B3AbstractHeapRepository *heaps)
{
    *o = (FTLOutput){ .proc = proc, .heaps = heaps, .frequency = 1 };
    Vector_resize(proc->arena, &o->blockLinks, 1);
}

void FTLOutput_initializeConstants(FTLOutput *o, LBasicBlock block)
{
    B3Procedure *p = o->proc;
#define CONSTANT(name, type, value) B3BasicBlock_append(p, block, o->name = B3Procedure_add##type##Constant(p, NULL, value))
    CONSTANT(int32Zero, Int32, 0);
    CONSTANT(int32One, Int32, 1);
    o->booleanTrue = o->int32One;
    o->booleanFalse = o->int32Zero;
    CONSTANT(int64Zero, Int64, 0);
    CONSTANT(intPtrZero, Int64, 0);
    CONSTANT(intPtrOne, Int64, 1);
    CONSTANT(intPtrTwo, Int64, 2);
    CONSTANT(intPtrThree, Int64, 3);
    CONSTANT(intPtrEight, Int64, 8);
    CONSTANT(doubleZero, Double, 0);
#undef CONSTANT
}

LBasicBlock FTLOutput_newBlock(FTLOutput *o)
{
    LBasicBlock result = B3Procedure_addBlock(o->proc, o->frequency);
    uint32_t link = result->index + 1, next = o->nextBlock ? o->nextBlock->index + 1 : 0;
    B3_check(!next || (next < o->blockLinks.size && o->blockLinks.data[next].block == o->nextBlock), "the next block is none of newBlock()");
    if (o->blockLinks.size <= link)
        Vector_resize(o->proc->arena, &o->blockLinks, link + 1);
    uint32_t previous = o->blockLinks.data[next].previous;
    o->blockLinks.data[link].block = result;
    o->blockLinks.data[link].previous = previous;
    o->blockLinks.data[link].next = next;
    o->blockLinks.data[previous].next = link;
    o->blockLinks.data[next].previous = link;
    return result;
}

LBasicBlock FTLOutput_insertNewBlocksBefore(FTLOutput *o, LBasicBlock next)
{
    LBasicBlock last = o->nextBlock;
    o->nextBlock = next;
    return last;
}

LBasicBlock FTLOutput_appendTo(FTLOutput *o, LBasicBlock block, LBasicBlock next)
{
    FTLOutput_appendToBlock(o, block);
    return FTLOutput_insertNewBlocksBefore(o, next);
}

void FTLOutput_appendToBlock(FTLOutput *o, LBasicBlock block)
{
    o->block = block;
}

void FTLOutput_applyBlockOrder(FTLOutput *o)
{
    B3Procedure *p = o->proc;
    Vector(LBasicBlock) order = { 0 };
    BitVector isInOrder = { 0 };
    Vector_reserve(p->arena, &order, p->blocks.size);
    for (uint32_t link = o->blockLinks.data[0].next; link; link = o->blockLinks.data[link].next) {
        Vector_append(p->arena, &order, o->blockLinks.data[link].block);
        BitVector_set(p->arena, &isInOrder, link - 1);
    }
    Vector_for(&p->blocks, i) {
        if (p->blocks.data[i] && !BitVector_get(&isInOrder, i))
            Vector_append(p->arena, &order, p->blocks.data[i]);
    }
    Vector_resize(p->arena, &p->blocks, order.size);
    Vector_for(&order, i) {
        p->blocks.data[i] = order.data[i];
        order.data[i]->index = i;
    }
    B3Procedure_invalidateCFG(p);
    Vector_resize(p->arena, &o->blockLinks, 0);
    Vector_resize(p->arena, &o->blockLinks, 1);
    o->nextBlock = NULL;
}

void FTLOutput_jump(FTLOutput *o, LBasicBlock to)
{
    B3BasicBlock_setSuccessor(o->block, normal(to));
    terminal(o, B3_Jump, 0, NULL);
}

void FTLOutput_branch(FTLOutput *o, LValue condition, FTLWeightedTarget taken, FTLWeightedTarget notTaken)
{
    if (hasInt(condition)) {
        FTLOutput_jump(o, asInt(condition) ? taken.target : notTaken.target);
        return;
    }
    B3BasicBlock_setSuccessors(o->block, FTLWeightedTarget_frequentedBlock(taken), FTLWeightedTarget_frequentedBlock(notTaken));
    terminal(o, B3_Branch, 1, &condition);
}

void FTLOutput_checkWithWeight(FTLOutput *o, LValue condition, FTLWeightedTarget taken, FTLWeight notTaken)
{
    LBasicBlock continuation = FTLOutput_newBlock(o);
    FTLOutput_branch(o, condition, taken, (FTLWeightedTarget){ continuation, notTaken });
    FTLOutput_appendToBlock(o, continuation);
}

void FTLOutput_check(FTLOutput *o, LValue condition, FTLWeightedTarget taken)
{
    FTLOutput_checkWithWeight(o, condition, taken, FTLWeight_inverse(taken.weight));
}

void FTLOutput_switchInstruction(FTLOutput *o, LValue value, const FTLSwitchCase *cases, uint32_t count, LBasicBlock fallThrough, FTLWeight fallThroughWeight)
{
    (void)fallThroughWeight;
    if (hasInt(value)) {
        LBasicBlock target = fallThrough;
        for (uint32_t i = 0; i < count; i++) {
            if (asInt(cases[i].value) == asInt(value)) {
                target = cases[i].target;
                break;
            }
        }
        FTLOutput_jump(o, target);
        return;
    }
    B3BasicBlock_clearSuccessors(o->block);
    B3SwitchValue *switchValue = (B3SwitchValue *)terminal(o, B3_Switch, 1, &value);
    B3SwitchValue_setFallThrough(switchValue, o->block, normal(fallThrough));
    for (uint32_t i = 0; i < count; i++)
        B3SwitchValue_appendCase(switchValue, o->block, asInt(cases[i].value), (B3FrequentedBlock){ cases[i].target, FTLWeight_frequencyClass(cases[i].weight) });
}

void FTLOutput_entrySwitch(FTLOutput *o, const LBasicBlock *cases, uint32_t count)
{
    B3_check(count == o->proc->numEntrypoints, "entrySwitch: as many blocks as entries");
    terminal(o, B3_EntrySwitch, 0, NULL);
    for (uint32_t i = 0; i < count; i++)
        B3BasicBlock_appendSuccessor(o->block, normal(cases[i]));
}

void FTLOutput_ret(FTLOutput *o, LValue v)
{
    B3BasicBlock_clearSuccessors(o->block);
    terminal(o, B3_Return, 1, &v);
}

void FTLOutput_unreachable(FTLOutput *o)
{
    B3BasicBlock_clearSuccessors(o->block);
    terminal(o, B3_Oops, 0, NULL);
}

void FTLOutput_trap(FTLOutput *o)
{
    FTLOutput_unreachable(o);
}

void FTLOutput_appendSuccessor(FTLOutput *o, FTLWeightedTarget t)
{
    B3BasicBlock_appendSuccessor(o->block, FTLWeightedTarget_frequentedBlock(t));
}

static void generateBreakpoint(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data)
{
    (void)params;
    (void)data;
    breakpoint(jit);
}

void FTLOutput_verify(FTLOutput *o, LValue v)
{
    B3StackmapValue_setGenerator(FTLOutput_speculate(o, FTLOutput_logicalNot(o, v)), generateBreakpoint, NULL);
}

LValue FTLOutput_constInt32(FTLOutput *o, int32_t v)
{
    return put(o, B3Procedure_addInt32Constant(o->proc, o->origin, v));
}

LValue FTLOutput_constInt64(FTLOutput *o, int64_t v)
{
    return put(o, B3Procedure_addInt64Constant(o->proc, o->origin, v));
}

LValue FTLOutput_constDouble(FTLOutput *o, double v)
{
    return put(o, B3Procedure_addDoubleConstant(o->proc, o->origin, v));
}

LValue FTLOutput_constBool(FTLOutput *o, bool v)
{
    return v ? o->booleanTrue : o->booleanFalse;
}

LValue FTLOutput_constIntPtr(FTLOutput *o, const void *address)
{
    return FTLOutput_constInt64(o, (int64_t)(uintptr_t)address);
}

LValue FTLOutput_alreadyRegisteredWeakPointer(FTLOutput *o, DFGGraph *graph, JSCell *cell)
{
    B3_check(DesiredWeakReferences_contains(&((const DFGPlan *)graph->plan)->weakReferences, cell), "a cell that the plan does not hold");
    return FTLOutput_constIntPtr(o, cell);
}

LValue FTLOutput_alreadyRegisteredFrozenPointer(FTLOutput *o, const DFGFrozenValue *value)
{
    B3_check(JSValue_isCell(value->value), "a frozen value that is no cell");
    return FTLOutput_constIntPtr(o, JSValue_asCell(value->value));
}

LValue FTLOutput_framePointer(FTLOutput *o)
{
    return make(o, B3Kind_make(B3_FramePointer), B3_Int64, 0, NULL);
}

B3SlotBaseValue *FTLOutput_lockedStackSlot(FTLOutput *o, uint64_t bytes)
{
    AirStackSlot *slot = B3Procedure_addStackSlot(o->proc, bytes);
    B3SlotBaseValue *result = (B3SlotBaseValue *)make(o, B3Kind_make(B3_SlotBase), B3_Int64, 0, NULL);
    result->slot = slot;
    return result;
}

LValue FTLOutput_phi(FTLOutput *o, B3Type type, uint32_t count, const FTLValueFromBlock *from)
{
    LValue phi = make(o, B3Kind_make(B3_Phi), type, 0, NULL);
    for (uint32_t i = 0; i < count; i++)
        FTLOutput_addIncomingToPhi(phi, from[i]);
    return phi;
}

void FTLOutput_addIncomingToPhi(LValue phi, FTLValueFromBlock from)
{
    if (!from.value)
        return;
    B3_check(from.value->kind.opcode == B3_Upsilon && phi->kind.opcode == B3_Phi, "addIncomingToPhi takes what anchor() gave");
    ((B3UpsilonValue *)from.value)->phi = phi;
}

FTLValueFromBlock FTLOutput_anchor(FTLOutput *o, LValue v)
{
    return (FTLValueFromBlock){ make(o, B3Kind_make(B3_Upsilon), B3_Void, 1, &v), o->block };
}

LValue FTLOutput_extract(FTLOutput *o, LValue tuple, uint32_t index)
{
    B3_check(B3Type_isTuple(tuple->type), "extract from a value that is no tuple");
    uint32_t number = tuple->type & ~B3_Tuple;
    B3_check(index < o->proc->tuples.data[number].count, "extract behind the end");
    LValue result = make(o, B3Kind_make(B3_Extract), o->proc->tuples.data[number].types[index], 1, &tuple);
    ((B3ExtractValue *)result)->index = (int32_t)index;
    return result;
}

LValue FTLOutput_load(FTLOutput *o, B3TypedPointer p, B3Kind kind, B3Type type)
{
    B3_check(B3Opcode_isLoad(kind.opcode), "load");
    LValue load = make(o, kind, type, 1, &p.value);
    B3AbstractHeapRepository_decorate(o->heaps, B3HeapDecoration_Memory, p.heap, load);
    return load;
}

LValue FTLOutput_store(FTLOutput *o, LValue value, B3TypedPointer p, B3Kind kind)
{
    B3_check(B3Opcode_isStore(kind.opcode), "store");
    LValue store = make(o, kind, B3_Void, 2, (LValue[]){ value, p.value });
    B3AbstractHeapRepository_decorate(o->heaps, B3HeapDecoration_Memory, p.heap, store);
    return store;
}

LValue FTLOutput_storeTyped(FTLOutput *o, LValue value, B3TypedPointer p, B3Opcode opcode, B3Type type)
{
    B3_check(value->type == type, "a store of a value of another type");
    return FTLOutput_store(o, value, p, B3Kind_make(opcode));
}

LValue FTLOutput_loadOfType(FTLOutput *o, B3TypedPointer p, FTLLoadType type)
{
    switch (type) {
    case FTL_Load8SignExt32:
        return FTLOutput_load8SignExt32(o, p);
    case FTL_Load8ZeroExt32:
        return FTLOutput_load8ZeroExt32(o, p);
    case FTL_Load16SignExt32:
        return FTLOutput_load16SignExt32(o, p);
    case FTL_Load16ZeroExt32:
        return FTLOutput_load16ZeroExt32(o, p);
    case FTL_Load32:
        return FTLOutput_load32(o, p);
    case FTL_Load64:
        return FTLOutput_load64(o, p);
    case FTL_LoadPtr:
        return FTLOutput_loadPtr(o, p);
    case FTL_LoadFloat:
        return FTLOutput_loadFloat(o, p);
    case FTL_LoadDouble:
        return FTLOutput_loadDouble(o, p);
    }
    B3_unreachable("loadOfType");
}

LValue FTLOutput_storeOfType(FTLOutput *o, LValue value, B3TypedPointer p, FTLStoreType type)
{
    switch (type) {
    case FTL_Store32As8:
        return FTLOutput_store32As8(o, value, p);
    case FTL_Store32As16:
        return FTLOutput_store32As16(o, value, p);
    case FTL_Store32:
        return FTLOutput_store32(o, value, p);
    case FTL_Store64:
        return FTLOutput_store64(o, value, p);
    case FTL_StorePtr:
        return FTLOutput_storePtr(o, value, p);
    case FTL_StoreFloat:
        return FTLOutput_storeFloat(o, value, p);
    case FTL_StoreDouble:
        return FTLOutput_storeDouble(o, value, p);
    }
    B3_unreachable("storeOfType");
}

static B3PatchpointValue *patchpointOn(FTLOutput *o, B3Type type, LValue operand, B3StackmapGenerator *generator)
{
    B3PatchpointValue *result = FTLOutput_patchpoint(o, type);
    B3StackmapValue_append(o->proc, &result->stackmap, operand, B3ValueRep_make(B3ValueRep_SomeRegister));
    B3StackmapValue_setGenerator(&result->stackmap, generator, NULL);
    return result;
}

#if defined(__x86_64__)
/// Until the helpers of generated code has Float16 on x64 (vcvtph2ps and its kin). The parser of DFG makes no node with one where the processor cannot do it.

static void clobberMacroRegisters(B3PatchpointValue *v)
{
    B3StackmapValue_clobber(&v->stackmap, RegisterSet_macroClobberedGPRs());
    B3StackmapValue_clobber(&v->stackmap, (RegisterSet){ .bits = RegisterSet_bit(fpTempRegister) });
}

/// AllowMacroScratchRegisterUsageIf(jit, isX86_64()).
static bool allowScratch(MacroAssembler *jit)
{
    return MacroAssembler_beginAllowScratch(jit);
}

static void endScratch(MacroAssembler *jit, bool before)
{
    MacroAssembler_endScratchScope(jit, before);
}
#else
static void clobberMacroRegisters(B3PatchpointValue *v)
{
    (void)v;
}

static bool allowScratch(MacroAssembler *jit)
{
    (void)jit;
    return false;
}

static void endScratch(MacroAssembler *jit, bool before)
{
    (void)jit;
    (void)before;
}
#endif

static void generateLoadFloat16AsDouble(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data)
{
    (void)data;
    FPRReg result = params->reps[0].reg;
    loadFloat16_mf(jit, (Address){ .base = params->reps[1].reg }, result);
    convertFloat16ToDouble_ff(jit, result, result);
}

LValue FTLOutput_loadFloat16AsDouble(FTLOutput *o, B3TypedPointer p)
{
    B3PatchpointValue *result = patchpointOn(o, B3_Double, p.value, generateLoadFloat16AsDouble);
    result->effects = (B3Effects){ .reads = B3_HEAP_TOP, .controlDependent = true };
    return &result->stackmap.base;
}

static void generateStoreDoubleAsFloat16(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data)
{
    (void)data;
    bool before = allowScratch(jit);
    FPRReg scratch = params->fpScratch[0];
    convertDoubleToFloat16_ff(jit, params->reps[0].reg, scratch);
    storeFloat16_fm(jit, scratch, (Address){ .base = params->reps[1].reg });
    endScratch(jit, before);
}

LValue FTLOutput_storeDoubleAsFloat16(FTLOutput *o, LValue value, B3TypedPointer p)
{
    B3PatchpointValue *result = patchpointOn(o, B3_Void, value, generateStoreDoubleAsFloat16);
    B3StackmapValue_append(o->proc, &result->stackmap, p.value, B3ValueRep_make(B3ValueRep_SomeRegister));
    result->numFPScratchRegisters = 1;
    clobberMacroRegisters(result);
    result->effects = (B3Effects){ .writes = B3_HEAP_TOP, .controlDependent = true };
    return &result->stackmap.base;
}

B3FenceValue *FTLOutput_fence(FTLOutput *o, const B3AbstractHeap *read, const B3AbstractHeap *write)
{
    LValue result = make(o, B3Kind_make(B3_Fence), B3_Void, 0, NULL);
    B3AbstractHeapRepository_decorate(o->heaps, B3HeapDecoration_FenceRead, read, result);
    B3AbstractHeapRepository_decorate(o->heaps, B3HeapDecoration_FenceWrite, write, result);
    return (B3FenceValue *)result;
}

B3BulkMemoryValue *FTLOutput_memoryMove(FTLOutput *o, LValue destination, LValue source, LValue byteCount, const B3AbstractHeap *read, const B3AbstractHeap *write)
{
    LValue result = make(o, B3Kind_make(B3_MemoryMove), B3_Void, 3, (LValue[]){ destination, source, byteCount });
    B3AbstractHeapRepository_decorate(o->heaps, B3HeapDecoration_BulkMemoryRead, read, result);
    B3AbstractHeapRepository_decorate(o->heaps, B3HeapDecoration_BulkMemoryWrite, write, result);
    return (B3BulkMemoryValue *)result;
}

LValue FTLOutput_addPtr(FTLOutput *o, LValue v, intptr_t immediate)
{
    return immediate ? FTLOutput_add(o, v, FTLOutput_constInt64(o, immediate)) : v;
}

B3TypedPointer FTLOutput_addressIn(FTLOutput *o, const B3AbstractHeap *heap, LValue base, intptr_t offset)
{
    return (B3TypedPointer){ heap, FTLOutput_addPtr(o, base, offset) };
}

B3TypedPointer FTLOutput_address(FTLOutput *o, LValue base, const B3AbstractHeap *field, intptr_t offset)
{
    return FTLOutput_addressIn(o, field, base, offset + field->offset);
}

LValue FTLOutput_baseIndexScaled(FTLOutput *o, LValue base, LValue index, FTLScale scale, intptr_t offset)
{
    LValue accumulated = NULL;
    switch (scale) {
    case FTLScale_One:
        accumulated = index;
        break;
    case FTLScale_Two:
        accumulated = FTLOutput_shl(o, index, o->intPtrOne);
        break;
    case FTLScale_Four:
        accumulated = FTLOutput_shl(o, index, o->intPtrTwo);
        break;
    case FTLScale_Eight:
    case FTLScale_Ptr:
        accumulated = FTLOutput_shl(o, index, o->intPtrThree);
        break;
    }
    return FTLOutput_add(o, base, FTLOutput_addPtr(o, accumulated, offset));
}

B3TypedPointer FTLOutput_baseIndexMasked(FTLOutput *o, B3IndexedAbstractHeap *heap, LValue base, LValue index, JSValue indexAsConstant, intptr_t offset, LValue mask)
{
    if (JSValue_isInt32(indexAsConstant))
        return FTLOutput_address(o, base, B3IndexedAbstractHeap_at(heap, JSValue_asInt32(indexAsConstant)), offset);
    if (mask)
        index = FTLOutput_bitAnd(o, mask, index);
    LValue scaled = FTLOutput_mul(o, index, FTLOutput_constInt64(o, (int64_t)heap->elementSize));
    return (B3TypedPointer){ &heap->atAnyIndex, FTLOutput_addPtr(o, FTLOutput_add(o, base, scaled), heap->offset + offset) };
}

B3TypedPointer FTLOutput_baseIndex(FTLOutput *o, B3IndexedAbstractHeap *heap, LValue base, LValue index, JSValue indexAsConstant, intptr_t offset)
{
    return FTLOutput_baseIndexMasked(o, heap, base, index, indexAsConstant, offset, NULL);
}

B3TypedPointer FTLOutput_absolute(FTLOutput *o, const void *address)
{
    return (B3TypedPointer){ B3IndexedAbstractHeap_at(&o->heaps->absolute, (intptr_t)address), FTLOutput_constIntPtr(o, address) };
}

static LValue atomic(FTLOutput *o, B3Opcode opcode, uint32_t count, const LValue *children, const B3AbstractHeap *heap, Width width)
{
    B3_check(children[0]->type == (width == Width64 ? B3_Int64 : B3_Int32), "an atomic of this width with an operand of that type");
    LValue result = make(o, B3Kind_make(opcode), children[0]->type, count, children);
    B3MemoryValue *memory = (B3MemoryValue *)result;
    memory->accessWidth = width;
    memory->range = B3_HEAP_BOTTOM;
    memory->fenceRange = B3_HEAP_BOTTOM;
    B3AbstractHeapRepository_decorate(o->heaps, B3HeapDecoration_Memory, heap, result);
    return result;
}

LValue FTLOutput_atomicXchgAdd(FTLOutput *o, LValue operand, B3TypedPointer p, Width w)
{
    return atomic(o, B3_AtomicXchgAdd, 2, (LValue[]){ operand, p.value }, p.heap, w);
}

LValue FTLOutput_atomicXchgAnd(FTLOutput *o, LValue operand, B3TypedPointer p, Width w)
{
    return atomic(o, B3_AtomicXchgAnd, 2, (LValue[]){ operand, p.value }, p.heap, w);
}

LValue FTLOutput_atomicXchgOr(FTLOutput *o, LValue operand, B3TypedPointer p, Width w)
{
    return atomic(o, B3_AtomicXchgOr, 2, (LValue[]){ operand, p.value }, p.heap, w);
}

LValue FTLOutput_atomicXchgSub(FTLOutput *o, LValue operand, B3TypedPointer p, Width w)
{
    return atomic(o, B3_AtomicXchgSub, 2, (LValue[]){ operand, p.value }, p.heap, w);
}

LValue FTLOutput_atomicXchgXor(FTLOutput *o, LValue operand, B3TypedPointer p, Width w)
{
    return atomic(o, B3_AtomicXchgXor, 2, (LValue[]){ operand, p.value }, p.heap, w);
}

LValue FTLOutput_atomicXchg(FTLOutput *o, LValue operand, B3TypedPointer p, Width w)
{
    return atomic(o, B3_AtomicXchg, 2, (LValue[]){ operand, p.value }, p.heap, w);
}

LValue FTLOutput_atomicStrongCAS(FTLOutput *o, LValue expected, LValue newValue, B3TypedPointer p, Width w)
{
    return atomic(o, B3_AtomicStrongCAS, 3, (LValue[]){ expected, newValue, p.value }, p.heap, w);
}

LValue FTLOutput_select(FTLOutput *o, LValue condition, LValue taken, LValue notTaken)
{
    return FTLOutput_selectWithPredictability(o, condition, taken, notTaken, FTLSelect_NotPredictable);
}

LValue FTLOutput_selectWithPredictability(FTLOutput *o, LValue condition, LValue taken, LValue notTaken, FTLSelectPredictability predictability)
{
    if (condition->kind.opcode == B3_Const32)
        return asInt(condition) ? taken : notTaken;
    if (predictability == FTLSelect_NotPredictable)
        return make(o, B3Kind_make(B3_Select), taken->type, 3, (LValue[]){ condition, taken, notTaken });

    LBasicBlock continuation = FTLOutput_newBlock(o), leftTakenBlock = FTLOutput_newBlock(o), rightTakenBlock = FTLOutput_newBlock(o);
    B3BasicBlock_setSuccessors(o->block, (B3FrequentedBlock){ leftTakenBlock, predictability != FTLSelect_RightLikely ? FrequencyClass_Normal : FrequencyClass_Rare },
        (B3FrequentedBlock){ rightTakenBlock, predictability != FTLSelect_LeftLikely ? FrequencyClass_Normal : FrequencyClass_Rare });
    terminal(o, B3_Branch, 1, &condition);
    FTLValueFromBlock from[2];
    o->block = leftTakenBlock;
    from[0] = FTLOutput_anchor(o, taken);
    FTLOutput_jump(o, continuation);
    o->block = rightTakenBlock;
    from[1] = FTLOutput_anchor(o, notTaken);
    FTLOutput_jump(o, continuation);
    o->block = continuation;
    return FTLOutput_phi(o, taken->type, 2, from);
}

LValue FTLOutput_operation(FTLOutput *o, const void *function)
{
    return FTLOutput_constIntPtr(o, function);
}

LValue FTLOutput_callValue(FTLOutput *o, B3Type type, LValue function, uint32_t count, const LValue *args)
{
    LValue result = B3Procedure_add(o->proc, B3Kind_make(B3_CCall), type, o->origin, 1, &function);
    for (uint32_t i = 0; i < count; i++)
        Vector_append(o->proc->arena, &result->list, args[i]);
    return put(o, result);
}

LValue FTLOutput_call(FTLOutput *o, B3Type type, const void *function, uint32_t count, const LValue *args)
{
    return FTLOutput_callValue(o, type, FTLOutput_operation(o, function), count, args);
}

LValue FTLOutput_callWithoutSideEffects(FTLOutput *o, B3Type type, const void *function, uint32_t count, const LValue *args)
{
    LValue result = FTLOutput_call(o, type, function, count, args);
    ((B3CCallValue *)result)->effects = (B3Effects){ 0 };
    return result;
}

static B3CheckValue *check(FTLOutput *o, B3Opcode opcode, B3Type type, uint32_t count, const LValue *children)
{
    return (B3CheckValue *)make(o, B3Kind_make(opcode), type, count, children);
}

B3CheckValue *FTLOutput_speculate(FTLOutput *o, LValue failCondition)
{
    return check(o, B3_Check, B3_Void, 1, &failCondition);
}

B3CheckValue *FTLOutput_speculateAdd(FTLOutput *o, LValue a, LValue b)
{
    return check(o, B3_CheckAdd, a->type, 2, (LValue[]){ a, b });
}

B3CheckValue *FTLOutput_speculateSub(FTLOutput *o, LValue a, LValue b)
{
    return check(o, B3_CheckSub, a->type, 2, (LValue[]){ a, b });
}

B3CheckValue *FTLOutput_speculateMul(FTLOutput *o, LValue a, LValue b)
{
    return check(o, B3_CheckMul, a->type, 2, (LValue[]){ a, b });
}

B3PatchpointValue *FTLOutput_patchpoint(FTLOutput *o, B3Type type)
{
    return (B3PatchpointValue *)make(o, B3Kind_make(B3_Patchpoint), type, 0, NULL);
}

LValue FTLOutput_doubleUnary(FTLOutput *o, DFGArithUnaryType type, LValue v)
{
    return FTLOutput_callWithoutSideEffects(o, B3_Double, (const void *)(uintptr_t)DFG_arithUnaryFunction(type), 1, &v);
}

LValue FTLOutput_doubleStdPow(FTLOutput *o, LValue base, LValue exponent)
{
    return FTLOutput_callWithoutSideEffects(o, B3_Double, (const void *)(uintptr_t)operationStdPowDouble, 2, (LValue[]){ base, exponent });
}

LValue FTLOutput_doublePowi(FTLOutput *o, LValue base, LValue exponent)
{
    LValue result;
    o->block = B3_powDoubleInt32(o->proc, o->block, o->origin, base, exponent, &result);
    return result;
}

LValue FTLOutput_zeroExt(FTLOutput *o, LValue v, B3Type type)
{
    if (v->type == type)
        return v;
    if (v->kind.opcode == B3_Const32)
        return FTLOutput_constInt64(o, (int64_t)(uint32_t)((const B3ConstValue *)v)->i32);
    return unary(o, B3_ZExt32, v);
}

LValue FTLOutput_bitCast(FTLOutput *o, LValue v, B3Type type)
{
    B3_check((type == B3_Int64 && v->type == B3_Double) || (type == B3_Double && v->type == B3_Int64), "bitCast between Int64 and Double");
    return unary(o, B3_BitwiseCast, v);
}

#define ONE_TO_ONE(name, opcode) LValue FTLOutput_##name(FTLOutput *o, LValue v) { return unary(o, B3_##opcode, v); }
ONE_TO_ONE(opaque, Opaque)
ONE_TO_ONE(neg, Neg)
ONE_TO_ONE(doubleNeg, Neg)
ONE_TO_ONE(purifyNaN, PurifyNaN)
ONE_TO_ONE(ctlz32, Clz)
ONE_TO_ONE(doubleAbs, Abs)
ONE_TO_ONE(doubleCeil, Ceil)
ONE_TO_ONE(doubleFloor, Floor)
ONE_TO_ONE(doubleTrunc, FTrunc)
ONE_TO_ONE(doubleSqrt, Sqrt)
ONE_TO_ONE(signExt32To64, SExt32)
ONE_TO_ONE(signExt32ToPtr, SExt32)
ONE_TO_ONE(intToDouble, IToD)
ONE_TO_ONE(doubleToFloat, DoubleToFloat)
ONE_TO_ONE(floatToDouble, FloatToDouble)

LValue FTLOutput_bitNot(FTLOutput *o, LValue v)
{
    return binary(o, B3_BitXor, v, put(o, B3Procedure_addIntConstant(o->proc, o->origin, v->type, -1)));
}

LValue FTLOutput_logicalNot(FTLOutput *o, LValue v)
{
    return binary(o, B3_Equal, v, o->int32Zero);
}

static void generateDoubleToInt32(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data)
{
    (void)data;
    truncateDoubleToInt32_fr(jit, params->reps[1].reg, params->reps[0].reg);
}

static void generateDoubleToInt64(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data)
{
    (void)data;
    truncateDoubleToInt64_fr(jit, params->reps[1].reg, params->reps[0].reg);
}

static void generateDoubleToUInt32(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data)
{
    (void)data;
    truncateDoubleToUint32_fr(jit, params->reps[1].reg, params->reps[0].reg);
}

static LValue truncateDouble(FTLOutput *o, LValue v, B3Type type, B3StackmapGenerator *generator)
{
    B3PatchpointValue *result = patchpointOn(o, type, v, generator);
    result->effects = (B3Effects){ 0 };
    return &result->stackmap.base;
}

LValue FTLOutput_doubleToInt32(FTLOutput *o, LValue v)
{
    return truncateDouble(o, v, B3_Int32, generateDoubleToInt32);
}

LValue FTLOutput_doubleToInt64(FTLOutput *o, LValue v)
{
    return truncateDouble(o, v, B3_Int64, generateDoubleToInt64);
}

LValue FTLOutput_doubleToUInt32(FTLOutput *o, LValue v)
{
    return truncateDouble(o, v, B3_Int32, generateDoubleToUInt32);
}

LValue FTLOutput_zeroExtPtr(FTLOutput *o, LValue v)
{
    return FTLOutput_zeroExt(o, v, B3_Int64);
}

LValue FTLOutput_unsignedToDouble(FTLOutput *o, LValue v)
{
    return FTLOutput_intToDouble(o, FTLOutput_zeroExt(o, v, B3_Int64));
}

LValue FTLOutput_castToInt32(FTLOutput *o, LValue v)
{
    if (v->type == B3_Int32)
        return v;
    if (v->kind.opcode == B3_Const64)
        return FTLOutput_constInt32(o, (int32_t)((const B3ConstValue *)v)->i64);
    return unary(o, B3_Trunc, v);
}

LValue FTLOutput_fround(FTLOutput *o, LValue v)
{
    return FTLOutput_floatToDouble(o, FTLOutput_doubleToFloat(o, v));
}

static void generateF16round(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data)
{
    (void)data;
    bool before = allowScratch(jit);
    FPRReg result = params->reps[0].reg;
    convertDoubleToFloat16_ff(jit, params->reps[1].reg, result);
    convertFloat16ToDouble_ff(jit, result, result);
    endScratch(jit, before);
}

LValue FTLOutput_f16round(FTLOutput *o, LValue v)
{
    B3PatchpointValue *result = patchpointOn(o, B3_Double, v, generateF16round);
    clobberMacroRegisters(result);
    return &result->stackmap.base;
}

LValue FTLOutput_nonNegative32(FTLOutput *o, LValue v)
{
    (void)o;
    return v;
}

LValue FTLOutput_isZero32(FTLOutput *o, LValue v)
{
    return binary(o, B3_Equal, v, o->int32Zero);
}

LValue FTLOutput_notZero32(FTLOutput *o, LValue v)
{
    return binary(o, B3_NotEqual, v, o->int32Zero);
}

LValue FTLOutput_isZero64(FTLOutput *o, LValue v)
{
    return binary(o, B3_Equal, v, o->int64Zero);
}

LValue FTLOutput_notZero64(FTLOutput *o, LValue v)
{
    return binary(o, B3_NotEqual, v, o->int64Zero);
}

LValue FTLOutput_isNull(FTLOutput *o, LValue v)
{
    return FTLOutput_isZero64(o, v);
}

LValue FTLOutput_notNull(FTLOutput *o, LValue v)
{
    return FTLOutput_notZero64(o, v);
}

LValue FTLOutput_add(FTLOutput *o, LValue a, LValue b)
{
    LValue result = B3Value_addConstant(o->proc, a, b);
    return result ? put(o, result) : binary(o, B3_Add, a, b);
}

#define TWO_TO_ONE(name, opcode) LValue FTLOutput_##name(FTLOutput *o, LValue a, LValue b) { return binary(o, B3_##opcode, a, b); }
TWO_TO_ONE(sub, Sub)
TWO_TO_ONE(mul, Mul)
TWO_TO_ONE(uMulHigh, UMulHigh)
TWO_TO_ONE(div, Div)
TWO_TO_ONE(mod, Mod)
TWO_TO_ONE(doubleAdd, Add)
TWO_TO_ONE(doubleSub, Sub)
TWO_TO_ONE(doubleMul, Mul)
TWO_TO_ONE(doubleDiv, Div)
TWO_TO_ONE(doubleMod, Mod)
TWO_TO_ONE(bitAnd, BitAnd)
TWO_TO_ONE(bitOr, BitOr)
TWO_TO_ONE(bitXor, BitXor)
TWO_TO_ONE(doubleMax, FMax)
TWO_TO_ONE(doubleMin, FMin)
TWO_TO_ONE(doubleEqual, Equal)
TWO_TO_ONE(doubleEqualOrUnordered, EqualOrUnordered)
TWO_TO_ONE(doubleNotEqualOrUnordered, NotEqual)
TWO_TO_ONE(doubleLessThan, LessThan)
TWO_TO_ONE(doubleLessThanOrEqual, LessEqual)
TWO_TO_ONE(doubleGreaterThan, GreaterThan)
TWO_TO_ONE(doubleGreaterThanOrEqual, GreaterEqual)

LValue FTLOutput_chillDiv(FTLOutput *o, LValue a, LValue b)
{
    return binaryOfKind(o, B3Kind_chill(B3_Div), a, b);
}

LValue FTLOutput_chillMod(FTLOutput *o, LValue a, LValue b)
{
    return binaryOfKind(o, B3Kind_chill(B3_Mod), a, b);
}

static LValue shift(FTLOutput *o, B3Opcode opcode, B3FoldBinary *fold, LValue v, LValue amount)
{
    amount = FTLOutput_castToInt32(o, amount);
    LValue result = fold(o->proc, v, amount);
    return result ? put(o, result) : binary(o, opcode, v, amount);
}

LValue FTLOutput_shl(FTLOutput *o, LValue v, LValue amount)
{
    return shift(o, B3_Shl, B3Value_shlConstant, v, amount);
}

LValue FTLOutput_aShr(FTLOutput *o, LValue v, LValue amount)
{
    return shift(o, B3_SShr, B3Value_sShrConstant, v, amount);
}

LValue FTLOutput_lShr(FTLOutput *o, LValue v, LValue amount)
{
    return shift(o, B3_ZShr, B3Value_zShrConstant, v, amount);
}

static LValue compare(FTLOutput *o, B3Opcode opcode, B3FoldCompare *fold, LValue a, LValue b)
{
    TriState result = fold(a, b);
    return result != TriState_Indeterminate ? FTLOutput_constBool(o, result == TriState_True) : binary(o, opcode, a, b);
}
#define COMPARE(name, opcode, fold) LValue FTLOutput_##name(FTLOutput *o, LValue a, LValue b) { return compare(o, B3_##opcode, B3Value_##fold##Constant, a, b); }
COMPARE(equal, Equal, equal)
COMPARE(notEqual, NotEqual, notEqual)
COMPARE(above, Above, above)
COMPARE(aboveOrEqual, AboveEqual, aboveEqual)
COMPARE(below, Below, below)
COMPARE(belowOrEqual, BelowEqual, belowEqual)
COMPARE(greaterThan, GreaterThan, greaterThan)
COMPARE(greaterThanOrEqual, GreaterEqual, greaterEqual)
COMPARE(lessThan, LessThan, lessThan)
COMPARE(lessThanOrEqual, LessEqual, lessEqual)

#define NOT_OF(name, opposite) LValue FTLOutput_##name(FTLOutput *o, LValue a, LValue b) { return FTLOutput_logicalNot(o, FTLOutput_##opposite(o, a, b)); }
NOT_OF(doubleNotEqualAndOrdered, doubleEqualOrUnordered)
NOT_OF(doubleLessThanOrUnordered, doubleGreaterThanOrEqual)
NOT_OF(doubleLessThanOrEqualOrUnordered, doubleGreaterThan)
NOT_OF(doubleGreaterThanOrUnordered, doubleLessThanOrEqual)
NOT_OF(doubleGreaterThanOrEqualOrUnordered, doubleLessThan)

#define TEST(name, question) LValue FTLOutput_##name(FTLOutput *o, LValue v, LValue mask) { return FTLOutput_##question(o, FTLOutput_bitAnd(o, v, mask)); }
TEST(testIsZero32, isZero32)
TEST(testNonZero32, notZero32)
TEST(testIsZero64, isZero64)
TEST(testNonZero64, notZero64)
TEST(testIsZeroPtr, isNull)
TEST(testNonZeroPtr, notNull)
