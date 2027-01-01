#include "JSCJSValue.h"
#include "../borders/doors.h"

#ifdef LOKMA_CORE
extern const ClassInfo JSModuleRecord_info;

int JSValue_cellTag(const JSCell *cell)
{
    if (cell->type > ObjectType)
        return JS_TAG_OBJECT;
    switch (cell->type) {
    case StringType:
        return JS_TAG_STRING;
    case SymbolType:
        return JS_TAG_SYMBOL;
    case HeapBigIntType:
        return JS_TAG_BIG_INT;
    case ObjectType:
        return JSCell_classInfo(cell) == &JSModuleRecord_info ? JS_TAG_MODULE : JS_TAG_OBJECT;
    case FunctionExecutableType:
    case UnlinkedFunctionExecutableType:
        return JS_TAG_FUNCTION_BYTECODE;
    default:
        __builtin_trap();
    }
}
#endif

bool js_is_string(JSValue value)
{
    int tag = JSValue_tag(value);
    return tag == JS_TAG_STRING || tag == JS_TAG_STRING_ROPE;
}

bool js_is_symbol(JSValue value)
{
    return JSValue_tag(value) == JS_TAG_SYMBOL;
}

bool js_is_big_int(JSValue value)
{
    int tag = JSValue_tag(value);
    return tag == JS_TAG_BIG_INT || tag == JS_TAG_SHORT_BIG_INT;
}

bool js_is_object(JSValue value)
{
    return JSValue_tag(value) == JS_TAG_OBJECT;
}

bool js_is_exception(JSValue value)
{
    return value == ValueException;
}

bool js_is_uninitialized(JSValue value)
{
    return JSValue_tag(value) == JS_TAG_UNINITIALIZED;
}
