/// Our own declarations for the port.
/// What CodeBlock.c, Executable.c and JSScope.c ask of other parts and no border declares yet. Each goes to the header of its part when that part has it; then this file goes.
#ifndef LOKMA_CODE_BLOCK_WANTED_H
#define LOKMA_CODE_BLOCK_WANTED_H
#include "code_block.h"
#include "executable.h"
#include "frame.h"
#include "layout.h"

/// The texts: names are counted, also those that no cell holds.
JSAtom JS_DupAtomRT(VM *vm, JSAtom name);
void JS_FreeAtomRT(VM *vm, JSAtom name);
/// UnlinkedCode.c: the names and the text that the executable holds.
void UnlinkedFunctionExecutable_releaseSource(VM *vm, UnlinkedFunctionExecutable *u);
/// The scopes, the frames: the realm.
VM *JSGlobalObject_vm(const JSGlobalObject *ctx);
JSGlobalObject *JSGlobalObject_ofCell(const JSCell *cell);
JSSymbolTableObject *JSGlobalObject_globalLexicalEnvironment(JSGlobalObject *ctx);
uint32_t JSGlobalObject_globalLexicalBindingEpoch(JSGlobalObject *ctx);
JSScope *JSGlobalObject_globalScopeExtension(JSGlobalObject *ctx);
JSObject *JSGlobalObject_objectPrototype(JSGlobalObject *ctx);
JSValue JSGlobalObject_linkTimeConstant(JSGlobalObject *ctx, int32_t which);
/// symbolTableCache: the table of a text and its clone in this realm, both weak. It holds nothing alive and is cleared at the end of marking.
SymbolTable *JSGlobalObject_symbolTableCacheGet(JSGlobalObject *ctx, SymbolTable *original);
void JSGlobalObject_symbolTableCacheSet(JSGlobalObject *ctx, SymbolTable *original, SymbolTable *clone);
/// The one Structure of the runtime for a kind of cell that no script sees.
Structure *VM_structureForCellType(VM *vm, JSType type);
/// The values: room for a cell in the space of its class. The sweep finds `destroy` through the space, so a cell with an end of its own that is no JSDestructibleObject may not come out of
/// Heap_allocate(). Never NULL. The head is not written yet.
void *VM_allocateCellFor(VM *vm, const Structure *structure);

/// The lists: the constant of a tagged template. createTemplateObject runs no script, but may throw for memory.
bool JSCell_isTemplateObjectDescriptor(const JSCell *cell);
uint32_t JSTemplateObjectDescriptor_endOffset(const JSCell *descriptor);
JSObject *JSTemplateObjectDescriptor_createTemplateObject(JSGlobalObject *ctx, JSCell *descriptor);

/// The objects. VMInquiry: runs no script. False: there is no own property of that name.
bool JSObject_getOwnPropertySlotForInquiry(JSGlobalObject *ctx, JSObject *o, JSAtom name, PropertySlot *slot);
/// [[HasProperty]], and the test of Symbol.unscopables for the object of a `with`. -1 with an exception.
int JSObject_hasProperty(JSGlobalObject *ctx, JSObject *o, JSAtom name), JSObject_isUnscopable(JSGlobalObject *ctx, JSObject *o, JSAtom name);

/// The interpreter's frame: LLInt::setEntrypoint, and the machine code of `catch` for an instruction of that width.
/// The generator of bytecode.
Structure *VM_symbolTableStructure(VM *vm);
void LLInt_setEntrypoint(CodeBlock *code);
const void *LLInt_handleCatch(uint8_t width);
/// The call links: ~CallLinkInfo. Leaves the list of the callee and lets go of the stub.
void CallLinkInfo_destroy(VM *vm, CallLinkInfo *info);
/// The caches: the caches of BaselineJITData, and the watchpoints of get_by_id in the interpreter.
void PropertyInlineCache_visitAggregate(PropertyInlineCache *cache, SlotVisitor *v);
void CodeBlock_destroyJITData(VM *vm, CodeBlock *code), CodeBlock_destroyLLIntGetByIdWatchpointMap(CodeBlock *code);
/// The interpreter and the interpreter, their thirds of reconcileLLIntMetadataAtGCEnd(): names with their watchpoints, then births and scopes; the second name of the interpreter comes before them.
void CodeBlock_reconcileLLIntPropertyCachesAtGCEnd(VM *vm, CodeBlock *codeBlock), CodeBlock_reconcileLLIntBirthsAndScopesAtGCEnd(VM *vm, CodeBlock *codeBlock);
void CodeBlock_updateAllArrayAllocationProfilePredictions(CodeBlock *codeBlock);
/// The interpreter: results of direct eval by their text.
void DirectEvalCodeCache_visitAggregate(struct DirectEvalCodeCache *cache, SlotVisitor *v), DirectEvalCodeCache_destroy(VM *vm, struct DirectEvalCodeCache *cache);
/// Executable.c: installCode() with no code, for jettison().
void ScriptExecutable_removeCode(VM *vm, FunctionExecutable *e, CodeSpecializationKind kind);
/// Executable.c, for JSFunction.c and Arguments.c (JSFunction.h has them too).
bool FunctionExecutable_usesNonSimpleParameterList(const FunctionExecutable *e), FunctionExecutable_isClassConstructorFunction(const FunctionExecutable *e);
uint32_t FunctionExecutable_numberOfClassElementDefinitions(const FunctionExecutable *e);
/// The profiles.
void CodeBlock_destroyLazyValueProfiles(CodeBlock *code);
/// The image: the text of a function that is still packed.
UnlinkedCodeBlock *CodeImage_unlinkedCodeBlockFor(JSGlobalObject *ctx, UnlinkedFunctionExecutable *u, CodeSpecializationKind kind);
#endif
