#include "testing.h"
#include "dfg_phases.h"
#include "DFGValidate.h"
#include "DFGStrengthReduction.h"
#include "operations.h"
#include "assembler.h"
#include "executable.h"
#include "inline_cache.h"
#include "profile.h"
#include "watch.h"
#include "../runtime/StringImpl.h"
#include "../interpreter/Interpreter.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK_EQ(a, b) ((__typeof__((a) + 0))(a) == (__typeof__((a) + 0))(b) ? (void)0 : (fprintf(stderr, "%s:%d: %s (%lld) != %s (%lld)\n", __FILE__, __LINE__, #a, (long long)(a), #b, (long long)(b)), Test_fail(__FILE__, __LINE__, #a " == " #b)))

enum {
    STRUCT_FINAL_WATCHED = 0,
    STRUCT_FINAL_UNWATCHED = 1,
    STRUCT_ARRAY_INT32 = 2,
    STRUCT_ARRAY_DOUBLE = 3,
    STRUCT_ARRAY_CONTIGUOUS = 4,
    STRUCT_STRING = 5,
    STRUCT_SYMBOL = 6,
    STRUCT_FUNCTION = 7,
    STRUCT_ACTIVATION = 8,
    STRUCT_ARGUMENTS = 9,
    STRUCT_PROMISE = 10,
    STRUCT_REGEXP = 11,
    STRUCT_COUNT = 12
};

static const ClassInfo testObjectClass = { .className = "Object", .inheritsJSTypeRange = { 1, 0 } };
static const ClassInfo testArrayClass = { .className = "Array", .parentClass = &testObjectClass, .inheritsJSTypeRange = { ArrayType, DerivedArrayType } };
static const ClassInfo testStringClass = { .className = "String", .inheritsJSTypeRange = { StringType, StringType } };
static const ClassInfo testSymbolClass = { .className = "Symbol", .inheritsJSTypeRange = { SymbolType, SymbolType } };
static const ClassInfo testFunctionClass = { .className = "Function", .parentClass = &testObjectClass, .inheritsJSTypeRange = { JSFunctionType, JSFunctionType } };

static _Alignas(16) Structure testStructures[STRUCT_COUNT];
static const bool structMayWatch[STRUCT_COUNT] = {
    [STRUCT_FINAL_WATCHED] = true,
    [STRUCT_FINAL_UNWATCHED] = false,
    [STRUCT_ARRAY_INT32] = true,
    [STRUCT_ARRAY_DOUBLE] = true,
    [STRUCT_ARRAY_CONTIGUOUS] = true,
    [STRUCT_STRING] = false,
    [STRUCT_SYMBOL] = false,
    [STRUCT_FUNCTION] = true,
    [STRUCT_ACTIVATION] = true,
    [STRUCT_ARGUMENTS] = true,
    [STRUCT_PROMISE] = true,
    [STRUCT_REGEXP] = true,
};

static StringImpl testSingleImpls[256];
static JSString testSingleStrings[256];
static JSString *testSinglePtrs[256];
static StringImpl testTypeofImpls[10];
static JSString testTypeofStrings[10];
static JSObject testObjects[16];
static CommonIdentifiers testPropertyNames;
static VMStructures testVMStructures;
static RealmWatchpointSets testRealmWatchpoints;
static _Alignas(16) uint8_t testGlobalBytes[4096];
static _Alignas(16) uint8_t testVMBytes[4096];
static JSGlobalObject *const testGlobalPtr = (JSGlobalObject *)(void *)testGlobalBytes;
static VM *const testVMPtr = (VM *)(void *)testVMBytes;
static CodeBlock testCodeBlockStorage;
static UnlinkedCodeBlock testUnlinkedStorage;
static DFGPlan testPlanStorage;

static _Thread_local bool worldWatchAll = true;
static _Thread_local bool worldWatched[STRUCT_COUNT];
static _Thread_local uint32_t worldLiveLocalMask = 0xffffu;
static _Thread_local uint32_t worldExitSiteMask;
static _Thread_local bool worldKillLocalAtExit;
static _Thread_local uint32_t worldKillLocalIndex;
static _Thread_local uint32_t worldKillAtBc;

uintptr_t structureIDBase;
const uint32_t MIN_ARRAY_STORAGE_CONSTRUCTION_LENGTH = 1024;

static void initWorldOnce(void)
{
    static const struct { uint8_t type, mode; const ClassInfo *info; } rows[STRUCT_COUNT] = {
        [STRUCT_FINAL_WATCHED] = { FinalObjectType, 0x00, &testObjectClass },
        [STRUCT_FINAL_UNWATCHED] = { FinalObjectType, 0x00, &testObjectClass },
        [STRUCT_ARRAY_INT32] = { ArrayType, (uint8_t)(IsArray | Int32Shape), &testArrayClass },
        [STRUCT_ARRAY_DOUBLE] = { ArrayType, (uint8_t)(IsArray | DoubleShape), &testArrayClass },
        [STRUCT_ARRAY_CONTIGUOUS] = { ArrayType, (uint8_t)(IsArray | ContiguousShape), &testArrayClass },
        [STRUCT_STRING] = { StringType, 0x00, &testStringClass },
        [STRUCT_SYMBOL] = { SymbolType, 0x00, &testSymbolClass },
        [STRUCT_FUNCTION] = { JSFunctionType, 0x00, &testFunctionClass },
        [STRUCT_ACTIVATION] = { LexicalEnvironmentType, 0x00, &testObjectClass },
        [STRUCT_ARGUMENTS] = { DirectArgumentsType, 0x00, &testObjectClass },
        [STRUCT_PROMISE] = { JSPromiseType, 0x00, &testObjectClass },
        [STRUCT_REGEXP] = { RegExpObjectType, 0x00, &testObjectClass },
    };
    for (uint32_t i = 0; i < STRUCT_COUNT; i++) {
        testStructures[i].typeInfoBlob = rows[i].mode | ((uint32_t)rows[i].type << 8);
        testStructures[i].classInfo = rows[i].info;
    }
    for (uint32_t i = 0; i < 256; i++) {
        static uint8_t chars[256];
        chars[i] = (uint8_t)i;
        testSingleImpls[i].length = 1;
        testSingleImpls[i].hashAndFlags = StringImpl_flagIs8Bit;
        testSingleImpls[i].data = &chars[i];
        testSingleStrings[i].fiber = (uintptr_t)&testSingleImpls[i];
        testSinglePtrs[i] = &testSingleStrings[i];
    }
    static const char *const typeofNames[10] = { "undefined", "boolean", "number", "string", "symbol", "bigint", "object", "function", "object", "object" };
    for (uint32_t i = 0; i < 10; i++) {
        testTypeofImpls[i].length = (uint32_t)strlen(typeofNames[i]);
        testTypeofImpls[i].hashAndFlags = StringImpl_flagIs8Bit | StringImpl_flagIsAtom;
        testTypeofImpls[i].data = (const void *)typeofNames[i];
        testTypeofStrings[i].fiber = (uintptr_t)&testTypeofImpls[i];
    }
    testCodeBlockStorage.globalObject = testGlobalPtr;
    testCodeBlockStorage.vm = testVMPtr;
    testCodeBlockStorage.unlinkedCode = &testUnlinkedStorage;
    testPlanStorage.base.vm = testVMPtr;
    testPlanStorage.base.codeBlock = &testCodeBlockStorage;
}

static void resetWorld(void)
{
    worldWatchAll = true;
    memset(worldWatched, 0, sizeof worldWatched);
    worldLiveLocalMask = 0xffffu;
    worldExitSiteMask = 0;
    worldKillLocalAtExit = false;
    worldKillLocalIndex = 0;
    worldKillAtBc = 0;
}

void DFGGate_leave(const char *kind, const char *what, int line)
{
    fprintf(stderr, "DFG trap (%s) at %s:%d\n", kind ? kind : "", what ? what : "", line);
    Test_fail(__FILE__, __LINE__, what ? what : "DFGGate_leave");
}

static bool isTestStructure(const Structure *s)
{
    return (uintptr_t)s - (uintptr_t)testStructures < sizeof testStructures;
}

bool Structure_dfgMayWatch(const Structure *s)
{
    if (!worldWatchAll)
        return false;
    return isTestStructure(s) ? structMayWatch[s - testStructures] : true;
}

void DFGGraph_watch(DFGGraph *g, Structure *s)
{
    (void)g;
    if (isTestStructure(s))
        worldWatched[s - testStructures] = true;
}

bool DFGGraph_tryWatch(DFGGraph *g, Structure *s)
{
    if (!Structure_dfgMayWatch(s))
        return false;
    DFGGraph_watch(g, s);
    return true;
}

bool DFGGraph_isWatched(DFGGraph *g, Structure *s)
{
    (void)g;
    return isTestStructure(s) && worldWatched[s - testStructures];
}

Structure *DFGGraph_registerStructure(DFGGraph *g, Structure *s) { (void)g; return s; }
void DFGGraph_assertIsRegistered(DFGGraph *g, Structure *s) { (void)g; CHECK(s != NULL); }
Structure *DFGGraph_stringStructure(DFGGraph *g) { (void)g; return &testStructures[STRUCT_STRING]; }
Structure *DFGGraph_symbolStructure(DFGGraph *g) { (void)g; return &testStructures[STRUCT_SYMBOL]; }
ArrayModes arrayModesFromStructure(const Structure *s) { return s ? (UINT32_C(1) << (s->typeInfoBlob & 0x1fu)) : 0; }
bool isResizableOrGrowableSharedTypedArrayIncludingDataView(const ClassInfo *classInfo) { (void)classInfo; return false; }

DFGFrozenValue *DFGGraph_freeze(DFGGraph *g, JSValue v)
{
    Vector_for(&g->frozenValues, i) {
        if (g->frozenValues.data[i]->value == v)
            return g->frozenValues.data[i];
    }
    DFGFrozenValue *f = Arena_allocate(g->arena, sizeof *f);
    *f = (DFGFrozenValue){ .value = v };
    if (JSValue_isCell(v))
        f->structure = &testStructures[STRUCT_FINAL_WATCHED];
    Vector_append(g->arena, &g->frozenValues, f);
    if (JSValue_isInt32(v))
        Vector_append(g->arena, &g->uint32ValuesInUse, (uint32_t)JSValue_asInt32(v));
    return f;
}

DFGFrozenValue *DFGGraph_freezeStrong(DFGGraph *g, JSValue v)
{
    DFGFrozenValue *f = DFGGraph_freeze(g, v);
    f->isStrong = true;
    return f;
}

bool DFGGraph_isSafeToLoad(DFGGraph *g, JSObject *base, PropertyOffset offset) { (void)g, (void)base, (void)offset; return false; }
bool DFGGraph_hasExitSite(DFGGraph *g, CodeOrigin at, uint8_t exitKind) { (void)g, (void)at; return (worldExitSiteMask & (UINT32_C(1) << (exitKind & 31u))) != 0; }
bool DFGGraph_hasGlobalExitSite(DFGGraph *g, CodeOrigin at, uint8_t exitKind) { return DFGGraph_hasExitSite(g, at, exitKind); }

void DFGGraph_forAllLiveInBytecode(DFGGraph *g, CodeOrigin at, void (*each)(void *data, DFGOperand o), void *data)
{
    (void)at;
    for (uint32_t a = 0; a < g->operands.arguments; a++)
        each(data, (DFGOperand){ DFG_OPERAND_ARGUMENT, (int32_t)a });
    for (uint32_t l = 0; l < g->operands.locals && l < 32; l++) {
        if (worldLiveLocalMask & (UINT32_C(1) << l))
            each(data, (DFGOperand){ DFG_OPERAND_LOCAL, (int32_t)l });
    }
}

void DFG_forAllKilledOperands(DFGGraph *g, const DFGNode *before, const DFGNode *after, void (*each)(void *data, DFGOperand o), void *data)
{
    (void)g;
    if (worldKillLocalAtExit && before && before->origin.forExit.bytecodeIndex == BytecodeIndex_make(worldKillAtBc, 0) && (!after || before->origin.forExit.bytecodeIndex != after->origin.forExit.bytecodeIndex))
        each(data, (DFGOperand){ DFG_OPERAND_LOCAL, (int32_t)worldKillLocalIndex });
}

bool DFGGraph_willCatchExceptionInMachineFrame(DFGGraph *g, CodeOrigin at, CodeOrigin *catchOrigin, const UnlinkedHandlerInfo **handler)
{
    (void)g, (void)at, (void)catchOrigin, (void)handler;
    return false;
}

bool DFGGraph_tryWatchAbsence(DFGGraph *g, JSGlobalObject *ctx, Structure *headStructure, JSAtom uid) { (void)g, (void)ctx, (void)headStructure, (void)uid; return false; }
bool DFGGraph_tryWatchArrayIteratorProtocol(DFGGraph *g, DFGNode *iterable, const DFGAbstractValue *v) { (void)g, (void)iterable, (void)v; return false; }
bool DFGGraph_tryWatchSetIteratorProtocol(DFGGraph *g, DFGNode *iterable, const DFGAbstractValue *v) { (void)g, (void)iterable, (void)v; return false; }
bool DFGGraph_watchCondition(DFGGraph *g, const ObjectPropertyCondition *c) { (void)g, (void)c; return false; }
void DFGGraph_watchFunctionExecutable(DFGGraph *g, FunctionExecutable *e) { (void)g, (void)e; }
JSValue DFGGraph_tryGetConstantClosureVar(DFGGraph *g, JSValue scope, uint32_t offset) { (void)g, (void)scope, (void)offset; return ValueEmpty; }
JSValue DFGGraph_tryGetConstantProperty(DFGGraph *g, JSValue base, const StructureSet *set, PropertyOffset offset) { (void)g, (void)base, (void)set, (void)offset; return ValueEmpty; }
JSArrayBufferView *DFGGraph_tryGetFoldableView(DFGGraph *g, JSValue v) { (void)g, (void)v; return NULL; }
bool DFGGraph_isWatchingGlobalObjectWatchpoint(DFGGraph *g, JSGlobalObject *ctx, WatchpointSet *set) { (void)g, (void)ctx, (void)set; return worldWatchAll; }

bool canUseMegamorphicGetById(JSAtom uid) { return uid != 0; }
bool canUseMegamorphicInById(JSAtom uid) { return uid != 0; }
bool canUseMegamorphicPutById(JSAtom uid) { return uid != 0; }
JSAtom CacheableIdentifier_uid(CacheableIdentifier i) { return (JSAtom)(i.bits >> 1); }
bool JSAtom_isSymbol(VM *vm, JSAtom name) { (void)vm, (void)name; return false; }
bool JSAtom_isPrivateName(VM *vm, JSAtom name) { (void)vm, (void)name; return false; }
bool JSBigInt_equals(const JSBigInt *x, const JSBigInt *y) { return x == y; }
JSCell *JSFunction_executable(const JSFunction *f) { (void)f; return NULL; }
Structure *JSFunction_selectStructureForNewFuncExp(JSGlobalObject *ctx, FunctionExecutable *e) { (void)ctx, (void)e; return &testStructures[STRUCT_FUNCTION]; }
bool JSBoundFunction_canSkipNameAndLengthMaterialization(JSGlobalObject *ctx, Structure *s) { (void)ctx, (void)s; return false; }
JSValue JSObject_getConstantOfSparseMapConcurrently(const JSObject *o, uint32_t index) { (void)o, (void)index; return ValueEmpty; }
JSAtom JSString_tryGetAtomConcurrently(const JSString *s) { (void)s; return 0; }
bool StringView_equal(StringView a, StringView b) { return a.length == b.length && (!a.length || !memcmp(a.data, b.data, a.length)); }

