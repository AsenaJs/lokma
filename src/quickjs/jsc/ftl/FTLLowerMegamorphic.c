/// The nodes of FTL's lowering that ask the VM's tables for names (places with many structures), and those that look at prototypes and own properties. JavaScriptCore: ftl/FTLLowerDFGToB3.cpp (BSD, two clauses).
#include "ftl.h"
#include "inline_cache.h"
#include "FTLLowerSupport.h"
#include "FTLExceptionTarget.h"
#include "FTLLowerArrays.h"
#include <string.h>
#include "../jit/AssemblyHelpers.h"
#include "../dfg/DFGFixup.h"
#include "../dfg/DFGStrengthReduction.h"
#include "operations.h"

typedef FTLLowerDFGToB3 L;
#define SELF(name) FTLLowerDFGToB3_##name
#define OUT(name) FTLOutput_##name
#define HEAP(name) (&l->heaps->name)

typedef enum Lookup { Lookup_Load, Lookup_Has, Lookup_Store } Lookup;
enum { noOperand = 0xff, theRealm = 0xfe, theName = 0xfd, maxArguments = 4 };

/// `base`, `key`, `value` and `arguments` are numbers in the list of the patchpoint, whose result, where there is one, is number 0.
typedef struct MegamorphicSite {
    FTLState *state;
    FTLPatchpointExceptionHandle *handle;
    CodeOrigin origin;
    JSGlobalObject *realm;
    CacheableIdentifier identifier;
    const void *slowOperation;
    uint8_t lookup, base, key, value, argumentCount;
    uint8_t arguments[maxArguments];
    bool asksPrototypeOfText, keyIsString, keyIsSymbol, keyIsNeverSymbol, keyCanBeRope;
} MegamorphicSite;
typedef struct LateMegamorphic {
    const MegamorphicSite *site;
    B3StackmapGenerationParams params;
    JumpList slowCases, reallocating, *exceptions;
    Label done;
    uint32_t callSite;
} LateMegamorphic;

static JSGlobalObject *realmOf(L *l) { return DFG_globalObjectFor(l->graph, l->node); }
static LValue realm(L *l) { return SELF(weakPointer)(l, (JSCell *)realmOf(l)); }
static bool hasResult(const MegamorphicSite *site) { return site->lookup != Lookup_Store; }
static GPRReg registerOf(const B3StackmapGenerationParams *params, uint8_t operand) { return params->reps[operand].reg; }
static void appendAll(MacroAssembler *jit, JumpList *to, const JumpList *from)
{
    Vector_for(from, i)
        JumpList_append(jit, to, from->data[i]);
}

