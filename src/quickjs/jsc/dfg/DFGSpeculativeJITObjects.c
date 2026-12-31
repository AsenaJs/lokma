/// Object and Reflect in the generator of the DFG, conversions to objects, keys and texts, and the few nodes that belong to no family: Identity, StrCat, CheckJSCast, RecordRegExpCachedResult.
/// Follows the functions of the same names in dfg/DFGSpeculativeJIT.cpp and DFGSpeculativeJIT64.cpp (two-clause BSD).
#include "dfg_codegen.h"
#include "AssemblyHelpers.h"
#include "executable.h"
#include "layout.h"
#include "operations.h"
#include "thunks.h"
#include "yarr.h"

typedef DFGSpeculativeJIT J;
#define SELF(name) DFGSpeculativeJIT_##name
#define NODE(name) void DFGSpeculativeJIT_compile##name(J *j, DFGNode *node)
#define M (j->masm)
#define CHILD(i) (node->children.child[i])
#define HAS(e) (DFGEdge_node(e) != NULL)
#define REG(r) ((EmitArg){ .kind = Arg_Reg, .reg = (r) })
#define PTR(p) ((EmitArg){ .kind = Arg_BigImm, .value = (int64_t)(uintptr_t)(p) })
#define NUM(n) ((EmitArg){ .kind = Arg_Imm, .value = (n) })
#define REALM constantArgument(SELF(globalObjectConstant)(j, node->origin.semantic))
#define OP(name) ((const void *)operation##name)
#define ARGS(...) sizeof((EmitArg[]){ __VA_ARGS__ }) / sizeof(EmitArg), (EmitArg[]){ __VA_ARGS__ }
#define CALL(operation, result, ...) SELF(callOperation)(j, operation, result, ARGS(__VA_ARGS__))
#define SLOW_CALL(list, operation, result, ...) SELF(addSlowPathGeneratorForCall)(j, &(list), operation, result, ARGS(__VA_ARGS__))
#define SLOW(jump) JumpList_append(M, &slow, jump)
#define FIELD(base, type, field) ((Address){ (base), offsetof(type, field) })
/// The lowest value of a field that can be NULL, a sentinel of 1, or a cell.
enum { sentinel = 1 };

extern const ClassInfo JSBoundFunction_info;
Structure *JSGlobalObject_arrayStructureForIndexingTypeDuringAllocation(JSGlobalObject *ctx, uint8_t indexingMode);
JSValue JSGlobalObject_globalThis(JSGlobalObject *ctx);
/// VM::hasOwnPropertyCache(): NULL as long as nobody has made it.
HasOwnPropertyCache_Entry *VM_hasOwnPropertyCache(VM *vm);
struct MicrotaskCallCache *VM_microtaskCallCache(VM *vm);

static EmitArg constantArgument(DFGLinkableConstant c) { return c.isUnlinked ? (EmitArg){ .kind = Arg_Addr, .reg = jitDataRegister, .offset = (int32_t)(offsetof(DFGJITData, constants) + c.index * sizeof(void *)) } : PTR(c.pointer); }
static DFGEdge varArg(J *j, const DFGNode *node, uint32_t i) { return *DFGGraph_varArgChild(j->graph, node, i); }
static JSGlobalObject *realmOf(J *j, const DFGNode *node) { return DFGGraph_baselineCodeBlockFor(j->graph, node->origin.semantic.inlineCallFrame)->globalObject; }
static void speculateAs(J *j, DFGEdge e, Reg cell) { SELF(speculateCellKind)(j, e, cell, DFGEdge_useKind(e)); }
static bool canBeRope(J *j, DFGEdge e)
{
    const DFGAbstractValue *v = DFGInPlaceAbstractState_forNode(j->state, (DFGNodeFlowProjection){ (uintptr_t)DFGEdge_node(e) });
    if (!(v->type & SpecString & ~SpecStringResolved))
        return false;
    if (v->value != ValueEmpty && JSValue_isCell(v->value) && ((const JSCell *)(uintptr_t)v->value)->type == StringType && !(__atomic_load_n(&((const JSString *)(uintptr_t)v->value)->fiber, __ATOMIC_ACQUIRE) & isRopeInPointer))
        return false;
    return DFGEdge_node(e)->op != DFG_LazyJSConstant;
}
/// A call with the value of the first child, which gives a cell.
static void callWithValue(J *j, DFGNode *node, const void *operation)
{
    DFG_OPERAND(value, JSValue, CHILD(0));
    const Reg v = DFG_reg(value);
    SELF(flushRegisters)(j);
    DFG_GPR_FLUSHED_CALL_RESULT(result);
    CALL(operation, DFG_reg(result), REALM, REG(v));
    SELF(cellResult)(j, DFG_reg(result), node);
}

