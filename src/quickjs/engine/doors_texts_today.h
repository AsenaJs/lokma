/// Door of 4.G1.8 for a value that is a text, whatever way it is stored, with the body of today's core. `library/lists.c` includes it. Its length is string_rope_get_len().
#ifndef LOKMA_DOORS_TEXTS_TODAY_H
#define LOKMA_DOORS_TEXTS_TODAY_H

/// False also for a value that is no text.
JS_DOOR bool js_value_text_is_wide(JSValueConst v)
{
    if (JS_VALUE_GET_TAG(v) == JS_TAG_STRING_ROPE)
        return JS_VALUE_GET_STRING_ROPE(v)->is_wide_char;
    return JS_VALUE_GET_TAG(v) == JS_TAG_STRING && js_text_is_wide(JS_VALUE_GET_STRING(v));
}
#endif
