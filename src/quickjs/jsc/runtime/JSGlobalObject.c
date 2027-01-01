/// The realm: birth, marking, end. Written from our own description; follows runtime/JSGlobalObject.cpp (two-clause BSD). JSGlobalObject.h is LGPL and was not opened.
#include "JSGlobalObject.h"
#include "Interpreter.h"
#include "ClassID.h"
#include "doors.h"

JSCell *JSGlobalObject_cell(JSGlobalObject *ctx) { return &ctx->object.cell; }
RealmWatchpointSets *JSGlobalObject_watchpoints(JSGlobalObject *ctx) { return &ctx->watchpoints; }
VM *JSGlobalObject_vm(const JSGlobalObject *ctx) { return ctx->rt; }
Structure *JSGlobalObject_calleeStructure(JSGlobalObject *ctx) { return ctx->calleeStructure; }
JSCallee *JSGlobalObject_zombieFrameCallee(JSGlobalObject *ctx) { return ctx->zombieFrameCallee; }
WeakRandom *JSGlobalObject_weakRandom(JSGlobalObject *ctx) { return &ctx->weakRandom; }

void js_promise_intrinsics_ready(JSContext *ctx)
{
    ctx->std_promise_then = !ctx->holds_jobs;
    ctx->std_promise_species = !ctx->holds_jobs;
    ctx->std_promise_resolve = !ctx->holds_jobs;
}

/// The shared half writes these fields without a barrier. So a marked realm shows them again in every round, as a root does.
static void visitFields(JSContext *ctx, SlotVisitor *v)
{
#define LOKMA_ONE(name) SlotVisitor_append(v, ctx->name);
    FOR_EACH_VALUE_OF_REALM(LOKMA_ONE)
#undef LOKMA_ONE
    for (int i = 0; i < JSGlobalObject_nativeErrorCount; i++)
        SlotVisitor_append(v, ctx->native_error_proto[i]);
    for (uint32_t i = 0; i < ctx->classProtoCount; i++)
        SlotVisitor_append(v, ctx->class_proto[i]);
}

void js_realm_states(JSRuntime *rt, JSClassID id) { rt->class_of_realm_states = id; }

static void visitStates(JSContext *ctx, SlotVisitor *v)
{
    JSClassID id = ctx->rt->class_of_realm_states;
    if (!id || !js_is_object(ctx->class_proto[id]))
        return;
    JSCell *states = JSValue_asCell(ctx->class_proto[id]);
    JSCell_classInfo(states)->methodTable.visitChildren(states, v);
}

void JSGlobalObject_visitRealms(void *opaque, SlotVisitor *v)
{
    VM *vm = opaque;
    struct list_head *each;
    list_for_each(each, &vm->context_list) {
        JSContext *ctx = list_entry(each, JSContext, link);
        if (Heap_isMarked(ctx)) {
            visitFields(ctx, v);
            visitStates(ctx, v);
        }
    }
}

