#ifndef LOKMA_LEFT_OUT_H
#define LOKMA_LEFT_OUT_H

#include "lokma.h"

/// Throws that the build left something out, and with which option it stays. `keep` is what `--keep` takes for it, NULL if
/// nobody can name it: then only a build without a cut has it. This is the one sentence for everything that a program can ask for: a name, `import()`,
/// `require()` and `process.getBuiltinModule()`. The test runner needs the command line, which no cut executable has, so it takes
/// the whole runtime and its own name.
static inline JSValue lk_throw_left_out(JSContext *ctx, const char *name, int length, const char *keep)
{
    if ((length >= 8 && !strncmp(name, "bun:test", 8)) || (length == 9 && !strncmp(name, "node:test", 9)))
        return JS_ThrowTypeError(ctx, "%.*s was left out of this executable, as of every one that --sealed cuts. To keep it, build with --no-cut --keep=%.*s", length, name, length, name);
    if (!keep)
        return JS_ThrowTypeError(ctx, "%.*s was left out of this executable. To keep it, build with --no-cut", length, name);
    return JS_ThrowTypeError(ctx, "%.*s was left out of this executable. To keep it, build with --keep=%s", length, name, keep);
}

/// The same for a built-in module. The internal ones cannot be named by a program.
static inline JSValue lk_throw_module_left_out(JSContext *ctx, const char *name)
{
    return lk_throw_left_out(ctx, name, (int)strlen(name), strncmp(name, "internal:", 9) ? name : NULL);
}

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
