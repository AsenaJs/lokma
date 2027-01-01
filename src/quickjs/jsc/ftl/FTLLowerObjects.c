/// The nodes of objects in FTL's lowering: structures and their checks, properties at known places, growing storage, barriers, births. JavaScriptCore: ftl/FTLLowerDFGToB3.cpp (BSD, two clauses).
#include "ftl.h"
#include "dfg_phases.h"
#include "watch.h"
#include "FTLLowerSupport.h"
#include "executable.h"
#include "operations.h"
#include <string.h>

Structure *JSGlobalObject_activationStructure(JSGlobalObject *ctx), *JSGlobalObject_generatorFunctionStructure(JSGlobalObject *ctx), *JSGlobalObject_asyncFunctionStructure(JSGlobalObject *ctx),
    *JSGlobalObject_asyncGeneratorFunctionStructure(JSGlobalObject *ctx), *JSFunction_selectStructureForNewFuncExp(JSGlobalObject *ctx, JSCell *executable);
typedef FTLLowerDFGToB3 L;
typedef Vector(FTLSwitchCase) SwitchCases;
typedef Vector(FTLValueFromBlock) Anchors;
typedef Vector(Structure *) Structures;
#define ARENA (l->graph->arena)
#define HEAP(name) (&l->heaps->name)

static bool isInline(PropertyOffset offset) { return offset < firstOutOfLineOffset; }
static bool hasDoubleResult(const DFGNode *node) { return (node->flags & NodeResultMask) == NodeResultDouble; }
static LValue structureIDOf(L *l, LValue cell) { return FTLOutput_load32At(&l->out, cell, HEAP(JSCell_structureID)); }
static LValue butterflyOf(L *l, LValue object) { return FTLOutput_loadPtrAt(&l->out, object, HEAP(JSObject_butterfly)); }
static ExitKind exitKindOf(DFGEdge e) { return DFGNode_hasConstant(DFGEdge_node(e)) ? ExitKind_BadConstantCache : ExitKind_BadCache; }

static void addTransition(L *l, CodeOrigin origin, Structure *from, Structure *to)
{
    const InlineCallFrame *frame = origin.inlineCallFrame;
    DesiredTransitions_addLazily(ARENA, &((DFGPlan *)(void *)l->graph->plan)->transitions, frame ? frame->baselineCodeBlock : NULL, from, to);
}

FTL_NODE(CheckStructure)
{
    FTLOutput *o = &l->out;
    const StructureSet *set = DFGNode_structureSet(node);
    const ExitKind kind = exitKindOf(FTL_CHILD1);
    if (DFGEdge_useKind(FTL_CHILD1) == CellOrOtherUse) {
        LValue value = FTLLowerDFGToB3_lowJSValueManual(l, FTL_CHILD1);
        LBasicBlock cellCase = FTLOutput_newBlock(o), notCellCase = FTLOutput_newBlock(o), continuation = FTLOutput_newBlock(o);
        FTLOutput_branch(o, FTLLowerDFGToB3_isCell(l, value, FTLLowerDFGToB3_provenType(l, FTL_CHILD1)), FTLWeightedTarget_unsure(cellCase), FTLWeightedTarget_unsure(notCellCase));
        LBasicBlock lastNext = FTLOutput_appendTo(o, cellCase, notCellCase);
        FTLLowerDFGToB3_checkStructure(l, structureIDOf(l, value), FTL_jsValueValue(value), kind, set->size, set->list);
        FTLOutput_jump(o, continuation);
        FTLOutput_appendTo(o, notCellCase, continuation);
        FTL_TYPE_CHECK(FTL_jsValueValue(value), FTL_CHILD1, SpecCell | SpecOther, FTLLowerDFGToB3_isNotOther(l, value, SpecFullTop));
        FTLOutput_jump(o, continuation);
        FTLOutput_appendTo(o, continuation, lastNext);
        return;
    }
    FTL_ASSERT(DFGEdge_useKind(FTL_CHILD1) == CellUse || DFGEdge_useKind(FTL_CHILD1) == KnownCellUse);
    LValue cell = FTLLowerDFGToB3_lowCell(l, FTL_CHILD1);
    FTLLowerDFGToB3_checkStructure(l, structureIDOf(l, cell), FTL_jsValueValue(cell), kind, set->size, set->list);
}

FTL_NODE(CheckStructureOrEmpty)
{
    FTLOutput *o = &l->out;
    const StructureSet *set = DFGNode_structureSet(node);
    const ExitKind kind = exitKindOf(FTL_CHILD1);
    LValue cell = FTLLowerDFGToB3_lowCell(l, FTL_CHILD1);
    const bool maySeeEmptyValue = FTLLowerDFGToB3_provenType(l, FTL_CHILD1) & SpecEmpty;
    LBasicBlock continuation = NULL, lastNext = NULL;
    if (maySeeEmptyValue) {
        LBasicBlock notEmpty = FTLOutput_newBlock(o);
        continuation = FTLOutput_newBlock(o);
        FTLOutput_branch(o, FTLOutput_isZero64(o, cell), FTLWeightedTarget_unsure(continuation), FTLWeightedTarget_unsure(notEmpty));
        lastNext = FTLOutput_appendTo(o, notEmpty, continuation);
    }
    FTLLowerDFGToB3_checkStructure(l, structureIDOf(l, cell), FTL_jsValueValue(cell), kind, set->size, set->list);
    if (maySeeEmptyValue) {
        FTLOutput_jump(o, continuation);
        FTLOutput_appendTo(o, continuation, lastNext);
    }
}

FTL_NODE(CheckStructureImmediate)
{
    FTLOutput *o = &l->out;
    const StructureSet *set = DFGNode_structureSet(node);
    LValue structure = FTLLowerDFGToB3_lowCell(l, FTL_CHILD1);
    if (!set->size) {
        FTLLowerDFGToB3_terminate(l, ExitKind_BadCache);
        return;
    }
    LBasicBlock continuation = set->size > 1 ? FTLOutput_newBlock(o) : NULL, lastNext = continuation ? FTLOutput_insertNewBlocksBefore(o, continuation) : NULL;
    for (uint32_t i = set->size; --i;) {
        LBasicBlock nextStructure = FTLOutput_newBlock(o);
        FTLOutput_branch(o, FTLOutput_equal(o, structure, FTLLowerDFGToB3_weakStructure(l, set->list[i])), FTLWeightedTarget_unsure(continuation), FTLWeightedTarget_unsure(nextStructure));
        FTLOutput_appendToBlock(o, nextStructure);
    }
    FTLLowerDFGToB3_speculate(l, ExitKind_BadCache, FTL_NO_VALUE, NULL, FTLOutput_notEqual(o, structure, FTLLowerDFGToB3_weakStructure(l, set->list[0])));
    if (continuation) {
        FTLOutput_jump(o, continuation);
        FTLOutput_appendTo(o, continuation, lastNext);
    }
}

FTL_NODE(PutStructure)
{
    FTLOutput *o = &l->out;
    Structure *from = DFGNode_transition(node)->previous, *to = DFGNode_transition(node)->next;
    addTransition(l, node->origin.semantic, from, to);
    LValue cell = FTLLowerDFGToB3_lowCell(l, FTL_CHILD1);
    const B3AbstractHeap *heap = Structure_transitionKind(to) == PropertyDeletion ? HEAP(JSCellHeaderAndNamedProperties) : HEAP(JSCell_structureID);
    FTLOutput_store32(o, FTLLowerDFGToB3_weakStructureID(l, to), (B3TypedPointer){ heap, FTLOutput_addPtr(o, cell, HEAP(JSCell_structureID)->offset) });
}

FTL_NODE(HasStructureWithFlags)
{
    FTLOutput *o = &l->out;
    LValue structure = FTLLowerDFGToB3_loadStructure(l, FTLLowerDFGToB3_lowCell(l, FTL_CHILD1));
    LValue flags = FTLOutput_load32At(o, structure, HEAP(Structure_bitField));
    FTLLowerDFGToB3_setBoolean(l, FTLOutput_testNonZero32(o, flags, FTLOutput_constInt32(o, (int32_t)node->opInfo)));
}

