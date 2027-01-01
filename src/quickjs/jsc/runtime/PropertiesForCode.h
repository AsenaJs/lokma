/// Names, private names and the cache that the interpreter keeps in its metadata, after llint/LLIntSlowPaths.cpp, runtime/CommonSlowPaths.cpp, bytecode/LLIntPrototypeLoadAdaptiveStructureWatchpoint.*
/// and bytecode/CodeBlock.cpp (two-clause BSD). Private fields and brands of an object are written from what the stock bun shows; JSObject.* (LGPL) was not read.
#ifndef LOKMA_PROPERTIES_FOR_CODE_H
#define LOKMA_PROPERTIES_FOR_CODE_H
#include "SlowPathsOfNames.h"
#include <stdlib.h>
#include "watch.h"
#include "PropertyMethods.h"
#include "StringImpl.h"
#include "JSValueProperties.h"

/// The steps of the instructions that look for a name between two calls.
enum { OpInstanceof_getHasInstance, OpInstanceof_getPrototype, OpInstanceof_instanceof };
enum { OpIteratorOpen_symbolCall, OpIteratorOpen_getNext };
enum { OpIteratorNext_computeNext, OpIteratorNext_getDone, OpIteratorNext_getValue };
/// PrivateFieldPutKind.
enum { PrivateFieldPutKind_None, PrivateFieldPutKind_Set, PrivateFieldPutKind_Define };

/// base.ident with the cache of the interpreter: for get_by_id, get_length and for the steps of iterator_open, iterator_next and instanceof. ValueException: it threw. The value is not stored.
JSValue performLLIntGetByID(BytecodeIndex index, CodeBlock *codeBlock, JSGlobalObject *ctx, JSValue base, JSAtom ident, GetByIdModeMetadata *metadata);

/// Hangs on the structure of an object between the one that is asked and the one that has the name. CodeBlock.llintGetByIdWatchpointMap leads from structure | index << 32 to a list of them.
typedef struct LLIntPrototypeLoadAdaptiveStructureWatchpoint { Watchpoint base; CodeBlock *owner; BytecodeIndex bytecodeIndex; ObjectPropertyCondition key; } LLIntPrototypeLoadAdaptiveStructureWatchpoint;
typedef struct LLIntGetByIdWatchpoints { uint32_t size; LLIntPrototypeLoadAdaptiveStructureWatchpoint watchpoints[]; } LLIntGetByIdWatchpoints;
/// `map` stands first: CodeBlock.llintGetByIdWatchpointMap points at it.
typedef struct StructureWatchpointMap { HashMap map; Arena arena; } StructureWatchpointMap;
/// The end of marking, for each marked CodeBlock with metadata: what names a dead structure, chain, symbol or prototype is emptied. The parts of reconcileLLIntMetadataAtGCEnd() that belong to names,
/// and all of reconcileLLIntGetByIdWatchpointsAtGCEnd(), in this order.
void CodeBlock_reconcileLLIntPropertyCachesAtGCEnd(VM *vm, CodeBlock *codeBlock);
/// The end of a CodeBlock that has such a map.
void CodeBlock_destroyLLIntGetByIdWatchpointMap(CodeBlock *codeBlock);

/// Private fields lie in the object itself, whatever its class, and no trap hears of them. False or ValueException: it threw. The slot says what a cache needs.
JSValue JSObject_getPrivateField(JSGlobalObject *ctx, JSObject *o, JSAtom name, PropertySlot *slot);
bool JSObject_hasPrivateField(JSGlobalObject *ctx, JSObject *o, JSAtom name), JSObject_setPrivateField(JSGlobalObject *ctx, JSObject *o, JSAtom name, JSValue value, PutPropertySlot *slot),
    JSObject_definePrivateField(JSGlobalObject *ctx, JSObject *o, JSAtom name, JSValue value, PutPropertySlot *slot);
bool JSObject_hasPrivateBrand(JSObject *o, JSAtom brand), JSObject_checkPrivateBrand(JSGlobalObject *ctx, JSObject *o, JSAtom brand), JSObject_setPrivateBrand(JSGlobalObject *ctx, JSObject *o, JSAtom brand);
/// Of a cell that is a symbol.
static inline JSAtom Symbol_uid(JSValue symbol) { return ((const Symbol *)(const void *)JSValue_asCell(symbol))->symbolImpl->atom; }
/// putDirectWithReify: makes or replaces a property that a literal or a field of a class names. `oldStructure`: the one in front of the write. Threw: VM.exception.
void JSObject_putDirectWithReify(JSGlobalObject *ctx, JSObject *o, JSAtom name, JSValue value, PutPropertySlot *slot, Structure **oldStructure);
/// A getter, a setter or both of a literal or a class, `present` says which; the half that is not named stays as it is. The attributes are DontEnum and DontDelete.
void JSObject_putAccessor(JSGlobalObject *ctx, JSValue base, JSAtom name, uint32_t attributes, JSValue getter, JSValue setter, uint8_t present);
/// Is the name an index, 0 to 2^32 - 2? JSAtom_isInt knows those up to 2^31 - 1.
bool JSAtom_parseIndex(VM *vm, JSAtom name, uint32_t *index);
/// Defines and throws if it was refused.
void JSObject_defineOwnPropertyOrThrow(JSGlobalObject *ctx, JSObject *o, JSAtom name, const PropertyDescriptor *descriptor);

/// Of the exceptions (ExceptionHelpers.h). `message` gets the text that threw behind it with appender 1.
void throwInvalidInParameterError(JSGlobalObject *ctx, JSValue value);

#endif