void JSSegmentedVariableObject_visitChildren(JSCell *cell, SlotVisitor *v);
RealmScopeStructures *JSGlobalObject_scopeStructures(JSGlobalObject *ctx) { return &ctx->scopeStructures; }
Structure *JSGlobalObject_nullPrototypeObjectStructure(JSGlobalObject *ctx) { return ctx->nullPrototypeObjectStructure; }
RealmVariables *JSGlobalObject_variables(JSGlobalObject *ctx) { return &ctx->variables; }
RealmWatch *JSGlobalObject_watch(JSGlobalObject *ctx) { return &ctx->watch; }
RealmIntrinsics *JSGlobalObject_intrinsics(JSGlobalObject *ctx) { return &ctx->intrinsics; }
const uint32_t LLInt_realmScopeFieldsOffset = offsetof(struct JSContext, variables.fields);
Structure *JSGlobalObject_regExpMatchesArrayStructure(JSGlobalObject *ctx) { return ctx->regExpMatchesArrayStructure; }
Structure *JSGlobalObject_regExpMatchesArrayWithIndicesStructure(JSGlobalObject *ctx) { return ctx->regExpMatchesArrayWithIndicesStructure; }
GlobalTypedArrays *JSGlobalObject_typedArrays(JSGlobalObject *ctx) { return &ctx->typedArrays; }
RealmArrays *JSGlobalObject_arrays(JSGlobalObject *ctx) { return &ctx->arrays; }
JSObject *JSGlobalObject_objectPrototype(JSGlobalObject *ctx) { return js_is_object(ctx->class_proto[JS_CLASS_OBJECT]) ? (JSObject *)JSValue_asCell(ctx->class_proto[JS_CLASS_OBJECT]) : NULL; }
void JSGlobalObject_visitModules(JSGlobalObject *ctx, SlotVisitor *v), RegExpCachedResult_visit(RegExpCachedResult *c, SlotVisitor *v);
void JSGlobalObject_visitChildren(JSCell *cell, SlotVisitor *v)
{
    JSSegmentedVariableObject_visitChildren(cell, v);
    RealmClassStructures_visit(&((JSContext *)(void *)cell)->classStructures, v);
    JSContext *ctx = (JSContext *)(void *)cell;
    RealmScopeStructures_visit(ctx, v);
    RealmVariables_visit(ctx, v);
    RealmArrays_visit(&ctx->arrays, v);
    RealmIntrinsics_visit(&ctx->intrinsics, v);
    RealmPromises_visit(&ctx->promises, v);
    RealmIteration_visit(&ctx->iteration, v);
    GlobalTypedArrays_visit(&ctx->typedArrays, v);
    SlotVisitor_appendCell(v, ctx->regExpMatchesArrayStructure);
    SlotVisitor_appendCell(v, ctx->regExpMatchesArrayWithIndicesStructure);
    SlotVisitor_appendCell(v, ctx->nullPrototypeObjectStructure);
    SlotVisitor_appendCell(v, ctx->regExpMatchesIndicesArrayStructure);
    SlotVisitor_appendCell(v, ctx->regExpStructure);
    RegExpCachedResult_visit(&ctx->regExpFields.regExpGlobalData.cachedResult, v);
    SlotVisitor_appendCell(v, ctx->calleeStructure);
    SlotVisitor_appendCell(v, ctx->globalCallee);
    SlotVisitor_appendCell(v, ctx->evalCallee);
    SlotVisitor_appendCell(v, ctx->zombieFrameCallee);
    visitFields(ctx, v);
    if (ctx->moduleRecordStructure)
        SlotVisitor_appendCell(v, ctx->moduleRecordStructure);
    if (ctx->moduleNamespaceStructure)
        SlotVisitor_appendCell(v, ctx->moduleNamespaceStructure);
    JSGlobalObject_visitModules(ctx, v);
}

void JSGlobalObject_destroy(VM *vm, JSCell *cell)
{
    RealmPromises_end(&((JSContext *)(void *)cell)->promises);
    JSContext *ctx = (JSContext *)(void *)cell;
    JSGlobalObject_destroyWatchpoints(vm, ctx);
    RealmVariables_destroy(vm, ctx);
    free(ctx->class_proto);
}