/// CCallHelpers::loadCacheableIdentifierImpl: the number of the name that a key stands for; a jump for all other keys.
static void loadKeyAtom(MacroAssembler *jit, const MegamorphicSite *site, GPRReg key, GPRReg to, JumpList *slow)
{
    Jump symbolDone = { 0 };
    if (site->keyIsSymbol)
        load64_mr(jit, (Address){ key, offsetof(Symbol, symbolImpl) }, to);
    else {
        if (!site->keyIsString) {
            JumpList_append(jit, slow, branchIfNotCell(jit, key));
            if (site->keyIsNeverSymbol)
                JumpList_append(jit, slow, branchIfNotString(jit, key));
            else {
                const Jump string = branchIfType(jit, key, StringType, StringType);
                JumpList_append(jit, slow, branchIfNotType(jit, key, SymbolType, SymbolType));
                load64_mr(jit, (Address){ key, offsetof(Symbol, symbolImpl) }, to);
                symbolDone = MacroAssembler_jump(jit);
                Jump_link(jit, string);
            }
        }
        load64_mr(jit, (Address){ key, offsetof(JSString, fiber) }, to);
        const JumpList notAtom = branchIfNotAtomStringImpl(jit, key, to, site->keyCanBeRope);
        appendAll(jit, slow, &notAtom);
        if (!site->keyIsString && !site->keyIsNeverSymbol)
            Jump_link(jit, symbolDone);
    }
    load32_mr(jit, (Address){ to, offsetof(StringImpl, atom) }, to);
}
static void callSlowOperation(MacroAssembler *jit, const LateMegamorphic *late, const void *operation, GPRReg result, uint32_t count, const EmitArg *arguments)
{
    FTL_callOperation(jit, late->site->state->graph->vm, B3StackmapGenerationParams_unavailableRegisters(&late->params), late->callSite, late->exceptions, operation, result, count, arguments);
    Jump_linkTo(jit, MacroAssembler_jump(jit), late->done);
}
static EmitArg inRegister(GPRReg reg) { return (EmitArg){ .kind = Arg_Reg, .reg = reg }; }
static EmitArg number(uint64_t value) { return (EmitArg){ .kind = Arg_BigImm, .value = (int64_t)value }; }
static void generateLateMegamorphic(MacroAssembler *jit, void *data)
{
    LateMegamorphic *late = data;
    const MegamorphicSite *site = late->site;
    const B3StackmapGenerationParams *params = &late->params;
    const bool before = MacroAssembler_beginAllowScratch(jit);
    JumpList_link(jit, &late->slowCases);
    EmitArg arguments[maxArguments];
    for (uint32_t i = 0; i < site->argumentCount; i++) {
        const uint8_t a = site->arguments[i];
        arguments[i] = a == theRealm ? number((uintptr_t)site->realm) : a == theName ? number(site->identifier.bits) : inRegister(registerOf(params, a));
    }
    callSlowOperation(jit, late, site->slowOperation, hasResult(site) ? registerOf(params, 0) : InvalidReg, site->argumentCount, arguments);
    if (site->lookup == Lookup_Store) {
        JumpList_link(jit, &late->reallocating);
        const EmitArg toGrow[] = { number((uintptr_t)site->state->graph->vm), inRegister(registerOf(params, site->base)), inRegister(registerOf(params, site->value)), inRegister(params->gpScratch[2]) };
        callSlowOperation(jit, late, operationPutByMegamorphicReallocating, InvalidReg, 4, toGrow);
    }
    MacroAssembler_endScratchScope(jit, before);
}
static void generateMegamorphic(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data)
{
    const MegamorphicSite *site = data;
    FTLState *s = site->state;
    VM *vm = s->graph->vm;
    const bool before = MacroAssembler_beginAllowScratch(jit);
    LateMegamorphic *late = Arena_allocate(s->graph->arena, sizeof *late);
    *late = (LateMegamorphic){ .site = site, .params = *params, .callSite = FTLState_addUniqueCallSiteIndex(s, site->origin) };
    late->exceptions = FTLExceptionTarget_jumps(FTLPatchpointExceptionHandle_scheduleExitCreation(site->handle, params), jit);
    FTLPatchpointExceptionHandle_scheduleExitCreationForUnwind(site->handle, params, late->callSite);

    const GPRReg base = registerOf(params, site->base), result = hasResult(site) ? registerOf(params, 0) : InvalidReg;
    const GPRReg scratch1 = params->gpScratch[0], scratch2 = params->gpScratch[1], scratch3 = params->gpScratch[2];
    const bool hasKey = site->key != noOperand;
    const GPRReg key = hasKey ? params->gpScratch[3] : InvalidReg;
    const JSAtom uid = hasKey ? 0 : CacheableIdentifier_uid(site->identifier);
    if (hasKey)
        loadKeyAtom(jit, site, registerOf(params, site->key), key, &late->slowCases);
    GPRReg lookupBase = base;
    if (site->asksPrototypeOfText) {
        lookupBase = hasKey ? scratch1 : params->gpScratch[3];
        move_rr(jit, base, lookupBase);
        const Jump notString = branchIfNotString(jit, base);
        move_ir(jit, TrustedImm((int64_t)(uintptr_t)JSGlobalObject_stringPrototype(site->realm)), lookupBase);
        Jump_link(jit, notString);
    }
    JumpList slow = { 0 };
    switch ((Lookup)site->lookup) {
    case Lookup_Load: slow = loadMegamorphicProperty(jit, vm, base, lookupBase, key, uid, result, scratch1, scratch2, scratch3); break;
    case Lookup_Has: slow = hasMegamorphicProperty(jit, vm, base, key, uid, result, scratch1, scratch2, scratch3); break;
    case Lookup_Store: slow = storeMegamorphicProperty(jit, vm, base, key, uid, registerOf(params, site->value), scratch1, scratch2, scratch3, &late->reallocating); break;
    }
    appendAll(jit, &late->slowCases, &slow);
    late->done = MacroAssembler_label(jit);
    B3StackmapGenerationParams_addLatePath(params, generateLateMegamorphic, late);
    MacroAssembler_endScratchScope(jit, before);
}

