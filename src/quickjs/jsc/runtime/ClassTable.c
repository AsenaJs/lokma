/// The ClassInfo of every class of the engine (classes.def), and the table by the numbers of quickjs-ng. The flags of JavaScriptCore's classes are read in their BSD files; those marked DERIVED in
/// classes.def follow from what the class does. The way of a class of the host is quickjs-ng's own (JS_NewClass1): its finalizer and its mark function keep their signatures.
#include "executable.h"
#include "code_block.h"
#include "thunks.h"
#include "yarr.h"
#include "ClassTable.h"
void JSIteratorHelper_visitChildren(JSCell *cell, SlotVisitor *v), JSIteratorConcat_visitChildren(JSCell *cell, SlotVisitor *v);
#include "VM.h"
#include "PropertyMethods.h"
#include "JSHostObject.h"
#include "MarkedSpace.h"
#include <stdlib.h>

typedef void Visit(JSCell *cell, SlotVisitor *v);
typedef void Destroy(VM *vm, JSCell *cell);
extern Visit RegExp_visitChildren, JSString_visitChildren, Symbol_visitChildren, GetterSetter_visitChildren, JSCellButterfly_visitChildren, JSPropertyNameEnumerator_visitChildren,
    FunctionRareData_visitChildren, SymbolTable_visitChildren, SparseArrayValueMap_visitChildren, Exception_visitChildren, JSPromiseReaction_visitChildren, JSSlimPromiseReaction_visitChildren,
    JSFullPromiseReaction_visitChildren, NativeExecutable_visitChildren, FunctionExecutable_visitChildren, UnlinkedFunctionExecutable_visitChildren, UnlinkedCodeBlock_visitChildren,
    CodeBlock_visitChildren, JSObject_visitChildren, JSFinalObject_visitChildren, ErrorInstance_visitChildren, JSInternalFieldObject_visitChildren,
    JSInternalFieldObjectWithFrameSlots_visitChildren, RegExpObject_visitChildren, DirectArguments_visitChildren, ScopedArguments_visitChildren, ClonedArguments_visitChildren,
    JSCallee_visitChildren, JSFunction_visitChildren, JSFunctionWithFields_visitChildren, JSNativeStdFunction_visitChildren, JSBoundFunction_visitChildren, InternalFunction_visitChildren, JSArrayBuffer_visitChildren,
    JSArrayBufferView_visitChildren, JSOrderedHashTable_visitChildren, WeakMapImpl_visitChildren, JSWeakObjectRef_visitChildren, JSFinalizationRegistry_visitChildren,
    JSAsyncFromSyncIterator_visitChildren, JSPromise_visitChildren, ProxyObject_visitChildren, JSScope_visitChildren, JSSymbolTableObject_visitChildren, JSSegmentedVariableObject_visitChildren,
    JSGlobalObject_visitChildren, JSLexicalEnvironment_visitChildren, JSModuleEnvironment_visitChildren, JSWithScope_visitChildren, JSModuleNamespaceObject_visitChildren,
    AbstractModuleRecord_visitChildren, JSModuleRecord_visitChildren, WeakMapImpl_visitOutputConstraints, FunctionExecutable_visitOutputConstraints;
extern Destroy RegExp_destroy, JSString_destroy, Symbol_destroy, FunctionRareData_destroy, SymbolTable_destroy, ScopedArgumentsTable_destroy, SparseArrayValueMap_destroy, Exception_destroy,
    NativeExecutable_destroy, JSNativeClosure_destroy, FunctionExecutable_destroy, UnlinkedFunctionExecutable_destroy, UnlinkedCodeBlock_destroy, CodeBlock_destroy, ErrorInstance_destroy, WeakMapImpl_destroy,
    JSFinalizationRegistry_destroy, JSSegmentedVariableObject_destroy, JSGlobalObject_destroy, JSModuleNamespaceObject_destroy, AbstractModuleRecord_destroy, JSModuleRecord_destroy;
#define None_visitChildren NULL
#define None_visitOutputConstraints NULL
#define None_destroy NULL