NODE(Identity)
{
    SELF(speculate)(j, CHILD(0));
    switch ((uint32_t)DFGEdge_useKind(CHILD(0))) {
    case DoubleRepAnyIntUse: case DoubleRepUse: case DoubleRepRealUse: {
        DFG_OPERAND(op, SpeculateDouble, CHILD(0));
        DFG_FPR_TEMPORARY(scratch);
        moveDouble_ff(M, DFG_reg(op), DFG_reg(scratch));
        SELF(doubleResult)(j, DFG_reg(scratch), node);
        return;
    }
    case Int52RepUse: {
        DFG_OPERAND(op, SpeculateInt52, CHILD(0));
        DFG_GPR_REUSE(result, op);
        move_rr(M, DFG_reg(op), DFG_reg(result));
        SELF(int52Result)(j, DFG_reg(result), node);
        return;
    }
    }
    DFG_OPERAND_MANUAL(op, JSValue, CHILD(0));
    DFG_GPR_REUSE(result, op);
    move_rr(M, DFG_reg(op), DFG_reg(result));
    SELF(jsValueResult)(j, DFG_reg(result), node);
}
NODE(StrCat)
{
    DFG_OPERAND_MANUAL(first, JSValue, CHILD(0));
    DFG_OPERAND_MANUAL(second, JSValue, CHILD(1));
    const Reg a = DFG_reg(first), b = DFG_reg(second);
    if (HAS(CHILD(2))) {
        DFG_OPERAND_MANUAL(third, JSValue, CHILD(2));
        const Reg c = DFG_reg(third);
        SELF(flushRegisters)(j);
        DFG_GPR_FLUSHED_CALL_RESULT(result);
        CALL(OP(StrCat3), DFG_reg(result), REALM, REG(a), REG(b), REG(c));
        SELF(cellResult)(j, DFG_reg(result), node);
        return;
    }
    SELF(flushRegisters)(j);
    DFG_GPR_FLUSHED_CALL_RESULT(result);
    CALL(OP(StrCat2), DFG_reg(result), REALM, REG(a), REG(b));
    SELF(cellResult)(j, DFG_reg(result), node);
}