/// `arguments` in the order of the slow operation; `scratches`: JavaScriptCore's numbers.
static MegamorphicSite *newSite(L *l, Lookup lookup, const void *slowOperation)
{
    MegamorphicSite *site = Arena_allocate(l->graph->arena, sizeof *site);
    *site = (MegamorphicSite){ .state = l->ftlState, .origin = l->node->origin.semantic, .realm = realmOf(l), .slowOperation = slowOperation, .lookup = (uint8_t)lookup, .key = noOperand, .value = noOperand };
    return site;
}
static LValue placeOf(L *l, MegamorphicSite *site, uint8_t scratches, uint32_t count, const LValue *operands)
{
    B3PatchpointValue *p = OUT(patchpoint)(&l->out, hasResult(site) ? B3_Int64 : B3_Void);
    for (uint32_t i = 0; i < count; i++)
        B3StackmapValue_append(l->proc, &p->stackmap, operands[i], B3ValueRep_make(B3ValueRep_SomeRegister));
    SELF(appendTagRegistersLate)(l, p);
    B3StackmapValue_clobber(&p->stackmap, RegisterSet_macroClobberedGPRs());
    p->numGPScratchRegisters = scratches;
    site->handle = SELF(preparePatchpointForExceptions)(l, p);
    B3StackmapValue_setGenerator(&p->stackmap, generateMegamorphic, site);
    return &p->stackmap.base;
}
#define PLACE(site, scratches, ...) placeOf(l, site, scratches, (uint32_t)(sizeof((LValue[]){ __VA_ARGS__ }) / sizeof(LValue)), (LValue[]){ __VA_ARGS__ })
#define ARGUMENTS(site, ...) do { \
        const uint8_t given[] = { __VA_ARGS__ }; \
        site->argumentCount = sizeof given; \
        memcpy(site->arguments, given, sizeof given); \
    } while (0)

static bool isProved(L *l, DFGEdge e, SpeculatedType type) { return !(SELF(provenType)(l, e) & ~type); }
static LValue lowKey(L *l, MegamorphicSite *site, DFGEdge e)
{
    const DFGUseKind use = DFGEdge_useKind(e);
    FTL_ASSERT(use == StringUse || use == SymbolUse || use == UntypedUse);
    LValue key = use == StringUse ? SELF(lowString)(l, e) : use == SymbolUse ? SELF(lowSymbol)(l, e) : SELF(lowJSValue)(l, e);
    site->keyIsString = use == StringUse || isProved(l, e, SpecString);
    site->keyIsSymbol = !site->keyIsString && (use == SymbolUse || isProved(l, e, SpecSymbol));
    site->keyCanBeRope = !site->keyIsSymbol && (SELF(provenType)(l, e) & SpecString & ~SpecStringResolved);
    return key;
}