FTL_NODE(GetButterfly) { FTLLowerDFGToB3_setStorage(l, butterflyOf(l, FTLLowerDFGToB3_lowCell(l, FTL_CHILD1))); }
FTL_NODE(ConstantStoragePointer) { FTLLowerDFGToB3_setStorage(l, FTLOutput_constIntPtr(&l->out, DFGNode_storagePointer(node))); }

#if defined(__x86_64__)
static bool hasAVX(void) { return CPUFeatures_supported() & CPU_AVX; }
#endif
static void generateBoxDouble(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data)
{
    (void)data;
#if defined(__x86_64__)
    if (!hasAVX()) {
        const bool before = MacroAssembler_beginAllowScratch(jit);
        sub64_fff(jit, params->reps[1].reg, params->reps[2].reg, params->reps[0].reg);
        MacroAssembler_endScratchScope(jit, before);
        return;
    }
#endif
    sub64_fff(jit, params->reps[1].reg, params->reps[2].reg, params->reps[0].reg);
}
static void generateUnboxDouble(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data) { (void)data, add64_fff(jit, params->reps[1].reg, params->reps[2].reg, params->reps[0].reg); }
static B3PatchpointValue *withNumberTag(L *l, LValue value, B3StackmapGenerator *generator)
{
    B3PatchpointValue *p = FTLOutput_patchpoint(&l->out, B3_Double);
    B3StackmapValue_append(l->proc, &p->stackmap, value, B3ValueRep_make(B3ValueRep_SomeRegister));
    B3StackmapValue_append(l->proc, &p->stackmap, l->numberTagAsDouble, B3ValueRep_make(B3ValueRep_SomeRegister));
    B3StackmapValue_setGenerator(&p->stackmap, generator, NULL);
    p->effects = (B3Effects){ 0 };
    return p;
}
/// A fraction and its JSValue, both in the registers of fractions.
static LValue boxDoubleAsDouble(L *l, LValue value)
{
    B3PatchpointValue *p = withNumberTag(l, value, generateBoxDouble);
#if defined(__x86_64__)
    if (!hasAVX())
        B3StackmapValue_clobber(&p->stackmap, (RegisterSet){ .bits = UINT64_C(1) << fpTempRegister });
#endif
    return &p->stackmap.base;
}
static LValue unboxDoubleAsDouble(L *l, LValue boxed) { return &withNumberTag(l, boxed, generateUnboxDouble)->stackmap.base; }

/// A field that was only ever seen with numbers may hold an Int32. `boxed` is the JSValue in a register of fractions.
static LValue unboxNumberAsDouble(L *l, LValue boxed, DFGNode *node)
{
    FTLOutput *o = &l->out;
    LBasicBlock nanCase = FTLOutput_newBlock(o), intCase = FTLOutput_newBlock(o), nonIntCase = FTLOutput_newBlock(o), continuation = FTLOutput_newBlock(o);
    LBasicBlock lastNext = FTLOutput_insertNewBlocksBefore(o, nanCase);
    LValue value = unboxDoubleAsDouble(l, boxed);
    FTLValueFromBlock results[3] = { FTLOutput_anchor(o, value) };
    FTLOutput_branch(o, FTLOutput_doubleEqual(o, value, value), FTLWeightedTarget_usually(continuation), FTLWeightedTarget_rarely(nanCase));
    FTLOutput_appendTo(o, nanCase, intCase);
    LValue boxedValue = FTLOutput_bitCast(o, boxed, B3_Int64);
    FTLOutput_branch(o, FTLLowerDFGToB3_isInt32(l, boxedValue, SpecFullTop), FTLWeightedTarget_unsure(intCase), FTLWeightedTarget_unsure(nonIntCase));
    FTLOutput_appendTo(o, intCase, nonIntCase);
    results[1] = FTLOutput_anchor(o, FTLOutput_intToDouble(o, FTLLowerDFGToB3_unboxInt32(l, boxedValue)));
    FTLOutput_jump(o, continuation);
    FTLOutput_appendTo(o, nonIntCase, continuation);
    FTLLowerDFGToB3_speculate(l, ExitKind_BadType, FTL_NO_VALUE, node, FTLLowerDFGToB3_isNotNumber(l, boxedValue, SpecFullTop));
    results[2] = FTLOutput_anchor(o, value);
    FTLOutput_jump(o, continuation);
    FTLOutput_appendTo(o, continuation, lastNext);
    return FTLOutput_phi(o, B3_Double, 3, results);
}

static void compileGetByOffset(L *l, DFGNode *node)
{
    const DFGStorageAccessData *data = DFGNode_storageAccessData(node);
    LValue base = FTLLowerDFGToB3_lowCell(l, FTL_CHILD2), storage = FTLLowerDFGToB3_lowStorage(l, FTL_CHILD1);
    if (hasDoubleResult(node)) {
        LValue value = unboxNumberAsDouble(l, FTLLowerDFGToB3_loadDoubleProperty(l, storage, data->identifierNumber, data->offset), node);
        FTLLowerDFGToB3_ensureStillAliveHere(l, 1, &base);
        FTLLowerDFGToB3_setDouble(l, value);
        return;
    }
    LValue value = FTLLowerDFGToB3_loadProperty(l, storage, data->identifierNumber, data->offset);
    FTLLowerDFGToB3_ensureStillAliveHere(l, 1, &base);
    FTLLowerDFGToB3_setJSValue(l, value);
}
FTL_NODE(GetByOffset) { compileGetByOffset(l, node); }
FTL_NODE(GetGetterSetterByOffset) { compileGetByOffset(l, node); }

static void addStructureCases(L *l, const StructureSet *set, LBasicBlock block, SwitchCases *cases, Structures *all)
{
    for (uint32_t j = set->size; j--;) {
        Structure *structure = DFGGraph_registerStructure(l->graph, set->list[j]);
        Vector_append(ARENA, all, structure);
        Vector_append(ARENA, cases, ((FTLSwitchCase){ FTLLowerDFGToB3_weakStructureID(l, structure), block, { 1 } }));
    }
}
static bool areStructuresChecked(L *l, DFGEdge e, const Structures *all)
{
    const StructureSet set = { .size = all->size, .capacity = all->size, .list = all->data };
    return DFGStructureAbstractValue_isSubsetOfSet(&FTLLowerDFGToB3_abstractValue(l, e)->structure, &set);
}
static int32_t numberOf(LValue constant) { return ((const B3ConstValue *)(const void *)constant)->i32; }
static void emitSwitchForMultiByOffset(L *l, LValue base, bool structuresChecked, SwitchCases *cases, LBasicBlock exit)
{
    FTLOutput *o = &l->out;
    if (!cases->size) {
        FTLOutput_jump(o, exit);
        return;
    }
    LBasicBlock fallThrough = exit;
    if (structuresChecked) {
        for (uint32_t i = 1; i < cases->size; i++)
            for (uint32_t k = i; k && numberOf(cases->data[k].value) < numberOf(cases->data[k - 1].value); k--) {
                const FTLSwitchCase other = cases->data[k];
                cases->data[k] = cases->data[k - 1], cases->data[k - 1] = other;
            }
        fallThrough = cases->data[--cases->size].target;
    }
    FTLOutput_switchInstruction(o, structureIDOf(l, base), cases->data, cases->size, fallThrough, (FTLWeight){ 0 });
}
static LBasicBlock *newBlocks(L *l, uint32_t count)
{
    LBasicBlock *blocks = Arena_allocate(ARENA, (count + 1) * sizeof *blocks);
    for (uint32_t i = count; i--;)
        blocks[i] = FTLOutput_newBlock(&l->out);
    return blocks;
}
/// No structure fits: leaves if that can be, and never goes on.
static void endInExit(L *l, LBasicBlock exit, LBasicBlock continuation, bool structuresChecked)
{
    FTLOutput *o = &l->out;
    FTLOutput_appendTo(o, exit, continuation);
    if (!structuresChecked)
        FTLLowerDFGToB3_speculate(l, ExitKind_BadCache, FTL_NO_VALUE, NULL, o->booleanTrue);
    FTLOutput_unreachable(o);
}