/// What compileObjectDefineProperty and compileObjectDefinePropertyFromFields do with the key: the operand that holds it, checked, and the register with the value.
typedef struct Key { DFGRegisterOperand operand, boxed; Reg reg; } Key;
static void Key_begin(J *j, Key *k, DFGEdge e)
{
    k->boxed = (DFGRegisterOperand){ .jit = j, .reg = InvalidReg };
    switch ((uint32_t)DFGEdge_useKind(e)) {
    case StringUse: case SymbolUse:
        k->operand = DFGRegisterOperand_begin(j, DFG_SpeculateCell, e, false);
        k->reg = DFG_reg(k->operand);
        speculateAs(j, e, k->reg);
        return;
    case Int32Use:
        k->operand = DFGRegisterOperand_begin(j, DFG_SpeculateInt32, e, false);
        k->boxed = DFGRegisterOperand_temporary(j);
        k->reg = DFG_reg(k->boxed);
        boxInt32(M, DFG_reg(k->operand), k->reg);
        return;
    case NumberUse:
        SELF(speculate)(j, e);
        k->operand = DFGRegisterOperand_begin(j, DFG_JSValue, e, true);
        k->reg = DFG_reg(k->operand);
        return;
    case UntypedUse:
        k->operand = DFGRegisterOperand_begin(j, DFG_JSValue, e, false);
        k->reg = DFG_reg(k->operand);
        return;
    }
    DFG_CRASH("a key of another use kind");
}
static void Key_end(Key *k)
{
    DFGRegisterOperand_end(&k->boxed);
    DFGRegisterOperand_end(&k->operand);
}
NODE(ObjectDefineProperty)
{
    DFG_OPERAND(target, SpeculateCell, CHILD(0));
    DFG_OPERAND(descriptor, SpeculateCell, CHILD(2));
    const Reg object = DFG_reg(target), fields = DFG_reg(descriptor);
    speculateAs(j, CHILD(0), object);
    speculateAs(j, CHILD(2), fields);
    Key key;
    Key_begin(j, &key, CHILD(1));
    SELF(flushRegisters)(j);
    CALL(OP(ObjectDefineProperty), InvalidReg, REALM, REG(object), REG(key.reg), REG(fields));
    Key_end(&key);
    SELF(noResult)(j, node);
}
/// The children: target, key, and the six fields of a descriptor in the order of Node::DescriptorSlot, empty where the descriptor has none.
NODE(ObjectDefinePropertyFromFields)
{
    enum { numberOfDescriptorSlots = 6 };
    DFG_OPERAND(target, SpeculateCell, varArg(j, node, 0));
    const Reg object = DFG_reg(target);
    speculateAs(j, varArg(j, node, 0), object);
    Key key;
    Key_begin(j, &key, varArg(j, node, 1));
    DFG_GPR_TEMPORARY(buffer);
    const Reg fields = DFG_reg(buffer);
    move_ir(M, TrustedImm((intptr_t)VM_scratchBufferForSize(j->vm, sizeof(EncodedJSValue) * numberOfDescriptorSlots)->values), fields);
    for (uint32_t slot = 0; slot < numberOfDescriptorSlots; slot++) {
        DFG_OPERAND(operand, JSValue, varArg(j, node, slot + 2));
        store64_rm(M, DFG_reg(operand), (Address){ fields, (int32_t)(sizeof(EncodedJSValue) * slot) });
        DFGRegisterOperand_use(&operand);
    }
    DFGRegisterOperand_use(&target);
    DFGRegisterOperand_use(&key.operand);
    SELF(flushRegisters)(j);
    CALL(OP(ObjectDefinePropertyFromFields), InvalidReg, REALM, REG(object), REG(key.reg), REG(fields));
    Key_end(&key);
}
NODE(ObjectAssign)
{
    DFG_OPERAND(target, SpeculateCell, CHILD(0));
    if (DFGEdge_useKind(CHILD(1)) == UntypedUse) {
        DFG_OPERAND(source, JSValue, CHILD(1));
        const Reg to = DFG_reg(target), from = DFG_reg(source);
        SELF(flushRegisters)(j);
        CALL(OP(ObjectAssignUntyped), InvalidReg, REALM, REG(to), REG(from));
        SELF(noResult)(j, node);
        return;
    }
    DFG_ASSERT(DFGEdge_useKind(CHILD(1)) == ObjectUse);
    DFG_OPERAND(source, SpeculateCell, CHILD(1));
    DFG_GPR_TEMPORARY(scratch);
    const Reg to = DFG_reg(target), from = DFG_reg(source), structure = DFG_reg(scratch);
    speculateAs(j, CHILD(1), from);
    SELF(flushRegisters)(j);
    JumpList generic = { 0 };
    JumpList_append(M, &generic, branchIfNotType(M, from, FinalObjectType, FinalObjectType));
    JumpList_append(M, &generic, branchTest8_cmi(M, NonZero, FIELD(from, JSCell, indexingTypeAndMisc), TrustedImm(IndexingShapeMask)));
    emitLoadStructure(M, from, structure);
    const Jump done = branchTest64_cmi(M, Zero, FIELD(structure, Structure, seenProperties), TrustedImm(-1));
    JumpList_link(M, &generic);
    CALL(OP(ObjectAssignObject), InvalidReg, REALM, REG(to), REG(from));
    Jump_link(M, done);
    SELF(noResult)(j, node);
}

