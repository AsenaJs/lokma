/// Border of repair R0: the doors of quickjs-ng (MIT). Every place in `engine/quickjs.c`, `core.c`, `glue/`, `plans/` and `wasm/` that reaches into a value, an object, a layout, a text or
/// a frame goes through one of these. With R0 their bodies do what the places do today, so nothing changes. Each later repair changes bodies and not the places.
///
/// So R0 can be done by many at once, file by file and function by function, and what comes after it touches few lines that others write too.
#ifndef LOKMA_DOORS_H
#define LOKMA_DOORS_H
#include "watch.h"

/// Values. The macros JS_VALUE_GET_TAG, JS_VALUE_GET_INT, JS_VALUE_GET_OBJ, JS_MKPTR, JS_VALUE_HAS_REF_COUNT and their like stay. New: whoever compares a raw tag asks these.
bool js_is_string(JSValue v), js_is_symbol(JSValue v), js_is_big_int(JSValue v), js_is_object(JSValue v), js_is_exception(JSValue v), js_is_uninitialized(JSValue v);

/// Objects: 259 lines in the engine and 282 in `glue/` with `->class_id`, 113 and 36 with `->prop`, 145 and 184 with `->shape`, 56 and 83 with `->proto`.
int js_class_of(const JSObject *p);
JSObject *js_proto_of(const JSObject *p);
bool js_is_extensible(const JSObject *p), js_is_exotic(const JSObject *p);
/// The fields of a class, `p->u` of today: a pointer to them, wherever they lie. The shared half writes `js_fields(p, name)`, the member `name` of a union that has one for each class,
/// and may write to it; the core gives that macro with this function behind it.
void *js_fields_of(JSObject *p);
typedef enum JSObjectFlag {
    JSObjectFlag_extensible, JSObjectFlag_constructor, JSObjectFlag_prototype, JSObjectFlag_uncatchableError, JSObjectFlag_masqueradesAsUndefined, JSObjectFlag_immutablePrototype
} JSObjectFlag;
bool js_has_flag(const JSObject *p, JSObjectFlag flag);
void js_set_flag(JSObject *p, JSObjectFlag flag, bool on);

/// Everywhere below: a parameter called `owned` goes over from C, also when the door fails, unless it says otherwise. What a door gives back is not protected, unless its name says take or new.
/// `attributes` are the JS_PROP_ of quickjs.h with the kind in JS_PROP_TMASK, whatever the structure stores.
///
/// Properties. A place is what find_own_property() gives back today: valid until the object changes.
typedef struct JSPlace { Structure *structure; PropertyOffset offset; uint32_t attributes; } JSPlace;
bool js_find_own(JSGlobalObject *ctx, JSObject *p, JSAtom name, JSPlace *place);
JSValue js_place_get(JSObject *p, JSPlace place);
/// The value goes over from C. Tells the watchers.
void js_place_set(JSGlobalObject *ctx, JSObject *p, JSPlace place, JSValue owned);
void js_place_get_accessor(JSObject *p, JSPlace place, JSObject **getter, JSObject **setter);
/// add_property(): -1 without memory. The name is new to the object: whoever calls has looked.
int js_add_own(JSGlobalObject *ctx, JSObject *p, JSAtom name, uint32_t attributes, JSValue owned);
/// 1 if it is gone or was never there, 0 if it may not go, -1 after an exception.
int js_remove_own(JSGlobalObject *ctx, JSObject *p, JSAtom name);
int js_change_attributes(JSGlobalObject *ctx, JSObject *p, JSPlace place, uint32_t attributes);
/// All names in the order of their birth, without those that were deleted.
uint32_t js_count_own(const JSObject *p);
bool js_next_own(const JSObject *p, uint32_t *cursor, JSAtom *name, JSPlace *place);
/// js_next_own() for a long walk (4.G1.2; Structure::forEachProperty): `at` goes from 0 to before js_own_walk_end(), and a name that was deleted is JS_ATOM_NULL. Everything is asked by
/// number, so nobody pays for what they do not look at. The object must not change until the end.
typedef struct JSOwnWalk { const JSObject *object; Structure *structure; const struct PropertyTable *table; } JSOwnWalk;
JSOwnWalk js_own_walk(const JSObject *p);
int js_own_walk_end(const JSOwnWalk *walk);
JSAtom js_own_walk_name(const JSOwnWalk *walk, int at);
uint32_t js_own_walk_attributes(const JSOwnWalk *walk, int at);
/// Of a property that holds a value.
JSValue js_own_walk_value(const JSOwnWalk *walk, int at);
/// Has each name of the object an ordinary value? False also if one was something else before.
bool js_has_only_values(const JSObject *p);
/// Is the property one that the host fills in at the first question (a lazy property of a static table)? js_place_fill_in() does so, and the place is good no more; -1 after an exception.
bool js_place_is_of_host(JSPlace place);
int js_place_fill_in(JSGlobalObject *ctx, JSObject *p, JSAtom name, JSPlace place);