FTL_NODE(GetByIdMegamorphic)
{
    MegamorphicSite *site = newSite(l, Lookup_Load, operationGetByIdMegamorphicGeneric);
    site->identifier = DFGNode_cacheableIdentifier(node), site->base = 1, site->asksPrototypeOfText = true;
    ARGUMENTS(site, theRealm, 1, theName);
    SELF(setJSValue)(l, PLACE(site, 4, SELF(lowCell)(l, FTL_CHILD1)));
}
FTL_NODE(GetByIdWithThisMegamorphic)
{
    LValue base = SELF(lowCell)(l, FTL_CHILD1);
    MegamorphicSite *site = newSite(l, Lookup_Load, operationGetByIdWithThisMegamorphicGeneric);
    site->identifier = DFGNode_cacheableIdentifier(node), site->base = 1;
    ARGUMENTS(site, theRealm, 1, 2, theName);
    SELF(setJSValue)(l, PLACE(site, 3, base, SELF(lowJSValue)(l, FTL_CHILD2)));
}
FTL_NODE(GetByValMegamorphic)
{
    LValue base = SELF(lowCell)(l, *DFGGraph_varArgChild(l->graph, node, 0));
    MegamorphicSite *site = newSite(l, Lookup_Load, operationGetByValMegamorphicGeneric);
    site->base = 1, site->key = 2, site->asksPrototypeOfText = true;
    ARGUMENTS(site, theRealm, 1, 2);
    SELF(setJSValue)(l, PLACE(site, 4, base, lowKey(l, site, *DFGGraph_varArgChild(l->graph, node, 1))));
}
FTL_NODE(GetByValWithThisMegamorphic)
{
    LValue base = SELF(lowCell)(l, FTL_CHILD1), thisValue = SELF(lowJSValue)(l, FTL_CHILD2);
    MegamorphicSite *site = newSite(l, Lookup_Load, operationGetByValWithThisMegamorphicGeneric);
    LValue key = lowKey(l, site, FTL_CHILD3);
    site->base = 1, site->key = 2, site->keyIsNeverSymbol = true, site->keyIsString = site->keyIsSymbol = false, site->keyCanBeRope = SELF(provenType)(l, FTL_CHILD3) & SpecString & ~SpecStringResolved;
    ARGUMENTS(site, theRealm, 1, 2, 3);
    SELF(setJSValue)(l, PLACE(site, 4, base, key, thisValue));
}
FTL_NODE(InByIdMegamorphic)
{
    MegamorphicSite *site = newSite(l, Lookup_Has, operationInByIdMegamorphicGeneric);
    site->identifier = DFGNode_cacheableIdentifier(node), site->base = 1;
    ARGUMENTS(site, theRealm, 1, theName);
    SELF(setJSValue)(l, PLACE(site, 3, SELF(lowCell)(l, FTL_CHILD1)));
}
FTL_NODE(InByValMegamorphic)
{
    LValue base = SELF(lowCell)(l, FTL_CHILD1);
    MegamorphicSite *site = newSite(l, Lookup_Has, operationInByValMegamorphicGeneric);
    site->base = 1, site->key = 2;
    ARGUMENTS(site, theRealm, 1, 2);
    SELF(setJSValue)(l, PLACE(site, 4, base, lowKey(l, site, FTL_CHILD2)));
}
static bool isStrict(const DFGNode *node) { return ECMAMode_isStrict(DFGNode_ecmaMode(node)); }
FTL_NODE(PutByIdMegamorphic)
{
    LValue base = SELF(lowCell)(l, FTL_CHILD1);
    MegamorphicSite *site = newSite(l, Lookup_Store, isStrict(node) ? (const void *)operationPutByIdStrictMegamorphicGeneric : (const void *)operationPutByIdSloppyMegamorphicGeneric);
    site->identifier = DFGNode_cacheableIdentifier(node), site->base = 0, site->value = 1;
    ARGUMENTS(site, theRealm, 1, 0, theName);
    (void)PLACE(site, 3, base, SELF(lowJSValue)(l, FTL_CHILD2));
}
FTL_NODE(PutByValMegamorphic)
{
    LValue base = SELF(lowCell)(l, *DFGGraph_varArgChild(l->graph, node, 0));
    MegamorphicSite *site = newSite(l, Lookup_Store, isStrict(node) ? (const void *)operationPutByValStrictMegamorphicGeneric : (const void *)operationPutByValSloppyMegamorphicGeneric);
    site->base = 0, site->key = 1, site->value = 2;
    LValue key = lowKey(l, site, *DFGGraph_varArgChild(l->graph, node, 1));
    ARGUMENTS(site, theRealm, 0, 1, 2);
    (void)PLACE(site, 4, base, key, SELF(lowJSValue)(l, *DFGGraph_varArgChild(l->graph, node, 2)));
}

