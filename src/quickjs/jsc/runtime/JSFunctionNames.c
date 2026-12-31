/// The texts of the names of functions, on the texts's texts. SetFunctionName and Function.prototype.bind of ECMA-262; JSFunction.* (LGPL licence) was not read.
#include "ScopeInternals.h"
#include "JSBoundFunction.h"
#include "JSString.h"

JSValue JSString_fromAtom(JSGlobalObject *ctx, JSAtom name)
{
    JSString *text = JSAtom_toJSString(ctx, name);
    return text ? JSValue_fromCell(text) : ValueException;
}
static JSString *textOf(JSGlobalObject *ctx, const char *letters);
/// "get " and "set " in front of the name of an accessor. NULL after an exception.
static JSString *withAccessorPrefix(JSGlobalObject *ctx, const JSFunction *f, JSString *name)
{
    const JSCell *e = JSFunction_executable(f);
    SourceParseMode mode = e->type == FunctionExecutableType ? ((const FunctionExecutable *)e)->unlinkedExecutable->parseMode : SourceParseMode_NormalFunctionMode;
    if (!name || (mode != SourceParseMode_GetterMode && mode != SourceParseMode_SetterMode))
        return name;
    JSString *prefix = textOf(ctx, mode == SourceParseMode_GetterMode ? "get " : "set ");
    return prefix ? jsString2(ctx, prefix, name) : NULL;
}
/// A function without a name has none in its executable, and the empty text here.
JSValue JSFunction_originalName(JSGlobalObject *ctx, const JSFunction *f)
{
    const JSCell *e = JSFunction_executable(f);
    JSAtom name = e->type == FunctionExecutableType ? ((const FunctionExecutable *)e)->unlinkedExecutable->ecmaName : ((const NativeExecutable *)e)->name;
    JSValue text = JSString_fromAtom(ctx, name ? name : ScopeAtom_empty_string);
    JSString *whole = text == ValueException ? NULL : withAccessorPrefix(ctx, f, (JSString *)JSValue_asCell(text));
    return whole ? JSValue_fromCell(whole) : ValueException;
}
double JSFunction_originalLength(const JSFunction *f)
{
    const JSCell *e = JSFunction_executable(f);
    return e->type == FunctionExecutableType ? ((const FunctionExecutable *)e)->unlinkedExecutable->functionLength : ((const NativeExecutable *)e)->length;
}
static JSString *textOf(JSGlobalObject *ctx, const char *letters)
{
    VM *vm = HeapCell_vm(JSGlobalObject_cell(ctx));
    JSAtom name = StringView_toAtom(vm, (StringView){ letters, (uint32_t)strlen(letters), true });
    if (!name) {
        throwOutOfMemoryError(ctx);
        return NULL;
    }
    JSString *text = JSAtom_toJSString(ctx, name);
    JS_FreeAtomRT(vm, name);
    return text;
}
JSString *JSBoundFunction_withPrefix(JSGlobalObject *ctx, JSString *name)
{
    JSString *prefix = textOf(ctx, "bound ");
    return prefix ? jsString2(ctx, prefix, name) : NULL;
}
void JSFunction_setFunctionName(JSGlobalObject *ctx, JSFunction *f, JSValue name)
{
    VM *vm = VM_ofCell(f);
    JSString *text = NULL;
    if (JSValue_isInt32(name))
        text = NumericStrings_addJSStringInt(vm, VM_numericStrings(vm), JSValue_asInt32(name));
    else if (JSValue_isNumber(name))
        text = NumericStrings_addJSStringDouble(vm, VM_numericStrings(vm), JSValue_asDouble(name));
    else if (JSValue_asCell(name)->type != SymbolType)
        text = (JSString *)JSValue_asCell(name);
    else {
        JSAtom symbol = StringImpl_toAtom(vm, ((const Symbol *)JSValue_asCell(name))->symbolImpl);
        StringImpl *description = JSAtom_string(vm, symbol);
        bool isPrivate = description && JSAtom_isPrivateName(vm, symbol);
        JS_FreeAtomRT(vm, symbol);
        if (isPrivate)
            text = JSString_create(vm, description);
        else {
            JSString *before = description ? textOf(ctx, "[") : textOf(ctx, ""), *after = description ? textOf(ctx, "]") : NULL;
            text = !description || !before || !after ? before : jsString3(ctx, before, JSString_create(vm, description), after);
        }
    }
    text = withAccessorPrefix(ctx, f, text);
    if (!text)
        return;
    JSObject_putDirect(vm, &f->object, ScopeAtom_name, JSValue_fromCell(text), ReadOnly | DontEnum, NULL);
    JSFunction_ensureRareData(vm, f)->reifiedBits |= FunctionRareData_hasReifiedName | FunctionRareData_hasModifiedName;
}
