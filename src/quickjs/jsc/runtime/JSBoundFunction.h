/// Bound functions: one birth of 96 bytes, name and length made when somebody asks. After runtime/JSBoundFunction.{h,cpp} and VM::getBoundFunction() (two-clause BSD).
#ifndef LOKMA_JS_BOUND_FUNCTION_H
#define LOKMA_JS_BOUND_FUNCTION_H
#include "JSFunction.h"
#include "thunks.h"

extern const ClassInfo JSBoundFunction_info;
static inline bool JSBoundFunction_is(const JSCell *cell) { return cell->type == JSFunctionType && JSCell_structure(cell)->classInfo == &JSBoundFunction_info; }
/// `length` a NaN and `nameMayBeNull` NULL: made late, only for a target that JSFunction_canAssumeNameAndLengthAreOriginal() is true of. The name is that of the target, without "bound ".
/// NULL: an exception.
JSBoundFunction *JSBoundFunction_create(VM *vm, JSGlobalObject *ctx, JSObject *targetFunction, JSValue boundThis, const JSValue *args, uint32_t argc, double length, JSString *nameMayBeNull);
/// For compiled code: the target is a function of this realm with its first prototype. Arguments that are not there are ValueEmpty. Never NULL.
JSBoundFunction *JSBoundFunction_createRaw(VM *vm, JSGlobalObject *ctx, JSFunction *targetFunction, uint32_t boundArgsLength, JSValue boundThis, JSValue arg0, JSValue arg1, JSValue arg2);
/// Function.prototype.bind for a target that can be called: asks it for `length` and `name` where a script can see the question. NULL: an exception.
JSBoundFunction *JSBoundFunction_bind(JSGlobalObject *ctx, JSObject *targetFunction, JSValue boundThis, const JSValue *args, uint32_t argc);
JSValue JSBoundFunction_boundArg(const JSBoundFunction *f, uint32_t index);
JSString *JSBoundFunction_name(JSGlobalObject *ctx, JSBoundFunction *f);
double JSBoundFunction_length(JSBoundFunction *f);
/// Whether `new` may be asked: getConstructData() of a bound function.
bool JSBoundFunction_canConstruct(JSBoundFunction *f);
bool JSBoundFunction_canSkipNameAndLengthMaterialization(JSGlobalObject *ctx, Structure *structure);
/// The executable of all bound functions of a runtime: one for a target that is a JSFunction, one for the others.
NativeExecutable *VM_getBoundFunction(VM *vm, JSGlobalObject *ctx, bool isJSFunction);
NativeFunction boundThisNoArgsFunctionCall, boundFunctionCall, boundFunctionConstruct;

/// Asked of others. The lists: VM_arrays (JSObjectElements.h).
Structure *JSGlobalObject_boundFunctionStructure(JSGlobalObject *ctx);
#endif
