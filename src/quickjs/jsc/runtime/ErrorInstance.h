/// Error objects: a stack that is captured as frames at the birth and becomes text, line and column when a script first asks. From our own description (4.2, "The end"), from glue/error.c of today's Lokma, which
/// has the text, and from measuring the stock bun; ErrorInstance.* (LGPL) were not read.
///
/// The frames are not marked, unless Error.prepareStackTrace is a function at the birth: it gets the functions themselves, and whether it is called may not hang on a collection. If code or callee of one dies, the end of the marking makes the text of the frames first (End_errorInstances): that needs no cell and no script.
/// `message` and `name` are read when the question comes, so a message that was changed before it is in the text.
#ifndef LOKMA_ERROR_INSTANCE_H
#define LOKMA_ERROR_INSTANCE_H
#include "PropertyMethods.h"
#include "VMTraps.h"
#include "JSString.h"
#include "executable.h"
#include "error_type.h"

typedef enum ErrorCodeType { ErrorCode_Native, ErrorCode_Function, ErrorCode_Constructor, ErrorCode_Global, ErrorCode_Eval, ErrorCode_Module } ErrorCodeType;
typedef struct ErrorStackFrame { StackFrame frame; ErrorCodeType type; } ErrorStackFrame;
/// What the frames say. Texts of the system's memory with one count each; NULL: none.
typedef struct ErrorInfo {
    uint32_t line, column;
    bool hasPosition;
    /// "\n    at f (file:1:2)" for each frame, and the file of the first frame that has a place.
    StringImpl *frames, *sourceURL;
} ErrorInfo;
typedef struct ErrorInstance {
    JSObject object;
    ErrorStackFrame *stackTrace;
    uint32_t stackTraceSize;
    /// hasStack: something is there to be made, and it has not been made yet.
    bool hasStack, isUncatchable, isParseError, holdsFrames;
    uint32_t parsedLine, parsedColumn;
    StringImpl *parsedFile;
    ErrorInfo info;
} ErrorInstance;

enum { ErrorName_originalLine, ErrorName_originalColumn, ErrorName_line, ErrorName_column, ErrorName_sourceURL, numberOfErrorNames };
/// In the VM; VM_errorInstances() gives its address. ErrorInstances_initialize() behind ClassTable_initialize(); _end() behind Heap_destroy() and before the names go. The names are made with the first stack.
/// isPreparing: Error.prepareStackTrace runs, and an error in it gets its text without another call.
typedef struct ErrorInstances { IsoSubspace space; JSAtom names[numberOfErrorNames]; bool isPreparing; } ErrorInstances;
ErrorInstances *VM_errorInstances(VM *vm);
void ErrorInstances_initialize(VM *vm), ErrorInstances_end(VM *vm);

ErrorInstance *ErrorInstance_createWithStructure(VM *vm, Structure *s);
bool ErrorInstance_isUncatchable(const JSObject *error);
void ErrorInstance_setUncatchable(JSObject *error, bool on);
/// The list that a capture writes. NULL: no memory, the old one stays; 0 gives it back.
ErrorStackFrame *ErrorStackFrames_reallocate(ErrorStackFrame *frames, uint32_t capacity);
/// `holdsFrames`: the error marks them. Before ErrorInstance_setStackTrace().
void ErrorInstance_holdFrames(ErrorInstance *e);
/// Takes the frames over and a count of `parsedFile`. An error that has a stack already keeps it.
void ErrorInstance_setStackTrace(VM *vm, ErrorInstance *e, ErrorStackFrame *frames, uint32_t count, StringImpl *parsedFile, uint32_t line, uint32_t column);
/// The properties line, column, sourceURL and stack are made if they have not been. false: an exception, out of the name or the message.
bool ErrorInstance_materializeErrorInfoIfNeeded(JSGlobalObject *ctx, ErrorInstance *e);
/// Neither makes a cell nor runs a script. For a parse error `parsedFile` comes first.
ErrorInfo ErrorInfo_compute(VM *vm, const ErrorStackFrame *frames, uint32_t count, const StringImpl *parsedFile, uint32_t line, uint32_t column);
void ErrorInfo_destroy(VM *vm, ErrorInfo *info);
/// The name that a stack shows for a function; false: it has none, and one in C is not shown at all then.
bool ErrorStackFrame_hasName(VM *vm, const JSCell *callee, const CodeBlock *codeBlock);
/// The same name with a count, NULL without one.
StringImpl *ErrorStackFrame_name(VM *vm, const JSCell *callee, const CodeBlock *codeBlock);
bool ErrorStackFrame_position(const ErrorStackFrame *f, uint32_t *line, uint32_t *column);

/// Asked of the unit of the engine (jsc/doors/error_objects.c): "Name: message", then `frames`. ValueException after an exception.
JSValue ErrorInstance_stackText(JSGlobalObject *ctx, JSObject *error, StringImpl *frames);
/// The list of CallSite objects for Error.prepareStackTrace, protected; undefined if no such function is set or if it runs already, ValueException after an exception. A frame of the file that did
/// not parse comes first.
JSValue ErrorInstance_callSites(JSGlobalObject *ctx, const ErrorStackFrame *frames, uint32_t count, const StringImpl *parsedFile, uint32_t line, uint32_t column);
/// Calls it, takes `callSites`. What it gives is the stack, protected.
JSValue ErrorInstance_prepareStackTrace(JSGlobalObject *ctx, JSObject *error, JSValue callSites);
/// An error of a class with a message in UTF-8, protected.
JSValue ErrorInstance_createProtected(JSGlobalObject *ctx, ErrorType type, const char *message, size_t length);
/// The file of a program, module or function, 0 if it has none.
JSAtom ScriptExecutable_sourceURL(const FunctionExecutable *executable);
#endif