StringImpl *StringImpl_create8BitIfPossible(const uint16_t *letters, uint32_t length)
{
    StringImpl *s = calloc(1, sizeof *s + length + 1);
    uint8_t *buf = (uint8_t *)(s + 1);
    for (uint32_t i = 0; i < length; i++)
        buf[i] = (uint8_t)letters[i];
    s->length = length;
    s->hashAndFlags = StringImpl_flagIs8Bit;
    s->data = buf;
    return s;
}

uint32_t Number_toLetters(double value, uint32_t radix, char *buffer, size_t size)
{
    if (radix == 10 && value >= INT32_MIN && value <= INT32_MAX && value == (int32_t)value)
        return (uint32_t)snprintf(buffer, size, "%d", (int32_t)value);
    return (uint32_t)snprintf(buffer, size, "%g", value);
}

bool DFG_reduceRegExp(DFGStrengthReduction *p) { (void)p; return false; }
RegisterSet RegisterSet_dfgCalleeSaveRegisters(void) { return (RegisterSet){ 0 }; }
bool MacroAssembler_supportsFloat16(void) { return false; }
double operationMathPow(double x, double y) { return y != y || (fabs(x) == 1.0 && isinf(y)) ? NAN : pow(x, y); }
double operationRoundDouble(double x) { return isfinite(x) ? copysign(ceil(x) - (ceil(x) - 0.5 > x), x) : x; }

bool concurrentJSMapHashOfLetters(const StringImpl *s, uint32_t *hash)
{
    uint32_t h = 17;
    for (uint32_t i = 0; i < s->length; i++)
        h = h * 31u + ((const uint8_t *)s->data)[i];
    *hash = h;
    return true;
}

bool concurrentJSMapHash(JSValue key, uint32_t *hash)
{
    if (JSValue_isCell(key))
        return false;
    *hash = (uint32_t)(key ^ (key >> 32)) * 2654435761u;
    return true;
}

RealmWatchpointSets *JSGlobalObject_watchpoints(JSGlobalObject *ctx) { (void)ctx; return &testRealmWatchpoints; }
JSCell *JSGlobalObject_cell(JSGlobalObject *ctx) { return (JSCell *)ctx; }
JSObject *JSGlobalObject_globalThis(JSGlobalObject *ctx) { (void)ctx; return &testObjects[0]; }
JSObject *JSGlobalObject_booleanPrototype(JSGlobalObject *ctx) { (void)ctx; return &testObjects[1]; }
JSObject *JSGlobalObject_numberPrototype(JSGlobalObject *ctx) { (void)ctx; return &testObjects[2]; }
JSObject *JSGlobalObject_stringPrototype(JSGlobalObject *ctx) { (void)ctx; return &testObjects[3]; }
JSObject *JSGlobalObject_symbolPrototype(JSGlobalObject *ctx) { (void)ctx; return &testObjects[4]; }
JSObject *JSGlobalObject_arrayConstructor(JSGlobalObject *ctx) { (void)ctx; return &testObjects[5]; }
JSObject *JSGlobalObject_objectConstructor(JSGlobalObject *ctx) { (void)ctx; return &testObjects[6]; }
JSObject *JSGlobalObject_promiseConstructor(JSGlobalObject *ctx) { (void)ctx; return &testObjects[7]; }
JSObject *JSGlobalObject_functionProtoHasInstanceSymbolFunction(JSGlobalObject *ctx) { (void)ctx; return NULL; }
JSFunction *JSGlobalObject_numberProtoToStringFunction(JSGlobalObject *ctx) { (void)ctx; return NULL; }
Structure *JSGlobalObject_activationStructure(JSGlobalObject *ctx) { (void)ctx; return &testStructures[STRUCT_ACTIVATION]; }
Structure *JSGlobalObject_asyncFunctionStructure(JSGlobalObject *ctx) { (void)ctx; return &testStructures[STRUCT_FUNCTION]; }
Structure *JSGlobalObject_asyncGeneratorFunctionStructure(JSGlobalObject *ctx) { (void)ctx; return &testStructures[STRUCT_FUNCTION]; }
Structure *JSGlobalObject_boundFunctionStructure(JSGlobalObject *ctx) { (void)ctx; return &testStructures[STRUCT_FUNCTION]; }
Structure *JSGlobalObject_clonedArgumentsStructure(JSGlobalObject *ctx) { (void)ctx; return &testStructures[STRUCT_ARGUMENTS]; }
Structure *JSGlobalObject_directArgumentsStructure(JSGlobalObject *ctx) { (void)ctx; return &testStructures[STRUCT_ARGUMENTS]; }
Structure *JSGlobalObject_emptyObjectStructureConcurrently(JSGlobalObject *ctx, uint32_t capacity) { (void)ctx, (void)capacity; return &testStructures[STRUCT_FINAL_WATCHED]; }
Structure *JSGlobalObject_generatorFunctionStructure(JSGlobalObject *ctx) { (void)ctx; return &testStructures[STRUCT_FUNCTION]; }
Structure *JSGlobalObject_nullPrototypeObjectStructure(JSGlobalObject *ctx) { (void)ctx; return &testStructures[STRUCT_FINAL_WATCHED]; }
Structure *JSGlobalObject_objectStructureForObjectConstructor(JSGlobalObject *ctx) { (void)ctx; return &testStructures[STRUCT_FINAL_WATCHED]; }
Structure *JSGlobalObject_promiseStructure(JSGlobalObject *ctx) { (void)ctx; return &testStructures[STRUCT_PROMISE]; }
Structure *JSGlobalObject_promiseStructureConcurrently(JSGlobalObject *ctx) { (void)ctx; return &testStructures[STRUCT_PROMISE]; }
Structure *JSGlobalObject_regExpMatchesArrayStructure(JSGlobalObject *ctx) { (void)ctx; return &testStructures[STRUCT_ARRAY_CONTIGUOUS]; }
Structure *JSGlobalObject_regExpMatchesArrayWithIndicesStructure(JSGlobalObject *ctx) { (void)ctx; return &testStructures[STRUCT_ARRAY_CONTIGUOUS]; }
Structure *JSGlobalObject_regExpStructure(JSGlobalObject *ctx) { (void)ctx; return &testStructures[STRUCT_REGEXP]; }
Structure *JSGlobalObject_restParameterStructure(JSGlobalObject *ctx) { (void)ctx; return &testStructures[STRUCT_ARRAY_CONTIGUOUS]; }
Structure *JSGlobalObject_scopedArgumentsStructure(JSGlobalObject *ctx) { (void)ctx; return &testStructures[STRUCT_ARGUMENTS]; }
Structure *JSGlobalObject_stringObjectStructure(JSGlobalObject *ctx) { (void)ctx; return &testStructures[STRUCT_FINAL_WATCHED]; }
Structure *JSGlobalObject_typedArrayStructureConcurrently(JSGlobalObject *ctx, uint8_t type, bool resizable) { (void)ctx, (void)type, (void)resizable; return &testStructures[STRUCT_FINAL_WATCHED]; }

Structure *JSGlobalObject_originalArrayStructureForIndexingType(JSGlobalObject *ctx, uint8_t indexing)
{
    (void)ctx;
    uint8_t shape = indexing & IndexingShapeMask;
    if (shape == Int32Shape)
        return &testStructures[STRUCT_ARRAY_INT32];
    if (shape == DoubleShape)
        return &testStructures[STRUCT_ARRAY_DOUBLE];
    return &testStructures[STRUCT_ARRAY_CONTIGUOUS];
}

Structure *JSGlobalObject_arrayStructureForIndexingTypeDuringAllocation(JSGlobalObject *ctx, uint8_t indexing)
{
    return JSGlobalObject_originalArrayStructureForIndexingType(ctx, indexing);
}

const CommonIdentifiers *VM_propertyNames(VM *vm) { (void)vm; return &testPropertyNames; }
VMStructures *VM_structures(VM *vm) { (void)vm; return &testVMStructures; }
JSString *const *VM_singleCharacterStrings(VM *vm) { (void)vm; return testSinglePtrs; }
JSString *VM_typeofString(VM *vm, TypeofType type) { (void)vm; return &testTypeofStrings[(uint32_t)type % 10u]; }
Structure *VM_cellButterflyStructure(VM *vm) { (void)vm; return &testStructures[STRUCT_FINAL_WATCHED]; }
Structure *VM_cellButterflyOnlyAtomStringsStructure(VM *vm) { (void)vm; return &testStructures[STRUCT_FINAL_WATCHED]; }
JSPropertyNameEnumerator *VM_emptyPropertyNameEnumerator(VM *vm) { (void)vm; return NULL; }
HasOwnPropertyCache_Entry *VM_hasOwnPropertyCache(VM *vm) { (void)vm; return NULL; }
JSBigInt *VM_heapBigIntConstantOne(VM *vm) { (void)vm; return NULL; }
static VMTexts testVMTexts;
VMTexts *VM_texts(VM *vm) { (void)vm; return &testVMTexts; }

PropertyOffset Structure_maxOffset(const Structure *s) { (void)s; return 0; }
uint32_t Structure_outOfLineCapacity(PropertyOffset maxOffset) { (void)maxOffset; return 0; }
StructureRareData *Structure_tryRareData(const Structure *s) { (void)s; return NULL; }
PropertyOffset Structure_getConcurrently(Structure *s, JSAtom name, uint32_t *attributes) { (void)s, (void)name, (void)attributes; return invalidOffset; }
bool Structure_propertyAccessesAreCacheable(const Structure *s) { (void)s; return false; }
bool Structure_propertyAccessesAreCacheableForAbsence(const Structure *s) { (void)s; return false; }
bool WatchpointSet_isStillValid(const WatchpointSet *s) { (void)s; return worldWatchAll; }
WatchpointState InlineWatchpointSet_state(const InlineWatchpointSet *s) { (void)s; return worldWatchAll ? IsWatched : IsInvalidated; }
void *InferredValue_inferredValue(const InferredValue *v) { (void)v; return NULL; }
void DesiredWatchpoints_addLazilyInlineSet(Arena *a, DesiredWatchpoints *d, InlineWatchpointSet *set) { (void)a, (void)d, (void)set; }
bool ObjectPropertyCondition_structureEnsuresValidity(VM *vm, const ObjectPropertyCondition *c, Concurrency where, Structure *structure) { (void)vm, (void)c, (void)where, (void)structure; return false; }
ObjectPropertyCondition ObjectPropertyCondition_attemptToMakeEquivalenceWithoutBarrier(const ObjectPropertyCondition *c) { return *c; }
CallData getConstructData(JSValue value) { (void)value; return (CallData){ 0 }; }

SpeculatedType ArgumentValueProfile_computeUpdatedPrediction(ArgumentValueProfile *p) { (void)p; return SpecNone; }
void ArrayProfile_computeUpdatedPrediction(ArrayProfile *p, CodeBlock *code) { (void)p, (void)code; }
ArrayProfile *CodeBlock_getArrayProfile(CodeBlock *code, BytecodeIndex at) { (void)code, (void)at; return NULL; }
const ArithProfile *CodeBlock_binaryArithProfileForBytecodeIndex(CodeBlock *code, BytecodeIndex at) { (void)code, (void)at; return NULL; }

void CallLinkStatus_filter(CallLinkStatus *s, JSValue callee) { (void)s, (void)callee; }
void GetByStatus_filter(Arena *a, GetByStatus *s, const StructureSet *set) { (void)a, (void)s, (void)set; }
void PutByStatus_filter(Arena *a, PutByStatus *s, const StructureSet *set) { (void)a, (void)s, (void)set; }
void InByStatus_filter(Arena *a, InByStatus *s, const StructureSet *set) { (void)a, (void)s, (void)set; }
void DeleteByStatus_filter(Arena *a, DeleteByStatus *s, const StructureSet *set) { (void)a, (void)s, (void)set; }
void CheckPrivateBrandStatus_filter(Arena *a, CheckPrivateBrandStatus *s, const StructureSet *set) { (void)a, (void)s, (void)set; }
void SetPrivateBrandStatus_filter(Arena *a, SetPrivateBrandStatus *s, const StructureSet *set) { (void)a, (void)s, (void)set; }
GetByStatus GetByStatus_computeForStructures(Arena *a, JSGlobalObject *ctx, const StructureSet *set, CacheableIdentifier id, bool isDirect) { (void)a, (void)ctx, (void)set, (void)id, (void)isDirect; return (GetByStatus){ 0 }; }
PutByStatus PutByStatus_computeForStructures(Arena *a, JSGlobalObject *ctx, const StructureSet *set, CacheableIdentifier id, bool isDirect, uint8_t kind) { (void)a, (void)ctx, (void)set, (void)id, (void)isDirect, (void)kind; return (PutByStatus){ 0 }; }
bool PutByVariant_reallocatesStorage(const ICVariant *v) { (void)v; return false; }
CallLinkStatus *RecordedStatuses_addCallLinkStatus(Arena *a, RecordedStatuses *r, CodeOrigin origin, const CallLinkStatus *status) { (void)a, (void)r, (void)origin, (void)status; return NULL; }
ICStatusOfAccess *RecordedStatusList_add(Arena *a, RecordedStatusList *l, CodeOrigin origin, const ICStatusOfAccess *status) { (void)a, (void)l, (void)origin, (void)status; return NULL; }

static DFGGraph *readGraph(Arena *arena, const char *text)
{
    char message[256] = "";
    DFGGraph *g = DFG_readGraph(arena, text, message, sizeof message);
    if (!g) {
        fprintf(stderr, "DFG_readGraph failed: %s\n", message);
        Test_fail(__FILE__, __LINE__, "DFG_readGraph succeeded");
    }
    g->vm = testVMPtr;
    g->codeBlock = &testCodeBlockStorage;
    g->profiledBlock = &testCodeBlockStorage;
    g->plan = &testPlanStorage.base;
    return g;
}

static void checkRoundTrip(DFGGraph *g, const char *label, bool recomputeCFA)
{
    Arena checkArena;
    Arena_begin(&checkArena);
    const char *first = DFGGraph_toText(g, label);
    DFGGraph *again = readGraph(&checkArena, first);
    if (recomputeCFA)
        CHECK(DFG_performCFA(again));
    const char *second = DFGGraph_toText(again, label);
    CHECK(!strcmp(first, second));
    Arena_end(&checkArena);
}

static uint32_t countOp(const DFGGraph *g, DFGNodeType op)
{
    uint32_t count = 0;
    Vector_for(&g->blocks, b) {
        const DFGBasicBlock *block = g->blocks.data[b];
        if (!block)
            continue;
        for (uint32_t i = 0; i < block->nodes.size; i++) {
            if (block->nodes.data[i]->op == op)
                count++;
        }
    }
    return count;
}

static uint32_t countPhis(const DFGGraph *g)
{
    uint32_t count = 0;
    Vector_for(&g->blocks, b) {
        const DFGBasicBlock *block = g->blocks.data[b];
        if (!block)
            continue;
        count += block->phis.size;
        for (uint32_t i = 0; i < block->nodes.size; i++) {
            if (block->nodes.data[i]->op == DFG_Phi)
                count++;
        }
    }
    return count;
}

static DFGNode *findFirstOp(const DFGGraph *g, DFGNodeType op)
{
    Vector_for(&g->blocks, b) {
        const DFGBasicBlock *block = g->blocks.data[b];
        if (!block)
            continue;
        for (uint32_t i = 0; i < block->nodes.size; i++) {
            if (block->nodes.data[i]->op == op)
                return block->nodes.data[i];
        }
    }
    return NULL;
}

static uint32_t countBlocks(const DFGGraph *g)
{
    uint32_t count = 0;
    Vector_for(&g->blocks, b) {
        if (g->blocks.data[b])
            count++;
    }
    return count;
}