typedef struct KeysOperations { CachedPropertyNamesKind kind; const void *ofObject, *ofValue; } KeysOperations;
/// operationOwnPropertyKeysVariantObject, operationOwnPropertyKeysVariant, Node::cachedPropertyNamesKind.
static void compileOwnPropertyKeysVariant(J *j, DFGNode *node, const KeysOperations keys)
{
    if (DFGEdge_useKind(CHILD(0)) == UntypedUse) {
        callWithValue(j, node, keys.ofValue);
        return;
    }
    DFG_ASSERT(DFGEdge_useKind(CHILD(0)) == ObjectUse);
    JSGlobalObject *ctx = realmOf(j, node);
    DFG_OPERAND(object, SpeculateCell, CHILD(0));
    if (!DFGGraph_isWatchingGlobalObjectWatchpoint(j->graph, ctx, &JSGlobalObject_watchpoints(ctx)->havingABadTimeWatchpointSet)) {
        const Reg o = DFG_reg(object);
        speculateAs(j, CHILD(0), o);
        SELF(flushRegisters)(j);
        DFG_GPR_FLUSHED_CALL_RESULT(result);
        CALL(keys.ofObject, DFG_reg(result), REALM, REG(o));
        SELF(cellResult)(j, DFG_reg(result), node);
        return;
    }
    DFG_GPR_TEMPORARY(first);
    DFG_GPR_TEMPORARY(second);
    DFG_GPR_TEMPORARY(third);
    DFG_GPR_TEMPORARY(fourth);
    DFG_GPR_TEMPORARY(result);
    const Reg o = DFG_reg(object), structure = DFG_reg(first), scratch = DFG_reg(second), scratch2 = DFG_reg(third), names = DFG_reg(fourth), r = DFG_reg(result);
    speculateAs(j, CHILD(0), o);
    JumpList slow = { 0 }, slowButArrayBuffer = { 0 };
    emitLoadStructure(M, o, structure);
    load64_mr(M, FIELD(structure, Structure, previousOrRareData), scratch);
    SLOW(branchTest64_crr(M, Zero, scratch, scratch));
    SLOW(branchIfType(M, scratch, StructureType, StructureType));
    load64_mr(M, (Address){ scratch, (int32_t)(offsetof(StructureRareData, cachedPropertyNames) + keys.kind * sizeof(void *)) }, scratch);
    SLOW(branch64_cri(M, BelowOrEqual, scratch, TrustedImm(sentinel)));

    Structure *arrayStructure = DFGGraph_registerStructure(j->graph, JSGlobalObject_arrayStructureForIndexingTypeDuringAllocation(ctx, IsArray | CopyOnWrite | ContiguousShape));
    move_rr(M, scratch, names);
    add64_ir(M, TrustedImm(offsetof(JSCellButterfly, values)), scratch);
    LocalAllocator *allocator = Heap_allocatorFor(j->vm, sizeof(JSObject), (CellAttributes){ DoesNotNeedDestruction, HeapCell_JSCell }, false);
    emitAllocateJSObject(M, r, (JITAllocator){ JITAllocator_Constant, allocator }, structure, arrayStructure, scratch2, &slowButArrayBuffer, SlowAllocationResult_UndefinedBehavior);
    store64_rm(M, scratch, FIELD(r, JSObject, butterfly));
    mutatorFence(M, j->vm);
    SLOW_CALL(slowButArrayBuffer, OP(NewArrayBuffer), r, PTR(j->vm), PTR(arrayStructure), REG(names));
    SLOW_CALL(slow, keys.ofObject, r, REALM, REG(o));
    SELF(cellResult)(j, r, node);
}
NODE(ObjectKeys) { compileOwnPropertyKeysVariant(j, node, (KeysOperations){ EnumerableStrings, OP(ObjectKeysObject), OP(ObjectKeys) }); }
NODE(ObjectGetOwnPropertyNames) { compileOwnPropertyKeysVariant(j, node, (KeysOperations){ Strings, OP(ObjectGetOwnPropertyNamesObject), OP(ObjectGetOwnPropertyNames) }); }
NODE(ObjectGetOwnPropertySymbols) { compileOwnPropertyKeysVariant(j, node, (KeysOperations){ Symbols, OP(ObjectGetOwnPropertySymbolsObject), OP(ObjectGetOwnPropertySymbols) }); }
NODE(ReflectOwnKeys) { compileOwnPropertyKeysVariant(j, node, (KeysOperations){ StringsAndSymbols, OP(ReflectOwnKeysObject), OP(ReflectOwnKeys) }); }