/// Elements: 295 lines in the engine and 107 in `glue/` with `u.array`, 107 and 41 with `fast_array`.
bool js_has_fast_elements(const JSObject *p);
uint32_t js_elements_length(const JSObject *p);
/// A hole gives ValueEmpty. Not owned.
JSValue js_element_get(const JSObject *p, uint32_t index);
/// Of an element that is there. False, and `owned` stays with the caller, if the list ends before it.
bool js_element_set(JSGlobalObject *ctx, JSObject *p, uint32_t index, JSValue owned);
/// Behind the last one of an array whose `length` is the number of its elements, and that may grow. All values go over, or none if it is false.
bool js_elements_append(JSGlobalObject *ctx, JSObject *p, const JSValue *owned, uint32_t count);
/// Shorter, `length` with it. False if it would get longer.
bool js_elements_set_length(JSGlobalObject *ctx, JSObject *p, uint32_t length);
/// Lists and their `length`, which may be larger than the number of the elements that lie in a row (4.G1.7). The first gives a number, an int32 up to INT32_MAX. js_array_note_length() writes the
/// `length` alone, at most INT32_MAX, of a list whose elements all lie before it.
JSValue js_array_length(const JSObject *p);
bool js_array_length_is(const JSObject *p, uint32_t length), js_array_length_is_writable(const JSObject *p);
void js_array_note_length(JSObject *p, uint32_t length);
/// The elements of a list that has them in a row as values, for reading, until the list changes. False for everything else.
bool js_elements_of(JSValue list, const JSValue **elements, uint32_t *count);
/// Room for so many elements at once. False after an exception.
bool js_elements_reserve(JSGlobalObject *ctx, JSObject *p, uint32_t count);
/// The next element of a list that nobody else has seen, where js_elements_reserve() has made room; `index` is the number of its elements. This core stores with the barrier of `p`, for between the
/// birth of the list and this store something may have been allocated.
void js_elements_fill(JSObject *p, uint32_t index, JSValue owned);
/// The next element of a list whose `length` counts it already. False, and `owned` stays with the caller, if there is no room for it or it is not counted yet.
bool js_elements_fill_counted(JSObject *p, JSValue owned);
/// js_elements_append() for values that stay with the caller. False after an exception, with nothing appended.
bool js_elements_append_copies(JSGlobalObject *ctx, JSObject *p, const JSValue *values, uint32_t count);
/// Take an element out of a list that has one; it goes to the caller, protected. `length` stays for the caller to set, as a script can see that. The marker may be reading the row: what is moved is
/// moved with gcSafeMemmove.
JSValue js_elements_take_first(JSObject *p), js_elements_take_last(JSObject *p);
void js_elements_reverse(JSObject *p);
/// The room of a list that js_allocate_fast_array() has just made, to be filled as a whole: nobody has seen the list, and nothing is allocated before the last value lies in it
/// (JSArray::tryCreateUninitializedRestricted, initializeIndex).
JSValue *js_elements_birth(JSObject *p);
/// For loops that read much: values in a row, or NULL if the kind is another one.
const JSValue *js_elements_as_values(const JSObject *p);
const double *js_elements_as_doubles(const JSObject *p);

/// Texts: 811 lines in the engine and 291 in `glue/`.
uint32_t js_text_length(const JSString *s);
bool js_text_is_wide(const JSString *s);
/// The letters. A rope becomes plain first; NULL without memory.
const void *js_text_letters(JSGlobalObject *ctx, JSString *s);
/// JS_ATOM_TYPE_STRING, _SYMBOL, _GLOBAL_SYMBOL or _PRIVATE of a name, 0 of a text that is none.
int js_text_kind(const JSString *s);
JSAtom js_text_atom(JSGlobalObject *ctx, const JSString *s);
/// Of a value that is a text, whatever way it is stored (4.G1.8). Nothing becomes plain for the question. The second is false also for a value that is no text.
uint32_t string_rope_get_len(JSValue v);
bool js_value_text_is_wide(JSValue v);
/// The text of a name that is no number, also of a symbol, and its letters; the second gives NULL for a symbol. Only for reading (4.G1.2).
const JSString *js_name_text(JSGlobalObject *ctx, JSAtom name);
JSString *js_name_letters(JSGlobalObject *ctx, JSAtom name);

/// Captured variables: 255 and 52 lines with `var_refs`, `pvalue`, JSVarRef.
JSValue js_captured_get(JSObject *function, uint32_t index);
void js_captured_set(JSGlobalObject *ctx, JSObject *function, uint32_t index, JSValue owned);

/// Frames: 341 and 48 lines. Outside of the interpreter nobody reads a field of a frame; js_walk_begin(), js_walk_next() and js_walk_values() stay, and these come beside them.
CallFrame *js_top_frame(VM *vm);
CallFrame *js_caller_frame(const CallFrame *frame);
JSValue js_frame_function(const CallFrame *frame);
int js_frame_arguments(const CallFrame *frame, const JSValue **argv);