static void testOSREntryValues(void *a, void *b)
{
    (void)a, (void)b;
    resetWorld();
    DFGAbstractValue value = { 0 };
    JSValue seven = JSValue_fromInt32(7);
    JSValue eight = JSValue_fromInt32(8);
    DFGAbstractValue_setNonCellType(&value, SpecInt32Only);
    CHECK(DFGAbstractValue_validateOSREntryValue(&value, seven, FlushedInt32));
    CHECK(!DFGAbstractValue_validateOSREntryValue(&value, ValueTrue, FlushedInt32));
    CHECK(!DFGAbstractValue_validateOSREntryValue(&value, ValueUndefined, FlushedJSValue));
    value.value = seven;
    CHECK(DFGAbstractValue_validateOSREntryValue(&value, seven, FlushedJSValue));
    CHECK(!DFGAbstractValue_validateOSREntryValue(&value, eight, FlushedJSValue));
    DFGAbstractValue_setNonCellType(&value, SpecInt52Any);
    CHECK(DFGAbstractValue_validateOSREntryValue(&value, seven, FlushedInt52));
    CHECK(!DFGAbstractValue_validateOSREntryValue(&value, ValueFalse, FlushedInt52));
    DFGAbstractValue_makeHeapTop(&value);
    const JSValue inputs[] = { ValueEmpty, ValueNull, ValueUndefined, ValueFalse, ValueTrue };
    for (size_t i = 0; i < sizeof inputs / sizeof *inputs; i++)
        CHECK_EQ(DFGAbstractValue_validateOSREntryValue(&value, inputs[i], FlushedJSValue), inputs[i] != ValueEmpty);
    DFGAbstractValue_makeBytecodeTop(&value);
    for (size_t i = 0; i < sizeof inputs / sizeof *inputs; i++)
        CHECK(DFGAbstractValue_validateOSREntryValue(&value, inputs[i], FlushedJSValue));
}

static void testValidateGraphText(void *a, void *b)
{
    (void)a, (void)b;
    resetWorld();
    static const char validCPS[] =
        "\nDFG for validCPS:\n"
        "  Fixpoint state: BeforeFixpoint; Form: ThreadedCPS; Unification state: GloballyUnified; Ref count state: EverythingIsLive\n"
        "  Arguments for block#0: D@0, D@1\n"
        "\n"
        "Block #0 (bc#0):\n"
        "  Execution count: 1.000000\n"
        "  Predecessors:\n"
        "  Successors:\n"
        "  States: StructuresAreWatched\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: arg1:D@1 arg0:D@0\n"
        "   D@0:<!0:->\tSetArgumentDefinitely(IsFlushed, this(A~BytecodeTop/FlushedJSValue), bc#0, ExitValid)\n"
        "   D@1:<!0:->\tSetArgumentDefinitely(IsFlushed, arg1(B~Int32/FlushedInt32), bc#0, ExitValid)\n"
        "   D@2:< 1:->\tGetLocal(Untyped:D@1, JS|PureInt, Int32, arg1(B~Int32/FlushedInt32), bc#1, ExitValid)\n"
        "   D@3:<!0:->\tReturn(Untyped:D@2, MustGen, bc#2, ExitValid)\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: arg1:D@2 arg0:D@0\n"
        "\n"
        "GC Values:\n";

    static const char invalidUpsilonInCPS[] =
        "\nDFG for badCPS:\n"
        "  Fixpoint state: BeforeFixpoint; Form: ThreadedCPS; Unification state: GloballyUnified; Ref count state: EverythingIsLive\n"
        "  Arguments for block#0: D@0\n"
        "\n"
        "Block #0 (bc#0):\n"
        "  Execution count: 1.000000\n"
        "  Predecessors:\n"
        "  Successors:\n"
        "  States: StructuresAreWatched\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: arg0:D@0\n"
        "   D@0:<!0:->\tSetArgumentDefinitely(IsFlushed, this(A~BytecodeTop/FlushedJSValue), bc#0, ExitValid)\n"
        "   D@1:< 1:->\tJSConstant(JS|PureInt, Int32, Int32: 1, bc#1, ExitValid)\n"
        "   D@2:<!0:->\tUpsilon(Untyped:D@1, MustGen, ^1, bc#1, ExitValid)\n"
        "   D@3:<!0:->\tReturn(Untyped:D@1, MustGen, bc#2, ExitValid)\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: arg0:D@0\n"
        "\n"
        "GC Values:\n";

    static const char invalidMissingTerminal[] =
        "\nDFG for noTerm:\n"
        "  Fixpoint state: BeforeFixpoint; Form: SSA; Unification state: GloballyUnified; Ref count state: EverythingIsLive\n"
        "  Argument formats for entrypoint index: 0 : FlushedJSValue\n"
        "\n"
        "Block #0 (bc#0):\n"
        "  Execution count: 1.000000\n"
        "  Predecessors:\n"
        "  Successors:\n"
        "  States: StructuresAreWatched\n"
        "  Live: \n"
        "   D@0:< 1:->\tJSConstant(JS|PureInt, Int32, Int32: 7, bc#0, ExitValid)\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Live: \n"
        "\n"
        "GC Values:\n";

    Arena arena;
    Arena_begin(&arena);
    DFGGraph *g = readGraph(&arena, validCPS);
    DFG_validate(g, true, "validCPS");
    checkRoundTrip(g, "validCPS", false);
    DFGGraph *bad1 = readGraph(&arena, invalidUpsilonInCPS);
    CHECK_EQ(DFG_findBrokenRule(bad1).rule, DFGRule_UpsilonOnlyInSSA);
    DFGGraph *bad2 = readGraph(&arena, invalidMissingTerminal);
    CHECK_EQ(DFG_findBrokenRule(bad2).rule, DFGRule_BlockHasATerminal);
    char message[128] = "";
    CHECK(!DFG_readGraph(&arena, "\nDFG for broken:\n  garbage\n", message, sizeof message));
    CHECK(!strncmp(message, "line ", 5));
    char invalidVariable[sizeof validCPS];
    memcpy(invalidVariable, validCPS, sizeof validCPS);
    char *variable = strstr(invalidVariable, "arg1(B~");
    CHECK(variable);
    variable[3] = '-';
    CHECK(!DFG_readGraph(&arena, invalidVariable, message, sizeof message));
    const char *link = strstr(validCPS, "arg1:D@1 arg0:D@0");
    CHECK(link);
    static const char *const badLinks[] = {
        "loc-1:D@1", "tmp+1:D@1", "arg 1:D@1", "arg2:D@1", "loc65536:D@1",
        "tmp4294967295:D@1", "arg4294967296:D@1", "loc18446744073709551616:D@1",
        "arg1:D@1tmp5:D@0", "arg1:D@1loc0:D@0", "tmp:D@1"
    };
    for (size_t i = 0; i < sizeof badLinks / sizeof *badLinks; i++) {
        char text[sizeof validCPS + 64];
        snprintf(text, sizeof text, "%.*s%s%s", (int)(link - validCPS), validCPS, badLinks[i], strchr(link, '\n'));
        message[0] = 0;
        CHECK(!DFG_readGraph(&arena, text, message, sizeof message));
        CHECK(!strncmp(message, "line ", 5));
    }
    Arena_end(&arena);
}

static void testCPSRethreadingPhase(void *a, void *b)
{
    (void)a, (void)b;
    resetWorld();
    static const char diamondLoadStore[] =
        "\nDFG for rethreadDiamond:\n"
        "  Fixpoint state: BeforeFixpoint; Form: LoadStore; Unification state: LocallyUnified; Ref count state: EverythingIsLive\n"
        "  Arguments for block#0: D@0, D@1\n"
        "\n"
        "Block #0 (bc#0):\n"
        "  Execution count: 1.000000\n"
        "  Predecessors:\n"
        "  Successors: #1 #2\n"
        "  States: StructuresAreWatched\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: \n"
        "   D@0:<!0:->\tSetArgumentDefinitely(IsFlushed, this(A~BytecodeTop/FlushedJSValue), bc#0, ExitValid)\n"
        "   D@1:<!0:->\tSetArgumentDefinitely(IsFlushed, arg1(B~Bool/FlushedBoolean), bc#0, ExitValid)\n"
        "   D@2:< 1:->\tGetLocal(JS|PureInt, Bool, arg1(B~Bool/FlushedBoolean), bc#1, ExitValid)\n"
        "   D@3:<!0:->\tBranch(Untyped:D@2, MustGen, T:#1, F:#2, bc#1, ExitValid)\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: \n"
        "\n"
        "Block #1 (bc#2):\n"
        "  Execution count: 1.000000\n"
        "  Predecessors: #0\n"
        "  Successors: #3\n"
        "  States: StructuresAreWatched\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: \n"
        "   D@4:< 1:->\tJSConstant(JS|PureInt, Int32, Int32: 10, bc#2, ExitValid)\n"
        "   D@5:<!0:->\tSetLocal(Untyped:D@4, MustGen, loc0(C~Int32/FlushedInt32), bc#2, ExitValid)\n"
        "   D@6:<!0:->\tJump(MustGen, T:#3, bc#3, ExitValid)\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: \n"
        "\n"
        "Block #2 (bc#4):\n"
        "  Execution count: 1.000000\n"
        "  Predecessors: #0\n"
        "  Successors: #3\n"
        "  States: StructuresAreWatched\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: \n"
        "   D@7:< 1:->\tJSConstant(JS|PureInt, Int32, Int32: 20, bc#4, ExitValid)\n"
        "   D@8:<!0:->\tSetLocal(Untyped:D@7, MustGen, loc0(D~Int32/FlushedInt32), bc#4, ExitValid)\n"
        "   D@9:<!0:->\tJump(MustGen, T:#3, bc#5, ExitValid)\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: \n"
        "\n"
        "Block #3 (bc#6):\n"
        "  Execution count: 1.000000\n"
        "  Predecessors: #1 #2\n"
        "  Successors:\n"
        "  States: StructuresAreWatched\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: \n"
        "   D@10:< 1:->\tGetLocal(JS|PureInt, Int32, loc0(E~Int32/FlushedInt32), bc#6, ExitValid)\n"
        "   D@11:<!0:->\tReturn(Untyped:D@10, MustGen, bc#7, ExitValid)\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: \n"
        "\n"
        "GC Values:\n";

    static const char linearNoPhi[] =
        "\nDFG for rethreadLinear:\n"
        "  Fixpoint state: BeforeFixpoint; Form: LoadStore; Unification state: LocallyUnified; Ref count state: EverythingIsLive\n"
        "  Arguments for block#0: D@0\n"
        "\n"
        "Block #0 (bc#0):\n"
        "  Execution count: 1.000000\n"
        "  Predecessors:\n"
        "  Successors: #1\n"
        "  States: StructuresAreWatched\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: \n"
        "   D@0:<!0:->\tSetArgumentDefinitely(IsFlushed, this(A~BytecodeTop/FlushedJSValue), bc#0, ExitValid)\n"
        "   D@1:< 1:->\tJSConstant(JS|PureInt, Int32, Int32: 1, bc#1, ExitValid)\n"
        "   D@2:<!0:->\tSetLocal(Untyped:D@1, MustGen, loc0(B~Int32/FlushedInt32), bc#1, ExitValid)\n"
        "   D@3:<!0:->\tSetLocal(Untyped:D@1, MustGen, loc1(C~Int32/FlushedInt32), bc#2, ExitValid)\n"
        "   D@4:<!0:->\tJump(MustGen, T:#1, bc#3, ExitValid)\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: \n"
        "\n"
        "Block #1 (bc#4):\n"
        "  Execution count: 1.000000\n"
        "  Predecessors: #0\n"
        "  Successors:\n"
        "  States: StructuresAreWatched\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: \n"
        "   D@5:< 1:->\tGetLocal(JS|PureInt, Int32, loc1(D~Int32/FlushedInt32), bc#4, ExitValid)\n"
        "   D@6:<!0:->\tReturn(Untyped:D@5, MustGen, bc#5, ExitValid)\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: \n"
        "\n"
        "GC Values:\n";

    Arena arena;
    Arena_begin(&arena);
    DFGGraph *g = readGraph(&arena, diamondLoadStore);
    CHECK(DFG_performCPSRethreading(g));
    CHECK_EQ(g->form, DFG_ThreadedCPS);
    CHECK(g->blocks.data[3]->phis.size >= 1);
    DFGNode *getLoc = findFirstOp(g, DFG_GetLocal);
    CHECK(getLoc && DFGNode_child(getLoc, 0) != NULL);
    DFGNode *getMerged = g->blocks.data[3]->nodes.data[0];
    CHECK_EQ(getMerged->op, DFG_GetLocal);
    CHECK_EQ(DFGNode_child(getMerged, 0)->op, DFG_Phi);
    DFG_validate(g, true, "CPSRethreading diamond");
    checkRoundTrip(g, "CPSRethreading diamond", false);

    DFGGraph *g2 = readGraph(&arena, linearNoPhi);
    CHECK(DFG_performCPSRethreading(g2));
    CHECK_EQ(g2->form, DFG_ThreadedCPS);
    CHECK_EQ(g2->blocks.data[1]->phis.size, 1u);
    CHECK_EQ(DFGNode_operand(g2->blocks.data[1]->phis.data[0]).value, 1);
    CHECK_EQ(countOp(g2, DFG_SetLocal), 2u);
    DFG_validate(g2, true, "CPSRethreading linear");
    checkRoundTrip(g2, "CPSRethreading linear", false);
    Arena_end(&arena);
}