FTL_NODE(MultiGetByOffset)
{
    FTLOutput *o = &l->out;
    LValue base = FTLLowerDFGToB3_lowCell(l, FTL_CHILD1);
    const DFGMultiGetByOffsetData *data = DFGNode_multiGetByOffsetData(node);
    const uint32_t count = data->cases.size;
    LBasicBlock *blocks = newBlocks(l, count), exit = FTLOutput_newBlock(o), continuation = FTLOutput_newBlock(o);
    SwitchCases cases = { 0 };
    Structures all = { 0 };
    const bool isDouble = hasDoubleResult(node);
    bool everyCaseLoadsFromBaseButterfly = count >= 2;
    for (uint32_t i = count; i--;) {
        const DFGMultiGetByOffsetCase *one = &data->cases.data[i];
        addStructureCases(l, &one->set, blocks[i], &cases, &all);
        everyCaseLoadsFromBaseButterfly &= one->method.kind == DFG_MethodLoad && !isInline(one->method.offset);
    }
    const bool structuresChecked = areStructuresChecked(l, FTL_CHILD1, &all);
    LValue baseButterfly = everyCaseLoadsFromBaseButterfly ? butterflyOf(l, base) : NULL;
    emitSwitchForMultiByOffset(l, base, structuresChecked, &cases, exit);
    LBasicBlock lastNext = o->nextBlock;
    Anchors results = { 0 };
    for (uint32_t i = count; i--;) {
        const DFGGetByOffsetMethod *method = &data->cases.data[i].method;
        FTLOutput_appendTo(o, blocks[i], i + 1 < count ? blocks[i + 1] : exit);
        LValue result = NULL;
        switch (method->kind) {
        case DFG_MethodInvalid: FTL_CRASH("a layout without a way to read it");
        case DFG_MethodConstant: {
            const JSValue constant = method->constantOrPrototype->value;
            double bits;
            memcpy(&bits, &constant, sizeof bits);
            result = isDouble ? FTLOutput_constDouble(o, bits) : FTLOutput_constInt64(o, (int64_t)constant);
            break;
        }
        case DFG_MethodLoad:
        case DFG_MethodLoadFromPrototype: {
            LValue storage = method->kind == DFG_MethodLoad ? base : FTLLowerDFGToB3_weakPointer(l, JSValue_asCell(method->constantOrPrototype->value));
            if (baseButterfly)
                storage = baseButterfly;
            else if (!isInline(method->offset))
                storage = butterflyOf(l, storage);
            result = (isDouble ? FTLLowerDFGToB3_loadDoubleProperty : FTLLowerDFGToB3_loadProperty)(l, storage, data->identifierNumber, method->offset);
            break;
        }
        }
        Vector_append(ARENA, &results, FTLOutput_anchor(o, result));
        FTLOutput_jump(o, continuation);
    }
    endInExit(l, exit, continuation, structuresChecked);
    FTLOutput_appendTo(o, continuation, lastNext);
    FTLLowerDFGToB3_ensureStillAliveHere(l, 1, &base);
    LValue result = FTLOutput_phi(o, isDouble ? B3_Double : B3_Int64, results.size, results.data);
    if (isDouble)
        FTLLowerDFGToB3_setDouble(l, unboxNumberAsDouble(l, result, node));
    else
        FTLLowerDFGToB3_setJSValue(l, result);
}

/// What PutByOffset and its kin store: a double is boxed, and one that may be an impure NaN is made pure before.
static LValue lowStoredValue(L *l, DFGEdge e)
{
    if (DFGEdge_useKind(e) != DoubleRepUse)
        return FTLLowerDFGToB3_lowJSValue(l, e);
    LValue value = FTLLowerDFGToB3_lowDouble(l, e);
    if (FTLLowerDFGToB3_provenType(l, e) & SpecDoubleImpureNaN)
        value = FTLOutput_purifyNaN(&l->out, value);
    return boxDoubleAsDouble(l, value);
}
static void storeStoredValue(L *l, DFGEdge e, LValue value, LValue storage, uint32_t identifierNumber, PropertyOffset offset)
{
    (DFGEdge_useKind(e) == DoubleRepUse ? FTLLowerDFGToB3_storeDoubleProperty : FTLLowerDFGToB3_storeProperty)(l, value, storage, identifierNumber, offset);
}

FTL_NODE(PutByOffset)
{
    const DFGStorageAccessData *data = DFGNode_storageAccessData(node);
    LValue storage = FTLLowerDFGToB3_lowStorage(l, FTL_CHILD1);
    storeStoredValue(l, FTL_CHILD3, lowStoredValue(l, FTL_CHILD3), storage, data->identifierNumber, data->offset);
}

/// PutByVariant::oldStructureForTransition: of the one or two in front the one that is another. The two are there when the same store also replaces the value in the new structure.
static Structure *oldStructureForTransition(FTLLowerDFGToB3 *l, const DFGMultiPutByOffsetCase *variant)
{
    FTL_ASSERT(variant->oldStructures.size <= 2);
    for (uint32_t i = variant->oldStructures.size; i--;)
        if (variant->oldStructures.list[i] != variant->newStructure)
            return variant->oldStructures.list[i];
    FTL_ASSERT(false);
    return NULL;
}
FTL_NODE(MultiPutByOffset)
{
    FTLOutput *o = &l->out;
    LValue base = FTLLowerDFGToB3_lowCell(l, FTL_CHILD1), value = lowStoredValue(l, FTL_CHILD2);
    const DFGMultiPutByOffsetData *data = DFGNode_multiPutByOffsetData(node);
    const uint32_t count = data->cases.size;
    LBasicBlock *blocks = newBlocks(l, count), exit = FTLOutput_newBlock(o), continuation = FTLOutput_newBlock(o);
    SwitchCases cases = { 0 };
    Structures all = { 0 };
    bool everyVariantReplacesInBaseButterfly = count >= 2;
    for (uint32_t i = count; i--;) {
        const DFGMultiPutByOffsetCase *variant = &data->cases.data[i];
        addStructureCases(l, &variant->oldStructures, blocks[i], &cases, &all);
        everyVariantReplacesInBaseButterfly &= !variant->isTransition && !isInline(variant->offset);
    }
    const bool structuresChecked = areStructuresChecked(l, FTL_CHILD1, &all);
    LValue baseButterfly = everyVariantReplacesInBaseButterfly ? butterflyOf(l, base) : NULL;
    emitSwitchForMultiByOffset(l, base, structuresChecked, &cases, exit);
    LBasicBlock lastNext = o->nextBlock;
    for (uint32_t i = count; i--;) {
        const DFGMultiPutByOffsetCase *variant = &data->cases.data[i];
        FTLOutput_appendTo(o, blocks[i], i + 1 < count ? blocks[i + 1] : exit);
        LValue storage;
        if (variant->isTransition) {
            Structure *before = oldStructureForTransition(l, variant);
            addTransition(l, l->origin.semantic, before, variant->newStructure);
            storage = FTLLowerDFGToB3_storageForTransition(l, base, variant->offset, before, variant->newStructure);
        } else
            storage = baseButterfly ? baseButterfly : isInline(variant->offset) ? base : butterflyOf(l, base);
        storeStoredValue(l, FTL_CHILD2, value, storage, data->identifierNumber, variant->offset);
        if (variant->isTransition)
            FTLOutput_store32At(o, FTLLowerDFGToB3_weakStructureID(l, DFGGraph_registerStructure(l->graph, variant->newStructure)), base, HEAP(JSCell_structureID));
        FTLOutput_jump(o, continuation);
    }
    endInExit(l, exit, continuation, structuresChecked);
    FTLOutput_appendTo(o, continuation, lastNext);
}

static void generateNothing(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data) { (void)jit, (void)params, (void)data; }