/// Typed arrays, `u.array.ptr` and `count` of today. The length can change under a view, so all of it comes at once and holds until a script runs. NULL and 0 for one that is detached or out of bounds.
/// `type` is the class id less JS_CLASS_UINT8C_ARRAY; `length` counts elements, of a DataView bytes.
typedef struct JSViewSpan { uint8_t *vector; size_t length, byteLength; uint8_t type; bool isShared; } JSViewSpan;
bool js_view_of(const JSObject *p, JSViewSpan *span);
/// One of them alone, of a typed array: 0 and NULL for one that is detached or out of bounds. js_view_set() is for the buffer, which knows when the memory of its views moves; on the new core a
/// view asks its buffer, and the door is empty.
uint32_t js_view_length(const JSObject *p);
void *js_view_memory(const JSObject *p);
void js_view_set(JSObject *p, void *memory, uint32_t length);

/// Is a part of the library still as it was built in? A question to the sets of the realm (watch.h), with the object as far as it can have a name of its own in the way. Today's body compares
/// layouts with the ones that the realm keeps. True is a promise; false only sends the caller the slow way. NULL asks for the realm alone.
typedef enum JSUntouched {
    Untouched_arrayIteratorProtocol, Untouched_arrayPrototype, Untouched_arraySpecies, Untouched_promiseThen, Untouched_promiseSpecies, Untouched_promiseResolve,
    Untouched_regExpPrimordialProperties, Untouched_regExpReplace, Untouched_regExpSplit, Untouched_regExpMatch, numberOfUntouched
} JSUntouched;
bool js_is_untouched(JSGlobalObject *ctx, const JSObject *object, JSUntouched what);
/// The part of the library is complete as it was built in: from now on js_is_untouched() may say yes. Here the sets of the realm are valid from their birth, and this one starts to watch.
void js_begin_untouched(JSGlobalObject *ctx, JSUntouched what);