/// The prototype of a structure, or that of the object where the structure has none: first the ordinary value, then the block that asks the object itself.
static LValue prototypeOwnedBy(L *l, LValue object)
{
    return OUT(load64)(&l->out, OUT(addressIn)(&l->out, &HEAP(properties)->atAnyIndex, object, sizeof(JSObject) + knownPolyProtoOffset * sizeof(JSValue)));
}
static LValue doesNotOverrideGetPrototype(L *l, LValue object)
{
    FTLOutput *o = &l->out;
    return OUT(testIsZero32)(o, OUT(load8ZeroExt32At)(o, object, HEAP(JSCell_typeInfoFlags)), OUT(constInt32)(o, OverridesGetPrototype));
}
FTL_NODE(InstanceOfMegamorphic)
{
    FTLOutput *o = &l->out;
    LValue value = SELF(lowCell)(l, FTL_CHILD1), prototype = SELF(lowCell)(l, FTL_CHILD2);
    LBasicBlock loop = OUT(newBlock)(o), fast = OUT(newBlock)(o), loadPolyProto = OUT(newBlock)(o), checkPrototype = OUT(newBlock)(o), checkNull = OUT(newBlock)(o), slowPath = OUT(newBlock)(o), continuation = OUT(newBlock)(o);
    const FTLValueFromBlock first = OUT(anchor)(o, value);
    OUT(branch)(o, SELF(isObject)(l, prototype, SELF(provenType)(l, FTL_CHILD2)), FTLWeightedTarget_usually(loop), FTLWeightedTarget_rarely(slowPath));

    LBasicBlock lastNext = OUT(appendTo)(o, loop, fast);
    LValue object = OUT(phi)(o, B3_Int64, 1, &first);
    OUT(branch)(o, doesNotOverrideGetPrototype(l, object), FTLWeightedTarget_usually(fast), FTLWeightedTarget_rarely(slowPath));

    OUT(appendTo)(o, fast, loadPolyProto);
    LValue bits = OUT(load64At)(o, SELF(loadStructure)(l, object), HEAP(Structure_prototype));
    FTLValueFromBlock found[2] = { OUT(anchor)(o, bits) };
    OUT(branch)(o, OUT(isZero64)(o, bits), FTLWeightedTarget_rarely(loadPolyProto), FTLWeightedTarget_usually(checkPrototype));
    OUT(appendTo)(o, loadPolyProto, checkPrototype);
    found[1] = OUT(anchor)(o, prototypeOwnedBy(l, object));
    OUT(jump)(o, checkPrototype);

    OUT(appendTo)(o, checkPrototype, checkNull);
    LValue loaded = OUT(phi)(o, B3_Int64, 2, found);
    FTLValueFromBlock results[3] = { OUT(anchor)(o, OUT(constInt64)(o, (int64_t)ValueTrue)) };
    OUT(branch)(o, OUT(equal)(o, loaded, prototype), FTLWeightedTarget_unsure(continuation), FTLWeightedTarget_unsure(checkNull));
    OUT(appendTo)(o, checkNull, slowPath);
    results[1] = OUT(anchor)(o, OUT(constInt64)(o, (int64_t)ValueFalse));
    OUT(addIncomingToPhi)(object, OUT(anchor)(o, loaded));
    OUT(branch)(o, SELF(isCell)(l, loaded, SpecFullTop), FTLWeightedTarget_unsure(loop), FTLWeightedTarget_unsure(continuation));

    OUT(appendTo)(o, slowPath, continuation);
    results[2] = OUT(anchor)(o, FTL_VM_CALL(l, B3_Int64, InstanceOfGeneric, realm(l), value, prototype));
    OUT(jump)(o, continuation);
    OUT(appendTo)(o, continuation, lastNext);
    SELF(setJSValue)(l, OUT(phi)(o, B3_Int64, 3, results));
}
FTL_NODE(GetPrototypeOf)
{
    FTLOutput *o = &l->out;
    const DFGEdge e = FTL_CHILD1;
    const DFGUseKind use = DFGEdge_useKind(e);
    const bool isKnownKind = use == ArrayUse || use == FunctionUse || use == FinalObjectUse;
    FTL_ASSERT(isKnownKind || use == ObjectUse || use == UntypedUse);
    LBasicBlock loadPolyProto = OUT(newBlock)(o), continuation = OUT(newBlock)(o), lastNext = OUT(insertNewBlocksBefore)(o, continuation);
    FTLValueFromBlock results[3];
    uint32_t count = 0;
    LValue object;
    if (isKnownKind) {
        object = SELF(lowCell)(l, e);
        if (use == ArrayUse)
            SELF(speculateArrayCell)(l, e, object);
        else if (use == FunctionUse)
            SELF(speculateFunctionCell)(l, e, object);
        else
            SELF(speculateFinalObjectCell)(l, e, object);
        const DFGAbstractValue *v = SELF(abstractValue)(l, e);
        if (v->type && !(v->type & ~SpecObject) && DFGStructureAbstractValue_isFinite(&v->structure)) {
            uint32_t poly = 0;
            const uint32_t size = DFGStructureAbstractValue_size(&v->structure);
            for (uint32_t i = 0; i < size; i++)
                poly += Structure_hasPolyProto(DFGStructureAbstractValue_at(&v->structure, i));
            if (size && (!poly || poly == size)) {
                SELF(setJSValue)(l, poly ? prototypeOwnedBy(l, object) : OUT(load64At)(o, SELF(loadStructure)(l, object), HEAP(Structure_prototype)));
                OUT(jump)(o, continuation);
                OUT(appendTo)(o, continuation, lastNext);
                return;
            }
        }
    } else {
        LBasicBlock fast = OUT(newBlock)(o), slowPath = OUT(newBlock)(o);
        if (use == ObjectUse)
            object = SELF(lowObject)(l, e);
        else {
            const SpeculatedType type = SELF(provenType)(l, e);
            object = SELF(lowJSValue)(l, e);
            LBasicBlock cellCase = OUT(newBlock)(o), objectCase = OUT(newBlock)(o);
            OUT(branch)(o, SELF(isCell)(l, object, type), FTLWeightedTarget_usually(cellCase), FTLWeightedTarget_rarely(slowPath));
            OUT(appendTo)(o, cellCase, objectCase);
            OUT(branch)(o, SELF(isObject)(l, object, type), FTLWeightedTarget_usually(objectCase), FTLWeightedTarget_rarely(slowPath));
            OUT(appendTo)(o, objectCase, slowPath);
        }
        OUT(branch)(o, doesNotOverrideGetPrototype(l, object), FTLWeightedTarget_usually(fast), FTLWeightedTarget_rarely(slowPath));
        OUT(appendTo)(o, slowPath, fast);
        results[count++] = OUT(anchor)(o, use == ObjectUse ? FTL_VM_CALL(l, B3_Int64, GetPrototypeOfObject, realm(l), object) : FTL_VM_CALL(l, B3_Int64, GetPrototypeOf, realm(l), object));
        OUT(jump)(o, continuation);
        OUT(appendTo)(o, fast, loadPolyProto);
    }
    LValue bits = OUT(load64At)(o, SELF(loadStructure)(l, object), HEAP(Structure_prototype));
    results[count++] = OUT(anchor)(o, bits);
    OUT(branch)(o, OUT(isZero64)(o, bits), FTLWeightedTarget_rarely(loadPolyProto), FTLWeightedTarget_usually(continuation));
    OUT(appendTo)(o, loadPolyProto, continuation);
    results[count++] = OUT(anchor)(o, prototypeOwnedBy(l, object));
    OUT(jump)(o, continuation);
    OUT(appendTo)(o, continuation, lastNext);
    SELF(setJSValue)(l, OUT(phi)(o, B3_Int64, count, results));
}