FTL_NODE(MultiDeleteByOffset)
{
    FTLOutput *o = &l->out;
    LValue base = FTLLowerDFGToB3_lowCell(l, FTL_CHILD1);
    const DFGMultiDeleteByOffsetData *data = DFGNode_multiDeleteByOffsetData(node);
    LBasicBlock exit = NULL, continuation = NULL, missTrue = NULL, missFalse = NULL;
    const uint32_t count = data->cases.size;
    LBasicBlock *blocks = Arena_allocate(ARENA, (count + 1) * sizeof *blocks);
    SwitchCases cases = { 0 };
    Structures all = { 0 };
    for (uint32_t i = count; i--;) {
        const DFGMultiPutByOffsetCase *variant = &data->cases.data[i];
        LBasicBlock *miss = variant->result ? &missTrue : &missFalse;
        if (variant->newStructure)
            blocks[i] = FTLOutput_newBlock(o);
        else
            blocks[i] = *miss = *miss ? *miss : FTLOutput_newBlock(o);
        addStructureCases(l, &variant->oldStructures, blocks[i], &cases, &all);
    }
    exit = FTLOutput_newBlock(o), continuation = FTLOutput_newBlock(o);
    const bool structuresChecked = areStructuresChecked(l, FTL_CHILD1, &all);
    emitSwitchForMultiByOffset(l, base, structuresChecked, &cases, exit);
    LBasicBlock lastNext = o->nextBlock;
    Anchors results = { 0 };
    bool writesStructures = false;
    for (uint32_t i = count; i--;) {
        const DFGMultiPutByOffsetCase *variant = &data->cases.data[i];
        if (!variant->newStructure)
            continue;
        writesStructures = true;
        FTLOutput_appendTo(o, blocks[i], exit);
        LValue storage = isInline(variant->offset) ? base : butterflyOf(l, base);
        FTLLowerDFGToB3_storeProperty(l, o->int64Zero, storage, data->identifierNumber, variant->offset);
        FTLOutput_store32At(o, FTLLowerDFGToB3_weakStructureID(l, DFGGraph_registerStructure(l->graph, variant->newStructure)), base, HEAP(JSCell_structureID));
        Vector_append(ARENA, &results, FTLOutput_anchor(o, variant->result ? o->booleanTrue : o->booleanFalse));
        FTLOutput_jump(o, continuation);
    }
    for (uint32_t i = 0; i < 2; i++) {
        LBasicBlock miss = i ? missTrue : missFalse;
        if (!miss)
            continue;
        FTLOutput_appendTo(o, miss, exit);
        Vector_append(ARENA, &results, FTLOutput_anchor(o, i ? o->booleanTrue : o->booleanFalse));
        FTLOutput_jump(o, continuation);
    }
    endInExit(l, exit, continuation, structuresChecked);
    FTLOutput_appendTo(o, continuation, lastNext);
    FTLLowerDFGToB3_setBoolean(l, FTLOutput_phi(o, B3_Int32, results.size, results.data));
    if (writesStructures) {
        B3PatchpointValue *p = FTLOutput_patchpoint(o, B3_Void);
        B3StackmapValue_setGenerator(&p->stackmap, generateNothing, NULL);
        B3AbstractHeapRepository_decorate(l->heaps, B3HeapDecoration_PatchpointWrite, HEAP(JSCellHeaderAndNamedProperties), &p->stackmap.base);
    }
}

FTL_NODE(MatchStructure)
{
    FTLOutput *o = &l->out;
    LValue base = FTLLowerDFGToB3_lowCell(l, FTL_CHILD1);
    const DFGMatchStructureData *data = DFGNode_matchStructureData(node);
    Structures all = { 0 }, sides[2] = { 0 };
    for (uint32_t i = 0; i < data->variants.size; i++) {
        Vector_append(ARENA, &all, data->variants.data[i].structure);
        Vector_append(ARENA, &sides[data->variants.data[i].result], data->variants.data[i].structure);
    }
    const bool structuresChecked = areStructuresChecked(l, FTL_CHILD1, &all);
    if (structuresChecked && all.size) {
        if (!sides[0].size || !sides[1].size) {
            FTLLowerDFGToB3_setBoolean(l, sides[1].size ? o->booleanTrue : o->booleanFalse);
            return;
        }
        const bool matchesTrue = sides[1].size <= sides[0].size;
        const Structures *list = &sides[matchesTrue];
        if (list->size <= 2) {
            LValue id = structureIDOf(l, base), matched = NULL;
            for (uint32_t i = 0; i < list->size; i++) {
                LValue is = FTLOutput_equal(o, id, FTLLowerDFGToB3_weakStructureID(l, list->data[i]));
                matched = matched ? FTLOutput_bitOr(o, matched, is) : is;
            }
            FTLLowerDFGToB3_setBoolean(l, matchesTrue ? matched : FTLOutput_logicalNot(o, matched));
            return;
        }
    }
    LBasicBlock trueBlock = FTLOutput_newBlock(o), falseBlock = FTLOutput_newBlock(o), exit = FTLOutput_newBlock(o), continuation = FTLOutput_newBlock(o);
    LBasicBlock lastNext = FTLOutput_insertNewBlocksBefore(o, trueBlock);
    SwitchCases cases = { 0 };
    for (uint32_t i = 0; i < data->variants.size; i++)
        Vector_append(ARENA, &cases, ((FTLSwitchCase){ FTLLowerDFGToB3_weakStructureID(l, data->variants.data[i].structure), data->variants.data[i].result ? trueBlock : falseBlock, { 1 } }));
    emitSwitchForMultiByOffset(l, base, structuresChecked, &cases, exit);
    FTLOutput_appendTo(o, trueBlock, falseBlock);
    FTLValueFromBlock results[2] = { FTLOutput_anchor(o, o->booleanTrue) };
    FTLOutput_jump(o, continuation);
    FTLOutput_appendTo(o, falseBlock, exit);
    results[1] = FTLOutput_anchor(o, o->booleanFalse);
    FTLOutput_jump(o, continuation);
    endInExit(l, exit, continuation, structuresChecked);
    FTLOutput_appendTo(o, continuation, lastNext);
    FTLLowerDFGToB3_setBoolean(l, FTLOutput_phi(o, B3_Int32, 2, results));
}

FTL_NODE(AllocatePropertyStorage) { FTLLowerDFGToB3_setStorage(l, FTLLowerDFGToB3_allocatePropertyStorage(l, FTLLowerDFGToB3_lowCell(l, FTL_CHILD1), DFGNode_transition(node)->previous)); }
FTL_NODE(ReallocatePropertyStorage)
{
    const DFGTransition *transition = DFGNode_transition(node);
    LValue object = FTLLowerDFGToB3_lowCell(l, FTL_CHILD1), oldStorage = FTLLowerDFGToB3_lowStorage(l, FTL_CHILD2);
    FTLLowerDFGToB3_setStorage(l, FTLLowerDFGToB3_reallocatePropertyStorage(l, object, oldStorage, transition->previous, transition->next));
}
FTL_NODE(NukeStructureAndSetButterfly)
{
    LValue storage = FTLLowerDFGToB3_lowStorage(l, FTL_CHILD2);
    FTLLowerDFGToB3_nukeStructureAndSetButterfly(l, storage, FTLLowerDFGToB3_lowCell(l, FTL_CHILD1));
}
FTL_NODE(StoreBarrier) { FTLLowerDFGToB3_emitStoreBarrier(l, FTLLowerDFGToB3_lowCell(l, FTL_CHILD1), false); }
FTL_NODE(FencedStoreBarrier) { FTLLowerDFGToB3_emitStoreBarrier(l, FTLLowerDFGToB3_lowCell(l, FTL_CHILD1), true); }

#define POINTER(x) FTLOutput_constIntPtr(o, (const void *)(intptr_t)(x))
#define USUALLY FTLWeightedTarget_usually
#define RARELY FTLWeightedTarget_rarely
#define UNSURE FTLWeightedTarget_unsure
static JSCell *cellOperandOf(const DFGNode *node) { return JSValue_asCell(DFGNode_cellOperand(node)->value); }
static LValue pointerTo(L *l, JSCell *cell) { return FTLLowerDFGToB3_weakPointer(l, cell); }
static LValue realmPointer(L *l) { return pointerTo(l, (JSCell *)(void *)FTLLowerDFGToB3_globalObject(l)); }
static LValue frozenStructure(L *l, Structure *structure) { return FTLLowerDFGToB3_frozenPointer(l, DFGGraph_freezeStrong(l->graph, JSValue_fromCell(structure))); }
static const B3AbstractHeap *internalField(L *l, uint32_t index) { return B3IndexedAbstractHeap_at(HEAP(JSInternalFieldObjectImpl_internalFields), index); }

