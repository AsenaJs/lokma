/// The realm of the new core: JSContext of quickjs-ng is the JSGlobalObject of JavaScriptCore, a cell, and the global object itself. The source is partly LGPL: written from
/// our own description and from what the JSContext of quickjs-ng holds. JS_DupContext() protects it, JS_FreeContext() lets go of it.
#ifndef LOKMA_JS_GLOBAL_OBJECT_H
#define LOKMA_JS_GLOBAL_OBJECT_H
#include "IteratorOperations.h"
#include "VM.h"
#include "ScopeStructures.h"
#include "JSGlobalObjectWatch.h"
#include "JSSegmentedVariableObject.h"
#include "RealmPromises.h"
#include "yarr.h"

/// JS_NATIVE_ERROR_COUNT of the shared half, which compares the two.
enum { JSGlobalObject_nativeErrorCount = 9 };

#include "ConstantFunctions.h"
struct JSContext {
    union { JSObject object; JSSegmentedVariableObject variableObject; };
    JSRuntime *rt;
    /// Callees of programs and evals, and of a frame that throws before it has one (the frames). No script sees them.
    Structure *calleeStructure;
    JSCallee *globalCallee, *evalCallee, *zombieFrameCallee;
    /// In rt->context_list. A weak record: a realm that nobody marked leaves the list at the end of marking.
    struct list_head link;
    RealmWatchpointSets watchpoints;
    WeakRandom weakRandom;
    RealmScopeStructures scopeStructures;
    /// The executables: global `var`, `let`, `const` and `class`. The objects: what the sets above watch. The lists: the structures of lists.
    RealmVariables variables;
    RealmWatch watch;
    RealmIntrinsics intrinsics;
    RealmArrays arrays;
    /// The promises.
    RealmPromises promises;
    /// The interpreter.
    RealmIteration iteration;
    /// The views.
    GlobalTypedArrays typedArrays;
    /// The parser of intrinsics.
    RealmClassStructures classStructures;
    /// NULL until whoever has the matches of regular expressions makes them (the listing of names), with the barrier of the realm.
    /// The operations of texts: of every Object.create(null).
    Structure *nullPrototypeObjectStructure;
    Structure *regExpMatchesArrayStructure, *regExpMatchesArrayWithIndicesStructure, *regExpMatchesIndicesArrayStructure, *regExpStructure;
    /// The regular expressions: RegExp.$1 and its like.
    JSGlobalObjectFields regExpFields;
    /// How many entries `class_proto` has.
    uint32_t classProtoCount;

    uint8_t std_array_prototype : 1;
    uint8_t std_array_iterator : 1;
    uint8_t std_promise_then : 1;
    uint8_t std_promise_species : 1;
    uint8_t std_promise_resolve : 1;
    uint8_t holds_jobs : 1;
    uint8_t evaluates_required : 1;
    JSValue *class_proto;
    JSValue function_proto;
    JSValue function_ctor;
    JSValue array_ctor;
    JSValue regexp_ctor;
    JSValue legacy_input;
    JSValue legacy_bytecode;
    JSValue legacy_assigned_input;
    int legacy_start;
    bool legacy_multiline;
    JSValue promise_ctor;
    JSValue native_error_proto[JSGlobalObject_nativeErrorCount];
    JSValue error_ctor;
    JSValue error_back_trace;
    JSValue error_prepare_stack;
    JSValue error_stack_trace_limit;
    JSValue iterator_ctor;
    JSValue iterator_ctor_getset;
    JSValue iterator_proto;
    JSValue async_iterator_proto;
    JSValue array_proto_values;
    JSValue throw_type_error;
    JSValue eval_obj;
    JSValue global_obj;
    JSValue global_var_obj;
    int64_t monotonic_origin;
    int interrupt_counter;
    struct list_head loaded_modules;
    Structure *moduleRecordStructure, *moduleNamespaceStructure;
    struct list_head held_jobs;
    JSValue (*compile_regexp)(JSContext *ctx, JSValueConst pattern,
                              JSValueConst flags);
    JSValue (*eval_internal)(JSContext *ctx, JSValueConst this_obj,
                             const char *input, size_t input_len,
                             const char *filename, int line, int flags, int scope_idx);
    void *user_opaque;
    double date_now;
    bool has_date_now;
    JSValue array_iterator_next;
    uint8_t regexp_places[11];
    uint8_t regexp_looks;
};
VM *JSGlobalObject_vm(const JSGlobalObject *ctx);
JSGlobalObject *JSGlobalObject_create(VM *vm);
void js_promise_intrinsics_ready(JSContext *ctx);
/// The host keeps the states of a realm in the object that `class_proto` has for this class: they are fields of the realm, and a store into them names the realm.
void js_realm_states(JSRuntime *rt, JSClassID id);
/// At the end of JS_NewContext(): the realm holds its prototypes and constructors by its marks alone from now on (RealmFields.c).
void js_realm_takes_fields(JSContext *ctx);
/// The structures of functions, scopes and `arguments`: behind the birth of their prototypes and before the first script (the generators, ObjectDoors.c).
RealmScopeStructures *JSGlobalObject_readyScopes(JSContext *ctx);
/// The structures of buffers and views: behind the birth of their prototypes.
void JSGlobalObject_readyTypedArrays(JSContext *ctx);
/// The global object, whose prototype is Object.prototype from now on. For JS_AddIntrinsicBasicObjects(). ValueException if there is no memory.
JSValue js_new_global_object(JSContext *ctx);
/// Behind ClassTable_newClass(): `class_proto` of every realm gets as many places as there are classes.
void JSGlobalObject_growClassPrototypes(VM *vm);
/// Every field of the realm that holds one value.
#define FOR_EACH_VALUE_OF_REALM(X) X(function_proto) X(function_ctor) X(array_ctor) X(regexp_ctor) X(legacy_input) X(legacy_bytecode) X(legacy_assigned_input) X(promise_ctor) X(error_ctor) X(error_back_trace) X(error_prepare_stack) X(error_stack_trace_limit) X(iterator_ctor) X(iterator_ctor_getset) X(iterator_proto) X(async_iterator_proto) X(array_proto_values) X(throw_type_error) X(eval_obj) X(global_obj) X(global_var_obj) X(array_iterator_next)
#endif