static void testUnificationPhase(void *a, void *b)
{
    (void)a, (void)b;
    resetWorld();
    static const char diamondToUnify[] =
        "\nDFG for unifyDiamond:\n"
        "  Fixpoint state: BeforeFixpoint; Form: LoadStore; Unification state: LocallyUnified; Ref count state: EverythingIsLive\n"
        "  Arguments for block#0: D@0, D@1\n"
        "\n"
        "Block #0 (bc#0):\n"
        "  Execution count: 1.000000\n"
        "  Predecessors:\n"
        "  Successors: #1 #2\n"
        "  States: StructuresAreWatched\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: \n"
        "   D@0:<!0:->\tSetArgumentDefinitely(IsFlushed, this(A~BytecodeTop/FlushedJSValue), bc#0, ExitValid)\n"
        "   D@1:<!0:->\tSetArgumentDefinitely(IsFlushed, arg1(B~Bool/FlushedBoolean), bc#0, ExitValid)\n"
        "   D@2:< 1:->\tGetLocal(JS|PureInt, Bool, arg1(B~Bool/FlushedBoolean), bc#1, ExitValid)\n"
        "   D@3:<!0:->\tBranch(Untyped:D@2, MustGen, T:#1, F:#2, bc#1, ExitValid)\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: \n"
        "\n"
        "Block #1 (bc#2):\n"
        "  Execution count: 1.000000\n"
        "  Predecessors: #0\n"
        "  Successors: #3\n"
        "  States: StructuresAreWatched\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: \n"
        "   D@4:< 1:->\tJSConstant(JS|PureInt, Int32, Int32: 1, bc#2, ExitValid)\n"
        "   D@5:<!0:->\tSetLocal(Untyped:D@4, MustGen, loc0(C~Int32/FlushedInt32), bc#2, ExitValid)\n"
        "   D@6:<!0:->\tSetLocal(Untyped:D@4, MustGen, loc1(D~Int32/FlushedInt32), bc#2, ExitValid)\n"
        "   D@7:<!0:->\tJump(MustGen, T:#3, bc#3, ExitValid)\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: \n"
        "\n"
        "Block #2 (bc#4):\n"
        "  Execution count: 1.000000\n"
        "  Predecessors: #0\n"
        "  Successors: #3\n"
        "  States: StructuresAreWatched\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: \n"
        "   D@8:< 1:->\tJSConstant(JS|PureInt, Int32, Int32: 2, bc#4, ExitValid)\n"
        "   D@9:<!0:->\tSetLocal(Untyped:D@8, MustGen, loc0(E~Int32/FlushedInt32), bc#4, ExitValid)\n"
        "   D@10:<!0:->\tSetLocal(Untyped:D@8, MustGen, loc1(F~Int32/FlushedInt32), bc#4, ExitValid)\n"
        "   D@11:<!0:->\tJump(MustGen, T:#3, bc#5, ExitValid)\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: \n"
        "\n"
        "Block #3 (bc#6):\n"
        "  Execution count: 1.000000\n"
        "  Predecessors: #1 #2\n"
        "  Successors:\n"
        "  States: StructuresAreWatched\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: \n"
        "   D@12:< 1:->\tGetLocal(JS|PureInt, Int32, loc0(G~Int32/FlushedInt32), bc#6, ExitValid)\n"
        "   D@13:< 1:->\tGetLocal(JS|PureInt, Int32, loc1(H~Int32/FlushedInt32), bc#6, ExitValid)\n"
        "   D@14:< 1:->\tArithAdd(Int32:D@12, Int32:D@13, Number|PureInt, Int32, Unchecked, bc#7, ExitValid)\n"
        "   D@15:<!0:->\tReturn(Untyped:D@14, MustGen, bc#8, ExitValid)\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: \n"
        "\n"
        "GC Values:\n";

    Arena arena;
    Arena_begin(&arena);
    DFGGraph *g = readGraph(&arena, diamondToUnify);
    CHECK(DFG_performCPSRethreading(g));
    CHECK(DFG_performUnification(g));
    CHECK_EQ(g->unificationState, DFG_GloballyUnified);
    DFGVariableAccessData *loc0Left = DFGVariableAccessData_find(DFGNode_variableAccessData(g->nodes.data[5]));
    DFGVariableAccessData *loc0Right = DFGVariableAccessData_find(DFGNode_variableAccessData(g->nodes.data[9]));
    DFGVariableAccessData *loc0Read = DFGVariableAccessData_find(DFGNode_variableAccessData(g->nodes.data[12]));
    DFGVariableAccessData *loc1Read = DFGVariableAccessData_find(DFGNode_variableAccessData(g->nodes.data[13]));
    CHECK(loc0Left == loc0Right && loc0Left == loc0Read);
    CHECK(loc0Read != loc1Read);
    DFG_validate(g, true, "Unification");
    checkRoundTrip(g, "Unification", false);
    Arena_end(&arena);
}

static void testPredictionPropagationPhase(void *a, void *b)
{
    (void)a, (void)b;
    resetWorld();
    static const char narrowInt32[] =
        "\nDFG for predInt32:\n"
        "  Fixpoint state: BeforeFixpoint; Form: LoadStore; Unification state: LocallyUnified; Ref count state: EverythingIsLive\n"
        "  Arguments for block#0: D@0, D@1\n"
        "\n"
        "Block #0 (bc#0):\n"
        "  Execution count: 1.000000\n"
        "  Predecessors:\n"
        "  Successors: #1\n"
        "  States: StructuresAreWatched\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: \n"
        "   D@0:<!0:->\tSetArgumentDefinitely(MustGen|IsFlushed, this(A~BytecodeTop/FlushedJSValue), bc#0, ExitValid)\n"
        "   D@1:<!0:->\tSetArgumentDefinitely(MustGen|IsFlushed, arg1(B~Int32/FlushedInt32), bc#0, ExitValid)\n"
        "   D@2:< 1:->\tGetLocal(JS|PureInt, None, arg1(B~Int32/FlushedInt32), bc#1, ExitValid)\n"
        "   D@3:< 1:->\tJSConstant(JS|PureInt, None, Int32: 5, bc#1, ExitValid)\n"
        "   D@4:< 1:->\tValueAdd(Untyped:D@2, Untyped:D@3, JS|PureInt, None, bc#2, ExitValid)\n"
        "   D@5:<!0:->\tSetLocal(Untyped:D@4, MustGen, loc0(C~None/FlushedJSValue), bc#3, ExitValid)\n"
        "   D@6:<!0:->\tJump(MustGen, T:#1, bc#4, ExitValid)\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: \n"
        "\n"
        "Block #1 (bc#5):\n"
        "  Execution count: 1.000000\n"
        "  Predecessors: #0\n"
        "  Successors:\n"
        "  States: StructuresAreWatched\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: \n"
        "   D@7:< 1:->\tGetLocal(JS|PureInt, None, loc0(D~None/FlushedJSValue), bc#5, ExitValid)\n"
        "   D@8:<!0:->\tReturn(Untyped:D@7, MustGen, bc#6, ExitValid)\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: \n"
        "\n"
        "GC Values:\n";

    static const char mixedStringOrInt[] =
        "\nDFG for predMixed:\n"
        "  Fixpoint state: BeforeFixpoint; Form: LoadStore; Unification state: LocallyUnified; Ref count state: EverythingIsLive\n"
        "  Arguments for block#0: D@0, D@1\n"
        "\n"
        "Block #0 (bc#0):\n"
        "  Execution count: 1.000000\n"
        "  Predecessors:\n"
        "  Successors:\n"
        "  States: StructuresAreWatched\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: \n"
        "   D@0:<!0:->\tSetArgumentDefinitely(IsFlushed, this(A~BytecodeTop/FlushedJSValue), bc#0, ExitValid)\n"
        "   D@1:<!0:->\tSetArgumentDefinitely(IsFlushed, arg1(B~String/FlushedCell), bc#0, ExitValid)\n"
        "   D@2:< 1:->\tGetLocal(JS|PureInt, None, arg1(B~String/FlushedCell), bc#1, ExitValid)\n"
        "   D@3:< 1:->\tJSConstant(JS|PureInt, None, Int32: 5, bc#1, ExitValid)\n"
        "   D@4:< 1:->\tValueAdd(Untyped:D@2, Untyped:D@3, JS|PureInt, None, bc#2, ExitValid)\n"
        "   D@5:<!0:->\tReturn(Untyped:D@4, MustGen, bc#3, ExitValid)\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: \n"
        "\n"
        "GC Values:\n";

    Arena arena;
    Arena_begin(&arena);
    DFGGraph *g = readGraph(&arena, narrowInt32);
    CHECK(DFG_performCPSRethreading(g));
    CHECK(DFG_performUnification(g));
    CHECK(DFG_performPredictionPropagation(g));
    CHECK(g->nodes.data[4]->prediction != SpecNone);
    CHECK((g->nodes.data[4]->prediction & SpecFullNumber) != 0);
    CHECK((g->nodes.data[4]->prediction & ~SpecFullNumber) == 0);
    CHECK((g->nodes.data[7]->prediction & SpecFullNumber) != 0);
    DFG_validate(g, true, "PredictionPropagation int32");
    checkRoundTrip(g, "PredictionPropagation int32", false);

    DFGGraph *g2 = readGraph(&arena, mixedStringOrInt);
    CHECK(DFG_performCPSRethreading(g2));
    CHECK(DFG_performUnification(g2));
    CHECK(DFG_performPredictionPropagation(g2));
    CHECK((g2->nodes.data[4]->prediction & SpecString) != 0);
    CHECK((g2->nodes.data[4]->prediction & SpecInt32Only) == 0);
    DFG_validate(g2, true, "PredictionPropagation mixed");
    checkRoundTrip(g2, "PredictionPropagation mixed", false);
    Arena_end(&arena);
}

static void testBackwardsPropagationPhase(void *a, void *b)
{
    (void)a, (void)b;
    resetWorld();
    static const char bitwiseUse[] =
        "\nDFG for backBitwise:\n"
        "  Fixpoint state: BeforeFixpoint; Form: ThreadedCPS; Unification state: GloballyUnified; Ref count state: EverythingIsLive\n"
        "  Arguments for block#0: D@0, D@1\n"
        "\n"
        "Block #0 (bc#0):\n"
        "  Execution count: 1.000000\n"
        "  Predecessors:\n"
        "  Successors:\n"
        "  States: StructuresAreWatched\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: arg1:D@1 arg0:D@0\n"
        "   D@0:<!0:->\tSetArgumentDefinitely(IsFlushed, this(A~BytecodeTop/FlushedJSValue), bc#0, ExitValid)\n"
        "   D@1:<!0:->\tSetArgumentDefinitely(IsFlushed, arg1(B~Int32/FlushedInt32), bc#0, ExitValid)\n"
        "   D@2:< 1:->\tGetLocal(Untyped:D@1, JS|PureInt, Int32, arg1(B~Int32/FlushedInt32), bc#1, ExitValid)\n"
        "   D@3:< 1:->\tJSConstant(JS|PureInt, Int32, Int32: 0, bc#1, ExitValid)\n"
        "   D@4:< 1:->\tArithAdd(Int32:D@2, Int32:D@2, Number|PureInt, Int32, CheckOverflow, bc#2, ExitValid)\n"
        "   D@5:< 1:->\tArithBitOr(Int32:D@4, Int32:D@3, Number|PureInt, Int32, bc#3, ExitValid)\n"
        "   D@6:<!0:->\tReturn(Untyped:D@5, MustGen, bc#4, ExitValid)\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: arg1:D@2 arg0:D@0\n"
        "\n"
        "GC Values:\n";

    static const char observedNegZero[] =
        "\nDFG for backNegZero:\n"
        "  Fixpoint state: BeforeFixpoint; Form: ThreadedCPS; Unification state: GloballyUnified; Ref count state: EverythingIsLive\n"
        "  Arguments for block#0: D@0, D@1\n"
        "\n"
        "Block #0 (bc#0):\n"
        "  Execution count: 1.000000\n"
        "  Predecessors:\n"
        "  Successors:\n"
        "  States: StructuresAreWatched\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: arg1:D@1 arg0:D@0\n"
        "   D@0:<!0:->\tSetArgumentDefinitely(IsFlushed, this(A~BytecodeTop/FlushedJSValue), bc#0, ExitValid)\n"
        "   D@1:<!0:->\tSetArgumentDefinitely(IsFlushed, arg1(B~Int32/FlushedInt32), bc#0, ExitValid)\n"
        "   D@2:< 1:->\tGetLocal(Untyped:D@1, JS|PureInt, Int32, arg1(B~Int32/FlushedInt32), bc#1, ExitValid)\n"
        "   D@3:< 1:->\tJSConstant(JS|PureInt, Int32, Int32: -1, bc#1, ExitValid)\n"
        "   D@4:< 1:->\tArithMul(Int32:D@2, Int32:D@3, Number|PureInt, Int32, CheckOverflowAndNegativeZero, bc#2, ExitValid)\n"
        "   D@5:<!0:->\tReturn(Untyped:D@4, MustGen, bc#3, ExitValid)\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: arg1:D@2 arg0:D@0\n"
        "\n"
        "GC Values:\n";

    Arena arena;
    Arena_begin(&arena);
    DFGGraph *g = readGraph(&arena, bitwiseUse);
    CHECK(DFG_performBackwardsPropagation(g));
    CHECK((g->nodes.data[4]->flags & NodeBytecodeUsesAsInt) != 0);
    CHECK((g->nodes.data[4]->flags & NodeBytecodeNeedsNegZero) == 0);
    DFG_validate(g, true, "BackwardsPropagation bitwise");
    checkRoundTrip(g, "BackwardsPropagation bitwise", false);

    DFGGraph *g2 = readGraph(&arena, observedNegZero);
    CHECK(DFG_performBackwardsPropagation(g2));
    CHECK((g2->nodes.data[4]->flags & NodeBytecodeNeedsNegZero) != 0);
    DFG_validate(g2, true, "BackwardsPropagation negzero");
    checkRoundTrip(g2, "BackwardsPropagation negzero", false);
    Arena_end(&arena);
}

static void testStaticExecutionCountPhase(void *a, void *b)
{
    (void)a, (void)b;
    resetWorld();
    static const char loopGraph[] =
        "\nDFG for countLoop:\n"
        "  Fixpoint state: BeforeFixpoint; Form: ThreadedCPS; Unification state: GloballyUnified; Ref count state: EverythingIsLive\n"
        "  Arguments for block#0: D@0, D@1\n"
        "\n"
        "Block #0 (bc#0):\n"
        "  Predecessors:\n"
        "  Successors: #1\n"
        "  States: StructuresAreWatched\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: arg1:D@1 arg0:D@0\n"
        "   D@0:<!0:->\tSetArgumentDefinitely(IsFlushed, this(A~BytecodeTop/FlushedJSValue), bc#0, ExitValid)\n"
        "   D@1:<!0:->\tSetArgumentDefinitely(IsFlushed, arg1(B~Bool/FlushedBoolean), bc#0, ExitValid)\n"
        "   D@2:<!0:->\tJump(MustGen, T:#1, bc#1, ExitValid)\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: arg1:D@1 arg0:D@0\n"
        "\n"
        "Block #1 (bc#2):\n"
        "  Predecessors: #0 #1\n"
        "  Successors: #1 #2\n"
        "  Phi Nodes: D@6<arg1,1, JS|PureInt>->(D@1, D@6)\n"
        "  States: StructuresAreWatched\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: arg1:D@6\n"
        "   D@3:< 1:->\tGetLocal(Untyped:D@6, JS|PureInt, Bool, arg1(B~Bool/FlushedBoolean), bc#2, ExitValid)\n"
        "   D@4:<!0:->\tBranch(Untyped:D@3, MustGen, T:#1, F:#2, bc#3, ExitValid)\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: arg1:D@6\n"
        "\n"
        "Block #2 (bc#4):\n"
        "  Predecessors: #1\n"
        "  Successors:\n"
        "  States: StructuresAreWatched\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: \n"
        "   D@5:<!0:->\tReturn(Untyped:D@3, MustGen, bc#4, ExitValid)\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: \n"
        "\n"
        "GC Values:\n";

    static const char straightGraph[] =
        "\nDFG for countStraight:\n"
        "  Fixpoint state: BeforeFixpoint; Form: ThreadedCPS; Unification state: GloballyUnified; Ref count state: EverythingIsLive\n"
        "  Arguments for block#0: D@0\n"
        "\n"
        "Block #0 (bc#0):\n"
        "  Predecessors:\n"
        "  Successors: #1\n"
        "  States: StructuresAreWatched\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: arg0:D@0\n"
        "   D@0:<!0:->\tSetArgumentDefinitely(IsFlushed, this(A~BytecodeTop/FlushedJSValue), bc#0, ExitValid)\n"
        "   D@1:<!0:->\tJump(MustGen, T:#1, bc#1, ExitValid)\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: arg0:D@0\n"
        "\n"
        "Block #1 (bc#2):\n"
        "  Predecessors: #0\n"
        "  Successors:\n"
        "  States: StructuresAreWatched\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: \n"
        "   D@2:< 1:->\tJSConstant(JS|PureInt, Int32, Int32: 1, bc#2, ExitValid)\n"
        "   D@3:<!0:->\tReturn(Untyped:D@2, MustGen, bc#3, ExitValid)\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: \n"
        "\n"
        "GC Values:\n";

    Arena arena;
    Arena_begin(&arena);
    DFGGraph *g = readGraph(&arena, loopGraph);
    CHECK(DFG_performStaticExecutionCountEstimation(g));
    CHECK(isfinite(g->blocks.data[0]->executionCount) && isfinite(g->blocks.data[1]->executionCount));
    CHECK(g->blocks.data[1]->executionCount > g->blocks.data[0]->executionCount);
    checkRoundTrip(g, "StaticExecutionCount loop", false);

    DFGGraph *g2 = readGraph(&arena, straightGraph);
    CHECK(DFG_performStaticExecutionCountEstimation(g2));
    CHECK(isfinite(g2->blocks.data[0]->executionCount) && isfinite(g2->blocks.data[1]->executionCount));
    CHECK(g2->blocks.data[0]->executionCount == g2->blocks.data[1]->executionCount);
    checkRoundTrip(g2, "StaticExecutionCount straight", false);
    Arena_end(&arena);
}