/// The two ways of a birth: `fast` stands at the end of the block that made the cell inline, the slow way is written between beginSlowBirth() and endBirth().
typedef struct Birth { LBasicBlock slowPath, continuation, lastNext; FTLValueFromBlock fast; } Birth;
static Birth beginBirth(L *l)
{
    FTLOutput *o = &l->out;
    Birth b = { .slowPath = FTLOutput_newBlock(o), .continuation = FTLOutput_newBlock(o) };
    b.lastNext = FTLOutput_insertNewBlocksBefore(o, b.slowPath);
    return b;
}
static void beginSlowBirth(L *l, Birth *b, LValue fast)
{
    FTLOutput *o = &l->out;
    b->fast = FTLOutput_anchor(o, fast);
    FTLOutput_jump(o, b->continuation);
    FTLOutput_appendTo(o, b->slowPath, b->continuation);
}
static LValue endBirth(L *l, const Birth *b, LValue slow)
{
    FTLOutput *o = &l->out;
    const FTLValueFromBlock both[] = { b->fast, FTLOutput_anchor(o, slow) };
    FTLOutput_jump(o, b->continuation);
    FTLOutput_appendTo(o, b->continuation, b->lastNext);
    return FTLOutput_phi(o, B3_Int64, 2, both);
}

FTL_NODE(NewObject)
{
    LValue object = FTLLowerDFGToB3_allocateObjectOf(l, DFGNode_structure(node));
    FTLLowerDFGToB3_setJSValue(l, object);
    FTLLowerDFGToB3_mutatorFence(l);
}

FTL_NODE(ObjectCreate)
{
    if (DFGEdge_useKind(FTL_CHILD1) == ObjectUse) {
        FTLLowerDFGToB3_setJSValue(l, FTL_VM_CALL(l, B3_Int64, ObjectCreateObject, realmPointer(l), FTLLowerDFGToB3_lowObject(l, FTL_CHILD1)));
        return;
    }
    FTL_ASSERT(DFGEdge_useKind(FTL_CHILD1) == UntypedUse);
    FTLLowerDFGToB3_setJSValue(l, FTL_VM_CALL(l, B3_Int64, ObjectCreate, realmPointer(l), FTLLowerDFGToB3_lowJSValue(l, FTL_CHILD1)));
}

FTL_NODE(CreateThis)
{
    enum { rareDataTag = 1 };
    FTLOutput *o = &l->out;
    LValue callee = FTLLowerDFGToB3_lowCell(l, FTL_CHILD1);
    LBasicBlock isFunctionBlock = FTLOutput_newBlock(o), hasRareData = FTLOutput_newBlock(o), polyProtoCase = FTLOutput_newBlock(o), slowPath = FTLOutput_newBlock(o), continuation = FTLOutput_newBlock(o);
    FTLOutput_branch(o, FTLLowerDFGToB3_isFunction(l, callee, FTLLowerDFGToB3_provenType(l, FTL_CHILD1)), USUALLY(isFunctionBlock), RARELY(slowPath));
    LBasicBlock lastNext = FTLOutput_appendTo(o, isFunctionBlock, hasRareData);
    LValue rareDataTags = FTLOutput_loadPtrAt(o, callee, HEAP(JSFunction_executableOrRareData));
    FTLOutput_branch(o, FTLOutput_testIsZeroPtr(o, rareDataTags, POINTER(rareDataTag)), RARELY(slowPath), USUALLY(hasRareData));
    FTLOutput_appendTo(o, hasRareData, polyProtoCase);
    LValue rareData = FTLOutput_sub(o, rareDataTags, POINTER(rareDataTag));
    LValue allocator = FTLOutput_loadPtrAt(o, rareData, HEAP(FunctionRareData_allocator)), structure = FTLOutput_loadPtrAt(o, rareData, HEAP(FunctionRareData_structure));
    LValue fastObject = FTLLowerDFGToB3_allocateObject(l, allocator, structure, o->intPtrZero, slowPath);
    FTLValueFromBlock results[3] = { FTLOutput_anchor(o, fastObject) };
    FTLOutput_branch(o, FTLOutput_isZero64(o, FTLOutput_load64At(o, structure, HEAP(Structure_prototype))), RARELY(polyProtoCase), USUALLY(continuation));
    FTLOutput_appendTo(o, polyProtoCase, slowPath);
    LValue prototype = FTLOutput_loadPtrAt(o, rareData, HEAP(FunctionRareData_prototype));
    FTLOutput_store64(o, prototype, FTLOutput_addressIn(o, &HEAP(properties)->atAnyIndex, fastObject, sizeof(JSObject) + knownPolyProtoOffset * sizeof(JSValue)));
    results[1] = FTLOutput_anchor(o, fastObject);
    FTLOutput_jump(o, continuation);
    FTLOutput_appendTo(o, slowPath, continuation);
    results[2] = FTLOutput_anchor(o, FTL_VM_CALL(l, B3_Int64, CreateThis, realmPointer(l), callee, FTLOutput_constInt32(o, (int32_t)node->opInfo)));
    FTLOutput_jump(o, continuation);
    FTLOutput_appendTo(o, continuation, lastNext);
    LValue result = FTLOutput_phi(o, B3_Int64, 3, results);
    FTLLowerDFGToB3_mutatorFence(l);
    FTLLowerDFGToB3_setJSValue(l, result);
}

static void newFunction(L *l, DFGNode *node, Structure *structureOfRealm, JITOperationID operation, JITOperationID operationWithInvalidatedWatchpoint)
{
    FTLOutput *o = &l->out;
    LValue scope = FTLLowerDFGToB3_lowCell(l, FTL_CHILD1);
    JSCell *cell = cellOperandOf(node);
    if (InferredValue_isStillValid(&((FunctionExecutable *)(void *)cell)->singleton)) {
        const LValue args[] = { realmPointer(l), scope, pointerTo(l, cell) };
        FTLLowerDFGToB3_setJSValue(l, FTLLowerDFGToB3_vmCall(l, B3_Int64, operation, 3, args));
        return;
    }
    Structure *structure = DFGGraph_registerStructure(l->graph, structureOfRealm);
    Birth b = beginBirth(l);
    LValue fast = FTLLowerDFGToB3_allocateObjectOfSize(l, sizeof(JSFunction), FTLLowerDFGToB3_weakStructure(l, structure), o->intPtrZero, b.slowPath);
    FTLOutput_storePtrAt(o, scope, fast, HEAP(JSCallee_scope));
    FTLOutput_storePtrAt(o, pointerTo(l, cell), fast, HEAP(JSFunction_executableOrRareData));
    FTLLowerDFGToB3_mutatorFence(l);
    beginSlowBirth(l, &b, fast);
    const FTLLazyArgument args[] = { FTL_lazyValue(realmPointer(l)), FTL_lazyValue(scope), FTL_lazyPointer(cell) };
    FTLLowerDFGToB3_setJSValue(l, endBirth(l, &b, FTLLowerDFGToB3_lazyCall(l, operationWithInvalidatedWatchpoint, 3, args)));
}
#define NEW_FUNCTION(structure, name) newFunction(l, node, structure, operationID##name, operationID##name##WithInvalidatedReallocationWatchpoint)
FTL_NODE(NewFunction)
{
    JSCell *cell = cellOperandOf(node);
    Structure *structure = JSFunction_selectStructureForNewFuncExp(FTLLowerDFGToB3_globalObject(l), cell);
    const UnlinkedFunctionExecutable *text = ((const FunctionExecutable *)(const void *)cell)->unlinkedExecutable;
    if (text->isBuiltinFunction)
        NEW_FUNCTION(structure, NewFunction);
    else if (text->parseMode == SourceParseMode_ArrowFunctionMode || text->parseMode == SourceParseMode_AsyncArrowFunctionMode || text->parseMode == SourceParseMode_AsyncArrowFunctionBodyMode)
        NEW_FUNCTION(structure, NewArrowFunction);
    else if (text->isStrict)
        NEW_FUNCTION(structure, NewStrictFunction);
    else
        NEW_FUNCTION(structure, NewSloppyFunction);
}
FTL_NODE(NewGeneratorFunction) { NEW_FUNCTION(JSGlobalObject_generatorFunctionStructure(FTLLowerDFGToB3_globalObject(l)), NewGeneratorFunction); }
FTL_NODE(NewAsyncFunction) { NEW_FUNCTION(JSGlobalObject_asyncFunctionStructure(FTLLowerDFGToB3_globalObject(l)), NewAsyncFunction); }
FTL_NODE(NewAsyncGeneratorFunction) { NEW_FUNCTION(JSGlobalObject_asyncGeneratorFunctionStructure(FTLLowerDFGToB3_globalObject(l)), NewAsyncGeneratorFunction); }

