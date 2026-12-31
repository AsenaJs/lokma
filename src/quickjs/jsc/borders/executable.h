/// Border of block 1: functions as texts, scopes and their names. From the behaviour of runtime/FunctionExecutable.h, ScriptExecutable.h, NativeExecutable.h, SymbolTable.h, VarOffset.h,
/// ScopeOffset.h, ConstantMode.h, JSScope.h, bytecode/UnlinkedFunctionExecutable.h (two-clause and three-clause BSD).
#ifndef LOKMA_EXECUTABLE_H
#define LOKMA_EXECUTABLE_H
#include "code_block.h"

typedef enum ConstructAbility { ConstructAbility_CanConstruct, ConstructAbility_CannotConstruct } ConstructAbility;
typedef enum ConstructorKind { ConstructorKind_None, ConstructorKind_Naked, ConstructorKind_Base, ConstructorKind_Extends } ConstructorKind;
typedef enum CodeType { GlobalCode, EvalCode, FunctionCode, ModuleCode } CodeType;
/// What an image of a program holds for a function: everything of JSFunctionBytecode that no realm changes. What `new` runs is a text of its own: there the
/// register of `this` holds new.target at the entry, and the function returns an object.
typedef struct UnlinkedFunctionExecutable {
    JSCell cell;
    uint8_t parseMode, constructAbility, constructorKind, derivedContextType, functionMode, superBinding, lexicallyScopedFeatures;
    /// `isFunctionExpression`: a name of its own is a scope of its own. `isInModule`: which rules the parser has for the text.
    bool isStrict, isBuiltinFunction, hasCapturedVariables, isInImage, usesNonSimpleParameterList, isFunctionExpression, isInModule;
    /// Marks of a text of the library: InlineAttribute::Always, and ImplementationVisibility::Private: no stack trace shows the function.
    bool isAlwaysInline, isPrivate;
    JSAtom name, ecmaName;
    uint32_t parameterCount, functionLength;
    UnlinkedCodeBlock *unlinkedCodeBlockForCall, *unlinkedCodeBlockForConstruct;
    struct { JSAtom fileName; int32_t line, column; uint32_t start, end; void *text; } source;
} UnlinkedFunctionExecutable;
static inline bool isGeneratorOrAsyncFunctionBodyParseMode(uint8_t parseMode)
{
    return parseMode == SourceParseMode_GeneratorBodyMode || parseMode == SourceParseMode_AsyncFunctionBodyMode || parseMode == SourceParseMode_AsyncArrowFunctionBodyMode ||
        parseMode == SourceParseMode_AsyncGeneratorBodyMode;
}
/// One for a function text in a realm: takes the place of JSFunctionBytecode in JSFunction. ProgramExecutable, EvalExecutable and ModuleProgramExecutable are the same struct with
/// another codeType and no `unlinkedExecutable`.
typedef struct FunctionExecutable {
    JSCell cell;
    /// ExecutableBase, at the same places as in NativeExecutable (thunks.h): a call that is not linked reads these four and asks nothing. Those of the best CodeBlock.
    JITCode *jitCodeForCall, *jitCodeForConstruct;
    const void *jitCodeForCallWithArityCheck, *jitCodeForConstructWithArityCheck;
    uint8_t codeType, intrinsic;
    bool didTryToEnterInLoop, neverInline, neverOptimize, neverFTLOptimize, canUseOSRExitFuzzing;
    /// Made when the first of its fields is needed; NULL for most functions.
    struct FunctionExecutableRareData *rareData;
    UnlinkedFunctionExecutable *unlinkedExecutable;
    JSGlobalObject *realm;
    CodeBlock *codeBlockForCall, *codeBlockForConstruct;
    /// "Only one closure of this text was made", and which.
    InferredValue singleton;
    /// The `set` of a SharedPolyProtoWatchpoint (layout.h), one count of it.
    InlineWatchpointSet *polyProtoWatchpoint;
    /// The one of the program, module or direct eval in which the text stands; that one has itself here. It keeps the template objects: an outer function whose code was thrown away links its
    /// inner functions anew, and a template has to stay the same object.
    struct FunctionExecutable *topLevelExecutable;
    /// Of a program, module or direct eval, which have no `unlinkedExecutable`.
    UnlinkedCodeBlock *unlinkedCodeBlock;
    SymbolTable *moduleEnvironmentSymbolTable;
} FunctionExecutable;
_Static_assert(offsetof(FunctionExecutable, jitCodeForCall) == 8 && offsetof(FunctionExecutable, jitCodeForConstruct) == 16, "ExecutableBase");
_Static_assert(offsetof(FunctionExecutable, jitCodeForCallWithArityCheck) == 24 && offsetof(FunctionExecutable, jitCodeForConstructWithArityCheck) == 32, "ExecutableBase");
/// FunctionExecutable::RareData, a block of its own outside of the heap, visited and freed with the executable. The kinds of the type profiler and the line that a debugger overrides are left out.
typedef struct FunctionExecutableRareData {
    /// The text of the function, for Function.prototype.toString, made when somebody asks. FTL reads it (FunctionToString).
    JSString *asString;
    uint32_t cachedPolyProtoStructureID;
    /// The list of texts of a tagged template, by source site, shared by calls and construction. It belongs to the executable, so it stays the same when a CodeBlock is thrown away and
    /// made anew, and is another one in another realm. The cells in it are held as long as the executable.
    struct TemplateObjectMap *templateObjectMap;
} FunctionExecutableRareData;
FunctionExecutableRareData *FunctionExecutable_ensureRareData(FunctionExecutable *e);
/// UnlinkedFunctionExecutable::link. NULL: no memory.
FunctionExecutable *FunctionExecutable_create(JSGlobalObject *ctx, UnlinkedFunctionExecutable *unlinked, FunctionExecutable *topLevelExecutable);
/// Program, module, direct eval.
FunctionExecutable *ScriptExecutable_create(JSGlobalObject *ctx, CodeType codeType, UnlinkedCodeBlock *unlinkedCodeBlock);
void FunctionExecutable_visitChildren(JSCell *cell, SlotVisitor *v), FunctionExecutable_visitOutputConstraints(JSCell *cell, SlotVisitor *v), FunctionExecutable_destroy(VM *vm, JSCell *cell);
void UnlinkedFunctionExecutable_visitChildren(JSCell *cell, SlotVisitor *v), UnlinkedFunctionExecutable_destroy(VM *vm, JSCell *cell);
/// At the end of marking, for each marked executable: code that nobody marked is thrown away.
void FunctionExecutable_reconcileWeakReferencesAtGCEnd(VM *vm, FunctionExecutable *e);
/// Lets go of all code. The next call makes it anew.
void ScriptExecutable_clearCode(FunctionExecutable *e);
JSObject *ScriptExecutable_createTemplateObject(JSGlobalObject *ctx, FunctionExecutable *executable, JSCell *descriptor, uint32_t startOffset, uint32_t endOffset);
/// NativeExecutable is in thunks.h.
CodeBlock *FunctionExecutable_codeBlockFor(const FunctionExecutable *e, CodeSpecializationKind kind);
const void *Executable_entrypointFor(const JSCell *executable, CodeSpecializationKind kind, bool mustCheckArity);
JSCell *JSFunction_executable(const JSFunction *f);

