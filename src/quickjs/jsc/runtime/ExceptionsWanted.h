/// Our own declarations for the port.
/// What exceptions need of other parts and no header has yet. A line goes when the header of the part has it.
#ifndef LOKMA_EXCEPTIONS_WANTED_H
#define LOKMA_EXCEPTIONS_WANTED_H
#include "VMTraps.h"
#include "error_type.h"

/// The library, error.c: an error of the realm with this message in UTF-8, not protected. Births with Assert, so never NULL.
bool JS_IsUncatchableError(JSValue value);
JSCell *ErrorInstance_create(JSGlobalObject *ctx, ErrorType type, const char *message, size_t length);
/// The objects, JSObject::calculatedClassName. Runs no script. The text lives as long as the object.
const char *JSObject_calculatedClassName(JSObject *object);
/// 4.K: "Symbol(description)" as a text, protected. ValueException without memory.
JSValue js_symbol_descriptive_string(JSGlobalObject *ctx, JSValue symbol);
/// The executables: the text that the offsets of ExpressionInfo count in, UTF-8. False if it was not kept.
bool CodeBlock_sourceText(const CodeBlock *codeBlock, const char **text, size_t *length);
/// The driver: `ctx->rt`.
VM *JSGlobalObject_vm(const JSGlobalObject *ctx);
/// The frames, CallFrame.cpp.
bool CallFrame_isZombieFrame(const CallFrame *frame, VM *vm);
/// The thunks of calls: the registers that the machine code of Baseline, DFG or FTL saved in this frame go to their places in the record of the entry (copyCalleeSavesToEntryFrameCalleeSavesBuffer).
void CodeBlock_copyCalleeSavesToBuffer(const CodeBlock *codeBlock, const CallFrame *frame, uint64_t *calleeSaveRegistersBuffer);
#endif