static void testInvalidationPointInjectionPhase(void *a, void *b)
{
    (void)a, (void)b;
    resetWorld();
    static const char withClobber[] =
        "\nDFG for invInject:\n"
        "  Fixpoint state: BeforeFixpoint; Form: ThreadedCPS; Unification state: GloballyUnified; Ref count state: EverythingIsLive\n"
        "  Arguments for block#0: D@0, D@1\n"
        "\n"
        "Block #0 (bc#0):\n"
        "  Execution count: 1.000000\n"
        "  Predecessors:\n"
        "  Successors:\n"
        "  States: StructuresAreWatched\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: arg1:D@1 arg0:D@0\n"
        "   D@0:<!0:->\tSetArgumentDefinitely(IsFlushed, this(A~BytecodeTop/FlushedJSValue), bc#0, ExitValid)\n"
        "   D@1:<!0:->\tSetArgumentDefinitely(IsFlushed, arg1(B~BytecodeTop/FlushedJSValue), bc#0, ExitValid)\n"
        "   D@2:< 1:->\tGetLocal(Untyped:D@1, JS|PureInt, BytecodeTop, arg1(B~BytecodeTop/FlushedJSValue), bc#1, ExitValid)\n"
        "   D@3:<!0:->\tPutById(Cell:D@2, Untyped:D@2, MustGen, cachable-id {0x100}, bc#2, ExitValid)\n"
        "   D@4:<!0:->\tReturn(Untyped:D@2, MustGen, bc#3, ExitValid)\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: arg1:D@2 arg0:D@0\n"
        "\n"
        "GC Values:\n";

    static const char pureNoFire[] =
        "\nDFG for invPure:\n"
        "  Fixpoint state: BeforeFixpoint; Form: ThreadedCPS; Unification state: GloballyUnified; Ref count state: EverythingIsLive\n"
        "  Arguments for block#0: D@0, D@1\n"
        "\n"
        "Block #0 (bc#0):\n"
        "  Execution count: 1.000000\n"
        "  Predecessors:\n"
        "  Successors:\n"
        "  States: StructuresAreWatched\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: arg1:D@1 arg0:D@0\n"
        "   D@0:<!0:->\tSetArgumentDefinitely(IsFlushed, this(A~BytecodeTop/FlushedJSValue), bc#0, ExitValid)\n"
        "   D@1:<!0:->\tSetArgumentDefinitely(IsFlushed, arg1(B~Int32/FlushedInt32), bc#0, ExitValid)\n"
        "   D@2:< 1:->\tGetLocal(Untyped:D@1, JS|PureInt, Int32, arg1(B~Int32/FlushedInt32), bc#1, ExitValid)\n"
        "   D@3:< 1:->\tArithAdd(Int32:D@2, Int32:D@2, Number|PureInt, Int32, Unchecked, bc#2, ExitValid)\n"
        "   D@4:<!0:->\tReturn(Untyped:D@3, MustGen, bc#3, ExitValid)\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: arg1:D@2 arg0:D@0\n"
        "\n"
        "GC Values:\n";

    Arena arena;
    Arena_begin(&arena);
    DFGGraph *g = readGraph(&arena, withClobber);
    CHECK(DFG_performInvalidationPointInjection(g));
    CHECK_EQ(countOp(g, DFG_InvalidationPoint), 1u);
    DFG_validate(g, true, "InvalidationPointInjection clobber");
    checkRoundTrip(g, "InvalidationPointInjection clobber", false);

    DFGGraph *g2 = readGraph(&arena, pureNoFire);
    CHECK(DFG_performInvalidationPointInjection(g2));
    CHECK_EQ(countOp(g2, DFG_InvalidationPoint), 0u);
    DFG_validate(g2, true, "InvalidationPointInjection pure");
    checkRoundTrip(g2, "InvalidationPointInjection pure", false);
    Arena_end(&arena);
}

static void testCFGSimplificationPhase(void *a, void *b)
{
    (void)a, (void)b;
    resetWorld();
    static const char constantBranch[] =
        "\nDFG for cfgConst:\n"
        "  Fixpoint state: BeforeFixpoint; Form: ThreadedCPS; Unification state: GloballyUnified; Ref count state: EverythingIsLive\n"
        "  Arguments for block#0: D@0\n"
        "\n"
        "Block #0 (bc#0):\n"
        "  Execution count: 1.000000\n"
        "  Predecessors:\n"
        "  Successors: #1 #2\n"
        "  States: StructuresAreWatched\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: arg0:D@0\n"
        "   D@0:<!0:->\tSetArgumentDefinitely(MustGen|IsFlushed, this(A~BytecodeTop/FlushedJSValue), bc#0, ExitValid)\n"
        "   D@1:< 1:->\tJSConstant(JS|PureInt, Bool, True, bc#1, ExitValid)\n"
        "   D@2:<!0:->\tBranch(Untyped:D@1, MustGen, T:#1, F:#2, bc#1, ExitValid)\n"
        "  States: TakeTrue, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: arg0:D@0\n"
        "\n"
        "Block #1 (bc#2):\n"
        "  Execution count: 1.000000\n"
        "  Predecessors: #0\n"
        "  Successors:\n"
        "  States: StructuresAreWatched\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: \n"
        "   D@3:< 1:->\tJSConstant(JS|PureInt, Int32, Int32: 11, bc#2, ExitValid)\n"
        "   D@4:<!0:->\tReturn(Untyped:D@3, MustGen, bc#3, ExitValid)\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: \n"
        "\n"
        "Block #2 (bc#4):\n"
        "  Execution count: 1.000000\n"
        "  Predecessors: #0\n"
        "  Successors:\n"
        "  States: StructuresAreWatched\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: \n"
        "   D@5:< 1:->\tJSConstant(JS|PureInt, Int32, Int32: 22, bc#4, ExitValid)\n"
        "   D@6:<!0:->\tReturn(Untyped:D@5, MustGen, bc#5, ExitValid)\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: \n"
        "\n"
        "GC Values:\n";

    static const char dynamicBranch[] =
        "\nDFG for cfgDynamic:\n"
        "  Fixpoint state: BeforeFixpoint; Form: ThreadedCPS; Unification state: GloballyUnified; Ref count state: EverythingIsLive\n"
        "  Arguments for block#0: D@0, D@1\n"
        "\n"
        "Block #0 (bc#0):\n"
        "  Execution count: 1.000000\n"
        "  Predecessors:\n"
        "  Successors: #1 #2\n"
        "  States: StructuresAreWatched\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: arg1:D@1 arg0:D@0\n"
        "   D@0:<!0:->\tSetArgumentDefinitely(MustGen|IsFlushed, this(A~BytecodeTop/FlushedJSValue), bc#0, ExitValid)\n"
        "   D@1:<!0:->\tSetArgumentDefinitely(MustGen|IsFlushed, arg1(B~Bool/FlushedBoolean), bc#0, ExitValid)\n"
        "   D@2:< 1:->\tGetLocal(Untyped:D@1, JS|PureInt, Bool, arg1(B~Bool/FlushedBoolean), bc#1, ExitValid)\n"
        "   D@3:<!0:->\tBranch(Untyped:D@2, MustGen, T:#1, F:#2, bc#1, ExitValid)\n"
        "  States: TakeBoth, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: arg1:D@2 arg0:D@0\n"
        "\n"
        "Block #1 (bc#2):\n"
        "  Execution count: 1.000000\n"
        "  Predecessors: #0\n"
        "  Successors:\n"
        "  States: StructuresAreWatched\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: \n"
        "   D@4:< 1:->\tJSConstant(JS|PureInt, Int32, Int32: 11, bc#2, ExitValid)\n"
        "   D@5:<!0:->\tReturn(Untyped:D@4, MustGen, bc#3, ExitValid)\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: \n"
        "\n"
        "Block #2 (bc#4):\n"
        "  Execution count: 1.000000\n"
        "  Predecessors: #0\n"
        "  Successors:\n"
        "  States: StructuresAreWatched\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: \n"
        "   D@6:< 1:->\tJSConstant(JS|PureInt, Int32, Int32: 22, bc#4, ExitValid)\n"
        "   D@7:<!0:->\tReturn(Untyped:D@6, MustGen, bc#5, ExitValid)\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: \n"
        "\n"
        "GC Values:\n";

    Arena arena;
    Arena_begin(&arena);
    for (unsigned inverse = 0; inverse < 2; inverse++) {
        DFGGraph *g = readGraph(&arena, constantBranch);
        if (inverse) {
            DFGNode_constant(g->nodes.data[1])->value = ValueFalse;
            g->blocks.data[0]->cfaBranchDirection = DFG_TakeFalse;
        }
        CHECK(DFG_performCFGSimplification(g));
        CHECK_EQ(countOp(g, DFG_Branch), 0u);
        CHECK_EQ(countBlocks(g), 1u);
        CHECK_EQ(countOp(g, DFG_Return), 1u);
        DFGNode *result = DFGNode_child(findFirstOp(g, DFG_Return), 0);
        CHECK(result && result->op == DFG_JSConstant);
        CHECK(JSValue_isInt32(DFGNode_constant(result)->value));
        CHECK_EQ(JSValue_asInt32(DFGNode_constant(result)->value), inverse ? 22 : 11);
        CHECK(DFG_performCPSRethreading(g));
        DFG_validate(g, true, "CFGSimplification const");
        checkRoundTrip(g, "CFGSimplification const", false);
    }

    DFGGraph *g2 = readGraph(&arena, dynamicBranch);
    CHECK(!DFG_performCFGSimplification(g2));
    CHECK_EQ(countOp(g2, DFG_Branch), 1u);
    CHECK_EQ(countBlocks(g2), 3u);
    DFG_validate(g2, true, "CFGSimplification dynamic");
    checkRoundTrip(g2, "CFGSimplification dynamic", false);
    Arena_end(&arena);
}

static void testCleanUpPhase(void *a, void *b)
{
    (void)a, (void)b;
    resetWorld();
    static const char withNoopCheck[] =
        "\nDFG for cleanupNoop:\n"
        "  Fixpoint state: BeforeFixpoint; Form: ThreadedCPS; Unification state: GloballyUnified; Ref count state: EverythingIsLive\n"
        "  Arguments for block#0: D@0, D@1\n"
        "\n"
        "Block #0 (bc#0):\n"
        "  Execution count: 1.000000\n"
        "  Predecessors:\n"
        "  Successors:\n"
        "  States: StructuresAreWatched\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: arg1:D@1 arg0:D@0\n"
        "   D@0:<!0:->\tSetArgumentDefinitely(IsFlushed, this(A~BytecodeTop/FlushedJSValue), bc#0, ExitValid)\n"
        "   D@1:<!0:->\tSetArgumentDefinitely(IsFlushed, arg1(B~BytecodeTop/FlushedJSValue), bc#0, ExitValid)\n"
        "   D@2:< 1:->\tGetLocal(Untyped:D@1, JS|PureInt, BytecodeTop, arg1(B~BytecodeTop/FlushedJSValue), bc#1, ExitValid)\n"
        "   D@3:<!0:->\tCheck(Untyped:D@2, MustGen, bc#2, ExitValid)\n"
        "   D@4:<!0:->\tReturn(Untyped:D@2, MustGen, bc#3, ExitValid)\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: arg1:D@2 arg0:D@0\n"
        "\n"
        "GC Values:\n";

    static const char withRealTypeCheck[] =
        "\nDFG for cleanupLiveCheck:\n"
        "  Fixpoint state: BeforeFixpoint; Form: ThreadedCPS; Unification state: GloballyUnified; Ref count state: EverythingIsLive\n"
        "  Arguments for block#0: D@0, D@1\n"
        "\n"
        "Block #0 (bc#0):\n"
        "  Execution count: 1.000000\n"
        "  Predecessors:\n"
        "  Successors:\n"
        "  States: StructuresAreWatched\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: arg1:D@1 arg0:D@0\n"
        "   D@0:<!0:->\tSetArgumentDefinitely(IsFlushed, this(A~BytecodeTop/FlushedJSValue), bc#0, ExitValid)\n"
        "   D@1:<!0:->\tSetArgumentDefinitely(IsFlushed, arg1(B~BytecodeTop/FlushedJSValue), bc#0, ExitValid)\n"
        "   D@2:< 1:->\tGetLocal(Untyped:D@1, JS|PureInt, BytecodeTop, arg1(B~BytecodeTop/FlushedJSValue), bc#1, ExitValid)\n"
        "   D@3:<!0:->\tCheck(Check:Int32:D@2, MustGen, bc#2, ExitValid)\n"
        "   D@4:<!0:->\tReturn(Untyped:D@2, MustGen, bc#3, ExitValid)\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: arg1:D@2 arg0:D@0\n"
        "\n"
        "GC Values:\n";

    Arena arena;
    Arena_begin(&arena);
    DFGGraph *g = readGraph(&arena, withNoopCheck);
    CHECK(!DFG_performCleanUp(g));
    CHECK_EQ(countOp(g, DFG_Check), 0u);
    DFG_validate(g, true, "CleanUp noop");
    checkRoundTrip(g, "CleanUp noop", false);

    DFGGraph *g2 = readGraph(&arena, withRealTypeCheck);
    CHECK(!DFG_performCleanUp(g2));
    CHECK_EQ(countOp(g2, DFG_Check), 1u);
    DFG_validate(g2, true, "CleanUp live check");
    checkRoundTrip(g2, "CleanUp live check", false);
    Arena_end(&arena);
}

static void testDCEPhase(void *a, void *b)
{
    (void)a, (void)b;
    resetWorld();
    static const char deadAndLive[] =
        "\nDFG for dceGraph:\n"
        "  Fixpoint state: FixpointConverged; Form: ThreadedCPS; Unification state: GloballyUnified; Ref count state: EverythingIsLive\n"
        "  Arguments for block#0: D@0, D@1\n"
        "\n"
        "Block #0 (bc#0):\n"
        "  Execution count: 1.000000\n"
        "  Predecessors:\n"
        "  Successors:\n"
        "  States: StructuresAreWatched\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: arg1:D@1 arg0:D@0\n"
        "   D@0:<!0:->\tSetArgumentDefinitely(MustGen|IsFlushed, this(A~Object/FlushedCell), bc#0, ExitValid)\n"
        "   D@1:<!0:->\tSetArgumentDefinitely(MustGen|IsFlushed, arg1(B~Int32/FlushedInt32), bc#0, ExitValid)\n"
        "   D@2:< 1:->\tGetLocal(Untyped:D@1, JS|PureInt, Int32, arg1(B~Int32/FlushedInt32), bc#1, ExitValid)\n"
        "   D@3:< 1:->\tJSConstant(JS|PureInt, Int32, Int32: 9, bc#2, ExitValid)\n"
        "   D@4:< 1:->\tArithAdd(Int32:D@2, Int32:D@3, Number|PureInt, Int32, Unchecked, bc#2, ExitValid)\n"
        "   D@9:< 1:->\tGetLocal(Untyped:D@0, JS|PureInt, Object, this(A~Object/FlushedCell), bc#3, ExitValid)\n"
        "   D@5:<!0:->\tPutGlobalVariable(KnownCell:D@9, Untyped:D@2, MustGen, global(0x5000), bc#3, ExitValid)\n"
        "   D@6:<!0:->\tReturn(Untyped:D@2, MustGen, bc#4, ExitValid)\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: arg1:D@2 arg0:D@9\n"
        "\n"
        "GC Values:\n";

    Arena arena;
    Arena_begin(&arena);
    DFGGraph *g = readGraph(&arena, deadAndLive);
    CHECK(DFG_performDCE(g));
    CHECK_EQ(g->refCountState, DFG_ExactRefCount);
    CHECK_EQ(countOp(g, DFG_ArithAdd), 0u);
    CHECK_EQ(countOp(g, DFG_PutGlobalVariable), 1u);
    CHECK(findFirstOp(g, DFG_PutGlobalVariable)->refCount >= 1u);
    DFG_validate(g, true, "DCE");
    checkRoundTrip(g, "DCE", false);
    Arena_end(&arena);
}