#define KIND_OF(type) ((type) == JSCellButterflyType ? HeapCell_JSCellWithIndexingHeader : HeapCell_JSCell)
#define CLASS(name, bytes, parent, text, cellType, typeFlags, first, last, id, visit, output, destroyer, destructionMode) \
    const ClassInfo name##_info = { \
        .className = text, .parentClass = parent, .inheritsJSTypeRange = { first, last }, .classID = id, .staticClassSize = bytes, \
        .methodTable = { visit##_visitChildren, output##_visitOutputConstraints, destroyer##_destroy, JSCell_estimatedSize, PROPERTY_METHODS_OF(name) }, \
    }; \
    const TypeInfo name##_typeInfo = { cellType, typeFlags }; \
    const HeapCellType name##_heapCellType = { .destruction = destructionMode, .cellKind = KIND_OF(cellType), .isSweptLast = false, .destroy = destroyer##_destroy };
#include "classes.def"

#define HEIR(id, parent, text, visit, destroyer, destructionMode) \
    static const ClassInfo id##_info = { \
        .className = text, .parentClass = &parent##_info, .inheritsJSTypeRange = { 1, 0 }, .classID = id, \
        .methodTable = { visit##_visitChildren, NULL, destroyer##_destroy, JSCell_estimatedSize, PROPERTY_METHODS_OF(parent) }, \
    }; \
    static const HeapCellType id##_heapCellType = { .destruction = destructionMode, .cellKind = HeapCell_JSCell, .isSweptLast = false, .destroy = destroyer##_destroy };
#include "classes.def"

/// Which of two classes with the same number the number leads to: an ordinary object and not the global one, DirectArguments and not ScopedArguments. The first row wins, and these stand first.
static const struct { const ClassInfo *info; const TypeInfo *typeInfo; const HeapCellType *heapCellType; } engineClasses[] = {
#define CLASS(name, ...) { &name##_info, &name##_typeInfo, &name##_heapCellType },
#define HEIR(id, parent, ...) { &id##_info, &parent##_typeInfo, &id##_heapCellType },
#include "classes.def"
};

/// Who marks at this moment on this thread: a mark function of the host gets a JS_MarkFunc, which has no room for the visitor.
static _Thread_local SlotVisitor *visitorOfHost;

static void appendForHost(JSRuntime *rt, JSGCObjectHeader *cell)
{
    (void)rt;
    SlotVisitor_appendCell(visitorOfHost, cell);
}

void JS_MarkValue(JSRuntime *rt, JSValueConst value, JS_MarkFunc *mark)
{
    (void)rt, (void)mark;
    if (JSValue_isCell(value))
        SlotVisitor_append(visitorOfHost, value);
}

static void visitHostObject(JSCell *cell, SlotVisitor *v)
{
    HostClass *c = HostClass_of(JSCell_classInfo(cell));
    JSObject_visitChildren(cell, v);
    if (!c->gcMark)
        return;
    SlotVisitor *outer = visitorOfHost;
    visitorOfHost = v;
    c->gcMark(c->vm, JSValue_fromCell(cell), appendForHost);
    visitorOfHost = outer;
}

static void destroyHostObject(VM *vm, JSCell *cell)
{
    HostClass_of(((JSDestructibleObject *)cell)->classInfo)->finalizer(vm, JSValue_fromCell(cell));
}

/// The class of an object, also for its finalizer: in a sweep the Structure may be gone already, and an object that needs destruction has its ClassInfo in itself.
const ClassInfo *JSObject_classInfoAlsoInSweep(const JSCell *cell)
{
    const Subspace *s = HeapCell_subspace(cell);
    return s->space->isSweeping && s == &s->space->subspaces[HeapCell_JSCell * 2 + 1].base ? ((const JSDestructibleObject *)cell)->classInfo : JSCell_classInfo(cell);
}
HostClass *HostClass_of(const ClassInfo *info)
{
    while (info->staticPropHashTable && info->parentClass)
        info = info->parentClass;
    return info->methodTable.visitChildren == visitHostObject ? (HostClass *)((char *)(uintptr_t)info - offsetof(HostClass, info)) : NULL;
}