typedef uint32_t ScopeOffset;
#define invalidScopeOffset UINT32_MAX
typedef enum VarKind { VarKind_Invalid, VarKind_Scope, VarKind_Stack, VarKind_DirectArgument } VarKind;
/// A name in a scope. `watchpointSet` says "was written once": a compiler that has seen it whole takes the value for a constant. NULL until
/// prepareToWatch(). It has an address of its own that never changes: metadata, `arguments` and code point at it, also when the table grows.
typedef struct SymbolTableEntry { JSAtom uid; uint8_t varKind, attributes; uint32_t offset; InlineWatchpointSet *watchpointSet; } SymbolTableEntry;
/// The upper four bits: which kind of name it is for the parser (JSVarKindEnum), for a text that is parsed later in reach of it.
enum { SymbolTableEntry_ReadOnly = 1, SymbolTableEntry_DontEnum = 2, SymbolTableEntry_Lexical = 4, SymbolTableEntry_varKindShift = 4 };
typedef enum SymbolTableScopeType { SymbolTable_VarScope, SymbolTable_GlobalLexicalScope, SymbolTable_LexicalScope, SymbolTable_CatchScope, SymbolTable_CatchScopeWithSimpleParameter, SymbolTable_FunctionNameScope } SymbolTableScopeType;
/// Lies in the constants of the code that makes the scope. Each CodeBlock clones it (SymbolTable::cloneScopePart), so that the watchpoints of two realms do not mix.
struct SymbolTable {
    JSCell cell;
    Lock lock;
    uint8_t scopeType;
    bool usesSloppyEval, nestedLexicalScope;
    uint32_t maxScopeOffset, size, capacity;
    SymbolTableEntry *entries;
    uint32_t *index;
    /// "One scope of this table was made", and which: then its variables can be constants.
    InferredValue singleton;
    /// Parameters that `arguments` and the scope share.
    struct ScopedArgumentsTable *arguments;
    struct SymbolTable *clonedFrom;
};
SymbolTableEntry *SymbolTable_get(SymbolTable *t, JSAtom uid);
/// The caller holds the lock of the table. Without a set the entry gets one, if compilers run and it is a variable of a scope.
InlineWatchpointSet *SymbolTableEntry_prepareToWatch(SymbolTableEntry *e);
InlineWatchpointSet *SymbolTable_prepareToWatchScopedArgument(SymbolTable *t, SymbolTableEntry *e, uint32_t argument);
/// Names and places, new watchpoint sets. `propagate`: `clonedFrom` is set, and who invalidates `singleton` does the same there. NULL: no memory. Nobody holds the new one yet.
SymbolTable *SymbolTable_cloneScopePart(VM *vm, SymbolTable *t, bool propagate);
void SymbolTable_visitChildren(JSCell *cell, SlotVisitor *v);
/// For SymbolTable_destroy(): the sets and the singleton, before the entries are freed.
void SymbolTable_destroyWatchpointSets(SymbolTable *t);

