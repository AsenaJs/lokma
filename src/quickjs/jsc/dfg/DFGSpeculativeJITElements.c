/// Machine code for elements of lists, texts, `arguments` and typed arrays. Follows dfg/DFGSpeculativeJIT.cpp, DFGSpeculativeJIT64.cpp, DFGArrayifySlowPathGenerator.h, DFGSaneStringGetByValSlowPathGenerator.h and
/// jit/AssemblyHelpers.cpp (two-clause BSD). Written: checks of lists, Arrayify, storage, lengths, GetByVal and PutByVal for every mode, enumerators, ArrayShift, DataView, Atomics, TypedArraySet.
#include "dfg_codegen.h"
#include "AssemblyHelpers.h"
#include "DFGSpeculativeJITCache.h"
#include "DFGSpeculativeJITTuple.h"
#include "layout.h"
#include "operations.h"
#include "watch.h"

typedef DFGSpeculativeJIT J;
#define SELF(name) DFGSpeculativeJIT_##name
#define NODE(name) void DFGSpeculativeJIT_compile##name(J *j, DFGNode *node)
#define M (j->masm)
#define ARG_REG(r) ((EmitArg){ .kind = Arg_Reg, .reg = r })
#define ARG_PTR(p) ((EmitArg){ .kind = Arg_BigImm, .value = (int64_t)(uintptr_t)(p) })
#define FIELD(base, type, field) ((Address){ base, offsetof(type, field) })
#define DFG_MAYBE(name) DFG_SCOPED name = { .jit = j, .reg = InvalidReg }

enum { MIN_SPARSE_ARRAY_INDEX = 100000, publicLengthOffset = -8, vectorLengthOffset = -4, maxSingleCharacterString = 0xff, invalidScopeOffset = -1 };
_Static_assert(offsetof(IndexingHeader, publicLength) == sizeof(IndexingHeader) + publicLengthOffset && offsetof(IndexingHeader, vectorLength) == sizeof(IndexingHeader) + vectorLengthOffset, "in front of the elements");

static Address publicLength(Reg storage) { return (Address){ storage, publicLengthOffset }; }
static Address vectorLength(Reg storage) { return (Address){ storage, vectorLengthOffset }; }
static BaseIndex element(Reg storage, Reg index) { return (BaseIndex){ storage, index, TimesEight, 0, 0 }; }
static BaseIndex storageElement(Reg storage, Reg index) { return (BaseIndex){ storage, index, TimesEight, offsetof(ArrayStorage, vector), 0 }; }
static DFGEdge childOf(J *j, DFGNode *node, uint32_t i) { return *DFGGraph_varArgChild(j->graph, node, i); }
static JSGlobalObject *realmOf(J *j, const DFGNode *node) { return DFGGraph_baselineCodeBlockFor(j->graph, node->origin.semantic.inlineCallFrame)->globalObject; }
static DFGAbstractValue *valueOf(J *j, DFGEdge e) { return DFGInPlaceAbstractState_forNode(j->state, (DFGNodeFlowProjection){ (uintptr_t)DFGEdge_node(e) }); }
/// ECMAMode: 0 is strict, 1 is sloppy.
static bool isStrict(const DFGNode *node) { return !DFGNode_ecmaMode(node); }
static bool hasDoubleResult(const DFGNode *node) { return (node->flags & NodeResultMask) == NodeResultDouble; }
static void exitIf(J *j, ExitKind kind, Jump jump) { SELF(speculationCheckJump)(j, kind, InvalidReg, NULL, jump); }
static void moveConstant(J *j, JSValue v, Reg to) { move_ir(M, TrustedImm((int64_t)v), to); }

typedef enum ElementKind { Element_Int, Element_Float, Element_BigInt } ElementKind;
typedef struct ElementType { uint8_t log, kind; bool isSigned, isClamped; } ElementType;
static ElementType elementTypeOf(J *j, DFGArrayType type)
{
    switch (type) {
    case Array_Int8Array: return (ElementType){ 0, Element_Int, true, false };
    case Array_Uint8Array: return (ElementType){ 0, Element_Int, false, false };
    case Array_Uint8ClampedArray: return (ElementType){ 0, Element_Int, false, true };
    case Array_Int16Array: return (ElementType){ 1, Element_Int, true, false };
    case Array_Uint16Array: return (ElementType){ 1, Element_Int, false, false };
    case Array_Int32Array: return (ElementType){ 2, Element_Int, true, false };
    case Array_Uint32Array: return (ElementType){ 2, Element_Int, false, false };
    case Array_Float16Array: return (ElementType){ 1, Element_Float, true, false };
    case Array_Float32Array: return (ElementType){ 2, Element_Float, true, false };
    case Array_Float64Array: return (ElementType){ 3, Element_Float, true, false };
    case Array_BigInt64Array: return (ElementType){ 3, Element_BigInt, true, false };
    case Array_BigUint64Array: return (ElementType){ 3, Element_BigInt, false, false };
    case Array_SelectUsingPredictions: case Array_SelectUsingArguments: case Array_Unprofiled: case Array_ForceExit: case Array_Generic: case Array_String: case Array_Undecided: case Array_Int32:
    case Array_Double: case Array_Contiguous: case Array_ArrayStorage: case Array_SlowPutArrayStorage: case Array_DirectArguments: case Array_ScopedArguments: case Array_AnyTypedArray:
        break;
    }
    DFG_CRASH("no typed array with one kind of element");
}

/// Graph::isNeverResizableOrGrowableSharedTypedArrayIncludingDataView.
static bool isNeverResizable(const DFGAbstractValue *v)
{
    if (!DFGStructureAbstractValue_isFinite(&v->structure) || DFGStructureAbstractValue_isClear(&v->structure))
        return false;
    for (uint32_t i = 0; i < DFGStructureAbstractValue_size(&v->structure); i++) {
        if (isResizableOrGrowableSharedTypedArrayIncludingDataView(DFGStructureAbstractValue_at(&v->structure, i)->classInfo))
            return false;
    }
    return true;
}
static Jump branchIfResizable(J *j, Reg view) { return branchTest8_cmi(M, NonZero, FIELD(view, JSArrayBufferView, mode), TrustedImm(isResizableOrGrowableSharedMode)); }

static JumpList jumpSlowForUnwantedArrayMode(J *j, Reg temp, DFGArrayMode mode)
{
    JumpList result = { 0 };
    uint32_t mask = IsArray | IndexingShapeMask;
    if (mode.action == Array_Write)
        mask |= CopyOnWrite;
    switch ((DFGArrayType)mode.type) {
    case Array_Int32: case Array_Double: case Array_Contiguous: case Array_Undecided: case Array_ArrayStorage: {
        const uint32_t shape = DFG_toIndexingShape(mode.type);
        switch ((DFGArrayClass)mode.arrayClass) {
        case Array_OriginalArray: case Array_OriginalNonCopyOnWriteArray: case Array_OriginalCopyOnWriteArray:
            break;
        case Array_IsArray:
            and32_ir(M, TrustedImm(mask), temp);
            JumpList_append(M, &result, branch32_cri(M, NotEqual, temp, TrustedImm(IsArray | shape)));
            return result;
        case Array_NonArray: case Array_OriginalNonArray:
            and32_ir(M, TrustedImm(mask), temp);
            JumpList_append(M, &result, branch32_cri(M, NotEqual, temp, TrustedImm(shape)));
            return result;
        case Array_PossiblyArray:
            and32_ir(M, TrustedImm(mask & ~(uint32_t)IsArray), temp);
            JumpList_append(M, &result, branch32_cri(M, NotEqual, temp, TrustedImm(shape)));
            return result;
        }
        break;
    }
    case Array_SlowPutArrayStorage:
        switch ((DFGArrayClass)mode.arrayClass) {
        case Array_OriginalArray: case Array_OriginalNonCopyOnWriteArray: case Array_OriginalCopyOnWriteArray:
            DFG_CRASH("a class with an original structure");
        case Array_IsArray:
            JumpList_append(M, &result, branchTest32_cri(M, Zero, temp, TrustedImm(IsArray)));
            break;
        case Array_NonArray: case Array_OriginalNonArray:
            JumpList_append(M, &result, branchTest32_cri(M, NonZero, temp, TrustedImm(IsArray)));
            break;
        case Array_PossiblyArray:
            break;
        }
        and32_ir(M, TrustedImm(IndexingShapeMask), temp);
        sub32_ir(M, TrustedImm(ArrayStorageShape), temp);
        JumpList_append(M, &result, branch32_cri(M, Above, temp, TrustedImm(SlowPutArrayStorageShape - ArrayStorageShape)));
        return result;
    case Array_SelectUsingPredictions: case Array_SelectUsingArguments: case Array_Unprofiled: case Array_ForceExit: case Array_Generic: case Array_String: case Array_DirectArguments: case Array_ScopedArguments:
    case Array_Int8Array: case Array_Int16Array: case Array_Int32Array: case Array_Uint8Array: case Array_Uint8ClampedArray: case Array_Uint16Array: case Array_Uint32Array: case Array_Float16Array:
    case Array_Float32Array: case Array_Float64Array: case Array_BigInt64Array: case Array_BigUint64Array: case Array_AnyTypedArray:
        break;
    }
    DFG_CRASH("no mode with a kind of list");
}

static void checkArray(J *j, DFGNode *node)
{
    const DFGArrayMode mode = DFGNode_arrayMode(node);
    const DFGEdge edge = node->children.child[0];
    DFG_ASSERT(DFGArrayMode_isSpecific(mode) && !DFGArrayMode_doesConversion(mode));
    const bool usesTemp = mode.type >= Array_Undecided && mode.type <= Array_SlowPutArrayStorage;
    DFG_OPERAND(base, SpeculateCell, edge);
    const Reg r = DFG_reg(base);
    Jump isEmpty = { 0 };
    if (!DFGArrayMode_alreadyChecked(mode, j->graph, node, valueOf(j, edge))) {
        DFG_MAYBE(temp);
        if (usesTemp)
            temp = DFGRegisterOperand_temporary(j);
        if (node->op == DFG_CheckArrayOrEmpty && (valueOf(j, edge)->type & SpecEmpty))
            isEmpty = branchIfEmpty(M, r);
        if (usesTemp) {
            load8_mr(M, (Address){ r, offsetof(JSCell, indexingTypeAndMisc) }, temp.reg);
            const JumpList jumps = jumpSlowForUnwantedArrayMode(j, temp.reg, mode);
            SELF(speculationCheck)(j, ExitKind_BadIndexingType, r, NULL, &jumps, NULL);
        } else {
            DFG_ASSERT(mode.type != Array_String);
            const uint8_t first = mode.type == Array_DirectArguments ? DirectArgumentsType : mode.type == Array_ScopedArguments ? ScopedArgumentsType : mode.type == Array_AnyTypedArray ? FirstTypedArrayType : DFG_toTypedArrayType(mode.type);
            SELF(speculationCheckJump)(j, ExitKind_BadType, r, NULL, branchIfNotType(M, r, first, mode.type == Array_AnyTypedArray ? LastTypedArrayTypeExcludingDataView : first));
        }
    }
    if (DFGArrayMode_isSomeTypedArrayView(mode) && !mode.mayBeResizable && !isNeverResizable(valueOf(j, edge)))
        SELF(speculationCheckJump)(j, ExitKind_UnexpectedResizableArrayBufferView, r, DFGEdge_node(edge), branchIfResizable(j, r));
    if (Jump_isSet(isEmpty))
        Jump_link(M, isEmpty);
    SELF(noResult)(j, node);
}
NODE(CheckArray) { checkArray(j, node); }
NODE(CheckArrayOrEmpty) { checkArray(j, node); }

typedef struct ArrayifyData { DFGNode *node; Reg base, property, temp, structure; DFGSilentRegisterSavePlans plans; } ArrayifyData;
/// Bun's fork: an index inside of the vector is not sparse, however large it is.
static void generateArrayify(J *j, DFGSlowPathGenerator *self)
{
    ArrayifyData *d = self->data;
    const DFGArrayMode mode = DFGNode_arrayMode(d->node);
    JumpList_link(M, &self->from);
    const void *operation = NULL;
    switch ((DFGArrayType)mode.type) {
    case Array_Int32: operation = (const void *)operationEnsureInt32; break;
    case Array_Double: operation = (const void *)operationEnsureDouble; break;
    case Array_Contiguous: operation = (const void *)operationEnsureContiguous; break;
    case Array_ArrayStorage: case Array_SlowPutArrayStorage: operation = (const void *)operationEnsureArrayStorage; break;
    case Array_SelectUsingPredictions: case Array_SelectUsingArguments: case Array_Unprofiled: case Array_ForceExit: case Array_Generic: case Array_String: case Array_Undecided: case Array_DirectArguments:
    case Array_ScopedArguments: case Array_Int8Array: case Array_Int16Array: case Array_Int32Array: case Array_Uint8Array: case Array_Uint8ClampedArray: case Array_Uint16Array: case Array_Uint32Array:
    case Array_Float16Array: case Array_Float32Array: case Array_Float64Array: case Array_BigInt64Array: case Array_BigUint64Array: case Array_AnyTypedArray:
        DFG_CRASH("nothing turns a list into this mode");
    }
    if (d->property != InvalidReg && (mode.type == Array_Int32 || mode.type == Array_Double || mode.type == Array_Contiguous)) {
        const Jump isSmall = branch32_cri(M, Below, d->property, TrustedImm(MIN_SPARSE_ARRAY_INDEX));
        JumpList sparse = { 0 };
        load8_mr(M, FIELD(d->base, JSCell, indexingTypeAndMisc), d->temp);
        JumpList_append(M, &sparse, branchTest32_cri(M, Zero, d->temp, TrustedImm(IndexingShapeMask)));
        load64_mr(M, FIELD(d->base, JSObject, butterfly), d->temp);
        JumpList_append(M, &sparse, branch32_crm(M, AboveOrEqual, d->property, vectorLength(d->temp)));
        SELF(speculationCheck)(j, ExitKind_SparseIndex, InvalidReg, NULL, &sparse, NULL);
        Jump_link(M, isSmall);
    }
    SELF(callOperationWithSilentSpill)(j, &d->plans, operation, d->temp, 2, (EmitArg[]){ ARG_PTR(j->vm), ARG_REG(d->base) });
    JumpList bad = { 0 };
    if (d->node->op == DFG_ArrayifyToStructure)
        JumpList_append(M, &bad, branchStructure(M, NotEqual, (Address){ d->base, offsetof(JSCell, structureID) }, DFGNode_structure(d->node)));
    else {
        load8_mr(M, (Address){ d->base, offsetof(JSCell, indexingTypeAndMisc) }, d->structure);
        bad = jumpSlowForUnwantedArrayMode(j, d->structure, mode);
    }
    SELF(speculationCheck)(j, ExitKind_BadIndexingType, d->base, NULL, &bad, NULL);
    Jump_linkTo(M, MacroAssembler_jump(M), self->to);
}
static void arrayify(J *j, DFGNode *node)
{
    const DFGArrayMode mode = DFGNode_arrayMode(node);
    DFG_ASSERT(DFGArrayMode_isSpecific(mode) && DFGArrayMode_doesConversion(mode));
    const bool toStructure = node->op == DFG_ArrayifyToStructure, hasProperty = node->children.child[1].word != 0;
    DFG_OPERAND(base, SpeculateCell, node->children.child[0]);
    DFG_MAYBE(property);
    if (hasProperty)
        property = DFGRegisterOperand_begin(j, DFG_SpeculateInt32, node->children.child[1], false);
    const Reg r = DFG_reg(base), index = hasProperty ? DFG_reg(property) : InvalidReg;
    DFG_GPR_TEMPORARY(temp);
    DFG_MAYBE(structure);
    if (!toStructure)
        structure = DFGRegisterOperand_temporary(j);
    JumpList slow = { 0 };
    if (toStructure)
        JumpList_append(M, &slow, branchStructure(M, NotEqual, (Address){ r, offsetof(JSCell, structureID) }, DFGNode_structure(node)));
    else {
        load8_mr(M, (Address){ r, offsetof(JSCell, indexingTypeAndMisc) }, temp.reg);
        slow = jumpSlowForUnwantedArrayMode(j, temp.reg, mode);
    }
    ArrayifyData *d = Arena_allocate(j->graph->arena, sizeof *d);
    *d = (ArrayifyData){ .node = node, .base = r, .property = index, .temp = temp.reg, .structure = structure.reg };
    SELF(silentSavePlans)(j, &d->plans, InvalidReg);
    DFGSlowPathGenerator **at = j->lastSlowPath;
    SELF(addSlowPathGenerator)(j, generateArrayify, d);
    (*at)->from = slow;
    (*at)->to = MacroAssembler_label(M);
    SELF(noResult)(j, node);
}
NODE(Arrayify) { arrayify(j, node); }
NODE(ArrayifyToStructure) { arrayify(j, node); }

NODE(GetIndexedPropertyStorage)
{
    const DFGArrayMode mode = DFGNode_arrayMode(node);
    DFG_ASSERT(mode.type != Array_String && DFGArrayMode_isSomeTypedArrayView(mode));
    DFG_OPERAND(base, SpeculateCell, node->children.child[0]);
    const Reg from = DFG_reg(base);
    DFG_GPR_TEMPORARY(storage);
    load64_mr(M, FIELD(from, JSArrayBufferView, vector), storage.reg);
    SELF(storageResult)(j, storage.reg, node);
}
NODE(CheckInBounds) { (void)node; DFG_CRASH("Unexpected node"); }
NODE(CheckInBoundsInt52) { (void)node; DFG_CRASH("Unexpected node"); }

static void getArrayLength(J *j, DFGNode *node)
{
    const DFGArrayMode mode = DFGNode_arrayMode(node);
    const DFGEdge child = node->children.child[0];
    switch ((DFGArrayType)mode.type) {
    case Array_Undecided: case Array_Int32: case Array_Double: case Array_Contiguous: case Array_ArrayStorage: case Array_SlowPutArrayStorage: {
        DFG_OPERAND(storage, Storage, node->children.child[1]);
        const Reg from = DFG_reg(storage);
        DFG_GPR_REUSE(result, storage);
        load32_mr(M, publicLength(from), DFG_reg(result));
        if (mode.type == Array_ArrayStorage || mode.type == Array_SlowPutArrayStorage)
            exitIf(j, ExitKind_Uncountable, branch32_cri(M, LessThan, result.reg, TrustedImm(0)));
        SELF(strictInt32Result)(j, result.reg, node);
        return;
    }
    case Array_String: {
        DFG_OPERAND(base, SpeculateCell, child);
        const Reg from = DFG_reg(base);
        DFG_GPR_REUSE(result, base);
        DFG_GPR_TEMPORARY(temp);
        load64_mr(M, FIELD(from, JSString, fiber), temp.reg);
        const Jump isRope = branchIfRopeStringImpl(M, temp.reg);
        load32_mr(M, FIELD(temp.reg, StringImpl, length), result.reg);
        const Jump done = MacroAssembler_jump(M);
        Jump_link(M, isRope);
        load32_mr(M, FIELD(from, JSRopeString, length), result.reg);
        Jump_link(M, done);
        SELF(strictInt32Result)(j, result.reg, node);
        return;
    }
    case Array_DirectArguments: {
        DFG_OPERAND(base, SpeculateCell, child);
        const Reg from = DFG_reg(base);
        DFG_GPR_REUSE(result, base);
        exitIf(j, ExitKind_ExoticObjectMode, branchTest64_cmi(M, NonZero, FIELD(from, DirectArguments, mappedArguments), TrustedImm(-1)));
        load32_mr(M, FIELD(from, DirectArguments, length), result.reg);
        SELF(strictInt32Result)(j, result.reg, node);
        return;
    }
    case Array_ScopedArguments: {
        DFG_OPERAND(base, SpeculateCell, child);
        const Reg from = DFG_reg(base);
        DFG_GPR_REUSE(result, base);
        exitIf(j, ExitKind_ExoticObjectMode, branchTest8_cmi(M, NonZero, FIELD(from, ScopedArguments, overrodeThings), TrustedImm(0xff)));
        load32_mr(M, FIELD(from, ScopedArguments, totalLength), result.reg);
        SELF(strictInt32Result)(j, result.reg, node);
        return;
    }
    case Array_Int8Array: case Array_Int16Array: case Array_Int32Array: case Array_Uint8Array: case Array_Uint8ClampedArray: case Array_Uint16Array: case Array_Uint32Array: case Array_Float16Array:
    case Array_Float32Array: case Array_Float64Array: case Array_BigInt64Array: case Array_BigUint64Array: case Array_AnyTypedArray: {
        DFG_OPERAND(base, SpeculateCell, child);
        const Reg from = DFG_reg(base);
        DFG_GPR_TEMPORARY(result);
        if (mode.mayBeResizable) {
            DFG_GPR_TEMPORARY(scratch);
            loadTypedArrayLength(M, from, result.reg, scratch.reg, result.reg, mode.type == Array_AnyTypedArray ? 0 : DFG_toTypedArrayType(mode.type));
        } else {
            if (!isNeverResizable(valueOf(j, child)))
                SELF(speculationCheckJump)(j, ExitKind_UnexpectedResizableArrayBufferView, from, node, branchIfResizable(j, from));
            load64_mr(M, FIELD(from, JSArrayBufferView, length), result.reg);
        }
        exitIf(j, ExitKind_Overflow, branch64_cri(M, Above, result.reg, TrustedImm(INT32_MAX)));
        SELF(strictInt32Result)(j, result.reg, node);
        return;
    }
    case Array_SelectUsingPredictions: case Array_SelectUsingArguments: case Array_Unprofiled: case Array_ForceExit: case Array_Generic:
        break;
    }
    DFG_CRASH("Bad array mode type");
}

