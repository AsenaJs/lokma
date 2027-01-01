/// What JSScope_resolve asks the object of a `with`. After isUnscopable() of runtime/JSScope.cpp (two-clause BSD).
#include "PropertyMethods.h"
#include "Interpreter.h"
#include "thunks.h"

/// Whether the object hides a name that it has. -1: an exception.
int JSObject_isUnscopable(JSGlobalObject *ctx, JSObject *o, JSAtom name)
{
    JSValue unscopables = JS_GetProperty(ctx, JSValue_fromCell(o), JS_ATOM_Symbol_unscopables);
    if (JS_IsException(unscopables))
        return -1;
    if (!js_is_object(unscopables))
        return 0;
    JSValue blocked = JS_GetProperty(ctx, unscopables, name);
    return JS_IsException(blocked) ? -1 : JS_ToBool(ctx, blocked);
}