/// JSScope::abstractResolve and resolve: for direct eval, `with`, and the global scope, when a CodeBlock is linked and at run time.
typedef struct ResolveOp { ResolveType type; uint32_t depth; Structure *structure; JSLexicalEnvironment *lexicalEnvironment; InlineWatchpointSet *watchpointSet; uintptr_t operand; JSAtom importedName; } ResolveOp;
ResolveOp JSScope_abstractResolve(JSGlobalObject *ctx, uint32_t depthOffset, JSScope *scope, JSAtom ident, bool isPut, ResolveType unlinkedType, InitializationMode mode);
JSObject *JSScope_resolve(JSGlobalObject *ctx, JSScope *scope, JSAtom ident);
JSObject *JSScope_objectAtScope(JSScope *scope);
JSScope *JSScope_constantScopeForCodeBlock(ResolveType type, CodeBlock *code);
static inline ResolveType ResolveType_make(ResolveType type, bool needsVarInjectionChecks)
{
    return !needsVarInjectionChecks ? type : type <= GlobalLexicalVar ? (ResolveType)(type + GlobalPropertyWithVarInjectionChecks) : type == ClosureVar ? ClosureVarWithVarInjectionChecks : type == UnresolvedProperty ? UnresolvedPropertyWithVarInjectionChecks : type;
}
static inline bool ResolveType_needsVarInjectionChecks(ResolveType type) { return (type >= GlobalPropertyWithVarInjectionChecks && type <= ClosureVarWithVarInjectionChecks) || type == UnresolvedPropertyWithVarInjectionChecks || type == Dynamic; }

/// The back half of the compiler of quickjs-ng, called by js_create_function() in place of resolve_labels() and compute_stack_size(). By then the functions inside of `fd` have gone
/// through resolve_variables(), so it is known which variables of `fd` are captured. A name of an outer function is written as resolve_scope with GlobalProperty, as JavaScriptCore
/// does: JSScope_abstractResolve() finds it when the CodeBlock is linked, in the scopes that are really there.
struct JSFunctionDef;
UnlinkedCodeBlock *BytecodeGenerator_generate(JSGlobalObject *ctx, struct JSFunctionDef *fd, CodeSpecializationKind kind);
#endif