NODE(GetArrayLength) { getArrayLength(j, node); }
NODE(GetUndetachedTypeArrayLength) { getArrayLength(j, node); }
NODE(GetTypedArrayLengthAsInt52)
{
    const DFGArrayMode mode = DFGNode_arrayMode(node);
    const DFGEdge child = node->children.child[0];
    DFG_ASSERT(DFGArrayMode_isSomeTypedArrayView(mode));
    DFG_OPERAND(base, SpeculateCell, child);
    const Reg from = DFG_reg(base);
    if (mode.mayBeResizable) {
        DFG_GPR_TEMPORARY(scratch);
        DFG_GPR_TEMPORARY(result);
        loadTypedArrayLength(M, from, result.reg, scratch.reg, result.reg, mode.type == Array_AnyTypedArray ? 0 : DFG_toTypedArrayType(mode.type));
        SELF(strictInt52Result)(j, result.reg, node);
        return;
    }
    DFG_GPR_REUSE(result, base);
    if (!isNeverResizable(valueOf(j, child)))
        SELF(speculationCheckJump)(j, ExitKind_UnexpectedResizableArrayBufferView, from, node, branchIfResizable(j, from));
    load64_mr(M, FIELD(from, JSArrayBufferView, length), result.reg);
    SELF(strictInt52Result)(j, result.reg, node);
}
/// compileGetTypedArrayByteOffset and compileGetTypedArrayByteOffsetAsInt52.
static void getByteOffset(J *j, DFGNode *node, bool asInt52)
{
    const DFGArrayMode mode = DFGNode_arrayMode(node);
    const DFGEdge child = node->children.child[0];
    DFG_OPERAND(base, SpeculateCell, child);
    const Reg from = DFG_reg(base);
    DFG_GPR_TEMPORARY(result);
    JumpList outOfBounds = { 0 };
    if (mode.mayBeResizable) {
        DFG_GPR_TEMPORARY(scratch);
        DFG_GPR_TEMPORARY(scratch2);
        outOfBounds = branchIfResizableOrGrowableSharedTypedArrayIsOutOfBounds(M, from, scratch.reg, scratch2.reg, mode.type == Array_AnyTypedArray ? 0 : DFG_toTypedArrayType(mode.type));
    } else if (!isNeverResizable(valueOf(j, child)))
        SELF(speculationCheckJump)(j, ExitKind_UnexpectedResizableArrayBufferView, from, node, branchIfResizable(j, from));
    load64_mr(M, FIELD(from, JSArrayBufferView, byteOffset), result.reg);
    if (!asInt52)
        exitIf(j, ExitKind_Overflow, branch64_cri(M, Above, result.reg, TrustedImm(INT32_MAX)));
    if (mode.mayBeResizable) {
        const Jump done = MacroAssembler_jump(M);
        JumpList_link(M, &outOfBounds);
        move_ir(M, TrustedImm(0), result.reg);
        Jump_link(M, done);
    }
    (asInt52 ? SELF(strictInt52Result) : SELF(strictInt32Result))(j, result.reg, node);
}
NODE(GetTypedArrayByteOffset) { getByteOffset(j, node, false); }
NODE(GetTypedArrayByteOffsetAsInt52) { getByteOffset(j, node, true); }

/// The jump for an index outside of the view; not set if the index is proved.
static Jump jumpForTypedArrayOutOfBounds(J *j, DFGNode *node, Reg base, Reg index, Reg scratch, Reg scratch2)
{
    const DFGArrayMode mode = DFGNode_arrayMode(node);
    const DFGEdge edge = childOf(j, node, 0);
    if (node->op == DFG_PutByValDirectResolved && isNeverResizable(valueOf(j, edge))) {
        DFG_ASSERT(DFGArrayMode_isInBounds(mode) && !mode.mayBeResizable);
        return (Jump){ 0 };
    }
    JSArrayBufferView *view = DFGGraph_tryGetFoldableView(j->graph, valueOf(j, edge)->value);
    if (view && !(view->mode & isResizableOrGrowableSharedMode)) {
        const DFGNode *indexNode = DFGEdge_node(childOf(j, node, 1));
        if (DFGNode_isConstant(indexNode)) {
            const JSValue v = DFGNode_constant(indexNode)->value;
            if (JSValue_isInt32(v) && (uint64_t)(int64_t)JSValue_asInt32(v) < view->length)
                return (Jump){ 0 };
        }
        if (view->length <= INT32_MAX)
            return branch32_cri(M, AboveOrEqual, index, ScriptImm((int32_t)view->length));
        signExtend32To64_rr(M, index, scratch);
        return branch64_cri(M, AboveOrEqual, scratch, ScriptImm((int64_t)view->length));
    }
    if (mode.mayBeResizable) {
        loadTypedArrayLength(M, base, scratch2, scratch, scratch2, DFG_toTypedArrayType(mode.type));
        signExtend32To64_rr(M, index, scratch);
        return branch64_crr(M, AboveOrEqual, scratch, scratch2);
    }
    if (!isNeverResizable(valueOf(j, edge)))
        SELF(speculationCheckJump)(j, ExitKind_UnexpectedResizableArrayBufferView, base, node, branchIfResizable(j, base));
    signExtend32To64_rr(M, index, scratch);
    return branch64_crm(M, AboveOrEqual, scratch, FIELD(base, JSArrayBufferView, length));
}

/// The `prefix` of compileGetByVal: NULL for GetByVal itself; EnumeratorGetByVal gives its own register and writes the short way for names of the object's own structure in front. It is asked when all registers of the
/// access are there: what is allocated behind it would be spilled on one of the two ways only.
typedef struct GetPrefix { void (*write)(J *j, DFGNode *node, struct GetPrefix *self, bool needsFlush, DFGRegisterOperand *holder); Reg base, index, enumerator, result; JumpList done, recover; } GetPrefix;
static Reg beginResult(J *j, DFGNode *node, GetPrefix *prefix, DataFormat *format, bool needsFlush, DFGRegisterOperand *holder)
{
    if (prefix) {
        *format = DataFormatJS;
        prefix->write(j, node, prefix, needsFlush, holder);
        return prefix->result = holder->reg;
    }
    if (hasDoubleResult(node)) {
        DFG_ASSERT(*format == DataFormatDouble && !needsFlush);
        return InvalidReg;
    }
    if (*format == DataFormatDouble)
        *format = DataFormatJS;
    if (needsFlush)
        SELF(flushRegisters)(j);
    *holder = needsFlush ? DFGRegisterOperand_specific(j, returnValueGPR) : DFGRegisterOperand_temporary(j);
    return holder->reg;
}
#define BEGIN_RESULT(name, format, needsFlush) DFG_MAYBE(name##Holder); const Reg name = beginResult(j, node, prefix, &format, needsFlush, &name##Holder)

static void slowGet(J *j, DFGNode *node, const JumpList *slow, const void *operation, Reg result, Reg base, Reg index)
{
    SELF(addSlowPathGeneratorForCall)(j, slow, operation, result, 3, (EmitArg[]){ ARG_PTR(realmOf(j, node)), ARG_REG(base), ARG_REG(index) });
}

static void getFromUndecided(J *j, DFGNode *node, GetPrefix *prefix)
{
    DFG_OPERAND(index, SpeculateStrictInt32, childOf(j, node, 1));
    const Reg i = DFG_reg(index);
    DataFormat format = DataFormatJS;
    BEGIN_RESULT(result, format, false);
    SELF(speculationCheckJump)(j, ExitKind_OutOfBounds, InvalidReg, node, branch32_cri(M, LessThan, i, TrustedImm(0)));
    moveConstant(j, ValueUndefined, result);
    SELF(jsValueResult)(j, result, node);
}

static void getFromContiguous(J *j, DFGNode *node, DFGArrayMode mode, GetPrefix *prefix)
{
    if (DFGArrayMode_isInBounds(mode)) {
        DFG_OPERAND(property, SpeculateStrictInt32, childOf(j, node, 1));
        DFG_OPERAND(storage, Storage, childOf(j, node, 2));
        const Reg index = DFG_reg(property), from = DFG_reg(storage);
        if (!j->compileOkay)
            return;
        DataFormat format = mode.type == Array_Int32 ? DataFormatJSInt32 : DataFormatJS;
        BEGIN_RESULT(result, format, false);
        exitIf(j, ExitKind_OutOfBounds, branch32_crm(M, AboveOrEqual, index, publicLength(from)));
        load64_xr(M, element(from, index), result);
        if (DFGArrayMode_isInBoundsSaneChain(mode)) {
            DFG_ASSERT(mode.type == Array_Contiguous);
            const Jump notHole = branchIfNotEmpty(M, result);
            moveConstant(j, ValueUndefined, result);
            Jump_link(M, notHole);
        } else
            exitIf(j, ExitKind_LoadFromHole, branchIfEmpty(M, result));
        if (format == DataFormatJSInt32)
            SELF(jsInt32Result)(j, result, node);
        else
            SELF(jsValueResult)(j, result, node);
        return;
    }
    DFG_OPERAND(base, SpeculateCell, childOf(j, node, 0));
    DFG_OPERAND(property, SpeculateStrictInt32, childOf(j, node, 1));
    DFG_OPERAND(storage, Storage, childOf(j, node, 2));
    const Reg object = DFG_reg(base), index = DFG_reg(property), from = DFG_reg(storage);
    if (!j->compileOkay)
        return;
    DataFormat format = DataFormatJS;
    BEGIN_RESULT(result, format, false);
    JumpList slow = { 0 };
    JumpList_append(M, &slow, branch32_crm(M, AboveOrEqual, index, publicLength(from)));
    load64_xr(M, element(from, index), result);
    if (DFGArrayMode_isOutOfBoundsSaneChain(mode)) {
        const Jump done = branchIfNotEmpty(M, result);
        JumpList_link(M, &slow);
        exitIf(j, ExitKind_NegativeIndex, branch32_cri(M, LessThan, index, TrustedImm(0)));
        moveConstant(j, ValueUndefined, result);
        Jump_link(M, done);
    } else {
        JumpList_append(M, &slow, branchIfEmpty(M, result));
        slowGet(j, node, &slow, (const void *)operationGetByValObjectInt, result, object, index);
    }
    SELF(jsValueResult)(j, result, node);
}

static void getFromDouble(J *j, DFGNode *node, DFGArrayMode mode, GetPrefix *prefix)
{
    if (DFGArrayMode_isInBounds(mode)) {
        DFG_OPERAND(property, SpeculateStrictInt32, childOf(j, node, 1));
        DFG_OPERAND(storage, Storage, childOf(j, node, 2));
        const Reg index = DFG_reg(property), from = DFG_reg(storage);
        if (!j->compileOkay)
            return;
        DFG_FPR_TEMPORARY(value);
        DataFormat format = DataFormatDouble;
        BEGIN_RESULT(result, format, false);
        exitIf(j, ExitKind_OutOfBounds, branch32_crm(M, AboveOrEqual, index, publicLength(from)));
        loadDouble_xf(M, element(from, index), value.reg);
        if (!DFGArrayMode_isInBoundsSaneChain(mode))
            exitIf(j, ExitKind_LoadFromHole, branchIfNaN(M, value.reg));
        if (format == DataFormatJS) {
            boxDouble(M, value.reg, result);
            SELF(jsValueResult)(j, result, node);
        } else
            SELF(doubleResult)(j, value.reg, node);
        return;
    }
    DFG_OPERAND(base, SpeculateCell, childOf(j, node, 0));
    DFG_OPERAND(property, SpeculateStrictInt32, childOf(j, node, 1));
    DFG_OPERAND(storage, Storage, childOf(j, node, 2));
    const Reg object = DFG_reg(base), index = DFG_reg(property), from = DFG_reg(storage);
    if (!j->compileOkay)
        return;
    DFG_FPR_TEMPORARY(value);
    DataFormat format = hasDoubleResult(node) ? DataFormatDouble : DataFormatJS;
    BEGIN_RESULT(result, format, false);
    JumpList slow = { 0 };
    JumpList_append(M, &slow, branch32_crm(M, AboveOrEqual, index, publicLength(from)));
    loadDouble_xf(M, element(from, index), value.reg);
    if (!DFGArrayMode_isOutOfBoundsSaneChain(mode)) {
        JumpList_append(M, &slow, branchIfNaN(M, value.reg));
        boxDouble(M, value.reg, result);
        slowGet(j, node, &slow, (const void *)operationGetByValObjectInt, result, object, index);
        SELF(jsValueResult)(j, result, node);
        return;
    }
    if (format == DataFormatJS) {
        JumpList_append(M, &slow, branchIfNaN(M, value.reg));
        boxDouble(M, value.reg, result);
    }
    const Jump done = MacroAssembler_jump(M);
    JumpList_link(M, &slow);
    exitIf(j, ExitKind_NegativeIndex, branch32_cri(M, LessThan, index, TrustedImm(0)));
    if (format == DataFormatJS)
        moveConstant(j, ValueUndefined, result);
    else
        move64ToDouble_if(M, TrustedImm(INT64_C(0x7ff8000000000000)), value.reg);
    Jump_link(M, done);
    if (format == DataFormatJS)
        SELF(jsValueResult)(j, result, node);
    else
        SELF(doubleResult)(j, value.reg, node);
}

static void getFromArrayStorage(J *j, DFGNode *node, DFGArrayMode mode, GetPrefix *prefix)
{
    const bool inBounds = DFGArrayMode_isInBounds(mode);
    DFG_MAYBE(base);
    if (!inBounds)
        base = DFGRegisterOperand_begin(j, DFG_SpeculateCell, childOf(j, node, 0), false);
    DFG_OPERAND(property, SpeculateStrictInt32, childOf(j, node, 1));
    DFG_OPERAND(storage, Storage, childOf(j, node, 2));
    const Reg object = inBounds ? InvalidReg : DFG_reg(base), index = DFG_reg(property), from = DFG_reg(storage);
    if (!j->compileOkay)
        return;
    DataFormat format = DataFormatJS;
    BEGIN_RESULT(result, format, false);
    JumpList slow = { 0 };
    const Jump outside = branch32_crm(M, AboveOrEqual, index, vectorLength(from));
    if (inBounds)
        exitIf(j, ExitKind_OutOfBounds, outside);
    else
        JumpList_append(M, &slow, outside);
    load64_xr(M, storageElement(from, index), result);
    if (inBounds)
        exitIf(j, ExitKind_LoadFromHole, branchIfEmpty(M, result));
    else {
        JumpList_append(M, &slow, branchIfEmpty(M, result));
        slowGet(j, node, &slow, (const void *)operationGetByValArrayStorageInt, result, object, index);
    }
    SELF(jsValueResult)(j, result, node);
}

typedef struct SaneStringData { DFGNode *node; Reg result, base, property; DFGSilentRegisterSavePlans plans; } SaneStringData;
static void generateSaneString(J *j, DFGSlowPathGenerator *self)
{
    SaneStringData *d = self->data;
    JumpList_link(M, &self->from);
    const Jump isNegative = branch32_cri(M, LessThan, d->property, TrustedImm(0));
    moveConstant(j, ValueUndefined, d->result);
    Jump_linkTo(M, MacroAssembler_jump(M), self->to);
    Jump_link(M, isNegative);
    SELF(silentSpill)(j, &d->plans);
    SELF(callOperationWithoutExceptionCheck)(j, (const void *)operationGetByValStringInt, d->result, 3, (EmitArg[]){ ARG_PTR(realmOf(j, d->node)), ARG_REG(d->base), ARG_REG(d->property) });
    SELF(silentFill)(j, &d->plans);
    SELF(exceptionCheck)(j, InvalidReg);
    Jump_linkTo(M, MacroAssembler_jump(M), self->to);
}
static void getFromString(J *j, DFGNode *node, DFGArrayMode mode, GetPrefix *prefix)
{
    DFG_OPERAND(base, SpeculateCell, childOf(j, node, 0));
    DFG_OPERAND(property, SpeculateStrictInt32, childOf(j, node, 1));
    const Reg text = DFG_reg(base), index = DFG_reg(property);
    const bool outOfBounds = DFGArrayMode_isOutOfBounds(mode);
    DataFormat format = outOfBounds ? DataFormatJS : DataFormatCell;
    BEGIN_RESULT(result, format, false);
    load64_mr(M, FIELD(text, JSString, fiber), result);
    JumpList outside = { 0 }, big = { 0 };
    JumpList_append(M, &outside, branch32_crm(M, AboveOrEqual, index, FIELD(result, StringImpl, length)));
    if (DFGArrayMode_isInBounds(mode))
        SELF(speculationCheck)(j, ExitKind_OutOfBounds, InvalidReg, NULL, &outside, NULL);
    const Jump is16Bit = branchTest32_cmi(M, Zero, FIELD(result, StringImpl, hashAndFlags), TrustedImm(StringImpl_flagIs8Bit));
    load64_mr(M, FIELD(result, StringImpl, data), result);
    load8_xr(M, (BaseIndex){ result, index, TimesOne, 0, 0 }, result);
    const Jump is8Bit = MacroAssembler_jump(M);
    Jump_link(M, is16Bit);
    load64_mr(M, FIELD(result, StringImpl, data), result);
    load16_xr(M, (BaseIndex){ result, index, TimesTwo, 0, 0 }, result);
    JumpList_append(M, &big, branch32_cri(M, Above, result, TrustedImm(maxSingleCharacterString)));
    Jump_link(M, is8Bit);
    lshift32_ir(M, TrustedImm(3), result);
    add64_ir(M, TrustedImm((int64_t)(uintptr_t)VM_singleCharacterStrings(j->vm)), result);
    load64_mr(M, (Address){ result, 0 }, result);
    SELF(addSlowPathGeneratorForCall)(j, &big, (const void *)operationSingleCharacterString, result, 2, (EmitArg[]){ ARG_PTR(j->vm), ARG_REG(result) });
    if (!outOfBounds) {
        SELF(cellResult)(j, result, node);
        return;
    }
    JSGlobalObject *realm = realmOf(j, node);
    if (DFGGraph_isWatchingGlobalObjectWatchpoint(j->graph, realm, &JSGlobalObject_watchpoints(realm)->stringPrototypeChainIsSaneWatchpointSet)) {
        SaneStringData *d = Arena_allocate(j->graph->arena, sizeof *d);
        *d = (SaneStringData){ .node = node, .result = result, .base = text, .property = index };
        SELF(silentSavePlans)(j, &d->plans, result);
        DFGSlowPathGenerator **at = j->lastSlowPath;
        SELF(addSlowPathGenerator)(j, generateSaneString, d);
        (*at)->from = outside;
        (*at)->to = MacroAssembler_label(M);
    } else
        slowGet(j, node, &outside, (const void *)operationGetByValStringInt, result, text, index);
    SELF(jsValueResult)(j, result, node);
}

static void getFromDirectArguments(J *j, DFGNode *node, DFGArrayMode mode, GetPrefix *prefix)
{
    DFG_OPERAND(base, SpeculateCell, childOf(j, node, 0));
    DFG_OPERAND(property, SpeculateStrictInt32, childOf(j, node, 1));
    const Reg from = DFG_reg(base), index = DFG_reg(property);
    DFG_GPR_TEMPORARY(scratch);
    if (!j->compileOkay)
        return;
    DataFormat format = DataFormatJS;
    BEGIN_RESULT(result, format, false);
    exitIf(j, ExitKind_ExoticObjectMode, branchTest64_cmi(M, NonZero, FIELD(from, DirectArguments, mappedArguments), TrustedImm(-1)));
    load32_mr(M, FIELD(from, DirectArguments, length), scratch.reg);
    JumpList outside = { 0 };
    JumpList_append(M, &outside, branch32_crr(M, AboveOrEqual, index, scratch.reg));
    if (DFGArrayMode_isInBounds(mode))
        SELF(speculationCheck)(j, ExitKind_OutOfBounds, InvalidReg, NULL, &outside, NULL);
    load64_xr(M, (BaseIndex){ from, index, TimesEight, offsetof(DirectArguments, storage), 0 }, result);
    if (!DFGArrayMode_isInBounds(mode))
        slowGet(j, node, &outside, (const void *)operationGetByValObjectInt, result, from, index);
    SELF(jsValueResult)(j, result, node);
}

/// The names of the arguments lie in the scope at the places that the table gives, the others in `storage`, counted from the end of the names.
static void getFromScopedArguments(J *j, DFGNode *node, GetPrefix *prefix)
{
    DFG_OPERAND(base, SpeculateCell, childOf(j, node, 0));
    DFG_OPERAND(property, SpeculateStrictInt32, childOf(j, node, 1));
    const Reg from = DFG_reg(base), index = DFG_reg(property);
    DFG_GPR_TEMPORARY(scratch);
    DFG_GPR_TEMPORARY(scratch2);
    if (!j->compileOkay)
        return;
    DataFormat format = DataFormatJS;
    BEGIN_RESULT(result, format, false);
    load64_mr(M, FIELD(from, ScopedArguments, storage), result);
    exitIf(j, ExitKind_ExoticObjectMode, branch32_crm(M, AboveOrEqual, index, FIELD(from, ScopedArguments, totalLength)));
    load64_mr(M, FIELD(from, ScopedArguments, table), scratch.reg);
    load32_mr(M, FIELD(scratch.reg, ScopedArgumentsTable, length), scratch2.reg);
    const Jump overflow = branch32_crr(M, AboveOrEqual, index, scratch2.reg);
    load64_mr(M, FIELD(from, ScopedArguments, scope), scratch2.reg);
    load64_mr(M, FIELD(scratch.reg, ScopedArgumentsTable, arguments), scratch.reg);
    load32_xr(M, (BaseIndex){ scratch.reg, index, TimesFour, 0, 0 }, scratch.reg);
    exitIf(j, ExitKind_ExoticObjectMode, branch32_cri(M, Equal, scratch.reg, TrustedImm(invalidScopeOffset)));
    load64_xr(M, (BaseIndex){ scratch2.reg, scratch.reg, TimesEight, offsetof(JSLexicalEnvironment, variables), 0 }, result);
    const Jump done = MacroAssembler_jump(M);
    Jump_link(M, overflow);
    sub32_rr(M, index, scratch2.reg);
    neg32_r(M, scratch2.reg);
    load64_xr(M, element(result, scratch2.reg), result);
    exitIf(j, ExitKind_ExoticObjectMode, branchIfEmpty(M, result));
    Jump_link(M, done);
    SELF(jsValueResult)(j, result, node);
}