/// An activation without its variables, inline; the slow way fills them with `initial`.
static LValue allocateActivation(L *l, Birth *b, Structure *structure, SymbolTable *table, LValue scope)
{
    FTLOutput *o = &l->out;
    LValue fast = FTLLowerDFGToB3_allocateObjectOfSize(l, sizeof(JSLexicalEnvironment) + (table->maxScopeOffset + 1) * sizeof(JSValue), FTLLowerDFGToB3_weakStructure(l, structure), o->intPtrZero, b->slowPath);
    FTLOutput_storePtrAt(o, scope, fast, HEAP(JSScope_next));
    FTLOutput_storePtrAt(o, pointerTo(l, &table->cell), fast, HEAP(JSSymbolTableObject_symbolTable));
    return fast;
}
static LValue slowActivation(L *l, Structure *structure, SymbolTable *table, LValue scope, JSValue initial)
{
    return FTL_LAZY_CALL(l, CreateActivationDirect, FTL_lazyValue(l->vmValue), FTL_lazyPointer(structure), FTL_lazyValue(scope), FTL_lazyPointer(table), FTL_lazyImmediate((int64_t)initial));
}
FTL_NODE(CreateActivation)
{
    FTLOutput *o = &l->out;
    LValue scope = FTLLowerDFGToB3_lowCell(l, FTL_CHILD1);
    SymbolTable *table = (SymbolTable *)(void *)cellOperandOf(node);
    Structure *structure = DFGGraph_registerStructure(l->graph, JSGlobalObject_activationStructure(FTLLowerDFGToB3_globalObject(l)));
    const JSValue initial = ((const DFGFrozenValue *)(uintptr_t)node->opInfo2)->value;
    FTL_ASSERT(initial == ValueUndefined || initial == ValueEmpty);
    LValue initialValue = FTLOutput_constInt64(o, (int64_t)initial);
    if (InferredValue_isStillValid(&table->singleton)) {
        FTLLowerDFGToB3_setJSValue(l, FTL_VM_CALL(l, B3_Int64, CreateActivationDirect, l->vmValue, FTLLowerDFGToB3_weakStructure(l, structure), scope, pointerTo(l, &table->cell), initialValue));
        return;
    }
    Birth b = beginBirth(l);
    LValue fast = allocateActivation(l, &b, structure, table, scope);
    for (uint32_t i = 0; i < table->maxScopeOffset + 1; i++)
        FTLOutput_store64At(o, initialValue, fast, B3IndexedAbstractHeap_at(HEAP(JSLexicalEnvironment_variables), i));
    FTLLowerDFGToB3_mutatorFence(l);
    beginSlowBirth(l, &b, fast);
    FTLLowerDFGToB3_setJSValue(l, endBirth(l, &b, slowActivation(l, structure, table, scope, initial)));
}
FTL_NODE(MaterializeCreateActivation)
{
    FTLOutput *o = &l->out;
    const DFGObjectMaterializationData *data = DFGNode_objectMaterializationData(node);
    const uint32_t count = data->properties.size;
    LValue *values = Arena_allocate(ARENA, (count + 1) * sizeof *values);
    for (uint32_t i = 0; i < count; i++)
        values[i] = FTLLowerDFGToB3_lowJSValue(l, *DFGGraph_varArgChild(l->graph, node, 2 + i));
    LValue scope = FTLLowerDFGToB3_lowCell(l, *DFGGraph_varArgChild(l->graph, node, 1));
    SymbolTable *table = (SymbolTable *)(void *)cellOperandOf(node);
    Structure *structure = DFGGraph_registerStructure(l->graph, JSGlobalObject_activationStructure(FTLLowerDFGToB3_globalObject(l)));
    Birth b = beginBirth(l);
    beginSlowBirth(l, &b, allocateActivation(l, &b, structure, table, scope));
    LValue activation = endBirth(l, &b, slowActivation(l, structure, table, scope, ValueUndefined));
    FTL_ASSERT(count == table->maxScopeOffset + 1);
    for (uint32_t i = 0; i < count; i++) {
        const DFGPromotedLocationDescriptor at = data->properties.data[i];
        FTL_ASSERT(at.kind == ClosureVarPLoc && at.info < count);
        for (uint32_t k = 0; k < i; k++)
            FTL_ASSERT(data->properties.data[k].info != at.info);
        FTLOutput_store64At(o, values[i], activation, B3IndexedAbstractHeap_at(HEAP(JSLexicalEnvironment_variables), at.info));
    }
    FTLLowerDFGToB3_mutatorFence(l);
    FTLLowerDFGToB3_setJSValue(l, activation);
}

/// Objects with internal fields: the first values of each class (initialValues()), and for the three kinds of generators their slots behind them.
enum { maxInternalFields = JSAsyncGenerator_numberOfInternalFields };
typedef struct FieldsBirth { JITOperationID operation; uint32_t count; bool hasFrameSlots; JSValue values[maxInternalFields]; } FieldsBirth;
/// No fields: a class that has none.
static FieldsBirth fieldsBirthOf(JSType type)
{
    const JSValue zero = JSValue_fromInt32(0), start = JSValue_fromInt32(JSGenerator_Init), u = ValueUndefined, null = ValueNull;
#define BIRTH(name, type, slots, ...) case type##Type: return (FieldsBirth){ operationIDNew##name, type##_numberOfInternalFields, slots, { __VA_ARGS__ } };
    switch ((int)type) {
    BIRTH(ArrayIterator, JSArrayIterator, false, zero, null, zero)
    BIRTH(MapIterator, JSMapIterator, false, zero, null, ValueEmpty, zero)
    BIRTH(SetIterator, JSSetIterator, false, zero, null, ValueEmpty, zero)
    BIRTH(StringIterator, JSStringIterator, false, zero, null)
    BIRTH(IteratorHelper, JSIteratorHelper, false, null, null)
    BIRTH(WrapForValidIterator, JSWrapForValidIterator, false, null, null)
    BIRTH(RegExpStringIterator, JSRegExpStringIterator, false, null, null, zero)
    BIRTH(Generator, JSGenerator, true, start, u, u)
    BIRTH(AsyncFunctionGenerator, JSAsyncFunctionGenerator, true, start, u, u, u)
    BIRTH(AsyncGenerator, JSAsyncGenerator, true, start, u, u, null, u, JSValue_fromInt32(JSAsyncGenerator_EmptyMode), u, u, u)
    }
#undef BIRTH
    return (FieldsBirth){ .count = 0 };
}
static LValue allocateWithFields(L *l, const FieldsBirth *f, Structure *structure, uint32_t slots, LBasicBlock slowPath)
{
    const size_t size = sizeof(JSInternalFieldObject) + (f->count + (f->hasFrameSlots ? 1 + slots : 0)) * sizeof(JSValue);
    LValue object = FTLLowerDFGToB3_allocateObjectOfSize(l, size, FTLLowerDFGToB3_weakStructure(l, structure), l->out.intPtrZero, slowPath);
    if (f->hasFrameSlots)
        FTLOutput_store64At(&l->out, FTLOutput_constInt64(&l->out, slots), object, internalField(l, f->count));
    return object;
}
FTL_NODE(NewInternalFieldObject)
{
    FTLOutput *o = &l->out;
    Structure *structure = DFGNode_structure(node);
    const FieldsBirth f = fieldsBirthOf(Structure_type(structure));
    FTL_ASSERT(f.count);
    const uint32_t slots = f.hasFrameSlots ? (uint32_t)node->opInfo2 : 0;
    Birth b = beginBirth(l);
    LValue fast = allocateWithFields(l, &f, structure, slots, b.slowPath);
    for (uint32_t i = 0; i < f.count; i++)
        FTLOutput_store64At(o, FTLOutput_constInt64(o, (int64_t)f.values[i]), fast, internalField(l, i));
    if (f.hasFrameSlots) {
        LValue firstSlot = FTLOutput_add(o, fast, POINTER(offsetof(JSInternalFieldObject, internalFields) + (f.count + 1) * sizeof(JSValue)));
        FTLLowerDFGToB3_splatWords(l, firstSlot, o->int32Zero, FTLOutput_constInt32(o, (int32_t)slots), FTLOutput_constInt64(o, ValueUndefined), &HEAP(JSInternalFieldObjectImpl_internalFields)->atAnyIndex);
    }
    FTLLowerDFGToB3_mutatorFence(l);
    beginSlowBirth(l, &b, fast);
    const LValue args[] = { l->vmValue, frozenStructure(l, structure), FTLOutput_constInt32(o, (int32_t)slots) };
    FTLLowerDFGToB3_setJSValue(l, endBirth(l, &b, FTLLowerDFGToB3_vmCall(l, B3_Int64, f.operation, f.hasFrameSlots ? 3 : 2, args)));
}
FTL_NODE(MaterializeNewInternalFieldObject)
{
    FTLOutput *o = &l->out;
    const DFGObjectMaterializationData *data = DFGNode_objectMaterializationData(node);
    const uint32_t count = data->properties.size;
    Structure *structure = DFGNode_structure(node);
    const FieldsBirth f = fieldsBirthOf(Structure_type(structure));
    FTL_ASSERT(f.count);
    FTL_ASSERT(f.hasFrameSlots ? count >= f.count : count == f.count);
    const uint32_t slots = count - f.count;
    LValue *values = Arena_allocate(ARENA, (count + 1) * sizeof *values);
    for (uint32_t i = 0; i < count; i++)
        values[i] = FTLLowerDFGToB3_lowJSValue(l, *DFGGraph_varArgChild(l->graph, node, 1 + i));
    Birth b = beginBirth(l);
    beginSlowBirth(l, &b, allocateWithFields(l, &f, structure, slots, b.slowPath));
    const FTLLazyArgument args[] = { FTL_lazyValue(l->vmValue), FTL_lazyPointer(structure), FTL_lazyImmediate(slots) };
    LValue object = endBirth(l, &b, FTLLowerDFGToB3_lazyCall(l, f.operation, f.hasFrameSlots ? 3 : 2, args));
    for (uint32_t i = 0; i < count; i++) {
        const DFGPromotedLocationDescriptor at = data->properties.data[i];
        FTL_ASSERT(at.kind == InternalFieldObjectPLoc && (at.info < f.count || (f.hasFrameSlots && at.info > f.count && at.info <= f.count + slots)));
        FTLOutput_store64At(o, values[i], object, internalField(l, at.info));
    }
    FTLLowerDFGToB3_mutatorFence(l);
    FTLLowerDFGToB3_setJSValue(l, object);
}