NODE(ObjectToString)
{
    if (DFGEdge_useKind(CHILD(0)) == UntypedUse) {
        callWithValue(j, node, OP(ObjectToStringUntyped));
        return;
    }
    DFG_ASSERT(DFGEdge_useKind(CHILD(0)) == ObjectUse);
    DFG_OPERAND(argument, SpeculateCell, CHILD(0));
    DFG_GPR_TEMPORARY(result);
    const Reg o = DFG_reg(argument), r = DFG_reg(result);
    speculateAs(j, CHILD(0), o);
    JumpList slow = { 0 };
    emitLoadStructure(M, o, r);
    load64_mr(M, FIELD(r, Structure, previousOrRareData), r);
    SLOW(branchTest64_crr(M, Zero, r, r));
    SLOW(branchIfType(M, r, StructureType, StructureType));
    load64_mr(M, FIELD(r, StructureRareData, specialPropertyCache), r);
    SLOW(branchTest64_crr(M, Zero, r, r));
    load64_mr(M, FIELD(r, SpecialPropertyCache, cache[ToStringTag].value), r);
    SLOW(branch64_cri(M, BelowOrEqual, r, TrustedImm(sentinel)));
    SLOW_CALL(slow, OP(ObjectToStringObjectSlow), r, REALM, REG(o));
    SELF(cellResult)(j, r, node);
}
NODE(SymbolToString)
{
    DFG_OPERAND(argument, SpeculateCell, CHILD(0));
    DFG_GPR_TEMPORARY(result);
    const Reg symbol = DFG_reg(argument), r = DFG_reg(result);
    SELF(speculateCellKind)(j, CHILD(0), symbol, SymbolUse);
    JumpList slow = { 0 };
    load64_mr(M, FIELD(symbol, Symbol, string), r);
    SLOW(branchTest64_crr(M, Zero, r, r));
    SLOW_CALL(slow, OP(SymbolToString), r, REALM, REG(symbol));
    SELF(cellResult)(j, r, node);
}
/// There is no JSRemoteFunction here.
NODE(FunctionToString)
{
    DFG_OPERAND(function, SpeculateCell, CHILD(0));
    DFG_GPR_TEMPORARY(second);
    DFG_GPR_TEMPORARY(result);
    const Reg f = DFG_reg(function), executable = DFG_reg(second), r = DFG_reg(result);
    SELF(speculateCellKind)(j, CHILD(0), f, FunctionUse);
    JumpList slow = { 0 };
    emitLoadStructure(M, f, r);
    load64_mr(M, FIELD(r, Structure, classInfo), r);
    move_ir(M, TrustedImm((intptr_t)&JSBoundFunction_info), executable);
    SLOW(branch64_crr(M, Equal, r, executable));

    load64_mr(M, FIELD(f, JSFunction, executableOrRareData), executable);
    const Jump hasExecutable = branchTest64_cri(M, Zero, executable, TrustedImm(1));
    load64_mr(M, (Address){ executable, (int32_t)offsetof(FunctionRareData, executable) - 1 }, executable);
    Jump_link(M, hasExecutable);
    const Jump isNativeExecutable = branch8_cmi(M, Equal, FIELD(executable, JSCell, type), TrustedImm(NativeExecutableType));
    load64_mr(M, FIELD(executable, FunctionExecutable, rareData), r);
    SLOW(branchTest64_crr(M, Zero, r, r));
    load64_mr(M, FIELD(r, FunctionExecutableRareData, asString), r);
    const Jump continuation = MacroAssembler_jump(M);
    Jump_link(M, isNativeExecutable);
    load64_mr(M, FIELD(executable, NativeExecutable, asString), r);
    Jump_link(M, continuation);
    SLOW(branchTest64_crr(M, Zero, r, r));
    SLOW_CALL(slow, OP(FunctionToString), r, REALM, REG(f));
    SELF(cellResult)(j, r, node);
}

