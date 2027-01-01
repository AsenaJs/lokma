/// Our own declarations for the port.
/// What the VM and the realm hold for functions, scopes and `arguments` (the scopes), and the calls that they make for it. Needs nothing but the borders.
#ifndef LOKMA_SCOPE_STRUCTURES_H
#define LOKMA_SCOPE_STRUCTURES_H
#include "executable.h"

/// The structures of this part and two values of the realm. A field of JSContext; the realm fills in the prototypes' side, visits it and gives its address.
typedef enum FunctionStructureKind {
    FunctionStructure_Sloppy, FunctionStructure_Strict, FunctionStructure_Arrow, FunctionStructure_Generator, FunctionStructure_Async, FunctionStructure_AsyncGenerator, numberOfFunctionStructures
} FunctionStructureKind;
typedef struct RealmScopeStructures {
    Structure *functions[numberOfFunctionStructures];
    Structure *activation, *moduleEnvironment, *withScope, *strictEvalActivation, *directArguments, *scopedArguments, *clonedArguments;
    /// Array.prototype.values, and the accessor of `callee` that throws.
    JSObject *arrayProtoValuesFunction;
    GetterSetter *throwTypeErrorArgumentsCalleeGetterSetter;
    Structure *boundFunction, *generator, *asyncGenerator, *asyncFunctionGenerator, *iteratorResult;
} RealmScopeStructures;
RealmScopeStructures *JSGlobalObject_scopeStructures(JSGlobalObject *ctx);
/// `functionPrototypes`: one for each kind. The two last fields are written by the caller.
void RealmScopeStructures_initialize(VM *vm, JSGlobalObject *ctx, JSObject *const functionPrototypes[numberOfFunctionStructures], JSObject *objectPrototype);
/// Behind the first: the objects of a generator, of an asynchronous one and the state of an `async` function, which no script sees.
void RealmScopeStructures_initializeGenerators(VM *vm, JSGlobalObject *ctx, JSObject *generatorPrototype, JSObject *asyncGeneratorPrototype);
/// JSGlobalObject::haveABadTime(): the structure of ClonedArguments becomes the one with SlowPutArrayStorage.
void RealmScopeStructures_haveABadTime(VM *vm, JSGlobalObject *ctx);
void RealmScopeStructures_visit(JSGlobalObject *ctx, SlotVisitor *v);

/// The spaces of the cells of this part that need `destroy` but have no ClassInfo inside, and the structures of these three. The VM has the pointer, NULL at first.
typedef struct ScopeSpaces ScopeSpaces;
ScopeSpaces **VM_scopeSpaces(VM *vm);
Structure *VM_functionRareDataStructure(VM *vm), *VM_symbolTableStructure(VM *vm), *VM_scopedArgumentsTableStructure(VM *vm);
/// Not initialized. For SymbolTable_create: the general space would take the first word of a table for a ClassInfo.
SymbolTable *VM_allocateSymbolTable(VM *vm);
/// For the constraint of the VM that names its own structures.
void ScopeSpaces_visit(VM *vm, SlotVisitor *v);
/// Behind Heap_destroy().
void ScopeSpaces_end(VM *vm);
#endif