/// `js_proxy_exotic_methods` of the library: one table for all runtimes, so whoever sets it says the same.
static const JSClassExoticMethods *_Atomic ProxyObject_exoticMethods;
void js_class_set_exotic(JSRuntime *rt, int classID, const JSClassExoticMethods *methods)
{
    const ClassTableEntry *entry = ClassTable_entry(&rt->classes, (JSClassID)classID);
    RELEASE_ASSERT(entry && entry->info == &ProxyObject_info);
    const JSClassExoticMethods *expected = NULL;
    RELEASE_ASSERT(methods && (atomic_compare_exchange_strong(&ProxyObject_exoticMethods, &expected, methods) || expected == methods));
}
const JSClassExoticMethods *ClassInfo_exoticMethods(const ClassInfo *info)
{
    const HostClass *c = HostClass_of(info);
    return c ? c->exotic : info->classID == JS_CLASS_PROXY ? ProxyObject_exoticMethods : NULL;
}

uint32_t HostClass_flags(const JSClassDef *definition)
{
    const JSClassExoticMethods *exotic = definition->exotic;
    uint32_t flags = definition->call ? OverridesGetCallData | ImplementsHasInstance | ImplementsDefaultHasInstance : 0;
    if (!exotic)
        return flags;
    if (exotic->get_own_property || exotic->has_property || exotic->get_property || exotic->get_own_property_flags || exotic->get_own_value_slot)
        flags |= OverridesGetOwnPropertySlot | InterceptsGetOwnPropertySlotByIndexEvenWhenLengthIsNotZero | ProhibitsPropertyCaching;
    if (exotic->get_own_property_names)
        flags |= OverridesGetOwnPropertyNames;
    if (exotic->set_property || exotic->define_own_property || exotic->get_own_property || exotic->delete_property)
        flags |= OverridesPut | ProhibitsPropertyCaching;
    if (exotic->prevent_extensions)
        flags |= OverridesIsExtensible;
    return flags;
}

static bool grow(ClassTable *table, uint32_t size)
{
    ClassTableEntry *entries = realloc(table->entries, size * sizeof *entries);
    if (!entries)
        return false;
    memset(entries + table->size, 0, (size - table->size) * sizeof *entries);
    table->entries = entries;
    table->size = size;
    return true;
}

bool ClassTable_initialize(ClassTable *table, VM *vm)
{
    *table = (ClassTable){ .vm = vm };
    if (!grow(table, JS_CLASS_INIT_COUNT))
        return false;
    for (size_t i = 0; i < sizeof engineClasses / sizeof *engineClasses; i++) {
        ClassTableEntry *entry = &table->entries[engineClasses[i].info->classID];
        if (engineClasses[i].info->classID && !entry->info)
            *entry = (ClassTableEntry){ .info = engineClasses[i].info, .typeInfo = *engineClasses[i].typeInfo, .heapCellType = engineClasses[i].heapCellType };
    }
    return true;
}

void ClassTable_end(ClassTable *table)
{
    for (uint32_t i = 0; i < table->size; i++)
        free(table->entries[i].host);
    free(table->entries);
    *table = (ClassTable){ 0 };
}

int ClassTable_newClass(ClassTable *table, JSClassID id, const JSClassDef *definition)
{
    if (!id || id > UINT16_MAX || ClassTable_entry(table, id))
        return -1;
    if (id >= table->size) {
        uint32_t size = table->size * 3 / 2;
        if (!grow(table, size > id ? size : id + 1))
            return -1;
    }
    size_t length = strlen(definition->class_name) + 1;
    HostClass *c = calloc(1, sizeof *c + length);
    if (!c)
        return -1;
    memcpy(c->className, definition->class_name, length);
    c->vm = table->vm;
    c->finalizer = definition->finalizer;
    c->gcMark = definition->gc_mark;
    c->call = definition->call;
    c->exotic = definition->exotic;
    c->info = (ClassInfo){
        .className = c->className, .parentClass = &JSObject_info, .inheritsJSTypeRange = { 1, 0 }, .classID = (uint16_t)id,
        .staticClassSize = sizeof(JSHostObject),
        .methodTable = { visitHostObject, NULL, c->finalizer ? destroyHostObject : NULL, JSCell_estimatedSize, c->exotic ? &ExoticObject_propertyMethods : NULL },
    };
    table->entries[id] = (ClassTableEntry){
        &c->info, { HostObjectType, HostClass_flags(definition) }, c->finalizer ? &JSDestructibleObject_heapCellType : &JSObject_heapCellType, c, c->call,
    };
    return 0;
}