static void loadInt(J *j, BaseIndex at, Reg result, ElementType type)
{
    switch (type.log) {
    case 0: (type.isSigned ? load8SignedExtendTo32_xr : load8_xr)(M, at, result); return;
    case 1: (type.isSigned ? load16SignedExtendTo32_xr : load16_xr)(M, at, result); return;
    case 2: load32_xr(M, at, result); return;
    }
    DFG_CRASH("no element of 1, 2 or 4 bytes");
}
static void getFromIntTypedArray(J *j, DFGNode *node, DFGArrayMode mode, ElementType type, GetPrefix *prefix)
{
    const bool isUint32 = type.log == 2 && !type.isSigned;
    DFG_OPERAND(base, SpeculateCell, childOf(j, node, 0));
    DFG_OPERAND(property, SpeculateStrictInt32, childOf(j, node, 1));
    DFG_OPERAND(storage, Storage, childOf(j, node, 2));
    const Reg view = DFG_reg(base), index = DFG_reg(property), from = DFG_reg(storage);
    DFG_GPR_TEMPORARY(scratch);
    DFG_MAYBE(fraction);
    if (isUint32)
        fraction = DFGRegisterOperand_fprTemporary(j);
    DFG_MAYBE(scratch2);
    if (mode.mayBeResizable)
        scratch2 = DFGRegisterOperand_temporary(j);
    DFG_MAYBE(holder);
    if (prefix) {
        DataFormat format = DataFormatJS;
        beginResult(j, node, prefix, &format, false, &holder);
    } else
        holder = DFGRegisterOperand_temporary(j);
    const Reg result = holder.reg;
    const bool mayMiss = DFGArrayMode_isOutOfBounds(mode), shouldBox = mayMiss || prefix;
    if (mayMiss)
        moveConstant(j, ValueUndefined, result);
    Jump outside = jumpForTypedArrayOutOfBounds(j, node, view, index, scratch.reg, scratch2.reg);
    if (Jump_isSet(outside) && !mayMiss) {
        exitIf(j, ExitKind_OutOfBounds, outside);
        outside = (Jump){ 0 };
    }
    loadInt(j, (BaseIndex){ from, index, type.log, 0, 0 }, result, type);
    if (isUint32 && isInt32Speculation(node->prediction)) {
        exitIf(j, ExitKind_Overflow, branch32_cri(M, LessThan, result, TrustedImm(0)));
        if (shouldBox)
            boxInt32(M, result, result);
    } else if (isUint32 && shouldBox) {
        convertUInt32ToDouble_rf(M, result, fraction.reg);
        boxDouble(M, fraction.reg, result);
    } else if (shouldBox)
        boxInt32(M, result, result);
    if (shouldBox) {
        if (Jump_isSet(outside))
            Jump_link(M, outside);
        SELF(jsValueResult)(j, result, node);
        return;
    }
    if (!isUint32 || isInt32Speculation(node->prediction)) {
        SELF(strictInt32Result)(j, result, node);
        return;
    }
    if (isInt32OrInt52Speculation(node->prediction)) {
        zeroExtend32ToWord_rr(M, result, result);
        SELF(strictInt52Result)(j, result, node);
        return;
    }
    convertUInt32ToDouble_rf(M, result, fraction.reg);
    SELF(doubleResult)(j, fraction.reg, node);
}
/// Numbers of 16 bits: x64 has no functions for them yet (the helpers of generated code).
static void loadFloat16(J *j, BaseIndex at, Reg to)
{
    loadFloat16_xf(M, at, to);
    convertFloat16ToDouble_ff(M, to, to);
}
static void storeFloat16(J *j, Reg from, Reg temp, BaseIndex at)
{
    convertDoubleToFloat16_ff(M, from, temp);
    storeFloat16_fx(M, temp, at);
}
static void getFromFloatTypedArray(J *j, DFGNode *node, DFGArrayMode mode, ElementType type, GetPrefix *prefix)
{
    DFG_OPERAND(base, SpeculateCell, childOf(j, node, 0));
    DFG_OPERAND(property, SpeculateStrictInt32, childOf(j, node, 1));
    DFG_OPERAND(storage, Storage, childOf(j, node, 2));
    const Reg view = DFG_reg(base), index = DFG_reg(property), from = DFG_reg(storage);
    DFG_GPR_TEMPORARY(scratch);
    DFG_FPR_TEMPORARY(value);
    DFG_MAYBE(scratch2);
    if (mode.mayBeResizable)
        scratch2 = DFGRegisterOperand_temporary(j);
    DataFormat format = DFGArrayMode_isOutOfBounds(mode) ? DataFormatJS : DataFormatDouble;
    BEGIN_RESULT(result, format, false);
    if (DFGArrayMode_isOutOfBounds(mode))
        moveConstant(j, ValueUndefined, result);
    Jump outside = jumpForTypedArrayOutOfBounds(j, node, view, index, scratch.reg, scratch2.reg);
    if (Jump_isSet(outside) && !DFGArrayMode_isOutOfBounds(mode)) {
        exitIf(j, ExitKind_OutOfBounds, outside);
        outside = (Jump){ 0 };
    }
    const BaseIndex at = { from, index, type.log, 0, 0 };
    if (type.log == 1) {
        loadFloat16(j, at, value.reg);
    } else if (type.log == 2) {
        loadFloat_xf(M, at, value.reg);
        convertFloatToDouble_ff(M, value.reg, value.reg);
    } else
        loadDouble_xf(M, at, value.reg);
    if (format == DataFormatDouble) {
        SELF(doubleResult)(j, value.reg, node);
        return;
    }
    purifyNaN_ff(M, value.reg, value.reg);
    boxDouble(M, value.reg, result);
    if (Jump_isSet(outside))
        Jump_link(M, outside);
    SELF(jsValueResult)(j, result, node);
}

/// compileGetByValForObjectWithString and compileGetByValForObjectWithSymbol.
static void getFromObjectWithKey(J *j, DFGNode *node, DFGUseKind keyKind, GetPrefix *prefix)
{
    const DFGEdge baseEdge = childOf(j, node, 0), keyEdge = childOf(j, node, 1);
    DFG_OPERAND(base, SpeculateCell, baseEdge);
    DFG_OPERAND(property, SpeculateCell, keyEdge);
    const Reg object = DFG_reg(base), key = DFG_reg(property);
    DataFormat format = DataFormatJS;
    BEGIN_RESULT(result, format, true);
    SELF(speculateCellKind)(j, baseEdge, object, ObjectUse);
    SELF(speculateCellKind)(j, keyEdge, key, keyKind);
    SELF(callOperation)(j, keyKind == StringUse ? (const void *)operationGetByValObjectString : (const void *)operationGetByValObjectSymbol, result, 3, (EmitArg[]){ ARG_PTR(realmOf(j, node)), ARG_REG(object), ARG_REG(key) });
    SELF(jsValueResult)(j, result, node);
}
static void getWithCache(J *j, DFGNode *node, GetPrefix *prefix)
{
    const DFGEdge baseEdge = childOf(j, node, 0), keyEdge = childOf(j, node, 1);
    DFG_OPERAND_MANUAL(base, JSValue, baseEdge);
    DFG_OPERAND_MANUAL(property, JSValue, keyEdge);
    const Reg object = DFG_reg(base), key = DFG_reg(property);
    SELF(speculate)(j, baseEdge);
    SELF(speculate)(j, keyEdge);
    DataFormat format = DataFormatJS;
    BEGIN_RESULT(result, format, true);
    SELF(emitCacheByVal)(j, AccessType_GetByVal, result, 2, (GPRReg[]){ object, key }, valueOf(j, baseEdge)->type & ~SpecCell, valueOf(j, keyEdge)->type);
    SELF(jsValueResult)(j, result, node);
}
static void getByVal(J *j, DFGNode *node, GetPrefix *prefix)
{
    const DFGArrayMode mode = DFGNode_arrayMode(node);
    switch ((DFGArrayType)mode.type) {
    case Array_AnyTypedArray: case Array_ForceExit: case Array_SelectUsingArguments: case Array_SelectUsingPredictions: case Array_Unprofiled:
        DFG_CRASH("Bad array mode type");
    case Array_Undecided: getFromUndecided(j, node, prefix); return;
    case Array_BigInt64Array: case Array_BigUint64Array: case Array_Generic: {
        if (!HashMap_find(&j->graph->slowGetByVal, (uint64_t)(uintptr_t)node)) {
            getWithCache(j, node, prefix);
            return;
        }
        const DFGUseKind keyKind = DFGEdge_useKind(childOf(j, node, 1));
        if (DFGEdge_useKind(childOf(j, node, 0)) == ObjectUse && (keyKind == StringUse || keyKind == SymbolUse)) {
            getFromObjectWithKey(j, node, keyKind, prefix);
            return;
        }
        DFG_OPERAND(base, JSValue, childOf(j, node, 0));
        DFG_OPERAND(property, JSValue, childOf(j, node, 1));
        const Reg object = DFG_reg(base), key = DFG_reg(property);
        DataFormat format = DataFormatJS;
        BEGIN_RESULT(result, format, true);
        SELF(callOperation)(j, (const void *)operationGetByValGeneric, result, 3, (EmitArg[]){ ARG_PTR(realmOf(j, node)), ARG_REG(object), ARG_REG(key) });
        SELF(jsValueResult)(j, result, node);
        return;
    }
    case Array_Int32: case Array_Contiguous: getFromContiguous(j, node, mode, prefix); return;
    case Array_Double: getFromDouble(j, node, mode, prefix); return;
    case Array_ArrayStorage: case Array_SlowPutArrayStorage: getFromArrayStorage(j, node, mode, prefix); return;
    case Array_String: getFromString(j, node, mode, prefix); return;
    case Array_DirectArguments: getFromDirectArguments(j, node, mode, prefix); return;
    case Array_ScopedArguments: getFromScopedArguments(j, node, prefix); return;
    case Array_Int8Array: case Array_Int16Array: case Array_Int32Array: case Array_Uint8Array: case Array_Uint8ClampedArray: case Array_Uint16Array: case Array_Uint32Array:
        getFromIntTypedArray(j, node, mode, elementTypeOf(j, mode.type), prefix);
        return;
    case Array_Float16Array: case Array_Float32Array: case Array_Float64Array:
        getFromFloatTypedArray(j, node, mode, elementTypeOf(j, mode.type), prefix);
        return;
    }
    DFG_CRASH("no array mode");
}

NODE(GetByVal) { getByVal(j, node, NULL); }