static void testPhantomInsertionPhase(void *a, void *b)
{
    (void)a, (void)b;
    resetWorld();
    static const char movHintBeforeExit[] =
        "\nDFG for phantomInsert:\n"
        "  Fixpoint state: FixpointConverged; Form: ThreadedCPS; Unification state: GloballyUnified; Ref count state: EverythingIsLive\n"
        "  Arguments for block#0: D@0, D@1\n"
        "\n"
        "Block #0 (bc#0):\n"
        "  Execution count: 1.000000\n"
        "  Predecessors:\n"
        "  Successors:\n"
        "  States: StructuresAreWatched\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: arg1:D@1 arg0:D@0\n"
        "   D@0:<!0:->\tSetArgumentDefinitely(MustGen|IsFlushed, this(A~Object/FlushedCell), bc#0, ExitValid)\n"
        "   D@1:<!0:->\tSetArgumentDefinitely(MustGen|IsFlushed, arg1(B~Int32/FlushedInt32), bc#0, ExitValid)\n"
        "   D@2:< 1:->\tGetLocal(Untyped:D@1, JS|PureInt, Int32, arg1(B~Int32/FlushedInt32), bc#1, ExitValid)\n"
        "   D@3:< 1:->\tJSConstant(JS|PureInt, Int32, Int32: 1, bc#1, ExitValid)\n"
        "   D@4:< 1:->\tArithAdd(Int32:D@2, Int32:D@3, Number|PureInt, Int32, Unchecked, bc#2, ExitValid)\n"
        "   D@5:<!0:->\tMovHint(Untyped:D@4, MustGen, loc0, bc#2, ExitValid)\n"
        "   D@9:< 1:->\tGetLocal(Untyped:D@0, JS|PureInt, Object, this(A~Object/FlushedCell), bc#3, ExitValid)\n"
        "   D@6:<!0:->\tPutGlobalVariable(KnownCell:D@9, Untyped:D@4, MustGen, global(0x5000), bc#3, ExitValid)\n"
        "   D@7:< 1:->\tArithAdd(Int32:D@2, Int32:D@2, Number|PureInt, Int32, CheckOverflow, bc#4, ExitValid)\n"
        "   D@8:<!0:->\tReturn(Untyped:D@7, MustGen, bc#5, ExitValid)\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: arg1:D@2 arg0:D@9\n"
        "\n"
        "GC Values:\n";

    Arena arena;
    Arena_begin(&arena);
    worldKillLocalAtExit = true;
    worldKillLocalIndex = 0;
    worldKillAtBc = 4;
    DFGGraph *g = readGraph(&arena, movHintBeforeExit);
    CHECK(DFG_performDCE(g));
    CHECK(DFG_performPhantomInsertion(g));
    CHECK_EQ(countOp(g, DFG_Phantom), 1u);
    DFGNode *phantom = findFirstOp(g, DFG_Phantom);
    CHECK(DFGNode_child(phantom, 0) == g->nodes.data[4]);
    DFGBasicBlock *block = g->blocks.data[0];
    CHECK(block->nodes.size >= 3);
    CHECK(block->nodes.data[block->nodes.size - 3] == g->nodes.data[7]);
    CHECK(block->nodes.data[block->nodes.size - 2] == phantom);
    CHECK(block->nodes.data[block->nodes.size - 1] == g->nodes.data[8]);
    DFG_validate(g, true, "PhantomInsertion kill");
    checkRoundTrip(g, "PhantomInsertion kill", false);

    worldKillLocalAtExit = false;
    DFGGraph *g2 = readGraph(&arena, movHintBeforeExit);
    CHECK(DFG_performDCE(g2));
    uint32_t beforePhantoms = countOp(g2, DFG_Phantom);
    CHECK(DFG_performPhantomInsertion(g2));
    CHECK_EQ(countOp(g2, DFG_Phantom), beforePhantoms);
    DFG_validate(g2, true, "PhantomInsertion no-kill");
    checkRoundTrip(g2, "PhantomInsertion no-kill", false);
    Arena_end(&arena);
}

static void testLocalCSEPhase(void *a, void *b)
{
    (void)a, (void)b;
    resetWorld();
    static const char redundantAdd[] =
        "\nDFG for localCSEAdd:\n"
        "  Fixpoint state: BeforeFixpoint; Form: ThreadedCPS; Unification state: GloballyUnified; Ref count state: EverythingIsLive\n"
        "  Arguments for block#0: D@0, D@1\n"
        "\n"
        "Block #0 (bc#0):\n"
        "  Execution count: 1.000000\n"
        "  Predecessors:\n"
        "  Successors:\n"
        "  States: StructuresAreWatched\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: arg1:D@1 arg0:D@0\n"
        "   D@0:<!0:->\tSetArgumentDefinitely(IsFlushed, this(A~BytecodeTop/FlushedJSValue), bc#0, ExitValid)\n"
        "   D@1:<!0:->\tSetArgumentDefinitely(IsFlushed, arg1(B~Int32/FlushedInt32), bc#0, ExitValid)\n"
        "   D@2:< 1:->\tGetLocal(Untyped:D@1, JS|PureInt, Int32, arg1(B~Int32/FlushedInt32), bc#1, ExitValid)\n"
        "   D@3:< 1:->\tJSConstant(JS|PureInt, Int32, Int32: 3, bc#1, ExitValid)\n"
        "   D@4:< 1:->\tArithAdd(Int32:D@2, Int32:D@3, Number|PureInt, Int32, Unchecked, bc#2, ExitValid)\n"
        "   D@5:< 1:->\tArithAdd(Int32:D@2, Int32:D@3, Number|PureInt, Int32, Unchecked, bc#3, ExitValid)\n"
        "   D@6:< 1:->\tArithBitXor(Int32:D@4, Int32:D@5, Number|PureInt, Int32, bc#4, ExitValid)\n"
        "   D@7:<!0:->\tReturn(Untyped:D@6, MustGen, bc#5, ExitValid)\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: arg1:D@2 arg0:D@0\n"
        "\n"
        "GC Values:\n";

    static const char clobberedGlobal[] =
        "\nDFG for localCSEClobber:\n"
        "  Fixpoint state: BeforeFixpoint; Form: ThreadedCPS; Unification state: GloballyUnified; Ref count state: EverythingIsLive\n"
        "  Arguments for block#0: D@0, D@1\n"
        "\n"
        "Block #0 (bc#0):\n"
        "  Execution count: 1.000000\n"
        "  Predecessors:\n"
        "  Successors:\n"
        "  States: StructuresAreWatched\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: arg1:D@1 arg0:D@0\n"
        "   D@0:<!0:->\tSetArgumentDefinitely(IsFlushed, this(A~Object/FlushedCell), bc#0, ExitValid)\n"
        "   D@1:<!0:->\tSetArgumentDefinitely(IsFlushed, arg1(B~Int32/FlushedInt32), bc#0, ExitValid)\n"
        "   D@2:< 1:->\tGetLocal(Untyped:D@1, JS|PureInt, Int32, arg1(B~Int32/FlushedInt32), bc#1, ExitValid)\n"
        "   D@3:< 1:->\tGetGlobalVar(JS|PureInt, Int32, global(0x5000), bc#2, ExitValid)\n"
        "   D@9:< 1:->\tGetLocal(Untyped:D@0, JS|PureInt, Object, this(A~Object/FlushedCell), bc#3, ExitValid)\n"
        "   D@4:<!0:->\tPutGlobalVariable(KnownCell:D@9, Untyped:D@2, MustGen, global(0x5000), bc#3, ExitValid)\n"
        "   D@5:< 1:->\tGetGlobalVar(JS|PureInt, Int32, global(0x5000), bc#4, ExitValid)\n"
        "   D@6:< 1:->\tArithAdd(Int32:D@3, Int32:D@5, Number|PureInt, Int32, Unchecked, bc#5, ExitValid)\n"
        "   D@7:<!0:->\tReturn(Untyped:D@6, MustGen, bc#6, ExitValid)\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: arg1:D@2 arg0:D@9\n"
        "\n"
        "GC Values:\n";

    Arena arena;
    Arena_begin(&arena);
    DFGGraph *g = readGraph(&arena, redundantAdd);
    CHECK(DFG_performLocalCSE(g));
    CHECK_EQ(countOp(g, DFG_ArithAdd), 1u);
    DFGNode *xr = findFirstOp(g, DFG_ArithBitXor);
    CHECK(xr && DFGNode_child(xr, 0) == DFGNode_child(xr, 1));
    DFG_validate(g, true, "LocalCSE redundant");
    checkRoundTrip(g, "LocalCSE redundant", false);

    DFGGraph *g2 = readGraph(&arena, clobberedGlobal);
    DFGNode *oldValue = g2->nodes.data[3];
    DFGNode *storedValue = g2->nodes.data[2];
    CHECK(DFG_performLocalCSE(g2));
    CHECK_EQ(countOp(g2, DFG_GetGlobalVar), 1u);
    DFGNode *sum = findFirstOp(g2, DFG_ArithAdd);
    CHECK(findFirstOp(g2, DFG_GetGlobalVar) == oldValue);
    CHECK(sum && DFGNode_child(sum, 0) == oldValue);
    DFGNode *store = findFirstOp(g2, DFG_PutGlobalVariable);
    CHECK(store && DFGNode_child(store, 1) == storedValue);
    CHECK(DFGNode_child(sum, 1) == storedValue);
    DFG_validate(g2, true, "LocalCSE clobber");
    checkRoundTrip(g2, "LocalCSE clobber", false);
    Arena_end(&arena);
}

static void testStoreBarrierAndClusteringPhases(void *a, void *b)
{
    (void)a, (void)b;
    resetWorld();
    static const char storeCell[] =
        "\nDFG for barrierCell:\n"
        "  Fixpoint state: FixpointConverged; Form: ThreadedCPS; Unification state: GloballyUnified; Ref count state: EverythingIsLive\n"
        "  Arguments for block#0: D@0, D@1, D@2\n"
        "\n"
        "Block #0 (bc#0):\n"
        "  Execution count: 1.000000\n"
        "  Predecessors:\n"
        "  Successors:\n"
        "  States: StructuresAreWatched\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: arg2:D@2 arg1:D@1 arg0:D@0\n"
        "   D@0:<!0:->\tSetArgumentDefinitely(IsFlushed, this(A~BytecodeTop/FlushedJSValue), bc#0, ExitValid)\n"
        "   D@1:<!0:->\tSetArgumentDefinitely(IsFlushed, arg1(B~Object/FlushedCell), bc#0, ExitValid)\n"
        "   D@2:<!0:->\tSetArgumentDefinitely(IsFlushed, arg2(C~BytecodeTop/FlushedJSValue), bc#0, ExitValid)\n"
        "   D@3:< 1:->\tGetLocal(Untyped:D@1, JS|PureInt, Object, arg1(B~Object/FlushedCell), bc#1, ExitValid)\n"
        "   D@4:< 1:->\tGetLocal(Untyped:D@2, JS|PureInt, BytecodeTop, arg2(C~BytecodeTop/FlushedJSValue), bc#1, ExitValid)\n"
        "   D@5:<!0:->\tPutByOffset(KnownCell:D@3, KnownCell:D@3, Untyped:D@4, MustGen, id0, 0, bc#2, ExitValid)\n"
        "   D@6:<!0:->\tReturn(Untyped:D@3, MustGen, bc#3, ExitValid)\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: arg2:D@4 arg1:D@3 arg0:D@0\n"
        "\n"
        "GC Values:\n";

    static const char storeInt32[] =
        "\nDFG for barrierInt:\n"
        "  Fixpoint state: FixpointConverged; Form: ThreadedCPS; Unification state: GloballyUnified; Ref count state: EverythingIsLive\n"
        "  Arguments for block#0: D@0, D@1\n"
        "\n"
        "Block #0 (bc#0):\n"
        "  Execution count: 1.000000\n"
        "  Predecessors:\n"
        "  Successors:\n"
        "  States: StructuresAreWatched\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: arg1:D@1 arg0:D@0\n"
        "   D@0:<!0:->\tSetArgumentDefinitely(IsFlushed, this(A~BytecodeTop/FlushedJSValue), bc#0, ExitValid)\n"
        "   D@1:<!0:->\tSetArgumentDefinitely(IsFlushed, arg1(B~Object/FlushedCell), bc#0, ExitValid)\n"
        "   D@2:< 1:->\tGetLocal(Untyped:D@1, JS|PureInt, Object, arg1(B~Object/FlushedCell), bc#1, ExitValid)\n"
        "   D@3:< 1:->\tJSConstant(JS|PureInt, Int32, Int32: 7, bc#1, ExitValid)\n"
        "   D@4:<!0:->\tPutByOffset(KnownCell:D@2, KnownCell:D@2, Untyped:D@3, MustGen, id0, 0, bc#2, ExitValid)\n"
        "   D@5:<!0:->\tReturn(Untyped:D@2, MustGen, bc#3, ExitValid)\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: arg1:D@2 arg0:D@0\n"
        "\n"
        "GC Values:\n";

    static const char clusterBarriers[] =
        "\nDFG for clusterBarriers:\n"
        "  Fixpoint state: FixpointConverged; Form: ThreadedCPS; Unification state: GloballyUnified; Ref count state: EverythingIsLive\n"
        "  Arguments for block#0: D@0, D@1, D@2\n"
        "\n"
        "Block #0 (bc#0):\n"
        "  Execution count: 1.000000\n"
        "  Predecessors:\n"
        "  Successors:\n"
        "  States: StructuresAreWatched\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: arg2:D@2 arg1:D@1 arg0:D@0\n"
        "   D@0:<!0:->\tSetArgumentDefinitely(IsFlushed, this(A~BytecodeTop/FlushedJSValue), bc#0, ExitValid)\n"
        "   D@1:<!0:->\tSetArgumentDefinitely(IsFlushed, arg1(B~Object/FlushedCell), bc#0, ExitValid)\n"
        "   D@2:<!0:->\tSetArgumentDefinitely(IsFlushed, arg2(C~Object/FlushedCell), bc#0, ExitValid)\n"
        "   D@3:< 1:->\tGetLocal(Untyped:D@1, JS|PureInt, Object, arg1(B~Object/FlushedCell), bc#1, ExitValid)\n"
        "   D@4:< 1:->\tGetLocal(Untyped:D@2, JS|PureInt, Object, arg2(C~Object/FlushedCell), bc#1, ExitValid)\n"
        "   D@5:<!0:->\tPutByOffset(KnownCell:D@3, KnownCell:D@3, Untyped:D@4, MustGen, id0, 0, bc#2, ExitValid)\n"
        "   D@6:<!0:->\tFencedStoreBarrier(KnownCell:D@3, MustGen, bc#2, ExitInvalid)\n"
        "   D@7:<!0:->\tPutByOffset(KnownCell:D@4, KnownCell:D@4, Untyped:D@3, MustGen, id0, 0, bc#3, ExitValid)\n"
        "   D@8:<!0:->\tFencedStoreBarrier(KnownCell:D@4, MustGen, bc#3, ExitInvalid)\n"
        "   D@9:<!0:->\tReturn(Untyped:D@3, MustGen, bc#4, ExitValid)\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: arg2:D@4 arg1:D@3 arg0:D@0\n"
        "\n"
        "GC Values:\n";

    Arena arena;
    Arena_begin(&arena);
    DFGGraph *g = readGraph(&arena, storeCell);
    CHECK(DFG_performFastStoreBarrierInsertion(g));
    CHECK_EQ(countOp(g, DFG_FencedStoreBarrier), 1u);
    CHECK(DFGNode_child(findFirstOp(g, DFG_FencedStoreBarrier), 0) == g->nodes.data[3]);
    CHECK_EQ(countOp(g, DFG_StoreBarrier), 0u);
    DFG_validate(g, true, "FastStoreBarrier cell");
    checkRoundTrip(g, "FastStoreBarrier cell", false);

    DFGGraph *g2 = readGraph(&arena, storeInt32);
    CHECK(DFG_performFastStoreBarrierInsertion(g2));
    CHECK_EQ(countOp(g2, DFG_FencedStoreBarrier), 0u);
    CHECK_EQ(countOp(g2, DFG_StoreBarrier), 0u);
    DFG_validate(g2, true, "FastStoreBarrier int32");
    checkRoundTrip(g2, "FastStoreBarrier int32", false);

    DFGGraph *g3 = readGraph(&arena, clusterBarriers);
    CHECK(DFG_performStoreBarrierClustering(g3));
    CHECK_EQ(countOp(g3, DFG_FencedStoreBarrier), 1u);
    CHECK_EQ(countOp(g3, DFG_StoreBarrier), 1u);
    const DFGBasicBlock *block = g3->blocks.data[0];
    uint32_t stores = 0;
    uint32_t i = 0;
    for (; i < block->nodes.size && stores < 2; i++) {
        if (block->nodes.data[i]->op == DFG_PutByOffset)
            stores++;
    }
    CHECK_EQ(stores, 2u);
    CHECK(i + 1 < block->nodes.size);
    CHECK_EQ(block->nodes.data[i]->op, DFG_FencedStoreBarrier);
    CHECK_EQ(block->nodes.data[i + 1]->op, DFG_StoreBarrier);
    DFGNode *fenced = DFGNode_child(block->nodes.data[i], 0);
    DFGNode *plain = DFGNode_child(block->nodes.data[i + 1], 0);
    CHECK((fenced == g3->nodes.data[3] && plain == g3->nodes.data[4])
        || (fenced == g3->nodes.data[4] && plain == g3->nodes.data[3]));
    DFG_validate(g3, true, "StoreBarrierClustering");
    checkRoundTrip(g3, "StoreBarrierClustering", false);
    Arena_end(&arena);
}