FTL_NODE(NewSymbol)
{
    LValue symbol;
    if (!DFGEdge_node(FTL_CHILD1))
        symbol = FTL_VM_CALL(l, B3_Int64, NewSymbol, l->vmValue);
    else if (DFGEdge_useKind(FTL_CHILD1) == StringUse)
        symbol = FTL_VM_CALL(l, B3_Int64, NewSymbolWithStringDescription, realmPointer(l), FTLLowerDFGToB3_lowString(l, FTL_CHILD1));
    else
        symbol = FTL_VM_CALL(l, B3_Int64, NewSymbolWithDescription, realmPointer(l), FTLLowerDFGToB3_lowJSValue(l, FTL_CHILD1));
    FTLLowerDFGToB3_setJSValue(l, symbol);
}

FTL_NODE(NewStringObject)
{
    Structure *structure = DFGNode_structure(node);
    LValue string = FTLLowerDFGToB3_lowString(l, FTL_CHILD1);
    Birth b = beginBirth(l);
    LValue fast = FTLLowerDFGToB3_allocateObjectOfSize(l, sizeof(JSInternalFieldObject) + JSWrapperObject_numberOfInternalFields * sizeof(JSValue), FTLLowerDFGToB3_weakStructure(l, structure), l->out.intPtrZero, b.slowPath);
    FTLOutput_store64At(&l->out, string, fast, internalField(l, JSWrapperObject_WrappedValue));
    FTLLowerDFGToB3_mutatorFence(l);
    beginSlowBirth(l, &b, fast);
    FTLLowerDFGToB3_setJSValue(l, endBirth(l, &b, FTL_LAZY_CALL(l, NewStringObject, FTL_lazyValue(l->vmValue), FTL_lazyValue(string), FTL_lazyPointer(structure))));
}

/// The fields that one structure of a MaterializeNewObject asks for, by index: a store may only happen below the length that the object really has.
typedef struct IndexedValue { int32_t index; LValue value; } IndexedValue;
static void storeIndexedValues(L *l, Structure *structure, const DFGObjectMaterializationData *data, const LValue *values, LValue butterfly, LValue publicLength)
{
    FTLOutput *o = &l->out;
    IndexedValue *all = Arena_allocate(ARENA, (data->properties.size + 1) * sizeof *all);
    uint32_t count = 0;
    for (uint32_t i = data->properties.size; i--;) {
        if (data->properties.data[i].kind != IndexedPropertyPLoc)
            continue;
        const IndexedValue one = { (int32_t)data->properties.data[i].info, values[i] };
        uint32_t k = count++;
        for (; k && all[k - 1].index >= one.index; k--) {
            FTL_ASSERT(all[k - 1].index != one.index);
            all[k] = all[k - 1];
        }
        all[k] = one;
    }
    if (!count)
        return;
    LBasicBlock *stores = newBlocks(l, count), *checks = newBlocks(l, count), indexLastNext = o->nextBlock;
    for (uint32_t i = count; i--;) {
        const int32_t index = all[i].index;
        LValue value = all[i].value;
        FTLOutput_branch(o, FTLOutput_below(o, FTLOutput_constInt32(o, index), publicLength), UNSURE(stores[i]), UNSURE(checks[i]));
        FTLOutput_appendTo(o, stores[i], checks[i]);
        const uint8_t shape = Structure_indexingType(structure) & IndexingShapeMask;
        if (shape == Int32Shape) {
            FTLLowerDFGToB3_speculate(l, ExitKind_BadType, FTL_NO_VALUE, NULL, FTLLowerDFGToB3_isNotInt32(l, value, SpecFullTop));
            FTLOutput_store64At(o, value, butterfly, B3IndexedAbstractHeap_at(HEAP(indexedInt32Properties), index));
        } else if (shape == DoubleShape) {
            LBasicBlock intCase = FTLOutput_newBlock(o), doubleCase = FTLOutput_newBlock(o), continuation = FTLOutput_newBlock(o);
            FTLOutput_branch(o, FTLLowerDFGToB3_isInt32(l, value, SpecFullTop), UNSURE(intCase), UNSURE(doubleCase));
            LBasicBlock lastNext = FTLOutput_appendTo(o, intCase, doubleCase);
            FTLValueFromBlock results[2] = { FTLOutput_anchor(o, FTLOutput_intToDouble(o, FTLLowerDFGToB3_unboxInt32(l, value))) };
            FTLOutput_jump(o, continuation);
            FTLOutput_appendTo(o, doubleCase, continuation);
            FTLLowerDFGToB3_speculate(l, ExitKind_BadType, FTL_NO_VALUE, NULL, FTLLowerDFGToB3_isNotNumber(l, value, SpecFullTop));
            results[1] = FTLOutput_anchor(o, FTLLowerDFGToB3_unboxDouble(l, value, NULL));
            FTLOutput_jump(o, continuation);
            FTLOutput_appendTo(o, continuation, lastNext);
            FTLOutput_storeDoubleAt(o, FTLOutput_phi(o, B3_Double, 2, results), butterfly, B3IndexedAbstractHeap_at(HEAP(indexedDoubleProperties), index));
        } else {
            FTL_ASSERT(shape == ContiguousShape);
            FTLOutput_store64At(o, value, butterfly, B3IndexedAbstractHeap_at(HEAP(indexedContiguousProperties), index));
        }
        FTLOutput_jump(o, checks[i]);
        FTLOutput_appendTo(o, checks[i], i ? stores[i - 1] : indexLastNext);
    }
}