/// Questions to code (door 3, 1.E3), for the library, `eval`, errors and `glue/`. JSCode is the text of one function in one realm, or of a program, an `eval` or a module: today
/// JSFunctionBytecode, here the executable. Nobody outside reads a field of it. What a door gives back is borrowed and lives as long as the code. Today's bodies are in
/// `engine/doors_code_today.h` and `engine/doors_listing_today.h`; the bodies for this core are 1.N7's, those of js_walk_... 4.G12's.
typedef struct FunctionExecutable JSCode;
typedef struct JSWalk JSWalk;
/// NULL for a native or bound function and for anything that is no function. js_value_code() is for code by itself, as compiling gives it.
JSCode *js_function_code(JSValue function), *js_object_code(const JSObject *function), *js_value_code(JSValue value);
JSValue js_code_value(const JSCode *code);
/// `prototype`: the function gets a property of that name as an object at its birth. A generator gets another one and has the flag not. `mayUse...` is what an `eval` in the code may write.
/// UnlinkedFunctionExecutable has them as isStrict, isBuiltinFunction, constructAbility, constructorKind, derivedContextType, superBinding.
typedef enum JSCodeFlag {
    JSCodeFlag_strict, JSCodeFlag_builtin, JSCodeFlag_prototype, JSCodeFlag_derivedConstructor,
    JSCodeFlag_mayUseNewTarget, JSCodeFlag_mayUseSuperCall, JSCodeFlag_mayUseSuperProperty, JSCodeFlag_mayUseArguments
} JSCodeFlag;
bool js_code_is(const JSCode *code, JSCodeFlag flag);
/// JS_FUNC_NORMAL, _GENERATOR, _ASYNC or _ASYNC_GENERATOR, out of the parseMode.
int js_code_kind(const JSCode *code);
/// Written or not; the second one tells the constructor of a class that writes none.
bool js_code_is_class_constructor(const JSCode *code);
typedef enum JSDefaultConstructor { JSDefaultConstructor_none, JSDefaultConstructor_base, JSDefaultConstructor_derived } JSDefaultConstructor;
JSDefaultConstructor js_code_default_constructor(const JSCode *code);
/// There is an `await` in it. None of a function inside of it.
bool js_code_awaits(const JSCode *code);
/// `script` is the file, for the code of `eval` and `new Function` that of the one that made it. A line of 0 or less: the code has no place that anybody should see.
JSAtom js_code_name(const JSCode *code), js_code_file(const JSCode *code), js_code_script(const JSCode *code);
int js_code_line(const JSCode *code), js_code_column(const JSCode *code);
JSGlobalObject *js_code_realm(const JSCode *code);
/// In UTF-8, NULL if it was left out or lies with the host. The text of the function lies in the whole one. `text_value` is for Function.prototype.toString, protected, undefined without one.
const char *js_code_text(const JSCode *code), *js_code_whole_text(const JSCode *code, size_t *length);
size_t js_code_text_length(const JSCode *code);
JSValue js_code_text_value(JSGlobalObject *ctx, const JSCode *code);
/// The place of a throw. `position` is what js_walk_position() or js_frame_position() gives, here a BytecodeIndex; ExpressionInfo answers.
int js_code_position(JSGlobalObject *ctx, const JSCode *code, uint32_t position, int *column);
bool js_code_has_positions(const JSCode *code), js_walk_has_position(const JSWalk *walk);
uint32_t js_frame_position(const CallFrame *frame, const JSCode *code);
/// What the function of a walk does at this moment: get_from_scope or put_to_scope of a global variable called `name`, in_by_val or in_by_id.
typedef enum JSStep { JSStep_getVariable, JSStep_putVariable, JSStep_in } JSStep;
bool js_walk_is_at(const JSWalk *walk, JSStep step, JSAtom name);
/// Between start and end of a handler of the CodeBlock.
bool js_walk_is_in_try(const JSWalk *walk);
/// It waits for a call and returns what that gives. On this core a tail call leaves no frame, so the question is only for a call that could not be one.
bool js_walk_returns_result(const JSWalk *walk);
/// The functions directly in it (functionDecls, functionExprs), NULL behind the last one. Begins with a cursor of 0.
JSCode *js_code_next_inner(const JSCode *code, uint32_t *cursor);
int js_code_argument_count(const JSCode *code), js_code_variable_count(const JSCode *code), js_code_captured_count(const JSCode *code);
JSAtom js_code_captured_name(const JSCode *code, int index);
/// A value that the host has hung on the code, for node:vm and a sourceURL: JavaScriptCore has the SourceOrigin and the ScriptFetcher of the text for it. Undefined without one.
JSValue js_code_host_value(const JSCode *code);
void js_code_set_host_value(JSGlobalObject *ctx, JSCode *code, JSValue owned);
/// Before the code runs. Each changes this function alone, but `script`, which belongs to the text.
void js_code_set_file(JSGlobalObject *ctx, JSCode *code, JSAtom file), js_code_set_script(JSGlobalObject *ctx, JSCode *code, JSAtom script);
void js_code_drop_text(VM *vm, JSCode *code), js_code_mark_builtin(JSCode *code);
/// For heap snapshots: listing and constants, and the tables beside them.
size_t js_code_size(const JSCode *code), js_code_tables_size(const JSCode *code);
int js_code_own_constant_count(const JSCode *code);
/// The stack code of the parser, for `glue/uses.c` and its like, which read a whole program before it runs, and for dumps. A function has it until its first call.
const uint8_t *js_listing_bytes(const JSCode *code), *js_listing_positions(const JSCode *code, int *length), *js_listing_ranges(const JSCode *code, int *length);
int js_listing_length(const JSCode *code), js_listing_stack_size(const JSCode *code), js_listing_constant_count(const JSCode *code);
JSValue js_listing_constant(const JSCode *code, uint32_t index);
const JSValue *js_listing_constants(const JSCode *code);
const struct JSClosureVar *js_listing_captured(const JSCode *code, int index);
const struct JSVarDef *js_listing_variables(const JSCode *code);

/// An object that is ready at once: JSRegExpMatchesArray, an iterator's result, a property descriptor. The structure is made once out of names and kept by the realm; `owned` has a value for each.
Structure *js_structure_from_names(JSGlobalObject *ctx, JSObject *prototype, int classID, const JSAtom *names, const uint32_t *attributes, uint32_t count);
/// `classID` is the one that the structure was made for. The values go over also if it is NULL, after an exception. js_structure_free() gives back what the realm kept; the collector does it later.
JSObject *js_new_with(JSGlobalObject *ctx, Structure *structure, int classID, const JSValue *owned, uint32_t count);
void js_structure_free(VM *vm, Structure *structure);
/// Of an object from js_new_with() that nobody has seen since its birth: the value for the name at `index` of its structure, where a number or undefined was put meanwhile. Stores with the barrier.
void js_new_with_late(JSGlobalObject *ctx, JSObject *p, uint32_t index, JSValue owned);
/// The structures that the realm keeps ready, each made once at its birth (4.G1.2; JSGlobalObject::objectStructureForObjectConstructor, arrayStructure, functionStructure, the arguments' ones).
/// js_ready_structure() gives NULL before it is made, js_ready_make() -1 after an exception. js_ready_object_from() takes the one of an empty object literal from the first of them.
typedef enum JSReadyStructure { Ready_object, Ready_array, Ready_function, Ready_arguments, Ready_mappedArguments } JSReadyStructure;
Structure *js_ready_structure(JSGlobalObject *ctx, JSReadyStructure which);
int js_ready_make(JSGlobalObject *ctx, JSReadyStructure which, JSValue prototype, int classID, const JSAtom *names, const uint32_t *attributes, uint32_t count);
void js_ready_object_from(JSGlobalObject *ctx, const JSObject *sample);