static void compileToObjectOrCallObjectConstructor(J *j, DFGNode *node)
{
    DFG_ASSERT(DFGEdge_useKind(CHILD(0)) == UntypedUse);
    DFG_OPERAND(value, JSValue, CHILD(0));
    DFG_GPR_REUSE(result, value);
    const Reg v = DFG_reg(value), r = DFG_reg(result);
    JumpList slow = { 0 };
    SLOW(branchIfNotCell(M, v));
    SLOW(branchIfNotObject(M, v));
    move_rr(M, v, r);
    if (node->op == DFG_ToObject) {
        const JSAtom errorMessage = DFGNode_identifierNumber(node) != UINT32_MAX ? j->graph->identifiers.data[DFGNode_identifierNumber(node)] : 0;
        SLOW_CALL(slow, OP(ToObject), r, REALM, REG(v), NUM((int32_t)errorMessage));
    } else {
        SLOW_CALL(slow, OP(CallObjectConstructor), r, constantArgument(SELF(cellConstant)(j, JSValue_asCell(DFGNode_cellOperand(node)->value))), REG(v));
    }
    SELF(cellResult)(j, r, node);
}
NODE(ToObject) { compileToObjectOrCallObjectConstructor(j, node); }
NODE(CallObjectConstructor) { compileToObjectOrCallObjectConstructor(j, node); }
NODE(ToPropertyKey)
{
    DFG_ASSERT(DFGEdge_useKind(CHILD(0)) == UntypedUse);
    DFG_OPERAND(argument, JSValue, CHILD(0));
    DFG_GPR_REUSE(result, argument);
    const Reg v = DFG_reg(argument), r = DFG_reg(result);
    DFGRegisterOperand_use(&argument);
    JumpList slow = { 0 };
    SLOW(branchIfNotCell(M, v));
    const Jump alreadyPropertyKey = branchIfType(M, v, SymbolType, SymbolType);
    SLOW(branchIfNotString(M, v));
    Jump_link(M, alreadyPropertyKey);
    move_rr(M, v, r);
    SLOW_CALL(slow, OP(ToPropertyKey), r, REALM, REG(v));
    SELF(jsCellResultUsed)(j, r, node);
}
NODE(HasOwnProperty)
{
    const DFGEdge keyEdge = CHILD(1);
    const DFGUseKind use = DFGEdge_useKind(keyEdge);
    DFG_ASSERT(use == UntypedUse || use == StringUse || use == SymbolUse);
    DFG_OPERAND(object, SpeculateCell, CHILD(0));
    DFG_GPR_TEMPORARY(uniquedStringImpl);
    DFG_GPR_TEMPORARY(temporary);
    DFG_GPR_TEMPORARY(hashOperand);
    DFG_GPR_TEMPORARY(structureOperand);
    DFG_GPR_TEMPORARY(result);
    DFG_SCOPED keyOperand = DFGRegisterOperand_begin(j, use == UntypedUse ? DFG_JSValue : DFG_SpeculateCell, keyEdge, false);
    const Reg key = DFG_reg(keyOperand), o = DFG_reg(object), impl = DFG_reg(uniquedStringImpl), temp = DFG_reg(temporary), hash = DFG_reg(hashOperand), structureID = DFG_reg(structureOperand), r = DFG_reg(result);
    SELF(speculateCellKind)(j, CHILD(0), o, ObjectUse);

    JumpList slow = { 0 };
    if (use == SymbolUse) {
        speculateAs(j, keyEdge, key);
        load64_mr(M, FIELD(key, Symbol, symbolImpl), impl);
    } else {
        Jump isNotString = { 0 };
        if (use == StringUse) {
            speculateAs(j, keyEdge, key);
        } else {
            SLOW(branchIfNotCell(M, key));
            isNotString = branchIfNotString(M, key);
        }
        load64_mr(M, FIELD(key, JSString, fiber), impl);
        if (canBeRope(j, keyEdge))
            SLOW(branchIfRopeStringImpl(M, impl));
        SLOW(branchTest32_cmi(M, Zero, FIELD(impl, StringImpl, hashAndFlags), TrustedImm(StringImpl_flagIsAtom)));
        if (use == UntypedUse) {
            const Jump hasUniquedImpl = MacroAssembler_jump(M);
            Jump_link(M, isNotString);
            SLOW(branchIfNotType(M, key, SymbolType, SymbolType));
            load64_mr(M, FIELD(key, Symbol, symbolImpl), impl);
            Jump_link(M, hasUniquedImpl);
        }
    }
    load32_mr(M, FIELD(impl, StringImpl, hashAndFlags), hash);
    load32_mr(M, FIELD(o, JSCell, structureID), structureID);
    urshift32_ir(M, TrustedImm(StringImpl_flagCount), hash);
    add32_rr(M, structureID, hash);
    and32_ir(M, TrustedImm(HasOwnPropertyCache_size - 1), hash);
    _Static_assert(sizeof(HasOwnPropertyCache_Entry) == 16, "a power of two, for the shift");
    lshift32_ir(M, TrustedImm(4), hash);
    HasOwnPropertyCache_Entry *cache = VM_hasOwnPropertyCache(j->vm);
    DFG_ASSERT(cache);
    move_ir(M, TrustedImm((intptr_t)cache), temp);
    add64_rr(M, hash, temp);
    SLOW(branch64_cmr(M, NotEqual, FIELD(temp, HasOwnPropertyCache_Entry, impl), impl));
    load8_mr(M, FIELD(temp, HasOwnPropertyCache_Entry, result), r);
    SLOW(branch32_cmr(M, NotEqual, FIELD(temp, HasOwnPropertyCache_Entry, structureID), structureID));
    const Jump done = MacroAssembler_jump(M);
    JumpList_link(M, &slow);
    SELF(callOperationWithSilentSpill)(j, NULL, OP(HasOwnProperty), r, ARGS(REALM, REG(o), REG(key)));
    Jump_link(M, done);
    or32_ir(M, TrustedImm(ValueFalse), r);
    SELF(blessedBooleanResult)(j, r, node);
}

