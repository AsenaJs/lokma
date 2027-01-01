/// Our own declarations for the port.
/// Births and spreading in C that the slow functions of births ask for (Births.c). No word of the interpreter in here, so that a file with the errors of the exceptions can include it.
#ifndef LOKMA_BIRTHS_H
#define LOKMA_BIRTHS_H
#include "layout.h"
#include "profile.h"

/// An empty object of this structure, no question to anybody. NULL never.
JSObject *JSFinalObject_createWithStructure(VM *vm, Structure *structure), *constructEmptyObject(JSGlobalObject *ctx, JSObject *prototype);
/// `length` holes, of the kind that the profile has seen. NULL: it threw.
JSObject *constructEmptyArray(JSGlobalObject *ctx, struct ArrayAllocationProfile *profile, uint32_t length);
Structure *JSGlobalObject_restParameterStructure(JSGlobalObject *ctx);
extern const uint32_t MIN_ARRAY_STORAGE_CONSTRUCTION_LENGTH;
/// The elements of `from` in a butterfly of another copy-on-write kind, Int32 to Contiguous. NULL: no memory.
JSCellButterfly *JSCellButterfly_tryCreateWithIndexingMode(VM *vm, uint8_t indexingMode, const JSCellButterfly *from);
/// The realm's half and the object's: nobody can see how this list is iterated, and no prototype answers for a hole.
bool JSArray_isIteratorProtocolFastAndNonObservable(JSObject *array);
/// NULL without an exception if the iteration can be seen. The second one runs the protocol. Both give Contiguous elements without holes.
JSCellButterfly *trySpreadFast(JSGlobalObject *ctx, JSCell *iterable), *spreadByIteratorProtocol(JSGlobalObject *ctx, JSValue iterable);
JSObject *JSScope_resolveScopeForHoistingFuncDeclInEval(JSGlobalObject *ctx, JSScope *scope, JSAtom ident);
void throwUndefinedVariableErrorForAtom(JSGlobalObject *ctx, JSAtom name), throwTDZErrorForAtom(JSGlobalObject *ctx, JSAtom name), throwInvalidArrayLengthError(JSGlobalObject *ctx);
#endif
