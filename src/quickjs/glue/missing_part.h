/// What an error says that a cut or a trimmed executable throws for a part that it does not have (`../left_out.h`). It reads the properties
/// of the error as the engine keeps them, so this file is for C that is compiled together with the engine.
#ifndef LOKMA_MISSING_PART_H
#define LOKMA_MISSING_PART_H

/// The own `message` of `error`, if it is a text that says that this executable lacks something, by the sentences that
/// `src/lokma/cut/programs/run.py` knows. For `JS_FreeCString`. NULL for any other value.
static inline const char *lk_message_about_a_missing_part(JSContext *ctx, JSValueConst error)
{
    static const char *const sentences[] = {
        " left out of this executable",
        "it isn't in this executable",
        "removed the feature it needs",
        "it doesn't include the Bun command line",
    };
    JSProperty *property;
    JSShapeProperty *shape = JS_IsObject(error) ? find_own_property(&property, JS_VALUE_GET_OBJ(error), JS_ATOM_message) : NULL;
    if (!shape || (shape->flags & JS_PROP_TMASK) || !JS_IsString(property->u.value))
        return NULL;
    const char *message = JS_ToCString(ctx, property->u.value);
    if (!message) {
        JS_FreeValue(ctx, JS_GetException(ctx));
        return NULL;
    }
    for (size_t i = 0; i < countof(sentences); i++)
        if (strstr(message, sentences[i]))
            return message;
    JS_FreeCString(ctx, message);
    return NULL;
}

/// Whether the build left something out and `error` says so. Whoever catches errors on purpose, as the loader of modules does
/// with those of a getter, hands this one on: `undefined` in its place would be a wrong answer without a word.
static inline bool lk_is_about_a_missing_part(JSContext *ctx, JSValueConst error)
{
    const char *message = lk_message_about_a_missing_part(ctx, error);
    JS_FreeCString(ctx, message);
    return message != NULL;
}

#endif