/// JS_NewContextRaw() without the intrinsics. The caller gets it protected.
JSGlobalObject *JSGlobalObject_create(VM *vm)
{
    VM_ENTRY_SCOPE(vm);
    JSValue *classProto = calloc(vm->classes.size, sizeof *classProto);
    if (!classProto)
        crashBecauseMemoryIsExhausted("the prototypes of a realm");
    for (uint32_t i = 0; i < vm->classes.size; i++)
        classProto[i] = ValueNull;
    Structure *s = Structure_create(vm, NULL, ValueNull, JSGlobalObject_typeInfo, &JSGlobalObject_info, 0, 0);
    Heap_protectCell(vm, &s->cell);
    JSContext *ctx = LocalAllocator_allocate(vm, &vm->globalObjectSpace.localAllocator, vm->globalObjectSpace.localAllocator.freeList.cellSize, AllocationFailureMode_Assert);
    memset((char *)ctx + sizeof(JSCell), 0, sizeof *ctx - sizeof(JSCell));
    ctx->rt = vm;
    ctx->class_proto = classProto;
    ctx->classProtoCount = vm->classes.size;
#define LOKMA_ONE(name) ctx->name = ValueUndefined;
    FOR_EACH_VALUE_OF_REALM(LOKMA_ONE)
#undef LOKMA_ONE
    ctx->regexp_ctor = ValueNull;
    for (int i = 0; i < JSGlobalObject_nativeErrorCount; i++)
        ctx->native_error_proto[i] = ValueUndefined;
    JSGlobalObject_initializeWatchpointSets(ctx);
    init_list_head(&ctx->loaded_modules);
    init_list_head(&ctx->held_jobs);
    ctx->global_obj = JSValue_fromCell(ctx);
    JSCell_initialize(&ctx->object.cell, s);
    list_add_tail(&ctx->link, &vm->context_list);
    Heap_protectCell(vm, &ctx->object.cell);
    Heap_unprotectCell(vm, &s->cell);
#define LOKMA_KEEP(field, birth) do { ctx->field = birth; Heap_writeBarrierOwner(vm, &ctx->object.cell); } while (0)
    LOKMA_KEEP(calleeStructure, Structure_create(vm, ctx, ValueNull, JSCallee_typeInfo, &JSCallee_info, 0, 0));
    LOKMA_KEEP(globalCallee, JSCallee_create(vm, ctx, NULL));
    LOKMA_KEEP(evalCallee, JSCallee_create(vm, ctx, NULL));
    LOKMA_KEEP(zombieFrameCallee, JSCallee_create(vm, ctx, NULL));
#undef LOKMA_KEEP
    RealmVariables_initialize(vm, ctx);
    return JSCell_finishCreation(vm, ctx);
}

void JSGlobalObject_readyTypedArrays(JSContext *ctx)
{
    static const JSClassID classes[numberOfTypedArrayTypes] = {
        JS_CLASS_INT8_ARRAY, JS_CLASS_UINT8_ARRAY, JS_CLASS_UINT8C_ARRAY, JS_CLASS_INT16_ARRAY, JS_CLASS_UINT16_ARRAY, JS_CLASS_INT32_ARRAY, JS_CLASS_UINT32_ARRAY, JS_CLASS_FLOAT16_ARRAY,
        JS_CLASS_FLOAT32_ARRAY, JS_CLASS_FLOAT64_ARRAY, JS_CLASS_BIG_INT64_ARRAY, JS_CLASS_BIG_UINT64_ARRAY, JS_CLASS_DATAVIEW,
    };
    JSObject *prototypes[numberOfTypedArrayTypes];
    for (int i = 0; i < numberOfTypedArrayTypes; i++) {
        RELEASE_ASSERT(js_is_object(ctx->class_proto[classes[i]]));
        prototypes[i] = (JSObject *)JSValue_asCell(ctx->class_proto[classes[i]]);
    }
    GlobalTypedArrays_initialize(ctx->rt, ctx, prototypes, (JSObject *)JSValue_asCell(ctx->class_proto[JS_CLASS_ARRAY_BUFFER]),
                                 (JSObject *)JSValue_asCell(ctx->class_proto[JS_CLASS_SHARED_ARRAY_BUFFER]), ClassTable_entry(&ctx->rt->classes, JS_CLASS_SHARED_ARRAY_BUFFER)->info);
    JSGlobalObject_readyClassStructures(ctx);
}

JSValue js_new_global_object(JSContext *ctx)
{
    if (!JSObject_setPrototypeOrdinary(ctx, &ctx->object, ctx->class_proto[JS_CLASS_OBJECT]))
        return ValueException;
    Heap_protectCell(ctx->rt, &ctx->object.cell);
    return ctx->global_obj;
}

void JSGlobalObject_growClassPrototypes(VM *vm)
{
    struct list_head *each;
    list_for_each(each, &vm->context_list) {
        JSContext *ctx = list_entry(each, JSContext, link);
        JSValue *grown = realloc(ctx->class_proto, vm->classes.size * sizeof *grown);
        if (!grown)
            crashBecauseMemoryIsExhausted("the prototypes of a realm");
        for (uint32_t i = ctx->classProtoCount; i < vm->classes.size; i++)
            grown[i] = ValueNull;
        ctx->class_proto = grown;
        ctx->classProtoCount = vm->classes.size;
    }
}
/// JSGlobalObject::addressOfGlobalThis: compiled code loads the value of `this` of sloppy code from there.
const JSValue *JSGlobalObject_addressOfGlobalThis(JSGlobalObject *ctx) { return &ctx->global_obj; }