static void slowPut(J *j, DFGNode *node, const JumpList *slow, const void *operation, Reg base, Reg index, Reg value)
{
    SELF(addSlowPathGeneratorForCall)(j, slow, operation, InvalidReg, 4, (EmitArg[]){ ARG_PTR(realmOf(j, node)), ARG_REG(base), ARG_REG(index), ARG_REG(value) });
}
#define PICK(sane, strict, direct, name, tail) \
    ((direct) ? (sane) ? (strict) ? (const void *)operation##name##DirectBeyondArrayBoundsSaneChainStrict##tail : (const void *)operation##name##DirectBeyondArrayBoundsSaneChainSloppy##tail \
                       : (strict) ? (const void *)operation##name##DirectBeyondArrayBoundsStrict##tail : (const void *)operation##name##DirectBeyondArrayBoundsSloppy##tail \
              : (sane) ? (strict) ? (const void *)operation##name##BeyondArrayBoundsSaneChainStrict##tail : (const void *)operation##name##BeyondArrayBoundsSaneChainSloppy##tail \
                       : (strict) ? (const void *)operation##name##BeyondArrayBoundsStrict##tail : (const void *)operation##name##BeyondArrayBoundsSloppy##tail)

/// compileContiguousPutByVal and compileDoublePutByVal: the same but for the form of the value.
static void putToVector(J *j, DFGNode *node, DFGArrayMode mode, bool isDouble)
{
    const DFGEdge valueEdge = childOf(j, node, 2);
    DFG_OPERAND(base, SpeculateCell, childOf(j, node, 0));
    DFG_OPERAND(property, SpeculateStrictInt32, childOf(j, node, 1));
    DFG_SCOPED value = DFGRegisterOperand_begin(j, isDouble ? DFG_SpeculateDouble : DFG_JSValue, valueEdge, !isDouble);
    const Reg object = DFG_reg(base), index = DFG_reg(property), v = DFG_reg(value);
    if (isDouble)
        DFG_TYPE_CHECK(InvalidReg, valueEdge, SpecFullRealNumber, branchIfNaN(M, v));
    if (!j->compileOkay)
        return;
    DFG_OPERAND(storage, Storage, childOf(j, node, 3));
    const Reg to = DFG_reg(storage);
    const bool resolved = node->op == DFG_PutByValDirectResolved;
    DFG_ASSERT(!resolved || DFGArrayMode_isInBounds(mode));
    DFG_MAYBE(temporary);
    if (!resolved && DFGArrayMode_mayStoreToHole(mode))
        temporary = DFGRegisterOperand_temporary(j);
    JumpList slow = { 0 };
    if (!resolved && DFGArrayMode_isInBounds(mode))
        exitIf(j, ExitKind_OutOfBounds, branch32_crm(M, AboveOrEqual, index, publicLength(to)));
    else if (!resolved) {
        const Jump inBounds = branch32_crm(M, Below, index, publicLength(to));
        JumpList_append(M, &slow, branch32_crm(M, AboveOrEqual, index, vectorLength(to)));
        if (!DFGArrayMode_isOutOfBounds(mode))
            SELF(speculationCheck)(j, ExitKind_OutOfBounds, InvalidReg, NULL, &slow, NULL);
        add32_irr(M, TrustedImm(1), index, temporary.reg);
        store32_rm(M, temporary.reg, publicLength(to));
        Jump_link(M, inBounds);
    }
    if (isDouble)
        storeDouble_fx(M, v, element(to, index));
    else
        store64_rx(M, v, element(to, index));
    if (resolved) {
        SELF(noResult)(j, node);
        return;
    }
    SELF(useChildren)(j, node);
    if (DFGArrayMode_isOutOfBounds(mode)) {
        const bool sane = DFGArrayMode_isOutOfBoundsSaneChain(mode), strict = isStrict(node), direct = node->op == DFG_PutByValDirect;
        slowPut(j, node, &slow, isDouble ? PICK(sane, strict, direct, PutDoubleByVal, ) : PICK(sane, strict, direct, PutByVal, ), object, index, v);
    }
}
static void putToArrayStorage(J *j, DFGNode *node, DFGArrayMode mode)
{
    DFG_OPERAND(base, SpeculateCell, childOf(j, node, 0));
    DFG_OPERAND(property, SpeculateStrictInt32, childOf(j, node, 1));
    DFG_OPERAND(value, JSValue, childOf(j, node, 2));
    DFG_OPERAND(storage, Storage, childOf(j, node, 3));
    const Reg object = DFG_reg(base), index = DFG_reg(property), v = DFG_reg(value), to = DFG_reg(storage);
    const BaseIndex at = storageElement(to, index);
    if (node->op == DFG_PutByValDirectResolved) {
        store64_rx(M, v, at);
        SELF(noResult)(j, node);
        return;
    }
    DFG_MAYBE(temporary);
    if (DFGArrayMode_mayStoreToHole(mode))
        temporary = DFGRegisterOperand_temporary(j);
    JumpList slow = { 0 };
    const Jump outside = branch32_crm(M, AboveOrEqual, index, vectorLength(to));
    if (DFGArrayMode_isOutOfBounds(mode))
        JumpList_append(M, &slow, outside);
    else
        exitIf(j, ExitKind_OutOfBounds, outside);
    if (DFGArrayMode_isInBounds(mode))
        exitIf(j, ExitKind_StoreToHole, branchTest64_cxi(M, Zero, at, TrustedImm(-1)));
    else {
        const Jump notHole = branchTest64_cxi(M, NonZero, at, TrustedImm(-1));
        if (DFGArrayMode_isSlowPut(mode))
            JumpList_append(M, &slow, MacroAssembler_jump(M));
        else {
            add32_im(M, TrustedImm(1), FIELD(to, ArrayStorage, numValuesInVector));
            const Jump lengthIsRight = branch32_crm(M, Below, index, publicLength(to));
            add32_irr(M, TrustedImm(1), index, temporary.reg);
            store32_rm(M, temporary.reg, publicLength(to));
            Jump_link(M, lengthIsRight);
        }
        Jump_link(M, notHole);
    }
    store64_rx(M, v, at);
    SELF(useChildren)(j, node);
    if (slow.size)
        slowPut(j, node, &slow, PICK(false, isStrict(node), node->op == DFG_PutByValDirect, PutByVal, ), object, index, v);
}

static double clampDoubleToByte(double d) { return __builtin_roundeven(!(d > 0) ? 0 : d > 255 ? 255 : d); }
static int32_t toInt32(double d)
{
    if (!__builtin_isfinite(d))
        return 0;
    const double m = __builtin_fmod(__builtin_trunc(d), 4294967296.0);
    return (int32_t)(uint32_t)(int64_t)m;
}
/// getIntTypedArrayStoreOperand. False: the constant is no number, and the code ends here.
static void clampIntegerToByte(J *j, Reg r, bool isInt52)
{
    const Jump inBounds = isInt52 ? branch64_cri(M, BelowOrEqual, r, TrustedImm(0xff)) : branch32_cri(M, BelowOrEqual, r, TrustedImm(0xff));
    const Jump tooBig = isInt52 ? branch64_cri(M, GreaterThan, r, TrustedImm(0xff)) : branch32_cri(M, GreaterThan, r, TrustedImm(0xff));
    move32_ir(M, TrustedImm(0), r);
    const Jump clamped = MacroAssembler_jump(M);
    Jump_link(M, tooBig);
    move32_ir(M, TrustedImm(255), r);
    Jump_link(M, clamped);
    Jump_link(M, inBounds);
}
static bool intStoreOperand(J *j, DFGRegisterOperand *value, Reg property, DFGEdge e, JumpList *slow, bool isClamped)
{
    const DFGNode *n = DFGEdge_node(e);
    if (DFGNode_isConstant(n) && !(speculationFromValue(DFGNode_constant(n)->value) & ~DFG_typeFilterFor(DFGEdge_useKind(e)))) {
        const JSValue v = DFGNode_constant(n)->value;
        if (!JSValue_isNumber(v)) {
            SELF(terminateSpeculativeExecution)(j, ExitKind_Uncountable, InvalidReg, NULL);
            return false;
        }
        const double d = JSValue_isInt32(v) ? JSValue_asInt32(v) : JSValue_asDouble(v);
        *value = DFGRegisterOperand_temporary(j);
        move32_ir(M, ScriptImm(toInt32(isClamped ? clampDoubleToByte(d) : d)), value->reg);
        return true;
    }
    switch ((DFGUseKind)DFGEdge_useKind(e)) {
    case Int32Use: case Int52RepUse: {
        const bool isInt52 = DFGEdge_useKind(e) == Int52RepUse;
        DFG_SCOPED operand = DFGRegisterOperand_begin(j, isInt52 ? DFG_SpeculateStrictInt52 : DFG_SpeculateInt32, e, false);
        const Reg from = DFG_reg(operand);
        *value = DFGRegisterOperand_temporary(j);
        move_rr(M, from, value->reg);
        if (isClamped)
            clampIntegerToByte(j, value->reg, isInt52);
        return true;
    }
    case DoubleRepUse: {
        DFG_OPERAND(operand, SpeculateDouble, e);
        const Reg from = DFG_reg(operand);
        *value = DFGRegisterOperand_temporary(j);
        const Reg to = value->reg;
        if (isClamped) {
            DFG_FPR_TEMPORARY(scratch);
            moveZeroToDouble_f(M, scratch.reg);
            const Jump tooSmall = branchDouble_cff(M, DoubleLessThanOrEqualOrUnordered, from, scratch.reg);
            move64ToDouble_if(M, TrustedImm(INT64_C(0x406fe00000000000)), scratch.reg);
            const Jump tooBig = branchDouble_cff(M, DoubleGreaterThanAndOrdered, from, scratch.reg);
            roundTowardNearestIntDouble_ff(M, from, scratch.reg);
            truncateDoubleToInt32_fr(M, scratch.reg, to);
            const Jump truncated = MacroAssembler_jump(M);
            Jump_link(M, tooSmall);
            move32_ir(M, TrustedImm(0), to);
            const Jump zeroed = MacroAssembler_jump(M);
            Jump_link(M, tooBig);
            move32_ir(M, TrustedImm(255), to);
            Jump_link(M, truncated);
            Jump_link(M, zeroed);
            return true;
        }
        const Jump notNaN = branchIfNotNaN(M, from);
        move32_ir(M, TrustedImm(0), to);
        const Jump fixed = MacroAssembler_jump(M);
        Jump_link(M, notNaN);
        const Jump truncated = branchTruncateDoubleToInt32_fr(M, from, to, true);
        boxInt32(M, property, property);
        boxDouble(M, from, to);
        JumpList_append(M, slow, MacroAssembler_jump(M));
        Jump_link(M, fixed);
        Jump_link(M, truncated);
        return true;
    }
    default:
        DFG_CRASH("a use kind that no store into whole numbers has");
    }
}
/// getIntTypedArrayStoreOperandForAtomics.
static bool intStoreOperandForAtomics(J *j, DFGRegisterOperand *value, Reg property, DFGEdge e)
{
    JumpList slow = { 0 };
    const bool result = intStoreOperand(j, value, property, e, &slow, false);
    DFG_ASSERT(!slow.size);
    return result;
}
static void finishTypedArrayStore(J *j, DFGNode *node, DFGArrayMode mode, Jump outside)
{
    if (!Jump_isSet(outside))
        return;
    if (DFGArrayMode_isInBounds(mode))
        exitIf(j, ExitKind_OutOfBounds, outside);
    else if (node->op == DFG_PutByValDirect)
        exitIf(j, ExitKind_Uncountable, outside);
    else
        Jump_link(M, outside);
}
static void putToIntTypedArray(J *j, DFGNode *node, DFGArrayMode mode, ElementType type)
{
    const DFGEdge valueEdge = childOf(j, node, 2);
    DFG_OPERAND(base, SpeculateCell, childOf(j, node, 0));
    DFG_OPERAND(property, SpeculateStrictInt32, childOf(j, node, 1));
    DFG_OPERAND(storage, Storage, childOf(j, node, 3));
    const Reg view = DFG_reg(base), index = DFG_reg(property), to = DFG_reg(storage);
    DFG_GPR_TEMPORARY(scratch);
    DFG_MAYBE(scratch2);
    if (mode.mayBeResizable)
        scratch2 = DFGRegisterOperand_temporary(j);
    const DFGNode *from = DFGEdge_node(valueEdge);
    const DFGArrayType source = from->op == DFG_GetByVal ? DFGNode_arrayMode(from).type : Array_Generic;
    const bool isClamped = type.isClamped && source != Array_Uint8Array && source != Array_Uint8ClampedArray;
    DFG_MAYBE(value);
    JumpList slow = { 0 };
    if (!intStoreOperand(j, &value, index, valueEdge, &slow, isClamped)) {
        SELF(noResult)(j, node);
        return;
    }
    const Jump outside = jumpForTypedArrayOutOfBounds(j, node, view, index, scratch.reg, scratch2.reg);
    const BaseIndex at = { to, index, type.log, 0, 0 };
    (type.log == 0 ? store8_rx : type.log == 1 ? store16_rx : store32_rx)(M, value.reg, at);
    finishTypedArrayStore(j, node, mode, outside);
    if (slow.size) {
        const bool strict = isStrict(node), direct = node->op == DFG_PutByValDirect;
        slowPut(j, node, &slow, direct ? strict ? (const void *)operationDirectPutByValStrictGeneric : (const void *)operationDirectPutByValSloppyGeneric
            : strict ? (const void *)operationPutByValStrictGeneric : (const void *)operationPutByValSloppyGeneric, view, index, value.reg);
    }
    SELF(noResult)(j, node);
}
static void putToFloatTypedArray(J *j, DFGNode *node, DFGArrayMode mode, ElementType type)
{
    DFG_OPERAND(base, SpeculateCell, childOf(j, node, 0));
    DFG_OPERAND(property, SpeculateStrictInt32, childOf(j, node, 1));
    DFG_OPERAND(value, SpeculateDouble, childOf(j, node, 2));
    DFG_OPERAND(storage, Storage, childOf(j, node, 3));
    const Reg view = DFG_reg(base), index = DFG_reg(property), v = DFG_reg(value), to = DFG_reg(storage);
    DFG_FPR_TEMPORARY(fraction);
    DFG_GPR_TEMPORARY(scratch);
    DFG_MAYBE(scratch2);
    if (mode.mayBeResizable)
        scratch2 = DFGRegisterOperand_temporary(j);
    const Jump outside = jumpForTypedArrayOutOfBounds(j, node, view, index, scratch.reg, scratch2.reg);
    const BaseIndex at = { to, index, type.log, 0, 0 };
    if (type.log == 1) {
        storeFloat16(j, v, fraction.reg, at);
    } else if (type.log == 2) {
        convertDoubleToFloat_ff(M, v, fraction.reg);
        storeFloat_fx(M, fraction.reg, at);
    } else
        storeDouble_fx(M, v, at);
    finishTypedArrayStore(j, node, mode, outside);
    SELF(noResult)(j, node);
}
/// compilePutByValForCellWithString and compilePutByValForCellWithSymbol.
static void putToCellWithKey(J *j, DFGNode *node, DFGUseKind keyKind)
{
    const DFGEdge keyEdge = childOf(j, node, 1);
    DFG_OPERAND(base, SpeculateCell, childOf(j, node, 0));
    DFG_OPERAND(property, SpeculateCell, keyEdge);
    DFG_OPERAND(value, JSValue, childOf(j, node, 2));
    const Reg object = DFG_reg(base), key = DFG_reg(property), v = DFG_reg(value);
    SELF(speculateCellKind)(j, keyEdge, key, keyKind);
    SELF(flushRegisters)(j);
    static const void *const operations[2][2][2] = {
        { { operationPutByValCellSymbolSloppy, operationPutByValCellSymbolStrict }, { operationPutByValDirectCellSymbolSloppy, operationPutByValDirectCellSymbolStrict } },
        { { operationPutByValCellStringSloppy, operationPutByValCellStringStrict }, { operationPutByValDirectCellStringSloppy, operationPutByValDirectCellStringStrict } },
    };
    SELF(callOperation)(j, operations[keyKind == StringUse][node->op == DFG_PutByValDirect][isStrict(node)], InvalidReg, 4, (EmitArg[]){ ARG_PTR(realmOf(j, node)), ARG_REG(object), ARG_REG(key), ARG_REG(v) });
    SELF(noResult)(j, node);
}
static void putWithCache(J *j, DFGNode *node)
{
    const DFGEdge baseEdge = childOf(j, node, 0), keyEdge = childOf(j, node, 1), valueEdge = childOf(j, node, 2);
    DFG_OPERAND_MANUAL(base, JSValue, baseEdge);
    DFG_OPERAND_MANUAL(property, JSValue, keyEdge);
    DFG_OPERAND_MANUAL(value, JSValue, valueEdge);
    const Reg object = DFG_reg(base), key = DFG_reg(property), v = DFG_reg(value);
    SELF(speculate)(j, baseEdge);
    SELF(speculate)(j, keyEdge);
    SELF(speculate)(j, valueEdge);
    SELF(flushRegisters)(j);
    const bool strict = isStrict(node);
    const AccessType type = node->op == DFG_PutByValDirect ? strict ? AccessType_PutByValDirectStrict : AccessType_PutByValDirectSloppy : strict ? AccessType_PutByValStrict : AccessType_PutByValSloppy;
    SELF(emitCacheByVal)(j, type, InvalidReg, 3, (GPRReg[]){ object, key, v }, false, valueOf(j, keyEdge)->type);
    SELF(noResult)(j, node);
}
static void putByVal(J *j, DFGNode *node)
{
    const DFGArrayMode mode = DFGArrayMode_modeForPut(DFGNode_arrayMode(node));
    const DFGEdge base = childOf(j, node, 0), property = childOf(j, node, 1), value = childOf(j, node, 2);
    switch ((DFGArrayType)mode.type) {
    case Array_AnyTypedArray: case Array_ForceExit: case Array_SelectUsingArguments: case Array_SelectUsingPredictions: case Array_Unprofiled: case Array_String: case Array_DirectArguments:
    case Array_ScopedArguments: case Array_Undecided:
        DFG_CRASH("Bad array mode type");
    case Array_BigInt64Array: case Array_BigUint64Array: case Array_Generic: {
        DFG_ASSERT(node->op == DFG_PutByVal || node->op == DFG_PutByValDirect);
        const bool isCell = DFGEdge_useKind(base) == CellUse || DFGEdge_useKind(base) == KnownCellUse;
        if (isCell && !HashMap_find(&j->graph->slowPutByVal, (uint64_t)(uintptr_t)node)) {
            putWithCache(j, node);
            return;
        }
        const DFGUseKind keyKind = DFGEdge_useKind(property);
        if (isCell && (keyKind == StringUse || keyKind == SymbolUse)) {
            putToCellWithKey(j, node, keyKind);
            return;
        }
        DFG_OPERAND(a, JSValue, base);
        DFG_OPERAND(b, JSValue, property);
        DFG_OPERAND(c, JSValue, value);
        const Reg x = DFG_reg(a), y = DFG_reg(b), z = DFG_reg(c);
        SELF(flushRegisters)(j);
        const bool strict = isStrict(node), direct = node->op == DFG_PutByValDirect;
        SELF(callOperation)(j, direct ? strict ? (const void *)operationDirectPutByValStrictGeneric : (const void *)operationDirectPutByValSloppyGeneric
            : strict ? (const void *)operationPutByValStrictGeneric : (const void *)operationPutByValSloppyGeneric, InvalidReg, 4, (EmitArg[]){ ARG_PTR(realmOf(j, node)), ARG_REG(x), ARG_REG(y), ARG_REG(z) });
        SELF(noResult)(j, node);
        return;
    }
    case Array_Int32: SELF(speculate)(j, value); putToVector(j, node, mode, false); return;
    case Array_Contiguous: putToVector(j, node, mode, false); return;
    case Array_Double: putToVector(j, node, mode, true); return;
    case Array_ArrayStorage: case Array_SlowPutArrayStorage: putToArrayStorage(j, node, mode); return;
    case Array_Int8Array: case Array_Int16Array: case Array_Int32Array: case Array_Uint8Array: case Array_Uint8ClampedArray: case Array_Uint16Array: case Array_Uint32Array:
        putToIntTypedArray(j, node, mode, elementTypeOf(j, mode.type));
        return;
    case Array_Float16Array: case Array_Float32Array: case Array_Float64Array:
        putToFloatTypedArray(j, node, mode, elementTypeOf(j, mode.type));
        return;
    }
    DFG_CRASH("no array mode");
}
NODE(PutByVal) { putByVal(j, node); }
NODE(PutByValDirect) { putByVal(j, node); }
NODE(PutByValDirectResolved) { putByVal(j, node); }

/// slowPathMove(): a constant for the result in a rare case.
typedef struct SlowMove { JSValue value; Reg to; } SlowMove;
static void generateSlowMove(J *j, DFGSlowPathGenerator *self)
{
    const SlowMove *d = self->data;
    JumpList_link(M, &self->from);
    moveConstant(j, d->value, d->to);
    Jump_linkTo(M, MacroAssembler_jump(M), self->to);
}
static void slowMove(J *j, Jump from, JSValue value, Reg to)
{
    SlowMove *d = Arena_allocate(j->graph->arena, sizeof *d);
    *d = (SlowMove){ value, to };
    DFGSlowPathGenerator **at = j->lastSlowPath;
    SELF(addSlowPathGenerator)(j, generateSlowMove, d);
    JumpList_append(M, &(*at)->from, from);
    (*at)->to = MacroAssembler_label(M);
}

/// ArrayPush: child 0 is the storage, child 1 the list, then come the elements. The new length is the result.
static void pushOne(J *j, DFGNode *node, DFGArrayMode mode)
{
    const DFGEdge e = childOf(j, node, 2);
    const bool isStorage = mode.type == Array_ArrayStorage, isDouble = mode.type == Array_Double;
    DFG_OPERAND(base, SpeculateCell, childOf(j, node, 1));
    DFG_OPERAND(storage, Storage, childOf(j, node, 0));
    DFG_GPR_TEMPORARY(length);
    const Reg object = DFG_reg(base), to = DFG_reg(storage), result = length.reg;
    if (isDouble || mode.type == Array_Int32)
        SELF(speculate)(j, e);
    DFG_SCOPED value = DFGRegisterOperand_begin(j, isDouble ? DFG_SpeculateDouble : DFG_JSValue, e, mode.type == Array_Int32);
    const Reg v = DFG_reg(value);
    load32_mr(M, publicLength(to), result);
    if (isStorage)
        exitIf(j, ExitKind_Uncountable, branch32_cri(M, Above, result, TrustedImm(INT32_MAX - 1)));
    JumpList slow = { 0 };
    JumpList_append(M, &slow, branch32_crm(M, AboveOrEqual, result, vectorLength(to)));
    if (isDouble)
        storeDouble_fx(M, v, element(to, result));
    else
        store64_rx(M, v, isStorage ? storageElement(to, result) : element(to, result));
    add32_ir(M, TrustedImm(1), result);
    store32_rm(M, result, publicLength(to));
    if (isStorage)
        add32_im(M, TrustedImm(1), FIELD(to, ArrayStorage, numValuesInVector));
    boxInt32(M, result, result);
    SELF(addSlowPathGeneratorForCall)(j, &slow, isDouble ? (const void *)operationArrayPushDouble : (const void *)operationArrayPush, result, 3, (EmitArg[]){ ARG_PTR(realmOf(j, node)), ARG_REG(v), ARG_REG(object) });
    SELF(jsValueResult)(j, result, node);
}
/// Several elements go straight into the list if it has room for all, else into a scratch buffer for the operation. The stores are written once, for both.
static void pushMany(J *j, DFGNode *node, DFGArrayMode mode, uint32_t count)
{
    const bool isStorage = mode.type == Array_ArrayStorage, isDouble = mode.type == Array_Double, isSlowPut = mode.type == Array_SlowPutArrayStorage;
    DFG_OPERAND(base, SpeculateCell, childOf(j, node, 1));
    DFG_OPERAND(storage, Storage, childOf(j, node, 0));
    DFG_GPR_TEMPORARY(length);
    const Reg object = DFG_reg(base), to = DFG_reg(storage), result = length.reg;
    if (isDouble || mode.type == Array_Int32) {
        for (uint32_t i = 0; i < count; i++)
            SELF(speculate)(j, childOf(j, node, i + 2));
    }
    DFG_GPR_TEMPORARY(buffer);
    const Reg at = buffer.reg;
    EncodedJSValue *scratch = VM_scratchBufferForSize(j->vm, count * sizeof(EncodedJSValue))->values;
    if (!isSlowPut) {
        load32_mr(M, publicLength(to), result);
        if (isStorage)
            exitIf(j, ExitKind_Uncountable, branch32_cri(M, Above, result, TrustedImm(INT32_MAX - (int32_t)count)));
        move_rr(M, result, at);
        add32_ir(M, TrustedImm((int32_t)count), at);
        const Jump noRoom = branch32_crm(M, Above, at, vectorLength(to));
        store32_rm(M, at, publicLength(to));
        getEffectiveAddress_xr(M, isStorage ? storageElement(to, result) : element(to, result), at);
        if (isStorage)
            add32_im(M, TrustedImm((int32_t)count), FIELD(to, ArrayStorage, numValuesInVector));
        add32_ir(M, TrustedImm((int32_t)count), result);
        boxInt32(M, result, result);
        const Jump hasRoom = MacroAssembler_jump(M);
        Jump_link(M, noRoom);
        move_ir(M, TrustedImm((int64_t)(uintptr_t)scratch), at);
        Jump_link(M, hasRoom);
    } else
        move_ir(M, TrustedImm((int64_t)(uintptr_t)scratch), at);
    for (uint32_t i = 0; i < count; i++) {
        DFG_SCOPED value = DFGRegisterOperand_begin(j, isDouble ? DFG_SpeculateDouble : DFG_JSValue, childOf(j, node, i + 2), mode.type == Array_Int32 || mode.type == Array_Contiguous);
        const Reg v = DFG_reg(value);
        const Address place = { at, (int32_t)(i * sizeof(EncodedJSValue)) };
        if (isDouble)
            storeDouble_fm(M, v, place);
        else
            store64_rm(M, v, place);
        DFGRegisterOperand_use(&value);
    }
    const EmitArg arguments[] = { ARG_PTR(realmOf(j, node)), ARG_REG(object), ARG_REG(at), { .kind = Arg_Imm, .value = count } };
    if (isSlowPut) {
        DFGRegisterOperand_use(&base);
        DFGRegisterOperand_use(&storage);
        SELF(flushRegisters)(j);
        SELF(callOperation)(j, (const void *)operationArrayPushMultipleSlow, result, 4, arguments);
        SELF(jsValueResultUsed)(j, result, node);
        return;
    }
    const Jump done = branchPtr_cri(M, NotEqual, at, TrustedImm((int64_t)(uintptr_t)scratch));
    JumpList slow = { 0 };
    JumpList_append(M, &slow, MacroAssembler_jump(M));
    SELF(addSlowPathGeneratorForCall)(j, &slow, isDouble ? (const void *)operationArrayPushDoubleMultiple : (const void *)operationArrayPushMultiple, result, 4, arguments);
    DFGRegisterOperand_use(&base);
    DFGRegisterOperand_use(&storage);
    Jump_link(M, done);
    SELF(jsValueResultUsed)(j, result, node);
}
NODE(ArrayPush)
{
    const DFGArrayMode mode = DFGNode_arrayMode(node);
    const uint32_t count = node->children.list.count - 2;
    DFG_ASSERT(DFGArrayMode_isJSArray(mode));
    switch ((DFGArrayType)mode.type) {
    case Array_Int32: case Array_Contiguous: case Array_Double: case Array_ArrayStorage:
        (count == 1 ? pushOne(j, node, mode) : pushMany(j, node, mode, count));
        return;
    case Array_SlowPutArrayStorage:
        pushMany(j, node, mode, count);
        return;
    case Array_SelectUsingPredictions: case Array_SelectUsingArguments: case Array_Unprofiled: case Array_ForceExit: case Array_Generic: case Array_String: case Array_Undecided: case Array_DirectArguments:
    case Array_ScopedArguments: case Array_Int8Array: case Array_Int16Array: case Array_Int32Array: case Array_Uint8Array: case Array_Uint8ClampedArray: case Array_Uint16Array: case Array_Uint32Array:
    case Array_Float16Array: case Array_Float32Array: case Array_Float64Array: case Array_BigInt64Array: case Array_BigUint64Array: case Array_AnyTypedArray:
        break;
    }
    DFG_CRASH("Bad array mode type");
}

/// ArrayUnshift: the children of ArrayPush. In code only for one element in front of a list with none or one, else the operation moves them.
static void unshiftOne(J *j, DFGNode *node, DFGArrayMode mode)
{
    const DFGEdge e = childOf(j, node, 2);
    const bool isDouble = mode.type == Array_Double;
    DFG_OPERAND(base, SpeculateCell, childOf(j, node, 1));
    DFG_OPERAND(storage, Storage, childOf(j, node, 0));
    DFG_GPR_TEMPORARY(length);
    const Reg object = DFG_reg(base), to = DFG_reg(storage), result = length.reg;
    if (isDouble || mode.type == Array_Int32)
        SELF(speculate)(j, e);
    DFG_SCOPED value = DFGRegisterOperand_begin(j, isDouble ? DFG_SpeculateDouble : DFG_JSValue, e, !isDouble);
    const Reg v = DFG_reg(value);
    DFG_SCOPED temporary = isDouble ? DFGRegisterOperand_fprTemporary(j) : DFGRegisterOperand_temporary(j);
    const Reg existing = temporary.reg;
    const Address first = { to, 0 }, second = { to, sizeof(JSValue) };
    JumpList slow = { 0 };
    load32_mr(M, publicLength(to), result);
    JumpList_append(M, &slow, branch32_cri(M, AboveOrEqual, result, TrustedImm(2)));
    const Jump isEmpty = branchTest32_cri(M, Zero, result, TrustedImm(-1));
    JumpList_append(M, &slow, branch32_cmi(M, Below, vectorLength(to), TrustedImm(2)));
    if (isDouble) {
        loadDouble_mf(M, first, existing);
        JumpList_append(M, &slow, branchIfNaN(M, existing));
        storeDouble_fm(M, existing, second);
    } else {
        load64_mr(M, first, existing);
        JumpList_append(M, &slow, branchIfEmpty(M, existing));
        store64_rm(M, existing, second);
    }
    const Jump hadOne = MacroAssembler_jump(M);
    Jump_link(M, isEmpty);
    JumpList_append(M, &slow, branch32_cmi(M, Below, vectorLength(to), TrustedImm(1)));
    Jump_link(M, hadOne);
    (isDouble ? storeDouble_fm : store64_rm)(M, v, first);
    add32_ir(M, TrustedImm(1), result);
    store32_rm(M, result, publicLength(to));
    boxInt32(M, result, result);
    SELF(addSlowPathGeneratorForCall)(j, &slow, isDouble ? (const void *)operationArrayUnshiftDouble : (const void *)operationArrayUnshift, result, 3, (EmitArg[]){ ARG_PTR(realmOf(j, node)), ARG_REG(object), ARG_REG(v) });
    SELF(jsValueResult)(j, result, node);
}
static void unshiftMany(J *j, DFGNode *node, DFGArrayMode mode, uint32_t count)
{
    const bool isDouble = mode.type == Array_Double;
    DFG_OPERAND(base, SpeculateCell, childOf(j, node, 1));
    DFG_OPERAND(storage, Storage, childOf(j, node, 0));
    DFG_GPR_TEMPORARY(length);
    const Reg object = DFG_reg(base), result = length.reg;
    if (isDouble || mode.type == Array_Int32) {
        for (uint32_t i = 0; i < count; i++)
            SELF(speculate)(j, childOf(j, node, i + 2));
    }
    DFG_GPR_TEMPORARY(buffer);
    move_ir(M, TrustedImm((int64_t)(uintptr_t)VM_scratchBufferForSize(j->vm, count * sizeof(EncodedJSValue))->values), buffer.reg);
    for (uint32_t i = 0; i < count; i++) {
        DFG_SCOPED value = DFGRegisterOperand_begin(j, isDouble ? DFG_SpeculateDouble : DFG_JSValue, childOf(j, node, i + 2), !isDouble);
        (isDouble ? storeDouble_fm : store64_rm)(M, DFG_reg(value), (Address){ buffer.reg, (int32_t)(i * sizeof(EncodedJSValue)) });
        DFGRegisterOperand_use(&value);
    }
    DFGRegisterOperand_use(&base);
    DFGRegisterOperand_use(&storage);
    SELF(flushRegisters)(j);
    SELF(callOperation)(j, isDouble ? (const void *)operationArrayUnshiftDoubleMultiple : (const void *)operationArrayUnshiftMultiple, result, 4,
        (EmitArg[]){ ARG_PTR(realmOf(j, node)), ARG_REG(object), ARG_REG(buffer.reg), { .kind = Arg_Imm, .value = count } });
    SELF(jsValueResultUsed)(j, result, node);
}
NODE(ArrayUnshift)
{
    const DFGArrayMode mode = DFGNode_arrayMode(node);
    const uint32_t count = node->children.list.count - 2;
    DFG_ASSERT(DFGArrayMode_isJSArray(mode) && count);
    if (mode.type != Array_Int32 && mode.type != Array_Contiguous && mode.type != Array_Double)
        DFG_CRASH("Bad array mode");
    (count == 1 ? unshiftOne(j, node, mode) : unshiftMany(j, node, mode, count));
}

/// --- MultiGetByVal and MultiPutByVal: a place that has seen a few kinds of lists and views asks one after the other
typedef struct MultiByVal {
    J *j;
    DFGNode *node;
    DFGArrayMode mode;
    ArrayModes modes;
    Reg base, index, scratch, storage;
    JumpList done, bailout, slow, listUndefined, viewUndefined;
} MultiByVal;
static uint8_t indexingModeOf(J *j, ArrayModes one)
{
    static const uint8_t all[] = { IsArray | Int32Shape, IsArray | DoubleShape, IsArray | ContiguousShape, IsArray | Int32Shape | CopyOnWrite, IsArray | DoubleShape | CopyOnWrite, IsArray | ContiguousShape | CopyOnWrite };
    for (uint32_t i = 0; i < sizeof all; i++)
        if (one == asArrayModesIgnoringTypedArrays(all[i]))
            return all[i];
    DFG_CRASH("no list of a multi access");
}
static DFGArrayType viewTypeOf(J *j, ArrayModes one)
{
    switch (one) {
    case Int8ArrayMode: return Array_Int8Array;
    case Int16ArrayMode: return Array_Int16Array;
    case Int32ArrayMode: return Array_Int32Array;
    case Uint8ArrayMode: return Array_Uint8Array;
    case Uint8ClampedArrayMode: return Array_Uint8ClampedArray;
    case Uint16ArrayMode: return Array_Uint16Array;
    case Uint32ArrayMode: return Array_Uint32Array;
    case Float32ArrayMode: return Array_Float32Array;
    case Float64ArrayMode: return Array_Float64Array;
    }
    DFG_CRASH("no view of a multi access");
}
/// The lists: `forOne` writes what is done with an object of one indexing mode. `mask` says whether a literal that is still shared counts for its own.
static void forEachList(MultiByVal *m, uint8_t mask, void (*forOne)(MultiByVal *m, uint8_t indexing, const void *own), const void *own)
{
    J *j = m->j;
    if (!(m->modes & ALL_ARRAY_ARRAY_MODES))
        return;
    load8_mr(M, FIELD(m->base, JSCell, indexingTypeAndMisc), m->scratch);
    and32_ir(M, TrustedImm(mask), m->scratch);
    for (ArrayModes left = m->modes & ALL_ARRAY_ARRAY_MODES; left; left &= left - 1) {
        const uint8_t indexing = indexingModeOf(j, left & -left);
        const Jump notMatching = branch32_cri(M, NotEqual, m->scratch, TrustedImm(indexing));
        forOne(m, indexing, own);
        Jump_link(M, notMatching);
    }
}
/// The views: one check of the length for all of them, then `forOne` for each kind of element with the vector in `storage`.
static void forEachView(MultiByVal *m, JumpList *outside, void (*forOne)(MultiByVal *m, DFGArrayType type, const void *own), const void *own)
{
    J *j = m->j;
    const ArrayModes views = m->modes & ALL_TYPED_ARRAY_MODES;
    if (!views)
        return;
    const bool isSingle = !(views & (views - 1));
    uint8_t type = 0;
    if (isSingle) {
        type = DFG_toTypedArrayType(viewTypeOf(j, views));
        JumpList_append(M, &m->bailout, branch8_cmi(M, NotEqual, FIELD(m->base, JSCell, type), TrustedImm(type)));
    } else
        JumpList_append(M, &m->bailout, branchIfNotType(M, m->base, FirstTypedArrayType, LastTypedArrayTypeExcludingDataView));
    if (m->mode.mayBeResizable)
        loadTypedArrayLength(M, m->base, m->scratch, m->storage, m->scratch, type);
    else {
        if (!isNeverResizable(valueOf(j, childOf(j, m->node, 0))))
            SELF(speculationCheckJump)(j, ExitKind_UnexpectedResizableArrayBufferView, m->base, m->node, branchIfResizable(j, m->base));
        load64_mr(M, FIELD(m->base, JSArrayBufferView, length), m->scratch);
    }
    signExtend32To64_rr(M, m->index, m->storage);
    const Jump outOfBounds = branch64_crr(M, AboveOrEqual, m->storage, m->scratch);
    if (DFGArrayMode_isOutOfBounds(m->mode))
        JumpList_append(M, outside, outOfBounds);
    else
        exitIf(j, ExitKind_OutOfBounds, outOfBounds);
    load64_mr(M, FIELD(m->base, JSArrayBufferView, vector), m->storage);
    if (isSingle) {
        forOne(m, viewTypeOf(j, views), own);
        return;
    }
    load8_mr(M, FIELD(m->base, JSCell, type), m->scratch);
    for (ArrayModes left = views; left; left &= left - 1) {
        const DFGArrayType one = viewTypeOf(j, left & -left);
        const Jump notMatching = branch32_cri(M, NotEqual, m->scratch, TrustedImm(DFG_toTypedArrayType(one)));
        forOne(m, one, own);
        Jump_link(M, notMatching);
    }
}
typedef struct MultiGet { Reg result, fraction, pureNaN, int52Scratch; DFGNodeFlags format; } MultiGet;
static void multiGetFromList(MultiByVal *m, uint8_t indexing, const void *own)
{
    J *j = m->j;
    const MultiGet *g = own;
    const bool isDouble = indexing == (IsArray | DoubleShape), isSane = DFGArrayMode_isInBoundsSaneChain(m->mode), isInBounds = DFGArrayMode_isInBounds(m->mode);
    load64_mr(M, FIELD(m->base, JSObject, butterfly), m->storage);
    const Jump outOfBounds = branch32_crm(M, AboveOrEqual, m->index, publicLength(m->storage));
    const BaseIndex at = element(m->storage, m->index);
    JumpList *slow = DFGArrayMode_isOutOfBoundsSaneChain(m->mode) ? &m->listUndefined : &m->slow;
    DFG_ASSERT(isInBounds && !isSane || g->format == NodeResultJS || isInBounds && g->format == NodeResultDouble);
    if (isInBounds)
        exitIf(j, ExitKind_OutOfBounds, outOfBounds);
    else
        JumpList_append(M, slow, outOfBounds);
    if (isDouble) {
        loadDouble_xf(M, at, g->fraction);
        if (isInBounds && isSane) {
            if (g->format == NodeResultDouble)
                moveDoubleConditionallyDouble_cfffff(M, DoubleNotEqualOrUnordered, g->fraction, g->fraction, g->pureNaN, g->fraction, g->fraction);
            else {
                boxDouble(M, g->fraction, g->result);
                const Jump notHole = branchIfNotNaN(M, g->fraction);
                moveConstant(j, ValueUndefined, g->result);
                Jump_link(M, notHole);
            }
        } else {
            const Jump isHole = branchIfNaN(M, g->fraction);
            if (isInBounds)
                exitIf(j, ExitKind_LoadFromHole, isHole);
            else
                JumpList_append(M, slow, isHole);
            if (g->format == NodeResultInt52) {
                JumpList failure = { 0 };
                branchConvertDoubleToInt52(M, g->fraction, g->result, &failure, m->scratch, g->int52Scratch, false);
                SELF(speculationCheck)(j, ExitKind_Int52Overflow, m->base, NULL, &failure, NULL);
            } else {
                DFG_ASSERT(g->format != NodeResultInt32);
                if (g->format != NodeResultDouble)
                    boxDouble(M, g->fraction, g->result);
            }
        }
    } else {
        load64_xr(M, at, g->result);
        if (isInBounds && isSane) {
            const Jump notHole = branchIfNotEmpty(M, g->result);
            moveConstant(j, ValueUndefined, g->result);
            Jump_link(M, notHole);
        } else {
            const Jump isHole = branchIfEmpty(M, g->result);
            if (isInBounds)
                exitIf(j, ExitKind_LoadFromHole, isHole);
            else
                JumpList_append(M, slow, isHole);
            DFG_ASSERT(g->format == NodeResultJS || indexing == (IsArray | Int32Shape));
            if (g->format == NodeResultInt52)
                signExtend32To64_rr(M, g->result, g->result);
            else if (g->format == NodeResultInt32)
                zeroExtend32ToWord_rr(M, g->result, g->result);
        }
    }
    JumpList_append(M, &m->done, MacroAssembler_jump(M));
}
static void multiGetFromView(MultiByVal *m, DFGArrayType array, const void *own)
{
    J *j = m->j;
    const MultiGet *g = own;
    const ElementType type = elementTypeOf(j, array);
    const BaseIndex at = { m->storage, m->index, type.log, 0, 0 };
    if (type.kind == Element_Int) {
        const bool fits = type.log < 2 || type.isSigned;
        DFG_ASSERT(g->format != NodeResultDouble);
        loadInt(j, at, m->scratch, type);
        if (g->format == NodeResultInt52)
            (type.isSigned ? signExtend32To64_rr : zeroExtend32ToWord_rr)(M, m->scratch, g->result);
        else if (g->format == NodeResultInt32) {
            DFG_ASSERT(fits);
            zeroExtend32ToWord_rr(M, m->scratch, g->result);
        } else if (fits || isInt32Speculation(m->node->prediction)) {
            if (!fits)
                exitIf(j, ExitKind_Overflow, branch32_cri(M, LessThan, m->scratch, TrustedImm(0)));
            boxInt32(M, m->scratch, g->result);
        } else {
            convertUInt32ToDouble_rf(M, m->scratch, g->fraction);
            boxDouble(M, g->fraction, g->result);
        }
    } else {
        DFG_ASSERT(g->format == NodeResultJS || g->format == NodeResultDouble);
        if (type.log == 2) {
            loadFloat_xf(M, at, g->fraction);
            convertFloatToDouble_ff(M, g->fraction, g->fraction);
        } else
            loadDouble_xf(M, at, g->fraction);
        if (g->format != NodeResultDouble) {
            purifyNaN_ff(M, g->fraction, g->fraction);
            boxDouble(M, g->fraction, g->result);
        }
    }
    JumpList_append(M, &m->done, MacroAssembler_jump(M));
}
NODE(MultiGetByVal)
{
    MultiByVal m = { .j = j, .node = node, .mode = DFGNode_arrayMode(node), .modes = DFGNode_multiByValData(node)->arrayModes };
    const ArrayModes doubles = asArrayModesIgnoringTypedArrays(IsArray | DoubleShape);
    const DFGNodeFlags result = node->flags & NodeResultMask;
    MultiGet g = { .fraction = InvalidReg, .pureNaN = InvalidReg, .int52Scratch = InvalidReg, .format = result == NodeResultDouble || result == NodeResultInt52 || result == NodeResultInt32 ? result : NodeResultJS };
    DFG_OPERAND(base, SpeculateCell, childOf(j, node, 0));
    DFG_OPERAND(property, SpeculateStrictInt32, childOf(j, node, 1));
    m.base = DFG_reg(base), m.index = DFG_reg(property);
    DFG_GPR_TEMPORARY(scratch);
    DFG_GPR_TEMPORARY(storage);
    DFG_GPR_TEMPORARY(value);
    m.scratch = scratch.reg, m.storage = storage.reg, g.result = value.reg;
    DFG_MAYBE(fraction);
    if (g.format == NodeResultDouble || m.modes & (doubles | Float32ArrayMode | Float64ArrayMode | Uint32ArrayMode)) {
        fraction = DFGRegisterOperand_fprTemporary(j);
        g.fraction = fraction.reg;
    }
    DFG_MAYBE(pureNaN);
    if (g.format == NodeResultDouble && DFGArrayMode_isInBoundsSaneChain(m.mode) && m.modes & doubles) {
        pureNaN = DFGRegisterOperand_fprTemporary(j);
        g.pureNaN = pureNaN.reg;
        move64ToDouble_if(M, TrustedImm((int64_t)PNaN_BITS), g.pureNaN);
    }
    DFG_MAYBE(int52Scratch);
    if (g.format == NodeResultInt52 && m.modes & doubles) {
        int52Scratch = DFGRegisterOperand_fprTemporary(j);
        g.int52Scratch = int52Scratch.reg;
    }
    forEachList(&m, IsArray | IndexingShapeMask, multiGetFromList, &g);
    forEachView(&m, &m.viewUndefined, multiGetFromView, &g);
    JumpList_append(M, &m.bailout, MacroAssembler_jump(M));
    SELF(speculationCheck)(j, ExitKind_BadIndexingType, m.base, NULL, &m.bailout, NULL);
    if (m.listUndefined.size) {
        JumpList_link(M, &m.listUndefined);
        exitIf(j, ExitKind_NegativeIndex, branch32_cri(M, LessThan, m.index, TrustedImm(0)));
    }
    if (m.viewUndefined.size || m.listUndefined.size) {
        JumpList_link(M, &m.viewUndefined);
        moveConstant(j, ValueUndefined, g.result);
    }
    JumpList_link(M, &m.done);
    if (m.slow.size)
        slowGet(j, node, &m.slow, (const void *)operationGetByValObjectInt, g.result, m.base, m.index);
    if (g.format == NodeResultDouble)
        SELF(doubleResult)(j, g.fraction, node);
    else if (g.format == NodeResultInt52)
        SELF(strictInt52Result)(j, g.result, node);
    else if (g.format == NodeResultInt32)
        SELF(strictInt32Result)(j, g.result, node);
    else
        SELF(jsValueResult)(j, g.result, node);
}
typedef struct MultiPut { Reg value, boxed, fraction, floatScratch, length; } MultiPut;
static void multiPutToList(MultiByVal *m, uint8_t indexing, const void *own)
{
    J *j = m->j;
    const MultiPut *p = own;
    const BaseIndex at = element(m->storage, m->index);
    load64_mr(M, FIELD(m->base, JSObject, butterfly), m->storage);
    if (DFGArrayMode_isInBounds(m->mode))
        exitIf(j, ExitKind_OutOfBounds, branch32_crm(M, AboveOrEqual, m->index, publicLength(m->storage)));
    else {
        const Jump inBounds = branch32_crm(M, Below, m->index, publicLength(m->storage));
        const Jump outOfVector = branch32_crm(M, AboveOrEqual, m->index, vectorLength(m->storage));
        if (DFGArrayMode_isOutOfBounds(m->mode))
            JumpList_append(M, &m->slow, outOfVector);
        else
            exitIf(j, ExitKind_OutOfBounds, outOfVector);
        add32_irr(M, TrustedImm(1), m->index, p->length);
        store32_rm(M, p->length, publicLength(m->storage));
        Jump_link(M, inBounds);
    }
    if ((indexing & IndexingShapeMask) == DoubleShape)
        storeDouble_fx(M, p->fraction, at);
    else
        store64_rx(M, p->boxed, at);
    JumpList_append(M, &m->done, MacroAssembler_jump(M));
}
static void multiPutToView(MultiByVal *m, DFGArrayType array, const void *own)
{
    J *j = m->j;
    const MultiPut *p = own;
    const ElementType type = elementTypeOf(j, array);
    const BaseIndex at = { m->storage, m->index, type.log, 0, 0 };
    if (type.isClamped) {
        move_rr(M, p->value, m->scratch);
        clampIntegerToByte(j, m->scratch, false);
        store8_rx(M, m->scratch, at);
    } else if (type.kind == Element_Int)
        (type.log == 0 ? store8_rx : type.log == 1 ? store16_rx : store32_rx)(M, p->value, at);
    else if (type.log == 2) {
        convertDoubleToFloat_ff(M, p->fraction, p->floatScratch);
        storeFloat_fx(M, p->floatScratch, at);
    } else
        storeDouble_fx(M, p->fraction, at);
    JumpList_append(M, &m->done, MacroAssembler_jump(M));
}
NODE(MultiPutByVal)
{
    MultiByVal m = { .j = j, .node = node, .mode = DFGArrayMode_modeForPut(DFGNode_arrayMode(node)), .modes = DFGNode_multiByValData(node)->arrayModes };
    const bool hasLists = m.modes & ALL_ARRAY_ARRAY_MODES;
    MultiPut p = { .boxed = InvalidReg, .fraction = InvalidReg, .floatScratch = InvalidReg, .length = InvalidReg };
    DFG_OPERAND(base, SpeculateCell, childOf(j, node, 0));
    DFG_OPERAND(property, SpeculateStrictInt32, childOf(j, node, 1));
    DFG_OPERAND(value, SpeculateInt32, childOf(j, node, 2));
    m.base = DFG_reg(base), m.index = DFG_reg(property), p.value = DFG_reg(value);
    DFG_GPR_TEMPORARY(scratch);
    DFG_GPR_TEMPORARY(storage);
    m.scratch = scratch.reg, m.storage = storage.reg;
    DFG_MAYBE(length);
    if (hasLists && !DFGArrayMode_isInBounds(m.mode)) {
        length = DFGRegisterOperand_temporary(j);
        p.length = length.reg;
    }
    DFG_MAYBE(boxed);
    if (m.modes & (asArrayModesIgnoringTypedArrays(IsArray | Int32Shape) | asArrayModesIgnoringTypedArrays(IsArray | ContiguousShape)) || hasLists && DFGArrayMode_isOutOfBounds(m.mode)) {
        boxed = DFGRegisterOperand_temporary(j);
        p.boxed = boxed.reg;
        boxInt32(M, p.value, p.boxed);
    }
    DFG_MAYBE(fraction);
    if (m.modes & (asArrayModesIgnoringTypedArrays(IsArray | DoubleShape) | Float32ArrayMode | Float64ArrayMode)) {
        fraction = DFGRegisterOperand_fprTemporary(j);
        p.fraction = fraction.reg;
        convertInt32ToDouble_rf(M, p.value, p.fraction);
    }
    DFG_MAYBE(floatScratch);
    if (m.modes & Float32ArrayMode) {
        floatScratch = DFGRegisterOperand_fprTemporary(j);
        p.floatScratch = floatScratch.reg;
    }
    forEachList(&m, IndexingModeMask, multiPutToList, &p);
    forEachView(&m, &m.done, multiPutToView, &p);
    JumpList_append(M, &m.bailout, MacroAssembler_jump(M));
    SELF(speculationCheck)(j, ExitKind_BadIndexingType, m.base, NULL, &m.bailout, NULL);
    JumpList_link(M, &m.done);
    if (m.slow.size)
        slowPut(j, node, &m.slow, isStrict(node) ? (const void *)operationPutByValBeyondArrayBoundsStrict : (const void *)operationPutByValBeyondArrayBoundsSloppy, m.base, m.index, p.boxed);
    SELF(noResult)(j, node);
}

NODE(ArrayPop)
{
    const DFGArrayMode mode = DFGNode_arrayMode(node);
    DFG_ASSERT(DFGArrayMode_isJSArray(mode));
    DFG_OPERAND(base, SpeculateCell, node->children.child[0]);
    DFG_OPERAND(storage, Storage, node->children.child[1]);
    DFG_GPR_TEMPORARY(value);
    DFG_GPR_TEMPORARY(storageLength);
    DFG_FPR_TEMPORARY(fraction);
    const Reg object = DFG_reg(base), from = DFG_reg(storage), result = value.reg, length = storageLength.reg;
    JumpList slow = { 0 };
    load32_mr(M, publicLength(from), length);
    const Jump isZero = branchTest32_cri(M, Zero, length, TrustedImm(-1));
    switch ((DFGArrayType)mode.type) {
    case Array_Int32: case Array_Double: case Array_Contiguous:
        sub32_ir(M, TrustedImm(1), length);
        store32_rm(M, length, publicLength(from));
        if (mode.type == Array_Double) {
            loadDouble_xf(M, element(from, length), fraction.reg);
            store64_ix(M, TrustedImm(INT64_C(0x7ff8000000000000)), element(from, length));
            JumpList_append(M, &slow, branchIfNaN(M, fraction.reg));
            boxDouble(M, fraction.reg, result);
        } else {
            load64_xr(M, element(from, length), result);
            store64_ix(M, TrustedImm(ValueEmpty), element(from, length));
            JumpList_append(M, &slow, branchIfEmpty(M, result));
        }
        slowMove(j, isZero, ValueUndefined, result);
        SELF(addSlowPathGeneratorForCall)(j, &slow, (const void *)operationArrayPopAndRecoverLength, result, 2, (EmitArg[]){ ARG_PTR(realmOf(j, node)), ARG_REG(object) });
        break;
    case Array_ArrayStorage:
        JumpList_append(M, &slow, isZero);
        sub32_ir(M, TrustedImm(1), length);
        JumpList_append(M, &slow, branch32_crm(M, AboveOrEqual, length, vectorLength(from)));
        load64_xr(M, storageElement(from, length), result);
        JumpList_append(M, &slow, branchIfEmpty(M, result));
        store32_rm(M, length, publicLength(from));
        store64_ix(M, TrustedImm(ValueEmpty), storageElement(from, length));
        sub32_im(M, TrustedImm(1), FIELD(from, ArrayStorage, numValuesInVector));
        SELF(addSlowPathGeneratorForCall)(j, &slow, (const void *)operationArrayPop, result, 2, (EmitArg[]){ ARG_PTR(realmOf(j, node)), ARG_REG(object) });
        break;
    case Array_SelectUsingPredictions: case Array_SelectUsingArguments: case Array_Unprofiled: case Array_ForceExit: case Array_Generic: case Array_String: case Array_Undecided: case Array_SlowPutArrayStorage:
    case Array_DirectArguments: case Array_ScopedArguments: case Array_Int8Array: case Array_Int16Array: case Array_Int32Array: case Array_Uint8Array: case Array_Uint8ClampedArray: case Array_Uint16Array:
    case Array_Uint32Array: case Array_Float16Array: case Array_Float32Array: case Array_Float64Array: case Array_BigInt64Array: case Array_BigUint64Array: case Array_AnyTypedArray:
        DFG_CRASH("Bad array mode type");
    }
    SELF(jsValueResult)(j, result, node);
}

typedef struct EnumeratorLoop { Reg index, mode, enumerator, newIndex; Label increment; Jump done; } EnumeratorLoop;
/// The `prefix` of compileHasIndexedProperty for EnumeratorNextUpdateIndexAndMode: from one index to the next.
static void beginEnumeratorLoop(J *j, EnumeratorLoop *loop)
{
    move_rr(M, loop->index, loop->newIndex);
    const Jump isFirst = branchTest32_crr(M, Zero, loop->mode, loop->mode);
    loop->increment = MacroAssembler_label(M);
    add32_ir(M, TrustedImm(1), loop->newIndex);
    Jump_link(M, isFirst);
    loop->done = branch32_crm(M, AboveOrEqual, loop->newIndex, FIELD(loop->enumerator, JSPropertyNameEnumerator, indexedLength));
}
typedef struct HasIndexedData { DFGNode *node; const void *operation; Reg base, index, result; DFGSilentRegisterSavePlans plans; } HasIndexedData;
/// The stack stays aligned to 16 bytes: x64 pushes twice.
#if defined(__x86_64__) || defined(_M_X64)
static void saveIndex(J *j, Reg r) { push_r(M, r), push_r(M, r); }
static void restoreIndex(J *j, Reg r) { pop_r(M, r), pop_r(M, r); }
#else
static void saveIndex(J *j, Reg r) { pushToSave_r(M, r); }
static void restoreIndex(J *j, Reg r) { popToRestore_r(M, r); }
#endif
/// preserveIndexReg: the index is no value of a node, so the plans do not know it.
static void generateHasIndexedKeepingIndex(J *j, DFGSlowPathGenerator *self)
{
    HasIndexedData *d = self->data;
    JumpList_link(M, &self->from);
    saveIndex(j, d->index);
    SELF(silentSpill)(j, &d->plans);
    SELF(callOperationWithoutExceptionCheck)(j, d->operation, InvalidReg, 3, (EmitArg[]){ ARG_PTR(realmOf(j, d->node)), ARG_REG(d->base), ARG_REG(d->index) });
    GPRReg exception;
    const bool isOpen = SELF(tryHandleOrGetExceptionUnderSilentSpill)(j, &d->plans, d->operation, d->result, &exception);
    if (isOpen && exception == d->index)
        exception = InvalidReg;
    move_rr(M, returnValueGPR, d->result);
    SELF(silentFill)(j, &d->plans);
    restoreIndex(j, d->index);
    if (isOpen)
        SELF(exceptionCheck)(j, exception);
    Jump_linkTo(M, MacroAssembler_jump(M), self->to);
}
/// compileHasIndexedProperty: 0 or 1 in `result`, which may be the register of `index`, unless there is a loop: that keeps its index.
static void hasIndexedProperty(J *j, DFGNode *node, const void *operation, Reg index, Reg result, EnumeratorLoop *loop)
{
    const DFGArrayMode mode = DFGNode_arrayMode(node);
    const DFGEdge baseEdge = childOf(j, node, 0);
    DFG_OPERAND(base, SpeculateCell, baseEdge);
    const Reg object = DFG_reg(base);
    if (DFGEdge_useKind(baseEdge) == ObjectUse)
        SELF(speculateCellKind)(j, baseEdge, object, ObjectUse);
    JumpList slow = { 0 };
    switch ((DFGArrayType)mode.type) {
    case Array_Int32: case Array_Contiguous: case Array_Double: case Array_ArrayStorage: {
        const bool isDouble = mode.type == Array_Double, isStorage = mode.type == Array_ArrayStorage;
        DFG_OPERAND(storage, Storage, childOf(j, node, DFGNode_storageChildIndex(node)));
        DFG_SCOPED scratch = isDouble ? DFGRegisterOperand_fprTemporary(j) : DFGRegisterOperand_temporary(j);
        const Reg from = DFG_reg(storage);
        if (loop)
            beginEnumeratorLoop(j, loop);
        const Jump outside = branch32_crm(M, AboveOrEqual, index, isStorage ? vectorLength(from) : publicLength(from));
        if (DFGArrayMode_isInBounds(mode))
            exitIf(j, ExitKind_OutOfBounds, outside);
        else
            JumpList_append(M, &slow, outside);
        if (isDouble)
            loadDouble_xf(M, element(from, index), scratch.reg);
        else
            load64_xr(M, isStorage ? storageElement(from, index) : element(from, index), scratch.reg);
        if (DFGArrayMode_isInBoundsSaneChain(mode)) {
            if (isDouble)
                compareDouble_cffr(M, DoubleEqualAndOrdered, scratch.reg, scratch.reg, result);
            else
                compare64_crir(M, NotEqual, scratch.reg, TrustedImm(ValueEmpty), result);
            break;
        }
        const Jump isHole = isDouble ? branchIfNaN(M, scratch.reg) : branchIfEmpty(M, scratch.reg);
        if (DFGArrayMode_isInBounds(mode))
            exitIf(j, ExitKind_LoadFromHole, isHole);
        else
            JumpList_append(M, &slow, isHole);
        move32_ir(M, TrustedImm(1), result);
        break;
    }
    case Array_SelectUsingPredictions: case Array_SelectUsingArguments: case Array_Unprofiled: case Array_ForceExit: case Array_Generic: case Array_String: case Array_Undecided: case Array_SlowPutArrayStorage:
    case Array_DirectArguments: case Array_ScopedArguments: case Array_Int8Array: case Array_Int16Array: case Array_Int32Array: case Array_Uint8Array: case Array_Uint8ClampedArray: case Array_Uint16Array:
    case Array_Uint32Array: case Array_Float16Array: case Array_Float32Array: case Array_Float64Array: case Array_BigInt64Array: case Array_BigUint64Array: case Array_AnyTypedArray:
        if (loop)
            beginEnumeratorLoop(j, loop);
        JumpList_append(M, &slow, MacroAssembler_jump(M));
        break;
    }
    if (loop && slow.size) {
        HasIndexedData *d = Arena_allocate(j->graph->arena, sizeof *d);
        *d = (HasIndexedData){ .node = node, .operation = operation, .base = object, .index = index, .result = result };
        SELF(silentSavePlans)(j, &d->plans, result);
        DFGSlowPathGenerator **at = j->lastSlowPath;
        SELF(addSlowPathGenerator)(j, generateHasIndexedKeepingIndex, d);
        (*at)->from = slow;
        (*at)->to = MacroAssembler_label(M);
    } else if (slow.size)
        SELF(addSlowPathGeneratorForCall)(j, &slow, operation, result, 3, (EmitArg[]){ ARG_PTR(realmOf(j, node)), ARG_REG(object), ARG_REG(index) });
}
static void hasIndexedPropertyWithCache(J *j, DFGNode *node)
{
    const DFGEdge baseEdge = childOf(j, node, 0), keyEdge = childOf(j, node, 1);
    DFG_OPERAND(base, SpeculateCell, baseEdge);
    DFG_OPERAND_MANUAL(property, JSValue, keyEdge);
    const Reg object = DFG_reg(base), key = DFG_reg(property);
    if (DFGEdge_useKind(baseEdge) == ObjectUse)
        SELF(speculateCellKind)(j, baseEdge, object, ObjectUse);
    SELF(speculate)(j, keyEdge);
    SELF(flushRegisters)(j);
    DFG_GPR_FLUSHED_CALL_RESULT(result);
    SELF(emitCacheByVal)(j, AccessType_InByVal, result.reg, 2, (GPRReg[]){ object, key }, false, SpecInt32Only);
    SELF(blessedBooleanResult)(j, result.reg, node);
}
NODE(HasIndexedProperty)
{
    const DFGArrayMode mode = DFGNode_arrayMode(node);
    if (mode.type != Array_Int32 && mode.type != Array_Contiguous && mode.type != Array_Double && mode.type != Array_ArrayStorage) {
        hasIndexedPropertyWithCache(j, node);
        return;
    }
    DFG_OPERAND(index, SpeculateStrictInt32, childOf(j, node, 1));
    const Reg i = DFG_reg(index);
    DFG_GPR_REUSE(result, index);
    hasIndexedProperty(j, node, (const void *)operationHasIndexedProperty, i, result.reg, NULL);
    SELF(unblessedBooleanResult)(j, result.reg, node);
}

/// Enumerators: `for (name in object)`.
#define ENUMERATOR(base, field) FIELD(base, JSPropertyNameEnumerator, field)
enum { ArrayWithUndecided = IsArray | UndecidedShape, IndexingTypeMask = IndexingModeMask | MayHaveIndexedAccessors };
JSPropertyNameEnumerator *VM_emptyPropertyNameEnumerator(VM *vm);
JSString *VM_sentinelString(VM *vm);
enum { IndexedMode = JSPropertyNameEnumerator_IndexedMode, GenericMode = JSPropertyNameEnumerator_GenericMode, OwnStructureMode = JSPropertyNameEnumerator_OwnStructureMode, enumerationModeMask = IndexedMode | GenericMode | OwnStructureMode };

NODE(GetPropertyEnumerator)
{
    const DFGEdge edge = node->children.child[0];
    const DFGUseKind use = DFGEdge_useKind(edge);
    if (use != CellUse && use != CellOrOtherUse) {
        DFG_OPERAND(base, JSValue, edge);
        const Reg from = DFG_reg(base);
        SELF(flushRegisters)(j);
        DFG_GPR_FLUSHED_CALL_RESULT(result);
        SELF(callOperation)(j, (const void *)operationGetPropertyEnumerator, result.reg, 2, (EmitArg[]){ ARG_PTR(realmOf(j, node)), ARG_REG(from) });
        SELF(cellResult)(j, result.reg, node);
        return;
    }
    DFG_OPERAND_MANUAL(base, JSValue, edge);
    DFG_GPR_TEMPORARY(result);
    const Reg from = DFG_reg(base), to = result.reg;
    SELF(speculate)(j, edge);
    if (!j->compileOkay)
        return;
    JumpList slow = { 0 }, done = { 0 };
    if (use == CellOrOtherUse) {
        const Jump notOther = branchIfNotOther(M, from, to);
        moveConstant(j, JSValue_fromCell((JSCell *)VM_emptyPropertyNameEnumerator(j->vm)), to);
        JumpList_append(M, &done, MacroAssembler_jump(M));
        Jump_link(M, notOther);
    }
    _Static_assert(NoIndexingShape < ArrayWithUndecided && IsArray < ArrayWithUndecided && UndecidedShape < ArrayWithUndecided && Int32Shape > ArrayWithUndecided, "no elements up to here");
    const DFGAbstractValue *value = valueOf(j, edge);
    Structure *only = NULL;
    StructureRareData *rareData = NULL;
    bool hasNoElements = false;
    if (value->type && !(value->type & ~SpecObject) && DFGStructureAbstractValue_isFinite(&value->structure)) {
        const uint32_t count = DFGStructureAbstractValue_size(&value->structure);
        hasNoElements = true;
        for (uint32_t i = 0; i < count; i++)
            hasNoElements &= Structure_indexingType(DFGStructureAbstractValue_at(&value->structure, i)) <= ArrayWithUndecided;
        if (count == 1) {
            only = DFGStructureAbstractValue_at(&value->structure, 0);
            rareData = Structure_tryRareData(only);
        }
    }
    if (!hasNoElements) {
        load8_mr(M, FIELD(from, JSCell, indexingTypeAndMisc), to);
        and32_ir(M, TrustedImm(IndexingTypeMask), to);
        JumpList_append(M, &slow, branch32_cri(M, Above, to, TrustedImm(ArrayWithUndecided)));
    }
    if (rareData)
        moveConstant(j, DFGGraph_freeze(j->graph, JSValue_fromCell((JSCell *)rareData))->value, to);
    else {
        if (only)
            moveConstant(j, JSValue_fromCell((JSCell *)only), to);
        else
            emitLoadStructure(M, from, to);
        load64_mr(M, FIELD(to, Structure, previousOrRareData), to);
        JumpList_append(M, &slow, branchTest64_crr(M, Zero, to, to));
        JumpList_append(M, &slow, branch8_cmi(M, Equal, FIELD(to, JSCell, type), TrustedImm(StructureType)));
    }
    load64_mr(M, FIELD(to, StructureRareData, cachedPropertyNameEnumeratorAndFlag), to);
    JumpList_append(M, &slow, branchTest64_crr(M, Zero, to, to));
    JumpList_append(M, &slow, branchTest64_cri(M, NonZero, to, TrustedImm(1)));
    JumpList_append(M, &done, MacroAssembler_jump(M));
    JumpList_link(M, &slow);
    SELF(callOperationWithSilentSpill)(j, NULL, (const void *)operationGetPropertyEnumeratorCell, to, 2, (EmitArg[]){ ARG_PTR(realmOf(j, node)), ARG_REG(from) });
    JumpList_link(M, &done);
    SELF(cellResult)(j, to, node);
}

static void indexAndModeResult(J *j, DFGNode *node, Reg index, Reg mode)
{
    SELF(useChildren)(j, node);
    SELF(strictInt32TupleResultWithoutUsingChildren)(j, index, node, 0);
    SELF(strictInt32TupleResultWithoutUsingChildren)(j, mode, node, 1);
}
/// moveConditionallyTest32(Zero, mode, -1, index) and 1: 0 for the first name, else the next index.
static void advanceIndex(J *j, Reg index, Reg mode, Reg to)
{
    add32_irr(M, TrustedImm(1), index, to);
    const Jump isNotFirst = branchTest32_crr(M, NonZero, mode, mode);
    move_rr(M, index, to);
    Jump_link(M, isNotFirst);
}
static void callNextUpdate(J *j, DFGNode *node, Reg base, Reg index, Reg mode, Reg enumerator, Reg newIndex, Reg newMode)
{
    SELF(callOperationWithoutExceptionCheck)(j, (const void *)operationEnumeratorNextUpdateIndexAndMode, InvalidReg, 5,
        (EmitArg[]){ ARG_PTR(realmOf(j, node)), ARG_REG(base), ARG_REG(index), ARG_REG(mode), ARG_REG(enumerator) });
    setupResults(M, newIndex, newMode);
    SELF(exceptionCheck)(j, InvalidReg);
}
NODE(EnumeratorNextUpdateIndexAndMode)
{
    const DFGEdge baseEdge = childOf(j, node, 0);
    const uint32_t seenModes = (uint32_t)node->opInfo2;
    DFG_OPERAND(indexOperand, SpeculateStrictInt32, childOf(j, node, 1));
    DFG_OPERAND(modeOperand, SpeculateStrictInt32, childOf(j, node, 2));
    DFG_OPERAND(enumeratorOperand, SpeculateCell, childOf(j, node, 3));
    const Reg index = DFG_reg(indexOperand), mode = DFG_reg(modeOperand), enumerator = DFG_reg(enumeratorOperand);
    if (seenModes == IndexedMode) {
        DFG_GPR_REUSE(newIndex, indexOperand);
        DFG_GPR_TEMPORARY(newMode);
        exitIf(j, ExitKind_BadCache, branch32_cmi(M, NotEqual, ENUMERATOR(enumerator, endGenericPropertyIndex), TrustedImm(0)));
        EnumeratorLoop loop = { .index = index, .mode = mode, .enumerator = enumerator, .newIndex = newIndex.reg };
        hasIndexedProperty(j, node, (const void *)operationHasEnumerableIndexedProperty, newIndex.reg, newMode.reg, &loop);
        Jump_linkTo(M, branchTest32_crr(M, Zero, newMode.reg, newMode.reg), loop.increment);
        Jump_link(M, loop.done);
        if (SELF(tupleData)(j, node, 1)->refCount)
            move32_ir(M, TrustedImm(IndexedMode), newMode.reg);
        indexAndModeResult(j, node, newIndex.reg, newMode.reg);
        return;
    }
    if (seenModes == OwnStructureMode && DFGEdge_useKind(baseEdge) == CellUse) {
        DFG_OPERAND(base, SpeculateCell, baseEdge);
        const Reg object = DFG_reg(base);
        DFG_GPR_TEMPORARY(newIndex);
        DFG_GPR_REUSE(newMode, modeOperand);
        load32_mr(M, FIELD(object, JSCell, structureID), newIndex.reg);
        exitIf(j, ExitKind_BadCache, branch32_crm(M, NotEqual, newIndex.reg, ENUMERATOR(enumerator, cachedStructureIDForNames)));
        load32_mr(M, ENUMERATOR(enumerator, flags), newIndex.reg);
        and32_ir(M, TrustedImm(enumerationModeMask), newIndex.reg);
        exitIf(j, ExitKind_BadCache, branch32_cri(M, NotEqual, newIndex.reg, TrustedImm(OwnStructureMode)));
        advanceIndex(j, index, mode, newIndex.reg);
        if (SELF(tupleData)(j, node, 1)->refCount)
            move32_ir(M, TrustedImm(OwnStructureMode), newMode.reg);
        indexAndModeResult(j, node, newIndex.reg, newMode.reg);
        return;
    }
    DFG_OPERAND(base, JSValue, baseEdge);
    const Reg object = DFG_reg(base);
    if (seenModes & OwnStructureMode) {
        DFG_GPR_TEMPORARY(newIndex);
        DFG_GPR_REUSE(newMode, modeOperand);
        SELF(flushRegisters)(j);
        JumpList slow = { 0 };
        load32_mr(M, ENUMERATOR(enumerator, flags), newIndex.reg);
        and32_ir(M, TrustedImm(IndexedMode | OwnStructureMode), newIndex.reg);
        JumpList_append(M, &slow, branch32_cri(M, NotEqual, newIndex.reg, TrustedImm(OwnStructureMode)));
        if (SELF(needsTypeCheck)(j, baseEdge, SpecCell))
            JumpList_append(M, &slow, branchIfNotCell(M, object));
        load32_mr(M, FIELD(object, JSCell, structureID), newIndex.reg);
        JumpList_append(M, &slow, branch32_crm(M, NotEqual, newIndex.reg, ENUMERATOR(enumerator, cachedStructureIDForNames)));
        advanceIndex(j, index, mode, newIndex.reg);
        const Jump hasNoGenericNames = branchTest32_cmi(M, Zero, ENUMERATOR(enumerator, flags), TrustedImm(GenericMode));
        JumpList_append(M, &slow, branch32_crm(M, AboveOrEqual, newIndex.reg, ENUMERATOR(enumerator, endStructurePropertyIndex)));
        Jump_link(M, hasNoGenericNames);
        move32_ir(M, TrustedImm(OwnStructureMode), newMode.reg);
        const Jump done = MacroAssembler_jump(M);
        JumpList_link(M, &slow);
        callNextUpdate(j, node, object, index, mode, enumerator, newIndex.reg, newMode.reg);
        Jump_link(M, done);
        indexAndModeResult(j, node, newIndex.reg, newMode.reg);
        return;
    }
    SELF(flushRegisters)(j);
    DFG_GPR_FLUSHED_CALL_RESULT(newIndex);
    DFG_GPR_SPECIFIC(newMode, returnValueGPR2);
    callNextUpdate(j, node, object, index, mode, enumerator, newIndex.reg, newMode.reg);
    indexAndModeResult(j, node, newIndex.reg, newMode.reg);
}
NODE(EnumeratorNextUpdatePropertyName)
{
    DFG_OPERAND(indexOperand, SpeculateStrictInt32, node->children.child[0]);
    DFG_OPERAND(modeOperand, SpeculateStrictInt32, node->children.child[1]);
    DFG_OPERAND(enumeratorOperand, SpeculateCell, node->children.child[2]);
    const Reg index = DFG_reg(indexOperand), mode = DFG_reg(modeOperand), enumerator = DFG_reg(enumeratorOperand);
    DFG_GPR_TEMPORARY(result);
    SELF(flushRegisters)(j);
    JumpList done = { 0 };
    if (node->opInfo2 & (OwnStructureMode | GenericMode)) {
        const Jump isIndex = branchTest32_cri(M, NonZero, mode, TrustedImm(IndexedMode));
        const Jump outside = branch32_crm(M, AboveOrEqual, index, ENUMERATOR(enumerator, endGenericPropertyIndex));
        load64_mr(M, ENUMERATOR(enumerator, cachedPropertyNamesVector), result.reg);
        load64_xr(M, element(result.reg, index), result.reg);
        JumpList_append(M, &done, MacroAssembler_jump(M));
        Jump_link(M, outside);
        moveConstant(j, JSValue_fromCell((JSCell *)VM_sentinelString(j->vm)), result.reg);
        JumpList_append(M, &done, MacroAssembler_jump(M));
        Jump_link(M, isIndex);
    }
    SELF(callOperation)(j, (const void *)operationEnumeratorNextUpdatePropertyName, result.reg, 4, (EmitArg[]){ ARG_PTR(realmOf(j, node)), ARG_REG(index), ARG_REG(mode), ARG_REG(enumerator) });
    JumpList_link(M, &done);
    SELF(cellResult)(j, result.reg, node);
}

static void enumeratorHasProperty(J *j, DFGNode *node, const void *operation)
{
    const DFGEdge baseEdge = childOf(j, node, 0);
    DFG_SCOPED base = DFGRegisterOperand_begin(j, DFG_isCell(DFGEdge_useKind(baseEdge)) ? DFG_SpeculateCell : DFG_JSValue, baseEdge, false);
    DFG_OPERAND(nameOperand, JSValue, childOf(j, node, 1));
    DFG_OPERAND(indexOperand, SpeculateStrictInt32, childOf(j, node, 2));
    DFG_OPERAND(modeOperand, SpeculateStrictInt32, childOf(j, node, 3));
    DFG_OPERAND(enumeratorOperand, SpeculateCell, childOf(j, node, 4));
    const Reg object = DFG_reg(base), name = DFG_reg(nameOperand), index = DFG_reg(indexOperand), mode = DFG_reg(modeOperand), enumerator = DFG_reg(enumeratorOperand);
    SELF(flushRegisters)(j);
    DFG_GPR_TEMPORARY(result);
    JumpList slow = { 0 };
    if (valueOf(j, baseEdge)->type & ~SpecCell)
        JumpList_append(M, &slow, branchIfNotCell(M, object));
    JumpList_append(M, &slow, branchTest32_cri(M, Zero, mode, TrustedImm(OwnStructureMode)));
    load32_mr(M, FIELD(object, JSCell, structureID), result.reg);
    JumpList_append(M, &slow, branch32_crm(M, NotEqual, result.reg, ENUMERATOR(enumerator, cachedStructureIDForNames)));
    moveConstant(j, ValueTrue, result.reg);
    const Jump done = MacroAssembler_jump(M);
    JumpList_link(M, &slow);
    SELF(callOperation)(j, operation, result.reg, 5, (EmitArg[]){ ARG_PTR(realmOf(j, node)), ARG_REG(object), ARG_REG(name), ARG_REG(index), ARG_REG(mode) });
    Jump_link(M, done);
    SELF(blessedBooleanResult)(j, result.reg, node);
}
NODE(EnumeratorInByVal) { enumeratorHasProperty(j, node, (const void *)operationEnumeratorInByVal); }
NODE(EnumeratorHasOwnProperty) { enumeratorHasProperty(j, node, (const void *)operationEnumeratorHasOwnProperty); }

/// The place of name `index` of the object's own structure: inside the object, then `outside` is linked and `scratch` becomes the distance from the first one in the butterfly.
static BaseIndex inlineSlot(Reg object, Reg index) { return (BaseIndex){ object, index, TimesEight, sizeof(JSObject), 0 }; }
static BaseIndex outOfLineSlot(J *j, Reg storage, Reg index, Reg enumerator, Reg scratch)
{
    move_rr(M, index, scratch);
    sub32_mr(M, ENUMERATOR(enumerator, cachedInlineCapacity), scratch);
    neg32_r(M, scratch);
    signExtend32To64_rr(M, scratch, scratch);
    return (BaseIndex){ storage, scratch, TimesEight, -(int32_t)(sizeof(IndexingHeader) + sizeof(JSValue)), 0 };
}
static void writeEnumeratorGet(J *j, DFGNode *node, GetPrefix *p, bool needsFlush, DFGRegisterOperand *holder)
{
    const DFGEdge baseEdge = childOf(j, node, 0), storageEdge = childOf(j, node, 2);
    const bool hasButterfly = storageEdge.word && !DFGArrayMode_isSomeTypedArrayView(DFGNode_arrayMode(node));
    DFG_SCOPED storage = hasButterfly ? DFGRegisterOperand_begin(j, DFG_Storage, storageEdge, false) : DFGRegisterOperand_temporary(j);
    DFG_OPERAND(indexOperand, SpeculateStrictInt32, childOf(j, node, 3));
    DFG_OPERAND(modeOperand, SpeculateStrictInt32, childOf(j, node, 4));
    DFG_OPERAND(enumeratorOperand, SpeculateCell, childOf(j, node, 5));
    const Reg index = p->index = DFG_reg(indexOperand), mode = DFG_reg(modeOperand), enumerator = p->enumerator = DFG_reg(enumeratorOperand), butterfly = DFG_reg(storage), object = p->base;
    DFG_GPR_TEMPORARY(scratch);
    if (needsFlush)
        SELF(flushRegisters)(j);
    *holder = needsFlush ? DFGRegisterOperand_specific(j, returnValueGPR) : DFGRegisterOperand_temporary(j);
    const Reg result = holder->reg;
    JumpList notNamed = { 0 };
    JumpList *generic = DFGEdge_node(childOf(j, node, 1)) == DFGEdge_node(childOf(j, node, 3)) ? &p->recover : &notNamed;
    JumpList_append(M, &notNamed, branchTest32_cri(M, NonZero, mode, TrustedImm(IndexedMode | GenericMode)));
    if (valueOf(j, baseEdge)->type & ~SpecCell)
        JumpList_append(M, generic, branchIfNotCell(M, object));
    load32_mr(M, FIELD(object, JSCell, structureID), scratch.reg);
    JumpList_append(M, generic, branch32_crm(M, NotEqual, scratch.reg, ENUMERATOR(enumerator, cachedStructureIDForNamesAndOffsets)));
    const Jump outside = branch32_crm(M, AboveOrEqual, index, ENUMERATOR(enumerator, cachedInlineCapacity));
    load64_xr(M, inlineSlot(object, index), result);
    JumpList_append(M, &p->done, MacroAssembler_jump(M));
    Jump_link(M, outside);
    const BaseIndex slot = outOfLineSlot(j, butterfly, index, enumerator, scratch.reg);
    if (!hasButterfly)
        load64_mr(M, FIELD(object, JSObject, butterfly), butterfly);
    load64_xr(M, slot, result);
    JumpList_append(M, &p->done, MacroAssembler_jump(M));
    JumpList_link(M, &notNamed);
}
/// The operand of the base in EnumeratorGetByVal and EnumeratorPutByVal: Fixup may have picked a narrower kind than CellUse.
static DFGRegisterOperand beginEnumeratorBase(J *j, DFGEdge edge)
{
    const bool isCell = DFG_isCell(DFGEdge_useKind(edge));
    DFGRegisterOperand base = DFGRegisterOperand_begin(j, isCell ? DFG_SpeculateCell : DFG_JSValue, edge, isCell);
    if (isCell)
        SELF(speculate)(j, edge);
    DFGRegisterOperand_reg(&base);
    return base;
}
NODE(EnumeratorGetByVal)
{
    DFG_SCOPED base = beginEnumeratorBase(j, childOf(j, node, 0));
    GetPrefix prefix = { .write = writeEnumeratorGet, .base = base.reg, .result = InvalidReg };
    getByVal(j, node, &prefix);
    if (!j->compileOkay || prefix.result == InvalidReg)
        return;
    if (prefix.recover.size)
        SELF(addSlowPathGeneratorForCall)(j, &prefix.recover, (const void *)operationEnumeratorRecoverNameAndGetByVal, prefix.result, 4,
            (EmitArg[]){ ARG_PTR(realmOf(j, node)), ARG_REG(prefix.base), ARG_REG(prefix.index), ARG_REG(prefix.enumerator) });
    JumpList_link(M, &prefix.done);
}
NODE(EnumeratorPutByVal)
{
    const DFGEdge baseEdge = childOf(j, node, 0), nameEdge = childOf(j, node, 1);
    DFG_SCOPED base = beginEnumeratorBase(j, baseEdge);
    DFG_OPERAND(nameOperand, JSValue, nameEdge);
    DFG_OPERAND(valueOperand, JSValue, childOf(j, node, 2));
    DFG_OPERAND(indexOperand, SpeculateStrictInt32, childOf(j, node, 4));
    DFG_OPERAND(modeOperand, SpeculateStrictInt32, childOf(j, node, 5));
    DFG_OPERAND(enumeratorOperand, SpeculateCell, childOf(j, node, 6));
    const Reg object = base.reg, name = DFG_reg(nameOperand), value = DFG_reg(valueOperand), index = DFG_reg(indexOperand), mode = DFG_reg(modeOperand), enumerator = DFG_reg(enumeratorOperand);
    DFG_GPR_TEMPORARY(scratch);
    DFG_GPR_TEMPORARY(storage);
    if (!j->compileOkay)
        return;
    SELF(flushRegisters)(j);
    JumpList notNamed = { 0 }, recover = { 0 }, done = { 0 };
    JumpList *generic = DFGEdge_node(nameEdge) == DFGEdge_node(childOf(j, node, 4)) ? &recover : &notNamed;
    JumpList_append(M, &notNamed, branchTest32_cri(M, NonZero, mode, TrustedImm(IndexedMode | GenericMode)));
    if (valueOf(j, baseEdge)->type & ~SpecCell)
        JumpList_append(M, generic, branchIfNotCell(M, object));
    load32_mr(M, FIELD(object, JSCell, structureID), scratch.reg);
    JumpList_append(M, generic, branch32_crm(M, NotEqual, scratch.reg, ENUMERATOR(enumerator, cachedStructureIDForNamesAndOffsets)));
    emitNonNullDecodeZeroExtendedStructureID(M, scratch.reg, scratch.reg);
    JumpList_append(M, generic, branchTest32_cmi(M, NonZero, FIELD(scratch.reg, Structure, bitField), TrustedImm(Structure_hasReadOnlyOrGetterSetterPropertiesExcludingProto | Structure_isWatchingReplacement)));
    const Jump outside = branch32_crm(M, AboveOrEqual, index, ENUMERATOR(enumerator, cachedInlineCapacity));
    store64_rx(M, value, inlineSlot(object, index));
    JumpList_append(M, &done, MacroAssembler_jump(M));
    Jump_link(M, outside);
    const BaseIndex slot = outOfLineSlot(j, storage.reg, index, enumerator, scratch.reg);
    load64_mr(M, FIELD(object, JSObject, butterfly), storage.reg);
    store64_rx(M, value, slot);
    JumpList_append(M, &done, MacroAssembler_jump(M));
    JumpList_link(M, &notNamed);
    SELF(emitCacheByVal)(j, isStrict(node) ? AccessType_PutByValStrict : AccessType_PutByValSloppy, InvalidReg, 3, (GPRReg[]){ object, name, value }, valueOf(j, baseEdge)->type & ~SpecCell, valueOf(j, nameEdge)->type);
    if (recover.size)
        SELF(addSlowPathGeneratorForCall)(j, &recover, (const void *)operationEnumeratorRecoverNameAndPutByVal, InvalidReg, 6,
            (EmitArg[]){ ARG_PTR(realmOf(j, node)), ARG_REG(object), ARG_REG(value), { .kind = Arg_BigImm, .value = isStrict(node) }, ARG_REG(index), ARG_REG(enumerator) });
    JumpList_link(M, &done);
    SELF(noResult)(j, node);
}

/// DirectArguments whose place is known: DFGNode.capturedArgumentsOffset() is the first opInfo.
NODE(GetFromArguments)
{
    DFG_OPERAND(arguments, SpeculateCell, node->children.child[0]);
    DFG_GPR_TEMPORARY(result);
    const Reg from = DFG_reg(arguments);
    load64_mr(M, (Address){ from, (int32_t)(offsetof(DirectArguments, storage) + (uint32_t)node->opInfo * sizeof(JSValue)) }, result.reg);
    SELF(jsValueResult)(j, result.reg, node);
}
NODE(PutToArguments)
{
    DFG_OPERAND(arguments, SpeculateCell, node->children.child[0]);
    DFG_OPERAND(value, JSValue, node->children.child[1]);
    const Reg to = DFG_reg(arguments), v = DFG_reg(value);
    store64_rm(M, v, (Address){ to, (int32_t)(offsetof(DirectArguments, storage) + (uint32_t)node->opInfo * sizeof(JSValue)) });
    SELF(noResult)(j, node);
}

/// JSArray::shiftThreshold. JavaScriptCore's number stands in a closed file, this one is ours and decides about speed only. Measured in instructions (x64, -O2, median of 21 lists that are emptied by
/// half): the operation for elements takes 127 + 2.75 for each one, operationArrayShift 811 once the list has the form ArrayStorage. They meet at 248.
enum { shiftThreshold = 248 };
NODE(ArrayShift)
{
    const DFGArrayMode mode = DFGNode_arrayMode(node);
    const void *operation = NULL;
    switch ((DFGArrayType)mode.type) {
    case Array_Int32: operation = (const void *)operationArrayShiftElementsInt32; break;
    case Array_Contiguous: operation = (const void *)operationArrayShiftElementsContiguous; break;
    case Array_Double: operation = (const void *)operationArrayShiftElementsDouble; break;
    case Array_SelectUsingPredictions: case Array_SelectUsingArguments: case Array_Unprofiled: case Array_ForceExit: case Array_Generic: case Array_String: case Array_Undecided: case Array_ArrayStorage:
    case Array_SlowPutArrayStorage: case Array_DirectArguments: case Array_ScopedArguments: case Array_Int8Array: case Array_Int16Array: case Array_Int32Array: case Array_Uint8Array: case Array_Uint8ClampedArray:
    case Array_Uint16Array: case Array_Uint32Array: case Array_Float16Array: case Array_Float32Array: case Array_Float64Array: case Array_BigInt64Array: case Array_BigUint64Array: case Array_AnyTypedArray:
        DFG_CRASH("Bad array mode");
    }
    const bool isDouble = mode.type == Array_Double;
    DFG_OPERAND(base, SpeculateCell, node->children.child[0]);
    DFG_OPERAND(storage, Storage, node->children.child[1]);
    const Reg object = DFG_reg(base), from = DFG_reg(storage);
    DFG_GPR_TEMPORARY(value);
    DFG_GPR_TEMPORARY(length);
    DFG_MAYBE(fraction);
    if (isDouble)
        fraction = DFGRegisterOperand_fprTemporary(j);
    const Address first = { from, 0 };
    JumpList slow = { 0 }, done = { 0 };
    load32_mr(M, publicLength(from), length.reg);
    const Jump isEmpty = branchTest32_crr(M, Zero, length.reg, length.reg), notOne = branch32_cri(M, NotEqual, length.reg, TrustedImm(1));
    if (isDouble) {
        loadDouble_mf(M, first, fraction.reg);
        JumpList_append(M, &slow, branchIfNaN(M, fraction.reg));
        boxDouble(M, fraction.reg, value.reg);
        store64_im(M, TrustedImm((int64_t)PNaN_BITS), first);
    } else {
        load64_mr(M, first, value.reg);
        JumpList_append(M, &slow, branchIfEmpty(M, value.reg));
        store64_im(M, TrustedImm(ValueEmpty), first);
    }
    store32_im(M, TrustedImm(0), publicLength(from));
    if (DFGArrayMode_isInBoundsSaneChain(mode)) {
        JumpList_append(M, &done, MacroAssembler_jump(M));
        Jump_link(M, notOne);
        JumpList_append(M, &slow, branch32_cri(M, Above, length.reg, TrustedImm(shiftThreshold)));
        SELF(callOperationWithSilentSpill)(j, NULL, operation, value.reg, 2, (EmitArg[]){ ARG_PTR(j->vm), ARG_REG(object) });
        JumpList_append(M, &slow, branchIfEmpty(M, value.reg));
    } else
        JumpList_append(M, &slow, notOne);
    slowMove(j, isEmpty, ValueUndefined, value.reg);
    SELF(addSlowPathGeneratorForCall)(j, &slow, (const void *)operationArrayShift, value.reg, 2, (EmitArg[]){ ARG_PTR(realmOf(j, node)), ARG_REG(object) });
    JumpList_link(M, &done);
    SELF(jsValueResult)(j, value.reg, node);
}

/// DataView.
static bool isWrittenAsLittleEndian(DFGDataViewData data) { return data.isLittleEndian == TriState_True; }
static DFGRegisterOperand beginLittleEndian(J *j, DFGEdge e) { return e.word ? DFGRegisterOperand_begin(j, DFG_SpeculateBoolean, e, false) : (DFGRegisterOperand){ .jit = j, .reg = InvalidReg }; }
/// Both ways if the program says the order only when it runs.
static void byOrder(J *j, DFGDataViewData data, Reg isLittle, void (*write)(J *j, const void *what, bool swaps), const void *what)
{
    if (data.isLittleEndian != TriState_Indeterminate) {
        write(j, what, !isWrittenAsLittleEndian(data));
        return;
    }
    DFG_ASSERT(isLittle != InvalidReg);
    const Jump isBig = branchTest32_cri(M, Zero, isLittle, TrustedImm(1));
    write(j, what, false);
    const Jump done = MacroAssembler_jump(M);
    Jump_link(M, isBig);
    write(j, what, true);
    Jump_link(M, done);
}
/// The place in the memory of the view: `t1` and `t2` become the index and the vector.
static BaseIndex dataViewPlace(J *j, DFGNode *node, DFGEdge edge, DFGDataViewData data, Reg view, Reg index, Reg t1, Reg t2)
{
    if (data.isResizable)
        loadTypedArrayLength(M, view, t1, t2, t1, DataViewType);
    else {
        if (!isNeverResizable(valueOf(j, edge)))
            SELF(speculationCheckJump)(j, ExitKind_UnexpectedResizableArrayBufferView, view, node, branchIfResizable(j, view));
        load64_mr(M, FIELD(view, JSArrayBufferView, length), t1);
    }
    exitIf(j, ExitKind_OutOfBounds, branch32_cri(M, LessThan, index, TrustedImm(0)));
    zeroExtend32ToWord_rr(M, index, t2);
    if (data.byteSize > 1)
        add64_ir(M, TrustedImm(data.byteSize - 1), t2);
    exitIf(j, ExitKind_OutOfBounds, branch64_crr(M, AboveOrEqual, t2, t1));
    load64_mr(M, FIELD(view, JSArrayBufferView, vector), t2);
    zeroExtend32ToWord_rr(M, index, t1);
    return (BaseIndex){ t2, t1, TimesOne, 0, 0 };
}
typedef struct DataViewAccess { DFGDataViewData data; BaseIndex at; Reg value, scratch, fraction; } DataViewAccess;
static void swapBytes(J *j, uint8_t size, Reg r) { (size == 2 ? byteSwap16_r : size == 4 ? byteSwap32_r : byteSwap64_r)(M, r); }
static void writeDataViewGet(J *j, const void *what, bool swaps)
{
    const DataViewAccess *a = what;
    const uint8_t size = a->data.byteSize;
    if (a->fraction != InvalidReg && !swaps) {
        if (size == 2)
            loadFloat16(j, a->at, a->fraction);
        else if (size == 4) {
            loadFloat_xf(M, a->at, a->fraction);
            convertFloatToDouble_ff(M, a->fraction, a->fraction);
        } else
            loadDouble_xf(M, a->at, a->fraction);
        return;
    }
    const bool isSigned = a->data.isSigned && a->fraction == InvalidReg;
    if (size == 1)
        (isSigned ? load8SignedExtendTo32_xr : load8_xr)(M, a->at, a->value);
    else if (size == 2)
        (isSigned && !swaps ? load16SignedExtendTo32_xr : load16_xr)(M, a->at, a->value);
    else
        (size == 4 ? load32_xr : load64_xr)(M, a->at, a->value);
    if (!swaps || size == 1)
        return;
    swapBytes(j, size, a->value);
    if (a->fraction == InvalidReg) {
        if (isSigned && size == 2)
            signExtend16To32_rr(M, a->value, a->value);
        return;
    }
    if (size == 2) {
        move16ToFloat16_rf(M, a->value, a->fraction);
        convertFloat16ToDouble_ff(M, a->fraction, a->fraction);
    } else if (size == 4) {
        move32ToFloat_rf(M, a->value, a->fraction);
        convertFloatToDouble_ff(M, a->fraction, a->fraction);
    } else
        move64ToDouble_rf(M, a->value, a->fraction);
}
void DFGElements_partsOfBigInt64(VM *vm, LocalAllocator **allocator, const Structure **structure, const JSBigInt **zero);
static void dataViewGet(J *j, DFGNode *node, bool isFloat)
{
    const DFGDataViewData data = { .asQuadWord = node->opInfo };
    const DFGEdge edge = node->children.child[0];
    DFG_OPERAND(viewOperand, SpeculateCell, edge);
    const Reg view = DFG_reg(viewOperand);
    SELF(speculateCellKind)(j, edge, view, DataViewObjectUse);
    DFG_OPERAND(indexOperand, SpeculateInt32, node->children.child[1]);
    const Reg index = DFG_reg(indexOperand);
    DFG_GPR_TEMPORARY(temp1);
    DFG_GPR_TEMPORARY(temp2);
    DFG_SCOPED order = beginLittleEndian(j, node->children.child[2]);
    const Reg isLittle = node->children.child[2].word ? DFG_reg(order) : InvalidReg, t1 = temp1.reg, t2 = temp2.reg;
    DFG_MAYBE(fraction);
    if (isFloat)
        fraction = DFGRegisterOperand_fprTemporary(j);
    const bool isBigInt = !isFloat && data.byteSize == 8;
    DFG_MAYBE(resultOperand);
    DFG_MAYBE(scratch);
    if (isBigInt) {
        resultOperand = DFGRegisterOperand_temporary(j);
        scratch = DFGRegisterOperand_temporary(j);
    }
    const DataViewAccess access = { .data = data, .at = dataViewPlace(j, node, edge, data, view, index, t1, t2), .value = t2, .scratch = InvalidReg, .fraction = fraction.reg };
    if (data.byteSize == 1)
        writeDataViewGet(j, &access, false);
    else
        byOrder(j, data, isLittle, writeDataViewGet, &access);
    if (isFloat) {
        SELF(doubleResult)(j, fraction.reg, node);
        return;
    }
    if (isBigInt) {
        LocalAllocator *allocator;
        const Structure *structure;
        const JSBigInt *zero;
        DFGElements_partsOfBigInt64(j->vm, &allocator, &structure, &zero);
        JumpList slow = { 0 };
        emitAllocateJSBigInt64(M, j->vm, resultOperand.reg, t2, scratch.reg, t1, allocator, structure, zero, data.isSigned, &slow);
        SELF(addSlowPathGeneratorForCall)(j, &slow, data.isSigned ? (const void *)operationInt64ToBigInt : (const void *)operationUInt64ToBigInt, resultOperand.reg, 2, (EmitArg[]){ ARG_PTR(realmOf(j, node)), ARG_REG(t2) });
        SELF(jsValueResult)(j, resultOperand.reg, node);
        return;
    }
    if (data.byteSize == 4 && !data.isSigned)
        SELF(strictInt52Result)(j, t2, node);
    else
        SELF(strictInt32Result)(j, t2, node);
}
NODE(DataViewGetInt) { dataViewGet(j, node, false); }
NODE(DataViewGetFloat) { dataViewGet(j, node, true); }

static void writeDataViewSet(J *j, const void *what, bool swaps)
{
    const DataViewAccess *a = what;
    const uint8_t size = a->data.byteSize;
    const bool isFloat = a->data.isFloatingPoint;
    if (isFloat && !swaps) {
        (size == 2 ? storeFloat16_fx : size == 4 ? storeFloat_fx : storeDouble_fx)(M, a->fraction, a->at);
        return;
    }
    Reg from = a->value;
    if (swaps) {
        if (isFloat)
            (size == 2 ? moveFloat16To16_fr : size == 4 ? moveFloatTo32_fr : moveDoubleTo64_fr)(M, a->fraction, a->scratch);
        else
            move_rr(M, a->value, a->scratch);
        swapBytes(j, size, a->scratch);
        from = a->scratch;
    }
    (size == 1 ? store8_rx : size == 2 ? store16_rx : size == 4 ? store32_rx : store64_rx)(M, from, a->at);
}
NODE(DataViewSet)
{
    const DFGDataViewData data = { .asQuadWord = node->opInfo };
    const DFGEdge edge = childOf(j, node, 0), valueEdge = childOf(j, node, 2), orderEdge = childOf(j, node, 3);
    const DFGUseKind use = DFGEdge_useKind(valueEdge);
    DFG_ASSERT(use == (data.isFloatingPoint ? DoubleRepUse : data.byteSize == 8 ? HeapBigIntUse : data.byteSize == 4 && use == Int52RepUse ? Int52RepUse : Int32Use));
    DFG_OPERAND(viewOperand, SpeculateCell, edge);
    const Reg view = DFG_reg(viewOperand);
    SELF(speculateCellKind)(j, edge, view, DataViewObjectUse);
    DFG_OPERAND(indexOperand, SpeculateInt32, childOf(j, node, 1));
    const Reg index = DFG_reg(indexOperand);
    DFG_SCOPED value = DFGRegisterOperand_begin(j, use == Int32Use ? DFG_SpeculateInt32 : use == DoubleRepUse ? DFG_SpeculateDouble : use == Int52RepUse ? DFG_SpeculateStrictInt52 : DFG_SpeculateCell, valueEdge, false);
    const Reg v = DFG_reg(value);
    if (use == HeapBigIntUse)
        SELF(speculateCellKind)(j, valueEdge, v, HeapBigIntUse);
    DFG_MAYBE(fraction);
    if (use == DoubleRepUse && data.byteSize < 8)
        fraction = DFGRegisterOperand_fprTemporary(j);
    DFG_GPR_TEMPORARY(temp1);
    DFG_GPR_TEMPORARY(temp2);
    DFG_GPR_TEMPORARY(temp3);
    DFG_SCOPED order = beginLittleEndian(j, orderEdge);
    const Reg isLittle = orderEdge.word ? DFG_reg(order) : InvalidReg;
    DataViewAccess access = { .data = data, .value = v, .scratch = temp3.reg, .fraction = InvalidReg };
    access.at = dataViewPlace(j, node, edge, data, view, index, temp1.reg, temp2.reg);
    if (data.isFloatingPoint) {
        access.fraction = data.byteSize < 8 ? fraction.reg : v;
        if (data.byteSize == 2)
            convertDoubleToFloat16_ff(M, v, access.fraction);
        else if (data.byteSize == 4)
            convertDoubleToFloat_ff(M, v, access.fraction);
    } else if (data.byteSize == 8) {
        toBigInt64(M, v, temp3.reg);
        access.value = temp3.reg;
    }
    if (data.byteSize == 1)
        writeDataViewSet(j, &access, false);
    else
        byOrder(j, data, isLittle, writeDataViewSet, &access);
    SELF(noResult)(j, node);
}
/// The first opInfo is mayBeResizableOrGrowableSharedArrayBuffer().
static void dataViewByteLength(J *j, DFGNode *node, bool asInt52)
{
    const DFGEdge edge = node->children.child[0];
    const bool mayBeResizable = node->opInfo;
    DFG_OPERAND(base, SpeculateCell, edge);
    DFG_MAYBE(scratch);
    if (mayBeResizable)
        scratch = DFGRegisterOperand_temporary(j);
    DFG_GPR_TEMPORARY(result);
    const Reg view = DFG_reg(base);
    SELF(speculateCellKind)(j, edge, view, DataViewObjectUse);
    if (mayBeResizable) {
        JumpList done = { 0 };
        const Jump outside = loadDataViewByteLength(M, view, result.reg, scratch.reg, result.reg, DataViewType, &done);
        SELF(speculationCheckJump)(j, ExitKind_OutOfBounds, view, node, outside);
        JumpList_link(M, &done);
    } else {
        if (!isNeverResizable(valueOf(j, edge)))
            SELF(speculationCheckJump)(j, ExitKind_UnexpectedResizableArrayBufferView, view, node, branchIfResizable(j, view));
        load64_mr(M, FIELD(view, JSArrayBufferView, length), result.reg);
    }
    if (asInt52) {
        SELF(strictInt52Result)(j, result.reg, node);
        return;
    }
    exitIf(j, ExitKind_Overflow, branch64_cri(M, Above, result.reg, TrustedImm(INT32_MAX)));
    SELF(strictInt32Result)(j, result.reg, node);
}
NODE(DataViewGetByteLength) { dataViewByteLength(j, node, false); }
NODE(DataViewGetByteLengthAsInt52) { dataViewByteLength(j, node, true); }

NODE(GetTypedArrayBuffer)
{
    DFG_OPERAND(base, SpeculateCell, node->children.child[0]);
    DFG_GPR_TEMPORARY(result);
    const Reg view = DFG_reg(base);
    const JumpList slow = loadTypedArrayBufferWrapper(M, view, result.reg);
    SELF(addSlowPathGeneratorForCall)(j, &slow, (const void *)operationGetTypedArrayBuffer, result.reg, 2, (EmitArg[]){ ARG_PTR(realmOf(j, node)), ARG_REG(view) });
    SELF(cellResult)(j, result.reg, node);
}
/// Two views of one kind: the bytes are moved. The first opInfo is typedArrayType().
NODE(TypedArraySet)
{
    const DFGEdge baseEdge = node->children.child[0], sourceEdge = node->children.child[1];
    const uint8_t log = elementTypeOf(j, DFG_toArrayType((uint8_t)node->opInfo)).log;
    DFG_OPERAND(baseOperand, SpeculateCell, baseEdge);
    DFG_OPERAND(sourceOperand, SpeculateCell, sourceEdge);
    DFG_OPERAND(offsetOperand, SpeculateStrictInt32, node->children.child[2]);
    DFG_GPR_TEMPORARY(baseStorage);
    DFG_GPR_TEMPORARY(sourceStorage);
    DFG_GPR_TEMPORARY(sizeOperand);
    const Reg base = DFG_reg(baseOperand), source = DFG_reg(sourceOperand), offset = DFG_reg(offsetOperand), to = baseStorage.reg, from = sourceStorage.reg, size = sizeOperand.reg;
    if (!isNeverResizable(valueOf(j, baseEdge)))
        SELF(speculationCheckJump)(j, ExitKind_UnexpectedResizableArrayBufferView, base, DFGEdge_node(baseEdge), branchIfResizable(j, base));
    if (!isNeverResizable(valueOf(j, sourceEdge)))
        SELF(speculationCheckJump)(j, ExitKind_UnexpectedResizableArrayBufferView, source, DFGEdge_node(sourceEdge), branchIfResizable(j, source));
    exitIf(j, ExitKind_OutOfBounds, branch32_cri(M, LessThan, offset, TrustedImm(0)));
    load64_mr(M, FIELD(source, JSArrayBufferView, length), size);
    add64_rrr(M, offset, size, to);
    exitIf(j, ExitKind_OutOfBounds, branch64_crm(M, Above, to, FIELD(base, JSArrayBufferView, length)));
    load64_mr(M, FIELD(base, JSArrayBufferView, vector), to);
    load64_mr(M, FIELD(source, JSArrayBufferView, vector), from);
    SELF(speculationCheckJump)(j, ExitKind_BadIndexingType, base, DFGEdge_node(baseEdge), branchTest64_crr(M, Zero, to, to));
    SELF(speculationCheckJump)(j, ExitKind_BadIndexingType, source, DFGEdge_node(sourceEdge), branchTest64_crr(M, Zero, from, from));
    getEffectiveAddress_xr(M, (BaseIndex){ to, offset, log, 0, 0 }, to);
    lshift64_ir(M, TrustedImm(log), size);
    SELF(flushRegisters)(j);
    SELF(callOperationWithoutExceptionCheck)(j, (const void *)operationTypedArraySet, InvalidReg, 3, (EmitArg[]){ ARG_REG(to), ARG_REG(from), ARG_REG(size) });
    SELF(noResult)(j, node);
}

/// Atomics.
static uint32_t numExtraAtomicsArgs(DFGNodeType op) { return op == DFG_AtomicsLoad ? 0 : op == DFG_AtomicsCompareExchange ? 2 : 1; }
#define ATOMICS(X) X(Add) X(And) X(CompareExchange) X(Exchange) X(Load) X(Or) X(Store) X(Sub) X(Xor)
static const void *atomicsOperation(J *j, DFGNodeType op)
{
#define ATOMICS_ONE(name) if (op == DFG_Atomics##name) return (const void *)operationAtomics##name;
    ATOMICS(ATOMICS_ONE)
#undef ATOMICS_ONE
    DFG_CRASH("no node of Atomics");
}
static void atomicsWithOperation(J *j, DFGNode *node, uint32_t extra)
{
    DFG_OPERAND(base, JSValue, childOf(j, node, 0));
    DFG_OPERAND(index, JSValue, childOf(j, node, 1));
    DFG_MAYBE(first);
    DFG_MAYBE(second);
    if (extra > 0)
        first = DFGRegisterOperand_begin(j, DFG_JSValue, childOf(j, node, 2), false);
    if (extra > 1)
        second = DFGRegisterOperand_begin(j, DFG_JSValue, childOf(j, node, 3), false);
    const EmitArg args[] = { ARG_PTR(realmOf(j, node)), ARG_REG(DFG_reg(base)), ARG_REG(DFG_reg(index)), ARG_REG(extra > 0 ? DFG_reg(first) : InvalidReg), ARG_REG(extra > 1 ? DFG_reg(second) : InvalidReg) };
    SELF(flushRegisters)(j);
    DFG_GPR_FLUSHED_CALL_RESULT(result);
    SELF(callOperation)(j, atomicsOperation(j, node->op), result.reg, 3 + extra, args);
    SELF(jsValueResult)(j, result.reg, node);
}
/// What is in memory after the load, out of a number of 32 bits.
static void narrow(J *j, Reg r, ElementType type)
{
    if (type.log == 0 && type.isSigned)
        signExtend8To32_rr(M, r, r);
    else if (type.log == 0)
        and32_ir(M, TrustedImm(0xff), r);
    else if (type.log == 1 && type.isSigned)
        signExtend16To32_rr(M, r, r);
    else if (type.log == 1)
        and32_ir(M, TrustedImm(0xffff), r);
}
/// branchAtomicWeakCAS8 and its kin, which are the strong ones on x64.
static JumpList branchIfExchanged(J *j, uint8_t log, Reg expectedAndClobbered, Reg fresh, BaseIndex at)
{
#if defined(__x86_64__) || defined(_M_X64)
    JumpList success = { 0 };
    JumpList_append(M, &success, (log == 0 ? branchAtomicStrongCAS8_crrx : log == 1 ? branchAtomicStrongCAS16_crrx : branchAtomicStrongCAS32_crrx)(M, Success, expectedAndClobbered, fresh, at));
    return success;
#else
    return (log == 0 ? branchAtomicWeakCAS8_crrx : log == 1 ? branchAtomicWeakCAS16_crrx : branchAtomicWeakCAS32_crrx)(M, Success, expectedAndClobbered, fresh, at);
#endif
}
static void atomics(J *j, DFGNode *node)
{
    const uint32_t extra = numExtraAtomicsArgs(node->op);
    const DFGEdge storageEdge = childOf(j, node, 2 + extra);
    if (!storageEdge.word) {
        atomicsWithOperation(j, node, extra);
        return;
    }
    const DFGArrayMode mode = DFGNode_arrayMode(node);
    const ElementType type = elementTypeOf(j, mode.type);
    DFG_OPERAND(base, SpeculateCell, childOf(j, node, 0));
    DFG_OPERAND(indexOperand, SpeculateStrictInt32, childOf(j, node, 1));
    DFG_GPR_TEMPORARY(scratch);
    const Reg view = DFG_reg(base), index = DFG_reg(indexOperand);
    DFG_MAYBE(scratch2);
    if (mode.mayBeResizable)
        scratch2 = DFGRegisterOperand_temporary(j);
    const Jump outside = jumpForTypedArrayOutOfBounds(j, node, view, index, scratch.reg, scratch2.reg);
    if (Jump_isSet(outside))
        exitIf(j, ExitKind_OutOfBounds, outside);
    DFG_MAYBE(first);
    DFG_MAYBE(second);
    if (extra > 1 && !intStoreOperandForAtomics(j, &second, index, childOf(j, node, 3)) || extra > 0 && !intStoreOperandForAtomics(j, &first, index, childOf(j, node, 2))) {
        SELF(noResult)(j, node);
        return;
    }
    DFG_OPERAND(storage, Storage, storageEdge);
    DFG_GPR_TEMPORARY(oldValue);
    DFG_GPR_TEMPORARY(resultOperand);
    DFG_GPR_TEMPORARY(newValue);
    const Reg memory = DFG_reg(storage), old = oldValue.reg, result = resultOperand.reg, fresh = newValue.reg, a = first.reg;
    const bool isUint32 = type.log == 2 && !type.isSigned;
    DFG_MAYBE(fraction);
    if (isUint32)
        fraction = DFGRegisterOperand_fprTemporary(j);
    const BaseIndex at = { memory, index, type.log, 0, 0 };
    const Label loop = MacroAssembler_label(M);
    loadInt(j, at, old, type);
    move_rr(M, old, fresh);
    move_rr(M, old, result);
    if (node->op == DFG_AtomicsAdd)
        add32_rr(M, a, fresh);
    else if (node->op == DFG_AtomicsAnd)
        and32_rr(M, a, fresh);
    else if (node->op == DFG_AtomicsCompareExchange) {
        narrow(j, a, type);
        const Jump fail = branch32_crr(M, NotEqual, old, a);
        move_rr(M, second.reg, fresh);
        Jump_link(M, fail);
    } else if (node->op == DFG_AtomicsExchange)
        move_rr(M, a, fresh);
    else if (node->op == DFG_AtomicsOr)
        or32_rr(M, a, fresh);
    else if (node->op == DFG_AtomicsStore) {
        move_rr(M, a, fresh);
        move_rr(M, a, result);
    } else if (node->op == DFG_AtomicsSub)
        sub32_rr(M, a, fresh);
    else if (node->op == DFG_AtomicsXor)
        xor32_rr(M, a, fresh);
    else
        DFG_ASSERT(node->op == DFG_AtomicsLoad);
    JumpList success = branchIfExchanged(j, type.log, old, fresh, at);
    Jump_linkTo(M, MacroAssembler_jump(M), loop);
    JumpList_link(M, &success);
    if (node->op == DFG_AtomicsStore) {
        const DFGUseKind use = DFGEdge_useKind(childOf(j, node, 2));
        DFG_ASSERT(use == Int32Use || use == Int52RepUse);
        if (use == Int32Use) {
            zeroExtend32ToWord_rr(M, result, result);
            SELF(strictInt32Result)(j, result, node);
        } else
            SELF(strictInt52Result)(j, result, node);
        return;
    }
    if (!isUint32)
        SELF(strictInt32Result)(j, result, node);
    else if (isInt32OrInt52Speculation(node->prediction)) {
        zeroExtend32ToWord_rr(M, result, result);
        SELF(strictInt52Result)(j, result, node);
    } else {
        convertUInt32ToDouble_rf(M, result, fraction.reg);
        SELF(doubleResult)(j, fraction.reg, node);
    }
}
#define ATOMICS_ONE(name) NODE(Atomics##name) { atomics(j, node); }
ATOMICS(ATOMICS_ONE)
#undef ATOMICS_ONE
NODE(AtomicsIsLockFree)
{
    const DFGEdge edge = childOf(j, node, 0);
    if (DFGEdge_useKind(edge) != Int32Use) {
        DFG_OPERAND(operand, JSValue, edge);
        const Reg from = DFG_reg(operand);
        SELF(flushRegisters)(j);
        DFG_GPR_FLUSHED_CALL_RESULT(result);
        SELF(callOperation)(j, (const void *)operationAtomicsIsLockFree, result.reg, 2, (EmitArg[]){ ARG_PTR(realmOf(j, node)), ARG_REG(from) });
        SELF(jsValueResult)(j, result.reg, node);
        return;
    }
    DFG_OPERAND(operand, SpeculateInt32, edge);
    DFG_GPR_TEMPORARY(result);
    const Reg size = DFG_reg(operand);
    moveConstant(j, ValueTrue, result.reg);
    JumpList done = { 0 };
    static const uint8_t sizes[] = { 8, 4, 1, 2 };
    for (uint32_t i = 0; i < 4; i++)
        JumpList_append(M, &done, branch32_cri(M, Equal, size, TrustedImm(sizes[i])));
    moveConstant(j, ValueFalse, result.reg);
    JumpList_link(M, &done);
    SELF(jsValueResult)(j, result.reg, node);
}

/// The answer of an iterator's `done`, and what constant folding makes of an arithmetic operand: false and true become 0 and 1, any other value stays.
NODE(BooleanToNumber)
{
    const DFGEdge e = node->children.child[0];
    const bool isUntyped = DFGEdge_useKind(e) == UntypedUse;
    DFG_ASSERT(isUntyped || DFGEdge_useKind(e) == BooleanUse || DFGEdge_useKind(e) == KnownBooleanUse);
    DFG_OPERAND_MANUAL(value, JSValue, e);
    DFG_GPR_TEMPORARY(number);
    const Reg v = DFG_reg(value), result = number.reg;
    move_rr(M, v, result);
    if (isUntyped && !SELF(needsTypeCheck)(j, e, SpecBoolInt32 | SpecBoolean)) {
        and32_ir(M, TrustedImm(1), result);
        SELF(strictInt32Result)(j, result, node);
        return;
    }
    xor64_ir(M, TrustedImm((int64_t)ValueFalse), result);
    if (!isUntyped) {
        DFG_TYPE_CHECK(v, e, SpecBoolean, branchTest64_cri(M, NonZero, result, TrustedImm(~1)));
        SELF(strictInt32Result)(j, result, node);
        return;
    }
    const Jump isBoolean = branchTest64_cri(M, Zero, result, TrustedImm(~1));
    move_rr(M, v, result);
    const Jump done = MacroAssembler_jump(M);
    Jump_link(M, isBoolean);
    boxInt32(M, result, result);
    Jump_link(M, done);
    SELF(jsValueResult)(j, result, node);
}