NODE(OpenAsyncFromSyncIterator) { callWithValue(j, node, OP(OpenAsyncFromSyncIterator)); }
NODE(EnqueueAsyncGeneratorDriver)
{
    DFG_OPERAND(iterator, SpeculateCell, CHILD(0));
    DFG_OPERAND(driver, SpeculateCell, CHILD(1));
    DFG_OPERAND(resumeValue, JSValue, CHILD(2));
    const Reg i = DFG_reg(iterator), d = DFG_reg(driver), v = DFG_reg(resumeValue);
    SELF(flushRegisters)(j);
    CALL(OP(EnqueueAsyncGeneratorDriver), InvalidReg, REALM, REG(i), REG(d), REG(v), PTR(VM_microtaskCallCache(j->vm)));
    SELF(noResult)(j, node);
}
/// storeRegExpCachedResult. The fields lie at the same place of every realm, and the cell of a realm is its beginning.
NODE(RecordRegExpCachedResult)
{
    DFG_OPERAND(globalObject, SpeculateCell, varArg(j, node, 0));
    DFG_OPERAND(regExp, SpeculateCell, varArg(j, node, 1));
    DFG_OPERAND(string, SpeculateCell, varArg(j, node, 2));
    DFG_OPERAND(start, SpeculateInt32, varArg(j, node, 3));
    DFG_OPERAND(end, SpeculateInt32, varArg(j, node, 4));
    const Reg realm = DFG_reg(globalObject), e = DFG_reg(regExp), s = DFG_reg(string), from = DFG_reg(start), to = DFG_reg(end);
    JSGlobalObject *any = realmOf(j, node);
    DFG_ASSERT((const void *)JSGlobalObject_cell(any) == (const void *)any);
    const int32_t offset = (int32_t)((const char *)&JSGlobalObject_fields(any)->regExpGlobalData.cachedResult - (const char *)any);
#define RESULT(field) ((Address){ realm, offset + (int32_t)offsetof(RegExpCachedResult, field) })
    store64_rm(M, e, RESULT(lastRegExp));
    store64_rm(M, s, RESULT(lastInput));
    store32_rm(M, from, RESULT(result.start));
    store32_rm(M, to, RESULT(result.end));
    store8_im(M, TrustedImm(0), RESULT(reified));
    store8_im(M, TrustedImm(0), RESULT(oneCharacterMatch));
#undef RESULT
    SELF(noResult)(j, node);
}
NODE(GetCellButterflySlot)
{
    DFG_OPERAND(scratch, SpeculateCell, CHILD(0));
    DFG_OPERAND(index, SpeculateInt32, CHILD(1));
    DFG_GPR_TEMPORARY(result);
    load64_xr(M, (BaseIndex){ DFG_reg(scratch), DFG_reg(index), TimesEight, offsetof(JSCellButterfly, values), 0 }, DFG_reg(result));
    SELF(jsValueResult)(j, DFG_reg(result), node);
}
NODE(PutCellButterflySlot)
{
    DFG_OPERAND(scratch, SpeculateCell, CHILD(0));
    DFG_OPERAND(index, SpeculateInt32, CHILD(1));
    DFG_OPERAND(value, JSValue, CHILD(2));
    store64_rx(M, DFG_reg(value), (BaseIndex){ DFG_reg(scratch), DFG_reg(index), TimesEight, offsetof(JSCellButterfly, values), 0 });
    SELF(noResult)(j, node);
}
/// Without the way over ClassInfo.checkSubClassSnippet: no class of ours brings a snippet.
static void compileCheckJSCast(J *j, DFGNode *node)
{
    const ClassInfo *info = (const ClassInfo *)(uintptr_t)node->opInfo;
    const bool isNegated = node->op == DFG_CheckNotJSCast;
    const uint8_t first = info->inheritsJSTypeRange[0], last = info->inheritsJSTypeRange[1];
    DFG_OPERAND(base, SpeculateCell, CHILD(0));
    const Reg cell = DFG_reg(base);
    if (first <= last) {
        SELF(speculationCheckJump)(j, ExitKind_BadType, cell, DFGEdge_node(CHILD(0)), isNegated ? branchIfType(M, cell, first, last) : branchIfNotType(M, cell, first, last));
        SELF(noResult)(j, node);
        return;
    }
    DFG_GPR_TEMPORARY(walked);
    DFG_GPR_TEMPORARY(second);
    const Reg other = DFG_reg(walked), specified = DFG_reg(second);
    emitLoadStructure(M, cell, other);
    load64_mr(M, FIELD(other, Structure, classInfo), other);
    move_ir(M, TrustedImm((intptr_t)info), specified);
    const Label loop = MacroAssembler_label(M);
    const Jump found = branch64_crr(M, Equal, other, specified);
    load64_mr(M, FIELD(other, ClassInfo, parentClass), other);
    Jump_linkTo(M, branchTest64_crr(M, NonZero, other, other), loop);
    const Jump notFound = MacroAssembler_jump(M);
    SELF(speculationCheckJump)(j, ExitKind_BadType, cell, DFGEdge_node(CHILD(0)), isNegated ? found : notFound);
    Jump_link(M, isNegated ? notFound : found);
    SELF(noResult)(j, node);
}
NODE(CheckJSCast) { compileCheckJSCast(j, node); }
NODE(CheckNotJSCast) { compileCheckJSCast(j, node); }
NODE(CheckDetached)
{
    DFG_OPERAND(base, SpeculateCell, CHILD(0));
    const Reg view = DFG_reg(base);
    SELF(speculationCheckJump)(j, ExitKind_BadIndexingType, view, DFGEdge_node(CHILD(0)), branchTest64_cmi(M, Zero, FIELD(view, JSArrayBufferView, vector), TrustedImm(-1)));
    SELF(noResult)(j, node);
}
/// The realm of quickjs-ng has its `this` as long as it lives, so it is a constant and no load.
NODE(GetGlobalThis)
{
    DFG_GPR_TEMPORARY(result);
    SELF(loadLinkableConstant)(j, SELF(cellConstant)(j, JSValue_asCell(JSGlobalObject_globalThis(realmOf(j, node)))), DFG_reg(result));
    SELF(cellResult)(j, DFG_reg(result), node);
}
NODE(ConstantStoragePointer)
{
    DFG_GPR_TEMPORARY(storage);
    SELF(loadLinkableConstant)(j, SELF(nonCellConstant)(j, DFGNode_storagePointer(node)), DFG_reg(storage));
    SELF(storageResult)(j, DFG_reg(storage), node);
}
NODE(ToPrimitive)
{
    DFG_ASSERT(DFGEdge_useKind(CHILD(0)) == UntypedUse);
    DFG_OPERAND(argument, JSValue, CHILD(0));
    DFG_GPR_REUSE(result, argument);
    const Reg v = DFG_reg(argument), r = DFG_reg(result);
    DFGRegisterOperand_use(&argument);
    JumpList slow = { 0 };
    const Jump alreadyPrimitive = branchIfNotCell(M, v);
    SLOW(branchIfObject(M, v));
    Jump_link(M, alreadyPrimitive);
    move_rr(M, v, r);
    SLOW_CALL(slow, OP(ToPrimitive), r, REALM, REG(v));
    SELF(jsValueResultUsed)(j, r, node);
}
/// NULL out of the operation: the iteration is finished, { undefined, true }.
NODE(RegExpStringIteratorNext)
{
    const Structure *structure = DFGNode_structure(node);
    DFG_ASSERT(structure->inlineCapacity == 2);
    DFG_OPERAND(iterator, SpeculateCell, CHILD(0));
    DFG_GPR_TEMPORARY(first);
    DFG_GPR_TEMPORARY(second);
    DFG_GPR_TEMPORARY(result);
    DFG_GPR_TEMPORARY(third);
    DFG_GPR_TEMPORARY(fourth);
    const Reg i = DFG_reg(iterator), value = DFG_reg(first), done = DFG_reg(second), r = DFG_reg(result), scratch1 = DFG_reg(third), scratch2 = DFG_reg(fourth);
    SELF(speculationCheckJump)(j, ExitKind_BadType, i, DFGEdge_node(CHILD(0)), branchIfNotType(M, i, JSRegExpStringIteratorType, JSRegExpStringIteratorType));
    SELF(flushRegisters)(j);
    CALL(OP(RegExpStringIteratorNext), value, REALM, REG(i));
    move_ir(M, TrustedImm(ValueFalse), done);
    const Jump hasMatch = branch64_cri(M, NotEqual, value, TrustedImm(ValueNull));
    move_ir(M, TrustedImm(ValueUndefined), value);
    move_ir(M, TrustedImm(ValueTrue), done);
    Jump_link(M, hasMatch);

    JumpList slow = { 0 };
    LocalAllocator *allocator = Heap_allocatorFor(j->vm, sizeof(JSObject) + 2 * sizeof(JSValue), (CellAttributes){ DoesNotNeedDestruction, HeapCell_JSCell }, false);
    emitAllocateJSObject(M, r, (JITAllocator){ JITAllocator_Constant, allocator }, scratch1, structure, scratch2, &slow, SlowAllocationResult_UndefinedBehavior);
    store64_rm(M, value, (Address){ r, sizeof(JSObject) });
    store64_rm(M, done, (Address){ r, sizeof(JSObject) + sizeof(JSValue) });
    mutatorFence(M, j->vm);
    SLOW_CALL(slow, OP(CreateIteratorResultObject), r, PTR(j->vm), PTR(structure), REG(value), REG(done));
    SELF(cellResult)(j, r, node);
}
