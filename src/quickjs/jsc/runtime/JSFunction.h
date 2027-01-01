/// Functions, lexical environments, the three kinds of `arguments`: what the operations, the interpreter, the realm and the table of classes call. JSFunction from our own description (JSFunction.*
/// is LGPL and was not read); the rest after FunctionRareData, ObjectAllocationProfile, InternalFunctionAllocationProfile, JSLexicalEnvironment, JSModuleEnvironment, JSWithScope,
/// StrictEvalActivation, JSSymbolTableObject, ScopedArgumentsTable, GenericArgumentsImpl, DirectArguments, ScopedArguments, ClonedArguments (two-clause BSD). The structs are in layout.h.
#ifndef LOKMA_JS_FUNCTION_H
#define LOKMA_JS_FUNCTION_H
#include "executable.h"
#include "profile.h"
#include "watch.h"
#include "JSObjectProperties.h"
#include "ScopeStructures.h"

/// JSFunction::create and createWithInvalidatedReallocationWatchpoint: the second does not tell the text that there is one more. The structure follows from the text.
JSFunction *JSFunction_create(VM *vm, JSGlobalObject *ctx, FunctionExecutable *executable, JSScope *scope);
JSFunction *JSFunction_createWithInvalidatedReallocationWatchpoint(VM *vm, JSGlobalObject *ctx, FunctionExecutable *executable, JSScope *scope);
FunctionStructureKind FunctionExecutable_structureKind(const FunctionExecutable *e);
/// JSFunction_executable() is in executable.h. rareData: NULL while there is none. Any thread.
FunctionRareData *JSFunction_rareData(const JSFunction *f);
FunctionRareData *JSFunction_ensureRareData(VM *vm, JSFunction *f);
/// What `new f` makes. The prototype is read from the property `prototype` (Object.prototype if it is no object). No getter runs.
FunctionRareData *JSFunction_ensureRareDataAndObjectAllocationProfile(JSGlobalObject *ctx, JSFunction *f, uint32_t inlineCapacity);
/// Whether `new f` may take the profile: `prototype` is a slot of the function that no script turned into anything else.
bool JSFunction_canUseAllocationProfiles(JSFunction *f);
/// length, name, prototype: made when somebody asks. False: an exception.
bool JSFunction_reifyLazyProperty(JSGlobalObject *ctx, JSFunction *f, JSAtom name);
/// Whether `prototype` is a slot that no script can turn into an accessor: functions of a script for `new`, and generators.
bool JSFunction_hasLazyPrototype(const JSFunction *f);
/// Nobody wrote `length` or `name`, so a bound function may leave its own for later. Never true of a bound function or one in C, which has both from its birth.
bool JSFunction_canAssumeNameAndLengthAreOriginal(const JSFunction *f);
/// What stands in the text. The name is ValueException after an exception.
JSValue JSFunction_originalName(JSGlobalObject *ctx, const JSFunction *f);
double JSFunction_originalLength(const JSFunction *f);
/// SetFunctionName: a text, a number, or a symbol, whose description goes into brackets. May throw.
void JSFunction_setFunctionName(JSGlobalObject *ctx, JSFunction *f, JSValue name);
/// The inner function of a generator or an `async` function. The outer one remembers it and gives it again for the same scope.
JSFunction *JSFunction_createGeneratorBody(VM *vm, JSGlobalObject *ctx, FunctionExecutable *executable, JSScope *scope, JSFunction *generator);
/// "bound " and this text. NULL: an exception.
JSString *JSBoundFunction_withPrefix(JSGlobalObject *ctx, JSString *name);
/// 0: go on as with an ordinary object. -1: an exception. For JSObject_exotic... and its siblings. `delete` and `defineOwnProperty` call it before they do the ordinary thing.
int JSFunction_getOwnPropertySlot(JSGlobalObject *ctx, JSFunction *f, JSAtom name), JSFunction_put(JSGlobalObject *ctx, JSFunction *f, JSAtom name);
int JSFunction_defineOwnProperty(JSGlobalObject *ctx, JSFunction *f, JSAtom name), JSFunction_deleteProperty(JSGlobalObject *ctx, JSFunction *f, JSAtom name);
typedef void OwnNameFunctor(void *opaque, JSAtom name, uint32_t attributes);
/// Names that are no index, in the order of today's engine: length, name, prototype first, but for one that was deleted once. False: an exception.
bool JSFunction_forEachOwnName(JSGlobalObject *ctx, JSFunction *f, OwnNameFunctor *functor, void *opaque_);