static LValue nameOf(L *l, const DFGNode *node) { return OUT(constInt32)(&l->out, (int32_t)l->graph->identifiers.data[DFGNode_identifierNumber(node)]); }
static LValue attributesOf(L *l, const DFGNode *node) { return OUT(constInt32)(&l->out, DFGNode_accessorAttributes(node)); }
FTL_NODE(PutGetterById) { (void)FTL_VM_CALL(l, B3_Void, PutGetterById, realm(l), SELF(lowCell)(l, FTL_CHILD1), nameOf(l, node), attributesOf(l, node), SELF(lowCell)(l, FTL_CHILD2)); }
FTL_NODE(PutSetterById) { (void)FTL_VM_CALL(l, B3_Void, PutSetterById, realm(l), SELF(lowCell)(l, FTL_CHILD1), nameOf(l, node), attributesOf(l, node), SELF(lowCell)(l, FTL_CHILD2)); }
FTL_NODE(PutGetterSetterById)
{
    LValue base = SELF(lowCell)(l, FTL_CHILD1), getter = SELF(lowJSValue)(l, FTL_CHILD2), setter = SELF(lowJSValue)(l, FTL_CHILD3);
    (void)FTL_VM_CALL(l, B3_Void, PutGetterSetter, realm(l), base, nameOf(l, node), attributesOf(l, node), getter, setter);
}
FTL_NODE(PutGetterByVal) { (void)FTL_VM_CALL(l, B3_Void, PutGetterByVal, realm(l), SELF(lowCell)(l, FTL_CHILD1), SELF(lowJSValue)(l, FTL_CHILD2), attributesOf(l, node), SELF(lowCell)(l, FTL_CHILD3)); }
FTL_NODE(PutSetterByVal) { (void)FTL_VM_CALL(l, B3_Void, PutSetterByVal, realm(l), SELF(lowCell)(l, FTL_CHILD1), SELF(lowJSValue)(l, FTL_CHILD2), attributesOf(l, node), SELF(lowCell)(l, FTL_CHILD3)); }

