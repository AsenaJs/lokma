#include "quickjs.h"
#include "../borders/doors.h"

extern const ClassInfo JSModuleRecord_info;

int js_kind_of_other_cell(const JSCell *cell)
{
    switch (cell->type) {
    case ObjectType:
        return JSCell_classInfo(cell) == &JSModuleRecord_info ? JS_TAG_MODULE : JS_TAG_OBJECT;
    case FunctionExecutableType:
    case UnlinkedFunctionExecutableType:
        return JS_TAG_FUNCTION_BYTECODE;
    default:
        __builtin_trap();
    }
}

bool js_is_string(JSValue value)
{
    return JS_VALUE_GET_TAG(value) == JS_TAG_STRING;
}

bool js_is_symbol(JSValue value)
{
    return JS_VALUE_GET_TAG(value) == JS_TAG_SYMBOL;
}

bool js_is_big_int(JSValue value)
{
    return JS_IsBigInt(value);
}

bool js_is_object(JSValue value)
{
    return JS_VALUE_GET_TAG(value) == JS_TAG_OBJECT;
}

bool js_is_exception(JSValue value)
{
    return value == ValueException;
}

bool js_is_uninitialized(JSValue value)
{
    return JS_IsUninitialized(value);
}