FunctionRareData *FunctionRareData_create(VM *vm, JSCell *executable);
void FunctionRareData_destroy(VM *vm, JSCell *cell);
void FunctionRareData_clear(VM *vm, FunctionRareData *r, const char *reason);
/// For `new` of a built-in class with this function as new.target: starts the watching, then FunctionRareData_createInternalFunctionAllocationStructureFromBase() of profile.h. Call this one.
Structure *FunctionRareData_internalFunctionAllocationStructure(VM *vm, JSGlobalObject *baseRealm, FunctionRareData *r, JSObject *prototype, Structure *base);
void FunctionRareData_clearInternalFunctionAllocationProfile(VM *vm, FunctionRareData *r, const char *reason);
void FunctionRareData_setBoundFunctionStructure(VM *vm, FunctionRareData *r, Structure *s), FunctionRareData_setGeneratorBodyFunction(VM *vm, FunctionRareData *r, JSFunction *body);
Watchpoint *FunctionRareData_createAllocationProfileClearingWatchpoint(FunctionRareData *r);
/// Bits of FunctionRareData.reifiedBits. The first four are JavaScriptCore's. A name that was deleted once stands where it was made anew, no longer in front.
enum { FunctionRareData_hasReifiedLength = 1, FunctionRareData_hasReifiedName = 2, FunctionRareData_hasModifiedLength = 4, FunctionRareData_hasModifiedName = 8, FunctionRareData_hasDeletedLength = 16, FunctionRareData_hasDeletedName = 32 };

/// Environments. `initialValue`: ValueUndefined or ValueEmpty (before its declaration). The constructor tells the SymbolTable that one more scope of it was made.
JSLexicalEnvironment *JSLexicalEnvironment_create(VM *vm, Structure *structure, JSScope *currentScope, SymbolTable *table, JSValue initialValue);
JSModuleEnvironment *JSModuleEnvironment_create(VM *vm, JSGlobalObject *ctx, JSScope *currentScope, SymbolTable *table, JSValue initialValue, JSCell *moduleRecord);
JSWithScope *JSWithScope_create(VM *vm, JSGlobalObject *ctx, JSScope *next, JSObject *object);
JSScope *StrictEvalActivation_create(VM *vm, JSGlobalObject *ctx, JSScope *currentScope);
/// A turn of a loop: a new scope of the same table with the values of the old one.
JSLexicalEnvironment *JSLexicalEnvironment_copyForNextIteration(VM *vm, const JSLexicalEnvironment *e);
/// put_to_scope at run time: the value first, then the set, so that a compiler which reads in between hears of it.
typedef enum SymbolTablePutMode { SymbolTablePut_Touch, SymbolTablePut_Invalidate } SymbolTablePutMode;
bool symbolTableGet(JSLexicalEnvironment *e, JSAtom name, PropertySlot *slot);
bool symbolTablePut(VM *vm, JSLexicalEnvironment *e, JSAtom name, JSValue value, SymbolTablePutMode mode, bool ignoreReadOnlyErrors, PropertyRefusal *refusal);
/// The scope as an object, for direct eval and `with`: 1 done, 0 go on as with an ordinary object, -1 an exception. A module asks its imports first.
int JSLexicalEnvironment_getOwnPropertySlot(JSGlobalObject *ctx, JSLexicalEnvironment *e, JSAtom name, PropertySlot *slot);
int JSLexicalEnvironment_put(JSGlobalObject *ctx, JSLexicalEnvironment *e, JSAtom name, JSValue value, PropertyRefusal *refusal);
/// True: the ordinary deletion may go on.
bool JSLexicalEnvironment_mayDelete(JSGlobalObject *ctx, JSLexicalEnvironment *e, JSAtom name);
void JSLexicalEnvironment_forEachName(JSLexicalEnvironment *e, OwnNameFunctor *functor, void *opaque_);

