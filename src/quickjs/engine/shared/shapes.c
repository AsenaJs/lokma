/// What of `core/shapes.c` touches no layout: one body for both cores. It asks for the rest through functions that each core has its own of.

static JSObject *object_or_null(JSValueConst val)
{
    if (JS_TAG_OBJECT == JS_VALUE_GET_TAG(val))
        return JS_VALUE_GET_OBJ(val);
    return NULL;
}