static void testStackLayoutAndVRegAllocPhases(void *a, void *b)
{
    (void)a, (void)b;
    resetWorld();
    static const char liveTwoValues[] =
        "\nDFG for layoutVreg:\n"
        "  Fixpoint state: FixpointConverged; Form: LoadStore; Unification state: LocallyUnified; Ref count state: EverythingIsLive\n"
        "  Arguments for block#0: D@0, D@1\n"
        "\n"
        "Block #0 (bc#0):\n"
        "  Execution count: 1.000000\n"
        "  Predecessors:\n"
        "  Successors: #1\n"
        "  States: StructuresAreWatched\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: \n"
        "   D@0:<!0:->\tSetArgumentDefinitely(MustGen|IsFlushed, this(A~BytecodeTop/FlushedJSValue), bc#0, ExitValid)\n"
        "   D@1:<!0:->\tSetArgumentDefinitely(MustGen|IsFlushed, arg1(B~Int32/FlushedInt32), bc#0, ExitValid)\n"
        "   D@2:< 1:->\tGetLocal(JS|PureInt, Int32, arg1(B~Int32/FlushedInt32), bc#1, ExitValid)\n"
        "   D@3:< 1:->\tJSConstant(JS|PureInt, Int32, Int32: 1, bc#1, ExitValid)\n"
        "   D@4:< 1:->\tJSConstant(JS|PureInt, Int32, Int32: 2, bc#1, ExitValid)\n"
        "   D@5:< 1:->\tArithAdd(Int32:D@2, Int32:D@3, Number|PureInt, Int32, Unchecked, bc#2, ExitValid)\n"
        "   D@6:< 1:->\tArithSub(Int32:D@2, Int32:D@4, Number|PureInt, Int32, Unchecked, bc#3, ExitValid)\n"
        "   D@7:< 1:->\tArithBitXor(Int32:D@5, Int32:D@6, Number|PureInt, Int32, bc#4, ExitValid)\n"
        "   D@8:<!0:->\tSetLocal(Untyped:D@7, MustGen, loc2(C~Int32/FlushedInt32), bc#5, ExitValid)\n"
        "   D@12:<!0:->\tSetLocal(Untyped:D@6, MustGen, tmp1(E~Int32/FlushedInt32), bc#5, ExitValid)\n"
        "   D@9:<!0:->\tJump(MustGen, T:#1, bc#6, ExitValid)\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: \n"
        "\n"
        "Block #1 (bc#7):\n"
        "  Execution count: 1.000000\n"
        "  Predecessors: #0\n"
        "  Successors:\n"
        "  States: StructuresAreWatched\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: \n"
        "   D@10:< 1:->\tGetLocal(JS|PureInt, Int32, loc2(D~Int32/FlushedInt32), bc#7, ExitValid)\n"
        "   D@13:< 1:->\tGetLocal(JS|PureInt, Int32, tmp1(F~Int32/FlushedInt32), bc#7, ExitValid)\n"
        "   D@14:< 1:->\tArithBitXor(Int32:D@10, Int32:D@13, Number|PureInt, Int32, bc#7, ExitValid)\n"
        "   D@11:<!0:->\tReturn(Untyped:D@14, MustGen, bc#8, ExitValid)\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: \n"
        "\n"
        "GC Values:\n";

    Arena arena;
    Arena_begin(&arena);
    DFGGraph *g = readGraph(&arena, liveTwoValues);
    CHECK_EQ(g->localVars, 3u);
    CHECK_EQ(g->tmps, 2u);
    CHECK_EQ(g->operands.locals, 3u);
    CHECK_EQ(g->operands.tmps, 2u);
    CHECK(DFG_performCPSRethreading(g));
    CHECK(DFG_performUnification(g));
    CHECK(DFG_performDCE(g));
    CHECK(DFG_performStackLayout(g));
    CHECK_EQ(g->nextMachineLocal, 2u);
    CHECK_EQ(DFGNode_variableAccessData(g->nodes.data[8])->machineLocal, virtualRegisterForLocal(0));
    CHECK_EQ(DFGNode_variableAccessData(g->nodes.data[12])->machineLocal, virtualRegisterForLocal(1));
    CHECK(DFG_performVirtualRegisterAllocation(g));
    CHECK(g->nodes.data[5]->virtualRegister != InvalidVirtualRegister);
    CHECK(g->nodes.data[6]->virtualRegister != InvalidVirtualRegister);
    CHECK(g->nodes.data[5]->virtualRegister != g->nodes.data[6]->virtualRegister);
    DFG_validate(g, true, "StackLayout+VRegAlloc");
    checkRoundTrip(g, "StackLayout+VRegAlloc", false);
    Arena_end(&arena);
}

static void testCFAPhase(void *a, void *b)
{
    (void)a, (void)b;
    resetWorld();
    static const char constantCompareBranch[] =
        "\nDFG for cfaConstBranch:\n"
        "  Fixpoint state: BeforeFixpoint; Form: ThreadedCPS; Unification state: GloballyUnified; Ref count state: EverythingIsLive\n"
        "  Arguments for block#0: D@0\n"
        "\n"
        "Block #0 (bc#0):\n"
        "  Execution count: 1.000000\n"
        "  Predecessors:\n"
        "  Successors: #1 #2\n"
        "  States: StructuresAreWatched\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: arg0:D@0\n"
        "   D@0:<!0:->\tSetArgumentDefinitely(MustGen|IsFlushed, this(A~BytecodeTop/FlushedJSValue), bc#0, ExitValid)\n"
        "   D@1:< 1:->\tJSConstant(JS|PureInt, Int32, Int32: 3, bc#1, ExitValid)\n"
        "   D@2:< 1:->\tJSConstant(JS|PureInt, Int32, Int32: 4, bc#1, ExitValid)\n"
        "   D@3:< 1:->\tArithAdd(Int32:D@1, Int32:D@2, Number|PureInt, Int32, Unchecked, bc#2, ExitValid)\n"
        "   D@4:< 1:->\tCompareGreater(Int32:D@3, Int32:D@2, Boolean|PureInt, Bool, bc#3, ExitValid)\n"
        "   D@5:<!0:->\tBranch(Untyped:D@4, MustGen, T:#1, F:#2, bc#4, ExitValid)\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: arg0:D@0\n"
        "\n"
        "Block #1 (bc#5):\n"
        "  Execution count: 1.000000\n"
        "  Predecessors: #0\n"
        "  Successors:\n"
        "  States: StructuresAreWatched\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: \n"
        "   D@6:< 1:->\tJSConstant(JS|PureInt, Int32, Int32: 100, bc#5, ExitValid)\n"
        "   D@7:<!0:->\tReturn(Untyped:D@6, MustGen, bc#6, ExitValid)\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: \n"
        "\n"
        "Block #2 (bc#7):\n"
        "  Execution count: 1.000000\n"
        "  Predecessors: #0\n"
        "  Successors:\n"
        "  States: StructuresAreWatched\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: \n"
        "   D@8:< 1:->\tJSConstant(JS|PureInt, Int32, Int32: 200, bc#7, ExitValid)\n"
        "   D@9:<!0:->\tReturn(Untyped:D@8, MustGen, bc#8, ExitValid)\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: \n"
        "\n"
        "GC Values:\n";

    static const char dynamicCompareBranch[] =
        "\nDFG for cfaDynBranch:\n"
        "  Fixpoint state: BeforeFixpoint; Form: ThreadedCPS; Unification state: GloballyUnified; Ref count state: EverythingIsLive\n"
        "  Arguments for block#0: D@0, D@1\n"
        "\n"
        "Block #0 (bc#0):\n"
        "  Execution count: 1.000000\n"
        "  Predecessors:\n"
        "  Successors: #1 #2\n"
        "  States: StructuresAreWatched\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: arg1:D@1 arg0:D@0\n"
        "   D@0:<!0:->\tSetArgumentDefinitely(MustGen|IsFlushed, this(A~BytecodeTop/FlushedJSValue), bc#0, ExitValid)\n"
        "   D@1:<!0:->\tSetArgumentDefinitely(MustGen|IsFlushed, arg1(B~Int32/FlushedInt32), bc#0, ExitValid)\n"
        "   D@2:< 1:->\tGetLocal(Untyped:D@1, JS|PureInt, Int32, arg1(B~Int32/FlushedInt32), bc#1, ExitValid)\n"
        "   D@3:< 1:->\tJSConstant(JS|PureInt, Int32, Int32: 4, bc#1, ExitValid)\n"
        "   D@4:< 1:->\tCompareGreater(Int32:D@2, Int32:D@3, Boolean|PureInt, Bool, bc#2, ExitValid)\n"
        "   D@5:<!0:->\tBranch(Untyped:D@4, MustGen, T:#1, F:#2, bc#3, ExitValid)\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: arg1:D@2 arg0:D@0\n"
        "\n"
        "Block #1 (bc#4):\n"
        "  Execution count: 1.000000\n"
        "  Predecessors: #0\n"
        "  Successors:\n"
        "  States: StructuresAreWatched\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: \n"
        "   D@6:< 1:->\tJSConstant(JS|PureInt, Int32, Int32: 100, bc#4, ExitValid)\n"
        "   D@7:<!0:->\tReturn(Untyped:D@6, MustGen, bc#5, ExitValid)\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: \n"
        "\n"
        "Block #2 (bc#6):\n"
        "  Execution count: 1.000000\n"
        "  Predecessors: #0\n"
        "  Successors:\n"
        "  States: StructuresAreWatched\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: \n"
        "   D@8:< 1:->\tJSConstant(JS|PureInt, Int32, Int32: 200, bc#6, ExitValid)\n"
        "   D@9:<!0:->\tReturn(Untyped:D@8, MustGen, bc#7, ExitValid)\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: \n"
        "\n"
        "GC Values:\n";

    Arena arena;
    Arena_begin(&arena);
    DFGGraph *g = readGraph(&arena, constantCompareBranch);
    CHECK(DFG_performCFA(g));
    CHECK_EQ(g->blocks.data[0]->cfaBranchDirection, DFG_TakeTrue);
    CHECK(g->blocks.data[0]->cfaDidFinish);
    CHECK(g->blocks.data[1]->cfaHasVisited);
    CHECK(!g->blocks.data[2]->cfaHasVisited);
    DFG_validate(g, true, "CFA const branch");
    checkRoundTrip(g, "CFA const branch", true);

    DFGGraph *g2 = readGraph(&arena, dynamicCompareBranch);
    CHECK(DFG_performCFA(g2));
    CHECK_EQ(g2->blocks.data[0]->cfaBranchDirection, DFG_TakeBoth);
    CHECK(g2->blocks.data[1]->cfaHasVisited);
    CHECK(g2->blocks.data[2]->cfaHasVisited);
    DFG_validate(g2, true, "CFA dynamic branch");
    checkRoundTrip(g2, "CFA dynamic branch", true);
    Arena_end(&arena);
}