/// An object with a butterfly for one structure. `butterfly` comes back with room for its properties, which are cleared, and with the holes of its elements.
static LValue materializeWithButterfly(L *l, Structure *structure, const DFGObjectMaterializationData *data, const LValue *values, LValue *butterfly)
{
    FTLOutput *o = &l->out;
    const uint32_t capacity = Structure_outOfLineCapacity(Structure_maxOffset(structure));
    const bool hasIndexingHeader = Structure_indexingType(structure) & IndexingShapeMask;
    LValue payload = o->intPtrZero, vectorLength = o->int32Zero, publicLength = o->int32Zero;
    if (hasIndexingHeader) {
        for (uint32_t i = data->properties.size; i--;) {
            if (data->properties.data[i].kind == PublicLengthPLoc)
                publicLength = values[i];
            else if (data->properties.data[i].kind == VectorLengthPLoc)
                vectorLength = values[i];
        }
        payload = FTLOutput_mul(o, FTLOutput_zeroExtPtr(o, vectorLength), o->intPtrEight);
    }
    LValue size = FTLOutput_add(o, POINTER(capacity * sizeof(JSValue) + (hasIndexingHeader ? sizeof(IndexingHeader) : 0)), payload);
    LBasicBlock slowPath = FTLOutput_newBlock(o), continuation = FTLOutput_newBlock(o), lastNext = FTLOutput_insertNewBlocksBefore(o, slowPath);
    const FTLValueFromBlock noButterfly = FTLOutput_anchor(o, o->intPtrZero);
    static const CellAttributes auxiliary = { DoesNotNeedDestruction, HeapCell_Auxiliary };
    LValue start = FTLLowerDFGToB3_allocateHeapCell(l, FTLLowerDFGToB3_allocatorForSize(l, auxiliary, size, slowPath), slowPath);
    LValue fastButterfly = FTLOutput_add(o, start, POINTER(capacity * sizeof(JSValue) + sizeof(IndexingHeader)));
    const FTLValueFromBlock haveButterfly = FTLOutput_anchor(o, fastButterfly);
    FTLLowerDFGToB3_splatWords(l, fastButterfly, FTLOutput_constInt32(o, -(int32_t)capacity - 1), FTLOutput_constInt32(o, -1), o->int64Zero, &HEAP(properties)->atAnyIndex);
    if (hasIndexingHeader)
        FTLOutput_store32At(o, vectorLength, fastButterfly, HEAP(Butterfly_vectorLength));
    LValue fast = FTLLowerDFGToB3_allocateObjectOfSize(l, sizeof(JSObject) + structure->inlineCapacity * sizeof(JSValue), FTLLowerDFGToB3_weakStructure(l, structure), fastButterfly, slowPath);
    FTLValueFromBlock objects[2] = { FTLOutput_anchor(o, fast) }, butterflies[2] = { FTLOutput_anchor(o, fastButterfly) };
    FTLOutput_jump(o, continuation);

    FTLOutput_appendTo(o, slowPath, continuation);
    LValue found = FTLOutput_phi(o, B3_Int64, 2, (FTLValueFromBlock[]){ noButterfly, haveButterfly });
    LValue slow = hasIndexingHeader
        ? FTL_LAZY_CALL(l, NewObjectWithButterflyWithIndexingHeaderAndVectorLength, FTL_lazyValue(l->vmValue), FTL_lazyPointer(structure), FTL_lazyValue(vectorLength), FTL_lazyValue(found))
        : FTL_LAZY_CALL(l, NewObjectWithButterfly, FTL_lazyValue(l->vmValue), FTL_lazyPointer(structure), FTL_lazyValue(found));
    objects[1] = FTLOutput_anchor(o, slow), butterflies[1] = FTLOutput_anchor(o, butterflyOf(l, slow));
    FTLOutput_jump(o, continuation);

    FTLOutput_appendTo(o, continuation, lastNext);
    LValue object = FTLOutput_phi(o, B3_Int64, 2, objects);
    *butterfly = FTLOutput_phi(o, B3_Int64, 2, butterflies);
    if (hasIndexingHeader) {
        FTLOutput_store32At(o, publicLength, *butterfly, HEAP(Butterfly_publicLength));
        FTLLowerDFGToB3_initializeArrayElements(l, FTLOutput_constInt32(o, Structure_indexingType(structure)), o->int32Zero, vectorLength, *butterfly);
        storeIndexedValues(l, structure, data, values, *butterfly, publicLength);
    }
    return object;
}

FTL_NODE(MaterializeNewObject)
{
    FTLOutput *o = &l->out;
    const DFGObjectMaterializationData *data = DFGNode_objectMaterializationData(node);
    const uint32_t propertyCount = data->properties.size;
    LValue *values = Arena_allocate(ARENA, (propertyCount + 1) * sizeof *values);
    for (uint32_t i = 0; i < propertyCount; i++) {
        const uint8_t kind = data->properties.data[i].kind;
        const DFGEdge e = *DFGGraph_varArgChild(l->graph, node, 1 + i);
        values[i] = kind == PublicLengthPLoc || kind == VectorLengthPLoc ? FTLLowerDFGToB3_lowInt32(l, e) : FTLLowerDFGToB3_lowJSValue(l, e);
    }
    const StructureSet *set = DFGNode_structureSet(node);
    LBasicBlock *blocks = newBlocks(l, set->size), dummyDefault = FTLOutput_newBlock(o), outerContinuation = FTLOutput_newBlock(o);
    SwitchCases cases = { 0 };
    for (uint32_t i = 0; i < set->size; i++)
        Vector_append(ARENA, &cases, ((FTLSwitchCase){ FTLLowerDFGToB3_weakStructure(l, set->list[i]), blocks[i], { 1 } }));
    FTLOutput_switchInstruction(o, FTLLowerDFGToB3_lowCell(l, *DFGGraph_varArgChild(l->graph, node, 0)), cases.data, cases.size, dummyDefault, (FTLWeight){ 0 });
    LBasicBlock outerLastNext = o->nextBlock;
    Anchors results = { 0 };
    for (uint32_t i = set->size; i--;) {
        FTLOutput_appendTo(o, blocks[i], i + 1 < set->size ? blocks[i + 1] : dummyDefault);
        Structure *structure = set->list[i];
        LValue object, butterfly = NULL;
        if (Structure_outOfLineCapacity(Structure_maxOffset(structure)) || Structure_indexingType(structure) & IndexingShapeMask)
            object = materializeWithButterfly(l, structure, data, values, &butterfly);
        else
            object = FTLLowerDFGToB3_allocateObjectOf(l, structure);
        uint64_t setInlineOffsets = 0;
        for (uint32_t k = 0; k < propertyCount; k++) {
            const DFGPromotedLocationDescriptor at = data->properties.data[k];
            if (at.kind != NamedPropertyPLoc)
                continue;
            const PropertyOffset offset = Structure_getConcurrently(structure, l->graph->identifiers.data[at.info], NULL);
            if (offset == invalidOffset)
                continue;
            if (isInline(offset))
                setInlineOffsets |= UINT64_C(1) << offset;
            FTLLowerDFGToB3_storeProperty(l, values[k], isInline(offset) ? object : butterfly, at.info, offset);
        }
        for (uint32_t k = structure->inlineCapacity; k--;) {
            if (!(setInlineOffsets >> k & 1))
                FTLOutput_store64(o, o->int64Zero, FTLOutput_addressIn(o, &HEAP(properties)->atAnyIndex, object, (intptr_t)(sizeof(JSObject) + k * sizeof(JSValue))));
        }
        Vector_append(ARENA, &results, FTLOutput_anchor(o, object));
        FTLOutput_jump(o, outerContinuation);
    }
    FTLOutput_appendTo(o, dummyDefault, outerContinuation);
    FTLOutput_unreachable(o);
    FTLOutput_appendTo(o, outerContinuation, outerLastNext);
    FTLLowerDFGToB3_setJSValue(l, FTLOutput_phi(o, B3_Int64, results.size, results.data));
    FTLLowerDFGToB3_mutatorFence(l);
}