/// A function that waits: today a frame in the heap, later a JSGenerator, JSAsyncFunctionGenerator or JSAsyncGenerator. JSWaiting is what the job of the reaction holds.
typedef struct JSWaiting JSWaiting;
/// NULL if the handler of a reaction is a function like any other.
JSWaiting *js_waiting_of(JSValue handler);
/// The function, for the realm of its job; undefined if it has ended. The second one for an object of JS_CLASS_ASYNC_GENERATOR.
JSValue js_waiting_function(const JSWaiting *waiting), js_waiting_generator_function(JSValue generator);
/// What the function goes on with when its job runs, a value or something thrown, where resuming finds them. It must have none yet.
void js_waiting_settle(JSGlobalObject *ctx, JSWaiting *waiting, JSValue owned, bool isThrown);

/// The class table, today `rt->class_array`, later ClassInfo and its MethodTable. The functions are those of quickjs.h.
JSAtom js_class_name(const VM *vm, int classID);

/// VM.exception, today `rt->current_exception`. `take` leaves none behind and gives it protected.
bool js_has_exception(const VM *vm);
/// ValueEmpty without one.
JSValue js_exception_get(const VM *vm);
/// Does nothing else: JS_GetException() also ends a stop.
JSValue js_exception_take(VM *vm);
void js_exception_set(JSGlobalObject *ctx, JSValue owned);

/// A text that is made too long and then cut: only between its birth and the first time that anybody else sees it (StringImpl::createUninitialized, then the true length).
JSString *js_text_begin(JSGlobalObject *ctx, uint32_t capacity, bool isWide, void **letters);
JSString *js_text_finish(JSGlobalObject *ctx, JSString *text, uint32_t length);

/// Objects that a walk has seen (JSON, structured clone): a set beside the walk and not a bit in the object. It protects nothing: the walk holds the root.
typedef struct JSSeenObjects { HashMap map; Arena arena; } JSSeenObjects;
void js_seen_begin(JSSeenObjects *seen), js_seen_end(JSSeenObjects *seen);
bool js_seen_add(JSSeenObjects *seen, const JSObject *p);
bool js_seen_remove(JSSeenObjects *seen, const JSObject *p);

/// Math.random: the next number of the realm. Every tier draws from the same state. The seed is 32 bits, as in `bun:jsc`.
double js_random_number(JSGlobalObject *ctx);
uint32_t js_random_seed(const JSGlobalObject *ctx);
void js_random_set_seed(JSGlobalObject *ctx, uint32_t seed);
/// For tests alone: the next place that asks for stops asks the host. Today it sets `interrupt_counter`, later it fires NeedWatchdogCheck.
void js_force_poll(JSGlobalObject *ctx);

/// A variable of a module, for the library and `glue/`: the pair of layout.h, the environment of the module that declares the name and the slot in it. Today `environment` is the JSVarRef and
/// `scopeOffset` 0; later JSModuleEnvironment and ScopeOffset. Borrowed, counts nothing: whoever keeps one in memory that nobody visits has a row in the table "Roots" for the environment.
/// The record of a module: today the struct of quickjs-ng, later JSModuleRecord.
typedef struct JSModuleDef JSModuleDef;
typedef struct JSBinding { void *environment; uint32_t scopeOffset; } JSBinding;
static inline bool js_binding_is_none(JSBinding binding) { return !binding.environment; }
/// The local export of `m` itself. False if it has none by that name, or none whose variable is made already.
bool js_export_binding(JSGlobalObject *ctx, JSModuleDef *m, JSAtom export_name, JSBinding *binding);
/// Also behind an export of an export (resolveExport): `holder` declares it, `export_index` is its export entry there. Both are written whenever the name was found, also for a namespace, which has
/// no binding. False with an exception if the search failed.
bool js_resolve_binding(JSGlobalObject *ctx, JSModuleDef *m, JSAtom export_name, JSBinding *binding, JSModuleDef **holder, int *export_index);
/// What a property of a module namespace object reads (JSModuleNamespaceObject_resolve). False for any other property.
bool js_property_binding(JSObject *object, JSAtom name, JSBinding *binding);
/// Not owned. ValueEmpty before the declaration has run, and for a live binding.
JSValue js_binding_get(JSBinding binding);
/// The value goes over. ValueEmpty takes the binding back to the state before its declaration. Never for a live binding.
void js_binding_set(JSGlobalObject *ctx, JSBinding binding, JSValue owned);
/// A live binding (`mock.module`) holds a function that is called for each read.
bool js_binding_is_live(JSBinding binding);
/// An export that no source declares, also after the linking. With a function as `reader` it is live. `reader` goes over, also when this fails. The name must be free.
bool js_binding_make_export(JSGlobalObject *ctx, JSModuleDef *m, JSAtom local_name, JSAtom export_name, JSValue reader, JSBinding *binding);
/// The function of a compiled `eval`: with `caller`, the frame of a direct one, in the scope of that frame.
JSValue js_closure_in_caller(JSGlobalObject *ctx, JSValue bytecode, CallFrame *caller);