/// ScopedArgumentsTable. Locked by whoever asks a SymbolTable for it; a change then makes a copy. NULL: no memory.
ScopedArgumentsTable *ScopedArgumentsTable_tryCreate(VM *vm, uint32_t length);
void ScopedArgumentsTable_destroy(VM *vm, JSCell *cell);
ScopedArgumentsTable *ScopedArgumentsTable_trySetLength(VM *vm, ScopedArgumentsTable *t, uint32_t length);
ScopedArgumentsTable *ScopedArgumentsTable_trySet(VM *vm, ScopedArgumentsTable *t, uint32_t index, ScopeOffset offset);
void ScopedArgumentsTable_trySetWatchpointSet(ScopedArgumentsTable *t, uint32_t index, InlineWatchpointSet *set);
ScopedArgumentsTable *SymbolTable_arguments(SymbolTable *t);

/// `arguments`. The values are those of the frame: `values` holds `capacity` of them, `length` were passed. Births do not fail but the one of ClonedArguments: NULL and an exception.
DirectArguments *DirectArguments_create(VM *vm, Structure *structure, uint32_t length, uint32_t capacity);
DirectArguments *DirectArguments_createByCopying(VM *vm, Structure *structure, const JSValue *values, uint32_t length, uint32_t capacity, JSFunction *callee);
ScopedArguments *ScopedArguments_createByCopying(VM *vm, Structure *structure, const JSValue *values, uint32_t totalLength, JSFunction *callee, ScopedArgumentsTable *table, JSLexicalEnvironment *scope);
ClonedArguments *ClonedArguments_createByCopying(JSGlobalObject *ctx, Structure *structure, const JSValue *values, uint32_t length, JSFunction *callee, Butterfly *butterfly);
static inline JSObject *DirectArguments_asObject(DirectArguments *a) { return &a->object; }
static inline bool isArgumentsType(uint8_t type) { return type >= DirectArgumentsType && type <= ClonedArgumentsType; }
/// The three classes as objects: 1 done, 0 go on as with an ordinary object, -1 an exception. A name that is an index comes to the ...ByIndex forms.
int Arguments_getOwnPropertySlot(JSGlobalObject *ctx, JSObject *o, JSAtom name, PropertySlot *slot), Arguments_getOwnPropertySlotByIndex(JSGlobalObject *ctx, JSObject *o, uint32_t index, PropertySlot *slot);
int Arguments_put(JSGlobalObject *ctx, JSObject *o, JSAtom name), Arguments_putByIndex(JSGlobalObject *ctx, JSObject *o, uint32_t index, JSValue value, JSValue receiver);
int Arguments_deleteProperty(JSGlobalObject *ctx, JSObject *o, JSAtom name), Arguments_defineOwnProperty(JSGlobalObject *ctx, JSObject *o, JSAtom name);
/// 1: deleted, 0: refused.
int Arguments_deletePropertyByIndex(JSGlobalObject *ctx, JSObject *o, uint32_t index);
PropertyRefusal Arguments_defineOwnIndexedProperty(JSGlobalObject *ctx, JSObject *o, uint32_t index, const PropertyDescriptor *descriptor);
/// Before the ordinary list of names: numbers that only the mapping has, then the names that are not made yet. False: an exception.
bool Arguments_forEachMappedIndex(JSObject *o, void (*functor)(void *opaque, uint32_t index), void *opaque_);
bool Arguments_materializeSpecialsForNames(JSGlobalObject *ctx, JSObject *o);
void Arguments_forEachSpecialName(JSObject *o, OwnNameFunctor *functor, void *opaque_);
/// GenericArgumentsImpl::copyToArguments: for `f.apply(x, arguments)` and `f(...arguments)`. False: a getter threw.
bool Arguments_copyToArguments(JSGlobalObject *ctx, JSObject *o, JSValue *firstElementDest, uint32_t offset, uint32_t length);
/// The length that a call with these arguments has, if no script can see how it was asked; else -1, and the caller reads `length`.
int64_t Arguments_lengthIfPlain(const JSObject *o);
/// The object's half of isIteratorProtocolFastAndNonObservable(). The realm's half is its watchpoint sets.
bool Arguments_isIteratorProtocolFastAndNonObservable(JSObject *o);