/// The letters of a constant key that is a symbol or a text whose letters are a name already. Every other key is asked while the code runs.
static const StringImpl *constantName(L *l, DFGEdge e)
{
    const JSValue v = SELF(provenValue)(l, e);
    if (v == ValueEmpty || !JSValue_isCell(v))
        return NULL;
    const JSCell *cell = JSValue_asCell(v);
    if (cell->type == SymbolType)
        return ((const Symbol *)(const void *)cell)->symbolImpl;
    if (cell->type != StringType)
        return NULL;
    const uintptr_t fiber = __atomic_load_n(&((const JSString *)(const void *)cell)->fiber, __ATOMIC_ACQUIRE);
    if (fiber & isRopeInPointer || !(((const StringImpl *)fiber)->hashAndFlags & StringImpl_flagIsAtom))
        return NULL;
    return (const StringImpl *)fiber;
}
FTL_NODE(HasOwnProperty)
{
    FTLOutput *o = &l->out;
    const DFGEdge e = FTL_CHILD2;
    const DFGUseKind use = DFGEdge_useKind(e);
    FTL_ASSERT(use == StringUse || use == SymbolUse || use == UntypedUse);
    LBasicBlock slowCase = OUT(newBlock)(o), continuation = OUT(newBlock)(o), lastNext;
    LValue object = SELF(lowObject)(l, FTL_CHILD1), key = use == StringUse ? SELF(lowString)(l, e) : use == SymbolUse ? SELF(lowSymbol)(l, e) : SELF(lowJSValue)(l, e), letters;
    const StringImpl *known = constantName(l, e);
    const bool canBeRope = SELF(provenType)(l, e) & SpecString & ~SpecStringResolved;
    if (known) {
        letters = OUT(constIntPtr)(o, known);
        lastNext = OUT(insertNewBlocksBefore)(o, slowCase);
    } else if (use == SymbolUse) {
        letters = OUT(loadPtrAt)(o, key, HEAP(Symbol_symbolImpl));
        lastNext = OUT(insertNewBlocksBefore)(o, slowCase);
    } else {
        LBasicBlock resolvedCase = OUT(newBlock)(o), hasLetters = OUT(newBlock)(o);
        FTLValueFromBlock found[2];
        uint32_t count = 0;
        LValue isResolved = o->booleanTrue, fiber;
        if (use == UntypedUse) {
            const SpeculatedType type = SELF(provenType)(l, e);
            LBasicBlock cellCase = OUT(newBlock)(o), stringCase = OUT(newBlock)(o), notStringCase = OUT(newBlock)(o), symbolCase = OUT(newBlock)(o);
            OUT(branch)(o, SELF(isCell)(l, key, type), FTLWeightedTarget_usually(cellCase), FTLWeightedTarget_rarely(slowCase));
            lastNext = OUT(appendTo)(o, cellCase, notStringCase);
            OUT(branch)(o, SELF(isString)(l, key, type & SpecCell), FTLWeightedTarget_unsure(stringCase), FTLWeightedTarget_unsure(notStringCase));
            OUT(appendTo)(o, notStringCase, symbolCase);
            OUT(branch)(o, SELF(isSymbol)(l, key, type & SpecCell), FTLWeightedTarget_unsure(symbolCase), FTLWeightedTarget_unsure(slowCase));
            OUT(appendTo)(o, symbolCase, stringCase);
            found[count++] = OUT(anchor)(o, OUT(loadPtrAt)(o, key, HEAP(Symbol_symbolImpl)));
            OUT(jump)(o, hasLetters);
            OUT(appendTo)(o, stringCase, resolvedCase);
        } else
            lastNext = OUT(insertNewBlocksBefore)(o, resolvedCase);
        fiber = OUT(loadPtrAt)(o, key, l->heaps->JSString_value);
        if (canBeRope)
            isResolved = OUT(testIsZero64)(o, fiber, OUT(constInt64)(o, isRopeInPointer));
        OUT(branch)(o, isResolved, FTLWeightedTarget_usually(resolvedCase), FTLWeightedTarget_rarely(slowCase));
        OUT(appendTo)(o, resolvedCase, hasLetters);
        found[count++] = OUT(anchor)(o, fiber);
        OUT(branch)(o, OUT(testIsZero32)(o, OUT(load32At)(o, fiber, HEAP(StringImpl_state)), OUT(constInt32)(o, StringImpl_flagIsAtom)), FTLWeightedTarget_rarely(slowCase), FTLWeightedTarget_usually(hasLetters));
        OUT(appendTo)(o, hasLetters, slowCase);
        letters = OUT(phi)(o, B3_Int64, count, found);
    }
    LValue hash = known ? OUT(constInt32)(o, (int32_t)(known->hashAndFlags >> StringImpl_flagCount)) : OUT(lShr)(o, OUT(load32At)(o, letters, HEAP(StringImpl_state)), OUT(constInt32)(o, StringImpl_flagCount));
    LValue structureID = OUT(load32At)(o, object, HEAP(JSCell_structureID));
    LValue index = OUT(zeroExtPtr)(o, OUT(bitAnd)(o, OUT(add)(o, hash, structureID), OUT(constInt32)(o, HasOwnPropertyCache_size - 1)));
    LValue cache = OUT(constIntPtr)(o, VM_ensureHasOwnPropertyCache(l->graph->vm));
#define ENTRY(field) OUT(baseIndex)(o, HEAP(HasOwnPropertyCache), cache, index, ValueEmpty, offsetof(HasOwnPropertyCache_Entry, field))
    LValue sameStructure = OUT(equal)(o, structureID, OUT(load32)(o, ENTRY(structureID))), sameName = OUT(equal)(o, letters, OUT(loadPtr)(o, ENTRY(impl)));
    FTLValueFromBlock results[2] = { OUT(anchor)(o, OUT(load8ZeroExt32)(o, ENTRY(result))) };
#undef ENTRY
    OUT(branch)(o, OUT(notZero32)(o, OUT(bitAnd)(o, sameStructure, sameName)), FTLWeightedTarget_usually(continuation), FTLWeightedTarget_rarely(slowCase));
    OUT(appendTo)(o, slowCase, continuation);
    results[1] = OUT(anchor)(o, OUT(notZero64)(o, FTL_VM_CALL(l, B3_Int64, HasOwnProperty, realm(l), object, key)));
    OUT(jump)(o, continuation);
    OUT(appendTo)(o, continuation, lastNext);
    SELF(setBoolean)(l, OUT(phi)(o, B3_Int32, 2, results));
}

