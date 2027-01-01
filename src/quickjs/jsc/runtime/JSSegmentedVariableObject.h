/// The two scopes that every script of a realm sees: the global object with its `var` names, and the global lexical environment with `let`, `const` and `class`. After
/// runtime/JSSegmentedVariableObject.h, JSGlobalLexicalEnvironment.h and the half of JSGlobalObject.cpp about names (two-clause and three-clause BSD). The variables lie in segments that never move, so code holds
/// the address of one.
#ifndef LOKMA_JS_SEGMENTED_VARIABLE_OBJECT_H
#define LOKMA_JS_SEGMENTED_VARIABLE_OBJECT_H
#include "executable.h"
#include "layout.h"
#include "watch.h"
#include "jsc/bytecode/BytecodeIntrinsicRegistry.h"

enum { JSSegmentedVariableObject_segmentSize = 16 };
typedef struct JSSegmentedVariableObject { JSSymbolTableObject base; JSValue (**segments)[JSSegmentedVariableObject_segmentSize]; uint32_t size, segmentCapacity; } JSSegmentedVariableObject;
typedef struct JSGlobalLexicalEnvironment { JSSegmentedVariableObject base; } JSGlobalLexicalEnvironment;
/// The place of the first of them.
uint32_t JSSegmentedVariableObject_addVariables(JSSegmentedVariableObject *o, uint32_t count, JSValue initialValue);

/// JSGlobalObject::symbolTableCache: the table of a text and its clone in this realm. It holds neither.
typedef struct SymbolTableCache { WeakGCHashTable table; struct SymbolTableCacheEntry { SymbolTable *original, *clone; } *entries; uint32_t size, capacity; } SymbolTableCache;

/// What an instruction of a scope reads of the realm without a call, at LLInt_realmScopeFieldsOffset. As the interpreter has it in BirthsForCode.h. `globalLexicalBindingEpoch` begins at 1: 0 in the metadata
/// means "a new `let` may have this name, look again".
typedef struct RealmScopeFields {
    uint32_t globalLexicalBindingEpoch;
    WatchpointSet *varInjectionWatchpointSet, *varReadOnlyWatchpointSet;
    JSObject *globalObject;
    JSSymbolTableObject *globalLexicalEnvironment;
} RealmScopeFields;

/// What the realm holds for this. A field of JSContext, which begins with a JSSegmentedVariableObject. The realm calls _initialize once the cell has its Structure, _visit beside JSObject_visitChildren() (names and variables of the global object too), and _destroy.
typedef struct RealmVariables {
    RealmScopeFields fields;
    JSScope *globalScopeExtension;
    /// Fired when a sloppy eval declares a variable, and when a global `var` becomes read-only.
    WatchpointSet varInjectionWatchpointSet, varReadOnlyWatchpointSet;
    SymbolTableCache symbolTableCache;
    /// ValueEmpty until somebody gives the object (JSGlobalObject_setLinkTimeConstant); a text that needs one before stops the process with its name.
    JSValue linkTimeConstants[numberOfLinkTimeConstants];
} RealmVariables;
RealmVariables *JSGlobalObject_variables(JSGlobalObject *ctx);
void RealmVariables_initialize(VM *vm, JSGlobalObject *ctx), RealmVariables_visit(JSGlobalObject *ctx, SlotVisitor *v), RealmVariables_destroy(VM *vm, JSGlobalObject *ctx);
/// The object or value of the engine for this number, kept by the realm; ValueEmpty if nobody has written it. jsc/doors/link_time_constants.c.
JSValue JSGlobalObject_makeLinkTimeConstant(JSGlobalObject *ctx, LinkTimeConstant which);
void JSGlobalObject_setLinkTimeConstant(VM *vm, JSGlobalObject *ctx, LinkTimeConstant which, JSValue value);
/// The scope in which a program begins.
JSScope *JSGlobalObject_globalScope(JSGlobalObject *ctx);

typedef enum BindingCreationContext { BindingCreationContext_Global, BindingCreationContext_Eval } BindingCreationContext;
/// These ask the global object for the name, so an exception may be there afterwards.
bool JSGlobalObject_canDeclareGlobalFunction(JSGlobalObject *ctx, JSAtom ident), JSGlobalObject_canDeclareGlobalVar(JSGlobalObject *ctx, JSAtom ident);
void JSGlobalObject_createGlobalFunctionBinding(JSGlobalObject *ctx, JSAtom ident, BindingCreationContext context), JSGlobalObject_createGlobalVarBinding(JSGlobalObject *ctx, JSAtom ident, BindingCreationContext context);
/// A global `let` was declared: each resolve_scope of a global property asks again.
void JSGlobalObject_bumpGlobalLexicalBindingEpoch(VM *vm, JSGlobalObject *ctx);

/// ProgramExecutable::initializeGlobalProperties: checks all names that the program declares, then makes them. The code itself makes none. False with an exception, and then there is no new name.
bool ProgramExecutable_initializeGlobalProperties(VM *vm, JSGlobalObject *ctx, FunctionExecutable *program);
/// Interpreter::executeProgram, for a text that is compiled already. The result is protected for the caller; ValueException with an exception.
JSValue Interpreter_executeProgram(JSGlobalObject *ctx, UnlinkedCodeBlock *unlinkedCodeBlock, JSValue thisValue);
/// Its first half: names and code, nothing has run yet. NULL with an exception.
CodeBlock *ProgramExecutable_prepare(VM *vm, JSGlobalObject *ctx, FunctionExecutable *program);
#endif