/// Asked of others.
/// The objects: header, butterfly and slots of an ordinary object.
void JSObject_visitChildren(JSCell *cell, SlotVisitor *v);
/// The lists: the object's own elements, without a question to its class.
bool JSObject_getOwnPropertySlotByIndexOrdinary(JSGlobalObject *ctx, JSObject *o, uint32_t index, PropertySlot *slot);
PropertyRefusal JSObject_putDirectIndex(JSGlobalObject *ctx, JSObject *o, uint32_t index, JSValue value, uint32_t attributes);
bool JSObject_deletePropertyByIndexOrdinary(JSGlobalObject *ctx, JSObject *o, uint32_t index);
PropertyRefusal JSObject_defineOwnIndexedPropertyOrdinary(JSGlobalObject *ctx, JSObject *o, uint32_t index, const PropertyDescriptor *descriptor);
/// The lists: with prototypes and getters. ValueException: it threw.
JSValue JSObject_getIndex(JSGlobalObject *ctx, JSObject *o, uint32_t index);
/// The texts: the text of a name; `prefix` get, set or none is in it already. ValueException: it threw.
JSValue JSString_fromAtom(JSGlobalObject *ctx, JSAtom name);
/// The executables: a parameter list with a default, a pattern or a rest; private and public fields of the class whose constructor this text is, and whether it is one.
bool FunctionExecutable_usesNonSimpleParameterList(const FunctionExecutable *e), FunctionExecutable_isClassConstructorFunction(const FunctionExecutable *e);
uint32_t FunctionExecutable_numberOfClassElementDefinitions(const FunctionExecutable *e);
/// The structures or the realm: StructureCache.
Structure *StructureCache_emptyObjectStructureForPrototype(JSGlobalObject *ctx, JSObject *prototype, uint32_t inlineCapacity, bool makePolyProto, FunctionExecutable *executable);
Structure *StructureCache_emptyStructureForPrototypeFromBaseStructure(JSGlobalObject *ctx, JSObject *prototype, Structure *base, bool shouldCacheStructure);
JSObject *JSGlobalObject_objectPrototype(JSGlobalObject *ctx);
/// The realm: a new ordinary object with this prototype (the objects); %GeneratorFunction.prototype.prototype% and the asynchronous one.
JSObject *constructEmptyObject(JSGlobalObject *ctx, JSObject *prototype), *JSGlobalObject_generatorPrototype(JSGlobalObject *ctx), *JSGlobalObject_asyncGeneratorPrototype(JSGlobalObject *ctx);
void throwOutOfMemoryError(JSGlobalObject *ctx);
/// The modules: 1 the import leads to a module that declares it, 0 no such import, -1 threw.
int JSModuleEnvironment_resolveImport(JSGlobalObject *ctx, JSModuleEnvironment *e, JSAtom name, JSModuleEnvironment **environment, uint32_t *scopeOffset);
#endif