/// An ordinary source without elements and names has nothing to give.
FTL_NODE(ObjectAssign)
{
    FTLOutput *o = &l->out;
    LValue target = SELF(lowCell)(l, FTL_CHILD1);
    if (DFGEdge_useKind(FTL_CHILD2) == UntypedUse) {
        (void)FTL_VM_CALL(l, B3_Void, ObjectAssignUntyped, realm(l), target, SELF(lowJSValue)(l, FTL_CHILD2));
        return;
    }
    FTL_ASSERT(DFGEdge_useKind(FTL_CHILD2) == ObjectUse);
    LValue source = SELF(lowObject)(l, FTL_CHILD2);
    LBasicBlock noElements = OUT(newBlock)(o), noNames = OUT(newBlock)(o), generic = OUT(newBlock)(o), continuation = OUT(newBlock)(o);
    OUT(branch)(o, OUT(equal)(o, OUT(load8ZeroExt32At)(o, source, HEAP(JSCell_typeInfoType)), OUT(constInt32)(o, FinalObjectType)), FTLWeightedTarget_unsure(noElements), FTLWeightedTarget_unsure(generic));
    LBasicBlock lastNext = OUT(appendTo)(o, noElements, noNames);
    OUT(branch)(o, OUT(testIsZero32)(o, OUT(load8ZeroExt32At)(o, source, HEAP(JSCell_indexingTypeAndMisc)), OUT(constInt32)(o, IndexingShapeMask)), FTLWeightedTarget_unsure(noNames), FTLWeightedTarget_unsure(generic));
    OUT(appendTo)(o, noNames, generic);
    OUT(branch)(o, OUT(isZero64)(o, OUT(load64At)(o, SELF(loadStructure)(l, source), HEAP(Structure_seenProperties))), FTLWeightedTarget_unsure(continuation), FTLWeightedTarget_unsure(generic));
    OUT(appendTo)(o, generic, continuation);
    (void)FTL_VM_CALL(l, B3_Void, ObjectAssignObject, realm(l), target, source);
    OUT(jump)(o, continuation);
    OUT(appendTo)(o, continuation, lastNext);
}

/// Two nodes that the lowering of calls has no body for yet; its body goes first where there is one.
FTL_NODE(GetExecutable)
{
    FTLOutput *o = &l->out;
    LValue function = SELF(lowCell)(l, FTL_CHILD1);
    SELF(speculateFunctionCell)(l, FTL_CHILD1, function);
    LBasicBlock hasRareData = OUT(newBlock)(o), continuation = OUT(newBlock)(o);
    LValue executableOrRareData = OUT(loadPtrAt)(o, function, HEAP(JSFunction_executableOrRareData));
    FTLValueFromBlock results[2] = { OUT(anchor)(o, executableOrRareData) };
    OUT(branch)(o, OUT(testIsZero64)(o, executableOrRareData, OUT(constInt64)(o, 1)), FTLWeightedTarget_unsure(continuation), FTLWeightedTarget_unsure(hasRareData));
    LBasicBlock lastNext = OUT(appendTo)(o, hasRareData, continuation);
    results[1] = OUT(anchor)(o, OUT(loadPtr)(o, OUT(address)(o, executableOrRareData, HEAP(FunctionRareData_executable), -1)));
    OUT(jump)(o, continuation);
    OUT(appendTo)(o, continuation, lastNext);
    SELF(setJSValue)(l, OUT(phi)(o, B3_Int64, 2, results));
}
FTL_NODE(SetFunctionName) { (void)FTL_VM_CALL(l, B3_Void, SetFunctionName, realm(l), SELF(lowCell)(l, FTL_CHILD1), SELF(lowJSValue)(l, FTL_CHILD2)); }
