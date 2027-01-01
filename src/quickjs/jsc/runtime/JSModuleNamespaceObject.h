/// The namespace object of a module and the environment behind an export. After runtime/JSModuleNamespaceObject.{h,cpp} and JSModuleEnvironment.{h,cpp} (two-clause and three-clause BSD).
#ifndef LOKMA_JS_MODULE_NAMESPACE_OBJECT_H
#define LOKMA_JS_MODULE_NAMESPACE_OBJECT_H
#include "JSFunction.h"
/// An export: the variable (environment, scopeOffset), or the namespace of `module` that is made at the first question.
typedef struct ModuleExport { JSAtom name; uint32_t scopeOffset; JSModuleEnvironment *environment; JSCell *module; } ModuleExport;
/// `entries` in the order of the language, `places` their numbers + 1 by hash; `mask` + 1 places.
typedef struct ModuleExportMap { uint32_t count, mask; ModuleExport *entries; uint32_t *places; } ModuleExportMap;

/// The spaces of records and namespace objects, made with the first module.
typedef struct ModuleSpaces ModuleSpaces;
void ModuleSpaces_end(VM *vm);
/// How many records the last marking has found. For tests.
size_t ModuleSpaces_markedRecords(VM *vm);
/// `size`: of the record with everything that the engine has behind it. Zeroed, with its head.
JSCell *ModuleSpaces_allocateRecord(JSGlobalObject *ctx, size_t size);
/// Takes `entries` (malloc) with their names. Not protected.
JSModuleNamespaceObject *JSModuleNamespaceObject_create(JSGlobalObject *ctx, JSCell *moduleRecord, ModuleExport *entries, uint32_t count, bool isDeferred);
ModuleExport *JSModuleNamespaceObject_find(const JSModuleNamespaceObject *o, JSAtom name);
/// The export leads to another variable from now on.
void JSModuleNamespaceObject_rebind(JSGlobalObject *ctx, JSModuleNamespaceObject *o, JSAtom name, JSModuleEnvironment *environment, uint32_t scopeOffset);

/// An environment of one variable that no source declares, for an export that comes late. `isLive`: the variable holds a function that is called for each read.
JSModuleEnvironment *JSModuleEnvironment_createLate(JSGlobalObject *ctx, JSCell *moduleRecord, JSAtom name, JSValue value, bool isLive);
bool JSModuleEnvironment_isLive(const JSModuleEnvironment *e);
/// What a read of the variable gives, ValueEmpty before its declaration, ValueException if a live one threw. Not protected.
JSValue JSModuleEnvironment_read(JSGlobalObject *ctx, JSModuleEnvironment *e, uint32_t scopeOffset);
/// mock.module and the linker: with the barrier, and whoever took the variable for a constant hears of it.
void JSModuleEnvironment_write(VM *vm, JSModuleEnvironment *e, uint32_t scopeOffset, JSValue value);

/// jsc/doors/modules.c. The namespace of a module, not protected; NULL with an exception. The second runs the module of a deferred one first.
JSModuleNamespaceObject *JSModuleRecord_namespace(JSGlobalObject *ctx, JSCell *record);
JSModuleNamespaceObject *JSModuleRecord_evaluatedNamespace(JSGlobalObject *ctx, JSCell *record);
void JSModuleRecord_runMicrotask(JSGlobalObject *ctx, bool isDone, bool isRejected, JSValue argument, JSValue record);
void JSGlobalObject_visitModules(JSGlobalObject *ctx, SlotVisitor *v);
#endif