/// The functions that make and link such variables have two bodies, on each core its own. Later (layout.h): js_create_module_var and
/// js_create_module_bytecode_function are JSModuleRecord_instantiateDeclarations; js_inner_module_linking asks AbstractModuleRecord_resolveImport; js_get_local_export_var_ref1 is
/// AbstractModuleRecord_resolveExport with JSModuleEnvironment_lookup; js_build_module_ns is AbstractModuleRecord_getModuleNamespace; js_mark_module_def is the visitChildren of the record;
/// JS_SetModuleExport writes with the barrier into the slot of the environment; `eval` gets the JSScope of the caller and not a list of variables.
///
/// Fields that hold a value in a struct of the library, 141 stores: the type WriteBarrier of heap.h.
/// A function of C stores into its own data (4.G1.2). `data` is what it was called with; the function that runs is the owner of the barrier. No compiler names a store that goes past this.
void js_own_data_set(JSGlobalObject *ctx, JSValue *data, int index, JSValue value);
/// The value of a boxed number, text, boolean, symbol, BigInt or date and the stack of an error, `js_fields(p, object_data)`, is one too. Maps and sets: the records of today are cells of JSC's own
/// kind here, and `engine/core/weak_keys.c` and `weak_dead.c` have no counterpart: JSWeakMap and the weak handles (4.G21) take their place, also for the host.

/// The host and WebAssembly (4.G1.14): what `core.c`, `glue/` and `wasm/` ask and the library does not. Today's bodies are in `engine/doors_host_today.h`.
///
/// The counter of stops. Work that is done takes `work` from it; true: it has run out, and whoever can stop asks js_counter_is_out(). Bodies: 4.G17. The interpreter of WebAssembly counts each
/// step of a loop with it, so it has to be one subtraction in the realm and no call.
bool js_count_down(JSGlobalObject *ctx, int work), js_count_has_run_out(const JSGlobalObject *ctx);
/// Pages that the system gave and no block of the runtime holds. False: over the limit, and nothing is counted. js_native_bytes_again() is for bytes that are still there after a failure and does
/// not ask. Beside the limit the collector has to hear of them (Heap_reportExtraMemoryAllocated and in every marking of the WebAssembly.Memory). Bodies: 4.G17.
bool js_native_bytes_take(VM *vm, size_t more);
void js_native_bytes_give(VM *vm, size_t bytes), js_native_bytes_again(VM *vm, size_t bytes);
/// The frame of a native function that the host calls by itself. Here the call of a host function has made it already (llint_vm_entry_to_native): js_native_frame_begin() keeps topCallFrame in the
/// room, js_native_frame() gives it, enter and leave do nothing. Bodies: 4.G12.
typedef struct JSNativeFrame { const CallFrame *frame; } JSNativeFrame;
const CallFrame *js_native_frame(const JSNativeFrame *room);
void js_native_frame_begin(JSGlobalObject *ctx, JSNativeFrame *room, JSValue callee, bool isConstruct);
void js_native_frame_enter(JSGlobalObject *ctx, JSNativeFrame *room), js_native_frame_leave(JSGlobalObject *ctx, JSNativeFrame *room);
/// A value in the pool of a scope of native code, by its address: one more holder and one less, each a protection here. js_cell_let_go() is always false here, so js_cell_end() is never called.
void js_cell_hold(void *cell), js_cell_end(VM *vm, JSValue v);
bool js_cell_let_go(void *cell);
/// An edge that is no WriteBarrier: a struct of C that belongs to `owner` leads to a cell or a realm, and visitChildren of `owner` goes there. Hold is the barrier of `owner` and protects nothing;
/// take is the barrier, and then the protection that the caller had ends; drop does nothing, because it also stands in finalizers. The mark function visits the realm.
void js_edge_hold(VM *vm, const void *owner, JSValue to), js_edge_take(VM *vm, const void *owner, JSValue owned), js_edge_drop(VM *vm, JSValue to);
struct JSGCObjectHeader;
JSGlobalObject *js_realm_edge_hold(const void *owner, JSGlobalObject *to);
void js_realm_edge_drop(JSGlobalObject *to), js_realm_edge_mark(VM *vm, JSGlobalObject *to, void (*mark)(VM *vm, struct JSGCObjectHeader *cell));
/// Is the heap sweeping (a finalizer runs)? From where on the runtime ends; what still lives after the last collection.
bool js_is_sweeping(const VM *vm);
void js_runtime_begins_to_end(VM *vm);
int64_t js_count_living(VM *vm);
/// Is the property the one that WebAssembly fills in at the first question?
bool js_place_is_of_wasm(JSPlace place);
/// A text whose letters belong to somebody else until `release` (StringImpl_createExternal). NULL after an exception. js_text_outside() gives what it was made of, false for any other text.
typedef void JSReleaseLetters(VM *vm, void *letters, void *opaque);
JSString *js_text_from_outside(JSGlobalObject *ctx, void *letters, uint32_t length, bool isWide, JSReleaseLetters *release, void *opaque);
bool js_text_outside(const JSString *text, JSReleaseLetters **release, void **letters, void **opaque);
/// A realm with the library and the prototypes of `host`, and with `scope` in the place of its scope of global variables if it is not undefined (node:vm). NULL without memory. Body: 1.N23.1.
JSGlobalObject *js_realm_copy(JSGlobalObject *host, JSValue scope);