static void testConstantFoldingPhase(void *a, void *b)
{
    (void)a, (void)b;
    resetWorld();
    static const char foldableAdd[] =
        "\nDFG for foldAdd:\n"
        "  Fixpoint state: BeforeFixpoint; Form: ThreadedCPS; Unification state: GloballyUnified; Ref count state: EverythingIsLive\n"
        "  Arguments for block#0: D@0\n"
        "\n"
        "Block #0 (bc#0):\n"
        "  Execution count: 1.000000\n"
        "  Predecessors:\n"
        "  Successors:\n"
        "  States: StructuresAreWatched\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: arg0:D@0\n"
        "   D@0:<!0:->\tSetArgumentDefinitely(MustGen|IsFlushed, this(A~BytecodeTop/FlushedJSValue), bc#0, ExitValid)\n"
        "   D@1:< 1:->\tJSConstant(JS|PureInt, Int32, Int32: 3, bc#1, ExitValid)\n"
        "   D@2:< 1:->\tJSConstant(JS|PureInt, Int32, Int32: 4, bc#1, ExitValid)\n"
        "   D@3:< 1:->\tArithAdd(Int32:D@1, Int32:D@2, Number|PureInt, Int32, CheckOverflow, bc#2, ExitValid)\n"
        "   D@4:<!0:->\tReturn(Untyped:D@3, MustGen, bc#3, ExitValid)\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: arg0:D@0\n"
        "\n"
        "GC Values:\n";

    static const char dynamicAddAndCheck[] =
        "\nDFG for foldDynamic:\n"
        "  Fixpoint state: BeforeFixpoint; Form: ThreadedCPS; Unification state: GloballyUnified; Ref count state: EverythingIsLive\n"
        "  Arguments for block#0: D@0, D@1\n"
        "\n"
        "Block #0 (bc#0):\n"
        "  Execution count: 1.000000\n"
        "  Predecessors:\n"
        "  Successors:\n"
        "  States: StructuresAreWatched\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: arg1:D@1 arg0:D@0\n"
        "   D@0:<!0:->\tSetArgumentDefinitely(MustGen|IsFlushed, this(A~BytecodeTop/FlushedJSValue), bc#0, ExitValid)\n"
        "   D@1:<!0:->\tSetArgumentDefinitely(MustGen|IsFlushed, arg1(B~BytecodeTop/FlushedJSValue), bc#0, ExitValid)\n"
        "   D@2:< 1:->\tGetLocal(Untyped:D@1, JS|PureInt, BytecodeTop, arg1(B~BytecodeTop/FlushedJSValue), bc#1, ExitValid)\n"
        "   D@3:<!0:->\tCheck(Check:Int32:D@2, MustGen, bc#2, ExitValid)\n"
        "   D@4:< 1:->\tJSConstant(JS|PureInt, Int32, Int32: 4, bc#2, ExitValid)\n"
        "   D@5:< 1:->\tArithAdd(Int32:D@2, Int32:D@4, Number|PureInt, Int32, Unchecked, bc#3, ExitValid)\n"
        "   D@6:<!0:->\tReturn(Untyped:D@5, MustGen, bc#4, ExitValid)\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: arg1:D@2 arg0:D@0\n"
        "\n"
        "GC Values:\n";

    Arena arena;
    Arena_begin(&arena);
    DFGGraph *g = readGraph(&arena, foldableAdd);
    CHECK(DFG_performCFA(g));
    CHECK(DFG_performConstantFolding(g));
    CHECK_EQ(countOp(g, DFG_ArithAdd), 0u);
    DFGNode *ret = findFirstOp(g, DFG_Return);
    CHECK(ret != NULL);
    DFGNode *val = DFGNode_child(ret, 0);
    CHECK_EQ(val->op, DFG_JSConstant);
    CHECK(DFGNode_constant(val) != NULL);
    CHECK(JSValue_isInt32(DFGNode_constant(val)->value));
    CHECK_EQ(JSValue_asInt32(DFGNode_constant(val)->value), 7);
    DFG_validate(g, true, "ConstantFolding add");
    checkRoundTrip(g, "ConstantFolding add", true);

    DFGGraph *g2 = readGraph(&arena, dynamicAddAndCheck);
    CHECK(DFG_performCFA(g2));
    CHECK(!DFG_performConstantFolding(g2));
    CHECK_EQ(countOp(g2, DFG_ArithAdd), 1u);
    CHECK_EQ(countOp(g2, DFG_Check), 1u);
    DFG_validate(g2, true, "ConstantFolding dynamic");
    checkRoundTrip(g2, "ConstantFolding dynamic", true);
    Arena_end(&arena);
}

static void testStrengthReductionPhase(void *a, void *b)
{
    (void)a, (void)b;
    resetWorld();
    static const char bitOrZero[] =
        "\nDFG for srBitOrZero:\n"
        "  Fixpoint state: FixpointNotConverged; Form: ThreadedCPS; Unification state: GloballyUnified; Ref count state: EverythingIsLive\n"
        "  Arguments for block#0: D@0, D@1\n"
        "\n"
        "Block #0 (bc#0):\n"
        "  Execution count: 1.000000\n"
        "  Predecessors:\n"
        "  Successors:\n"
        "  States: StructuresAreWatched\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: arg1:D@1 arg0:D@0\n"
        "   D@0:<!0:->\tSetArgumentDefinitely(MustGen|IsFlushed, this(A~BytecodeTop/FlushedJSValue), bc#0, ExitValid)\n"
        "   D@1:<!0:->\tSetArgumentDefinitely(MustGen|IsFlushed, arg1(B~Int32/FlushedInt32), bc#0, ExitValid)\n"
        "   D@2:< 1:->\tGetLocal(Untyped:D@1, JS|PureInt, Int32, arg1(B~Int32/FlushedInt32), bc#1, ExitValid)\n"
        "   D@3:< 1:->\tJSConstant(JS|PureInt, Int32, Int32: 0, bc#1, ExitValid)\n"
        "   D@4:< 1:->\tArithBitOr(Int32:D@2, Int32:D@3, Number|PureInt, Int32, bc#2, ExitValid)\n"
        "   D@5:<!0:->\tReturn(Untyped:D@4, MustGen, bc#3, ExitValid)\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: arg1:D@2 arg0:D@0\n"
        "\n"
        "GC Values:\n";

    static const char bitOrFive[] =
        "\nDFG for srBitOrFive:\n"
        "  Fixpoint state: FixpointNotConverged; Form: ThreadedCPS; Unification state: GloballyUnified; Ref count state: EverythingIsLive\n"
        "  Arguments for block#0: D@0, D@1\n"
        "\n"
        "Block #0 (bc#0):\n"
        "  Execution count: 1.000000\n"
        "  Predecessors:\n"
        "  Successors:\n"
        "  States: StructuresAreWatched\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: arg1:D@1 arg0:D@0\n"
        "   D@0:<!0:->\tSetArgumentDefinitely(MustGen|IsFlushed, this(A~BytecodeTop/FlushedJSValue), bc#0, ExitValid)\n"
        "   D@1:<!0:->\tSetArgumentDefinitely(MustGen|IsFlushed, arg1(B~Int32/FlushedInt32), bc#0, ExitValid)\n"
        "   D@2:< 1:->\tGetLocal(Untyped:D@1, JS|PureInt, Int32, arg1(B~Int32/FlushedInt32), bc#1, ExitValid)\n"
        "   D@3:< 1:->\tJSConstant(JS|PureInt, Int32, Int32: 5, bc#1, ExitValid)\n"
        "   D@4:< 1:->\tArithBitOr(Int32:D@2, Int32:D@3, Number|PureInt, Int32, bc#2, ExitValid)\n"
        "   D@5:<!0:->\tReturn(Untyped:D@4, MustGen, bc#3, ExitValid)\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: arg1:D@2 arg0:D@0\n"
        "\n"
        "GC Values:\n";

    static const char doubleAddZero[] =
        "\nDFG for srDoubleAddZero:\n"
        "  Fixpoint state: FixpointNotConverged; Form: ThreadedCPS; Unification state: GloballyUnified; Ref count state: EverythingIsLive\n"
        "  Arguments for block#0: D@0, D@1\n"
        "\n"
        "Block #0 (bc#0):\n"
        "  Execution count: 1.000000\n"
        "  Predecessors:\n"
        "  Successors:\n"
        "  States: StructuresAreWatched\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: arg1:D@1 arg0:D@0\n"
        "   D@0:<!0:->\tSetArgumentDefinitely(MustGen|IsFlushed, this(A~BytecodeTop/FlushedJSValue), bc#0, ExitValid)\n"
        "   D@1:<!0:->\tSetArgumentDefinitely(MustGen|IsFlushed, arg1(B~BytecodeDouble/FlushedJSValue), bc#0, ExitValid)\n"
        "   D@2:< 1:->\tGetLocal(Untyped:D@1, JS|PureInt, BytecodeDouble, arg1(B~BytecodeDouble/FlushedJSValue), bc#1, ExitValid)\n"
        "   D@3:< 1:->\tDoubleConstant(Double|PureInt, BytecodeDouble, Double: 0, 0.000000, bc#1, ExitValid)\n"
        "   D@4:< 1:->\tArithAdd(DoubleRep:D@2, DoubleRep:D@3, Double|PureInt, BytecodeDouble, Unchecked, bc#2, ExitValid)\n"
        "   D@5:<!0:->\tReturn(DoubleRep:D@4, MustGen, bc#3, ExitValid)\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: arg1:D@2 arg0:D@0\n"
        "\n"
        "GC Values:\n";

    Arena arena;
    Arena_begin(&arena);
    DFGGraph *g = readGraph(&arena, bitOrZero);
    bool reduced = DFG_performStrengthReduction(g);
    CHECK_EQ(countOp(g, DFG_ArithBitOr), 0u);
    CHECK(reduced);
    CHECK_EQ(countOp(g, DFG_Identity), 1u);
    CHECK(DFGNode_child(findFirstOp(g, DFG_Identity), 0) == findFirstOp(g, DFG_GetLocal));
    DFG_validate(g, true, "StrengthReduction bitor 0");
    checkRoundTrip(g, "StrengthReduction bitor 0", false);

    DFGGraph *g2 = readGraph(&arena, bitOrFive);
    bool changed = DFG_performStrengthReduction(g2);
    CHECK_EQ(countOp(g2, DFG_ArithBitOr), 1u);
    CHECK(!changed);
    CHECK_EQ(countOp(g2, DFG_Identity), 0u);
    DFG_validate(g2, true, "StrengthReduction bitor 5");
    checkRoundTrip(g2, "StrengthReduction bitor 5", false);

    DFGGraph *g3 = readGraph(&arena, doubleAddZero);
    CHECK(!DFG_performStrengthReduction(g3));
    CHECK_EQ(countOp(g3, DFG_ArithAdd), 1u);
    DFG_validate(g3, true, "StrengthReduction double add");
    checkRoundTrip(g3, "StrengthReduction double add", false);
    Arena_end(&arena);
}

static void testFixupPhase(void *a, void *b)
{
    (void)a, (void)b;
    resetWorld();
    static const char valueAddInts[] =
        "\nDFG for fixupAddInt:\n"
        "  Fixpoint state: BeforeFixpoint; Form: ThreadedCPS; Unification state: GloballyUnified; Ref count state: EverythingIsLive\n"
        "  Arguments for block#0: D@0, D@1\n"
        "\n"
        "Block #0 (bc#0):\n"
        "  Execution count: 1.000000\n"
        "  Predecessors:\n"
        "  Successors:\n"
        "  States: StructuresAreWatched\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: arg1:D@1 arg0:D@0\n"
        "   D@0:<!0:->\tSetArgumentDefinitely(MustGen|IsFlushed, this(A~BytecodeTop/FlushedJSValue), bc#0, ExitValid)\n"
        "   D@1:<!0:->\tSetArgumentDefinitely(MustGen|IsFlushed, arg1(B~Int32/FlushedInt32), bc#0, ExitValid)\n"
        "   D@2:< 1:->\tGetLocal(Untyped:D@1, JS|PureInt, Int32, arg1(B~Int32/FlushedInt32), bc#1, ExitValid)\n"
        "   D@3:< 1:->\tJSConstant(JS|PureInt, Int32, Int32: 5, bc#1, ExitValid)\n"
        "   D@4:< 1:->\tValueAdd(Untyped:D@2, Untyped:D@3, JS|PureInt, Int32, bc#2, ExitValid)\n"
        "   D@5:<!0:->\tReturn(Untyped:D@4, MustGen, bc#3, ExitValid)\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: arg1:D@2 arg0:D@0\n"
        "\n"
        "GC Values:\n";

    static const char valueAddString[] =
        "\nDFG for fixupAddStr:\n"
        "  Fixpoint state: BeforeFixpoint; Form: ThreadedCPS; Unification state: GloballyUnified; Ref count state: EverythingIsLive\n"
        "  Arguments for block#0: D@0, D@1\n"
        "\n"
        "Block #0 (bc#0):\n"
        "  Execution count: 1.000000\n"
        "  Predecessors:\n"
        "  Successors:\n"
        "  States: StructuresAreWatched\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: arg1:D@1 arg0:D@0\n"
        "   D@0:<!0:->\tSetArgumentDefinitely(MustGen|IsFlushed, this(A~BytecodeTop/FlushedJSValue), bc#0, ExitValid)\n"
        "   D@1:<!0:->\tSetArgumentDefinitely(MustGen|IsFlushed, arg1(B~String/FlushedCell), bc#0, ExitValid)\n"
        "   D@2:< 1:->\tGetLocal(Untyped:D@1, JS|PureInt, String, arg1(B~String/FlushedCell), bc#1, ExitValid)\n"
        "   D@3:< 1:->\tJSConstant(JS|PureInt, Int32, Int32: 5, bc#1, ExitValid)\n"
        "   D@4:< 1:->\tValueAdd(Untyped:D@2, Untyped:D@3, JS|PureInt, String, bc#2, ExitValid)\n"
        "   D@5:<!0:->\tReturn(Untyped:D@4, MustGen, bc#3, ExitValid)\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: arg1:D@2 arg0:D@0\n"
        "\n"
        "GC Values:\n";

    Arena arena;
    Arena_begin(&arena);
    DFGGraph *g = readGraph(&arena, valueAddInts);
    CHECK(DFG_performFixup(g));
    CHECK_EQ(countOp(g, DFG_ValueAdd), 0u);
    CHECK_EQ(countOp(g, DFG_ArithAdd), 1u);
    DFGNode *add = findFirstOp(g, DFG_ArithAdd);
    CHECK_EQ(DFGEdge_useKind(add->children.child[0]), Int32Use);
    CHECK_EQ(DFGEdge_useKind(add->children.child[1]), Int32Use);
    DFG_validate(g, true, "Fixup ValueAdd int32");
    checkRoundTrip(g, "Fixup ValueAdd int32", false);

    DFGGraph *g2 = readGraph(&arena, valueAddString);
    CHECK(DFG_performFixup(g2));
    CHECK_EQ(countOp(g2, DFG_ArithAdd), 0u);
    CHECK_EQ(countOp(g2, DFG_MakeRope), 1u);
    CHECK_EQ(countOp(g2, DFG_Return), 1u);
    CHECK(DFGNode_child(findFirstOp(g2, DFG_Return), 0) == findFirstOp(g2, DFG_MakeRope));
    DFG_validate(g2, true, "Fixup ValueAdd string");
    checkRoundTrip(g2, "Fixup ValueAdd string", false);
    Arena_end(&arena);
}

static void addAll(void)
{
    initWorldOnce();
    Test_add("osrEntryValues", testOSREntryValues, NULL, NULL);
    Test_add("validateGraphText", testValidateGraphText, NULL, NULL);
    Test_add("phaseCPSRethreading", testCPSRethreadingPhase, NULL, NULL);
    Test_add("phaseUnification", testUnificationPhase, NULL, NULL);
    Test_add("phasePredictionPropagation", testPredictionPropagationPhase, NULL, NULL);
    Test_add("phaseBackwardsPropagation", testBackwardsPropagationPhase, NULL, NULL);
    Test_add("phaseStaticExecutionCount", testStaticExecutionCountPhase, NULL, NULL);
    Test_add("phaseInvalidationPointInjection", testInvalidationPointInjectionPhase, NULL, NULL);
    Test_add("phaseCFGSimplification", testCFGSimplificationPhase, NULL, NULL);
    Test_add("phaseCleanUp", testCleanUpPhase, NULL, NULL);
    Test_add("phaseDCE", testDCEPhase, NULL, NULL);
    Test_add("phasePhantomInsertion", testPhantomInsertionPhase, NULL, NULL);
    Test_add("phaseLocalCSE", testLocalCSEPhase, NULL, NULL);
    Test_add("phaseStoreBarriers", testStoreBarrierAndClusteringPhases, NULL, NULL);
    Test_add("phaseStackLayoutAndVRegAlloc", testStackLayoutAndVRegAllocPhases, NULL, NULL);
    Test_add("phaseCFA", testCFAPhase, NULL, NULL);
    Test_add("phaseConstantFolding", testConstantFoldingPhase, NULL, NULL);
    Test_add("phaseStrengthReduction", testStrengthReductionPhase, NULL, NULL);
    Test_add("phaseFixup", testFixupPhase, NULL, NULL);
}

int main(int argc, char **argv) { return Test_main(argc, argv, addAll); }