/// Errors, tests and modules of the host (the doors, the doors): what `glue/error.c`, `test_runner.c`, `node_vm.c` and the modules ask and nobody else does. Today's bodies are in
/// `engine/doors_glue_today.h`.
///
/// The value of a data property that `p` has itself, undefined for any other property and without one. Runs nothing.
JSValue js_own_data(JSObject *p, JSAtom name);
bool js_has_own(JSObject *p, JSAtom name);
/// The value of the property is not made yet and the library or the host will make it (a lazy property of a static table); not for one that waits for a function to be bound. The second one: it
/// is the namespace of another module, which is made at the first question. Here such a namespace is made with the record of its module, and the answer is false.
bool js_place_is_unmade(JSPlace place), js_place_is_of_namespace(JSPlace place);
/// Is the Structure the same? True: names and attributes are the same. False says nothing.
bool js_same_structure(const JSObject *a, const JSObject *b);
/// Has somebody a weak reference to it? Asked only behind js_is_only_mine(), so true is right here always. js_has_only_holders(): no more than so many, all known to the caller; always false here.
bool js_is_watched(const JSObject *p), js_has_only_holders(const void *cell, int count);
/// The fields of a walk, which nobody reads by themselves. js_walk_frame() is NULL for a function that waits; the function is undefined for a program, a module or an `eval`; the code is NULL for a
/// function in C; js_walk_is_placed(): js_walk_position() answers.
bool js_walk_is_over(const JSWalk *walk), js_walk_is_constructor(const JSWalk *walk), js_walk_is_placed(const JSWalk *walk);
void js_walk_stop(JSWalk *walk);
CallFrame *js_walk_frame(const JSWalk *walk);
JSValue js_walk_function(const JSWalk *walk);
JSCode *js_walk_code(const JSWalk *walk);
/// The callers of an async function that has waited, Interpreter::getAsyncStackTrace. The generator of the function that runs in the frame, NULL for any other function; what settles its promise,
/// that promise or a resolving function of it; a walk that stands at a function that waits, by the number of the `await` in its generator; the same place alone, false if it has ended.
JSWaiting *js_frame_waiting(CallFrame *frame);
JSValue js_waiting_resolver(const JSWaiting *waiting);
void js_walk_to_waiting(JSWalk *walk, JSWaiting *waiting);
bool js_waiting_position(const JSWaiting *waiting, const JSCode *code, uint32_t *position);
/// Any thread: the next place that asks for stops asks the host (VMTraps::fireTrap). The limit of js_native_bytes_take(), 0 without one.
void js_count_runs_out(JSGlobalObject *ctx);
size_t js_memory_limit(const VM *vm);
/// The variable of the local export with this number, without a search. js_export_bind(): the export with this number came from another module and is a local one from now on.
JSBinding js_export_binding_at(const JSModuleDef *m, int index);
void js_export_bind(JSModuleDef *m, int index, JSBinding binding);
/// The variable of an export that js_find_own() does not show, because a JSModuleNamespaceObject has it in its own table: js_property_binding() for an object of that class, else false.
bool js_hidden_export(JSObject *namespace_, JSAtom name, JSBinding *binding);
/// Lazy modules: a property of a namespace reads the variable from now on, or asks `reader` at the next question. -1 without memory. The namespace object needs a mark for such an entry; how, is
/// The library's.
int js_property_bind(JSGlobalObject *ctx, JSObject *namespace_, JSAtom name, JSBinding binding);
int js_property_ask(JSGlobalObject *ctx, JSObject *namespace_, JSAtom name, int (*reader)(JSGlobalObject *ctx, JSValue object, JSAtom name));

/// The rest of the host (the doors): what the other files of `glue/` ask. Today's bodies are at the end of `engine/doors_glue_today.h`.
///
/// Can an object of the class be called although it is no function of a script? How does the class answer for its names, and is `finalizer` the one of its cells?
bool js_class_is_callable(const VM *vm, int classID);
const struct JSClassExoticMethods *js_class_exotic(const VM *vm, int classID);
bool js_class_ends_with(const VM *vm, int classID, void (*finalizer)(VM *vm, JSValue v));
/// The structure of `sample` for more objects like it, kept by the caller: a field that its mark function goes to with js_structure_edge_mark(). js_new_bare(): an object of it without names.
Structure *js_structure_of(JSGlobalObject *ctx, const JSObject *sample);
void js_structure_edge_mark(VM *vm, Structure *structure, void (*mark)(VM *vm, void *cell));
JSValue js_new_bare(JSGlobalObject *ctx, Structure *structure, int classID);
/// Memory: taken now in bytes and in blocks, and how much may be taken (js_memory_limit). js_memory_blocks() is only compared with itself: did anything change?
size_t js_memory_used(const VM *vm), js_memory_blocks(const VM *vm);
void js_set_memory_limit(VM *vm, size_t limit);
/// Do the letters of a text belong to the host, or to a longer text that it keeps alive? The most bytes that js_text_begin() has room for.
bool js_text_is_outside(const JSString *text), js_text_is_part(const JSString *text);
size_t js_text_longest_bytes(void);
const JSString *js_name_text_in(const VM *vm, JSAtom name);
/// A rope. js_rope_whole(): the text that it became, undefined if nobody has read it yet; borrowed. js_rope_set_whole(): it becomes `owned`. js_rope_halves(): two addresses, only for comparing.
struct JSStringRope;
uint32_t js_rope_length(const struct JSStringRope *rope);
bool js_rope_is_wide(const struct JSStringRope *rope);
void js_rope_halves(const struct JSStringRope *rope, const void **left, const void **right);
JSValue js_rope_whole(const struct JSStringRope *rope);
void js_rope_set_whole(JSGlobalObject *ctx, struct JSStringRope *rope, JSValue owned);
/// Bytes that the core holds for the cell itself (JSCell::estimatedSize), for whoever reports memory.
size_t js_text_size(const JSString *text), js_rope_size(void), js_object_size(const JSObject *p);
/// Every living cell that can hold others, in no order (HeapIterationScope, MarkedSpace::forEachLiveCell). `visit` makes and frees nothing; false from it ends the walk.
/// js_cell_is_held(): it is not about to be freed; here that is HeapCell_isLive().
typedef enum JSCellSort { JSCellSort_object, JSCellSort_structure, JSCellSort_other } JSCellSort;
void js_visit_cells(VM *vm, bool (*visit)(void *opaque, const void *cell, JSCellSort sort), void *opaque);
bool js_cell_is_held(const void *cell);
/// A number for the Structure of an object, only for showing (StructureID). How many places its names take, those of deleted ones too.
uintptr_t js_structure_number(const JSObject *p);
int js_own_name_places(const JSObject *p);
/// The row of the static table that a property which nobody has read will be made from, NULL for any other property; and another row in its place. js_place_host_reader(): who of the host fills it in,
/// NULL for any other property.
const struct JSCFunctionListEntry *js_place_library_entry(JSPlace place);
void js_place_set_library_entry(JSPlace place, const struct JSCFunctionListEntry *entry);
int (*js_place_host_reader(JSPlace place))(JSGlobalObject *ctx, JSValue object, JSAtom name);
/// The variable behind a property whose kind is JS_PROP_VARREF, and the function that a live binding calls for each read. Borrowed.
JSBinding js_place_binding(JSPlace place);
JSValue js_binding_reader(JSBinding binding);
/// An argument that a variable of the function shares, of an object of JS_CLASS_MAPPED_ARGUMENTS.
JSValue js_mapped_argument_get(const JSObject *p, uint32_t index);
/// The function of C that runs is on no stack until js_top_frame_show(). js_frame_place(): only to be compared with another place of the same function.
CallFrame *js_top_frame_hide(VM *vm);
void js_top_frame_show(VM *vm, CallFrame *frame);
bool js_frame_is_constructor(const CallFrame *frame);
const void *js_frame_place(const CallFrame *frame);
/// The room of a list with fast elements (vectorLength). `length` alone, up to UINT32_MAX. js_element_store(): an element that is there or the next one; false without memory, without an exception,
/// and `owned` stays with the caller.
uint32_t js_elements_capacity(const JSObject *p);
void js_array_note_long_length(JSObject *p, uint32_t length);
bool js_element_store(VM *vm, JSObject *p, uint32_t index, JSValue owned);
/// JSObject::setPrototypeDirect. js_make_exotic(): the object, the only one of its class, answers through `methods` from now on; -1 without memory.
void js_set_prototype_unasked(JSGlobalObject *ctx, JSObject *object, JSObject *proto);
int js_make_exotic(JSGlobalObject *ctx, JSObject *object, const struct JSClassExoticMethods *methods);

/// Who holds what: 120 lines in the engine and 21 in `glue/` with JS_REF_COUNT.
/// "Nobody else has it", asked today in 20 places. After the new heap it is always false, and each of these places has another answer (table in port-4-ground.md, R4).
bool js_is_only_mine(const void *cell);
#endif
