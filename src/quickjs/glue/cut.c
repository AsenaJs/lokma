#include "../lokma.h"
#include "../left_out.h"
#include "../builtins/bytecode.h"
#include <stdlib.h>
#include <unistd.h>

/// What a program that was cut (`src/lokma/cut`) has in the place of what was left out. The tables of the runtime name
/// these functions, and no other code does: the linker has to be told to keep them.
#define CUT_KEPT __attribute__((used, retain, noinline))

/// The line for a part that was left out and is needed after all. `part` is its name and, behind a tab, what `--keep` takes
/// for it. No tab stands behind what no sealed program has. The address leads to the caller.
static int cut_describe(char *text, size_t size, const char *part, const void *caller)
{
    const char *tab = strchr(part, '\t');
    int length = tab
        ? snprintf(text, size, "lokma: %.*s was left out of this executable, because nothing in the program names it, and it is needed now (called from %p). To keep it, build with --keep=%s\n", (int)(tab - part), part, caller, tab + 1)
        : snprintf(text, size, "lokma: %s was left out of this executable, as of every one that --sealed cuts, and it is needed now (called from %p). To keep it, build with --no-cut\n", *part ? part : "a part without a name", caller);
    return length < (int)size ? length : (int)size - 1;
}

/// Native code called something that was left out. It expects no error, so the process ends.
CUT_KEPT _Noreturn void lokma_cut_call(const char *part)
{
    char text[512];
    int length = cut_describe(text, sizeof(text), part, __builtin_return_address(0));
    (void)!write(STDERR_FILENO, text, length);
    _exit(134);
}

/// `LK_EMPTY` for a caller that expects an `LkValue`, and `JS_EXCEPTION` for one that expects a `JSValue` of two words.
typedef struct CutThrown {
    LkValue value;
    int64_t tag;
} CutThrown;

_Static_assert(sizeof(CutThrown) == sizeof(JSValue) && offsetof(CutThrown, tag) == offsetof(JSValue, tag), "a thrown value fits both callers");

/// The program used a function or a value in a table of names. `name` is what the program calls it. Behind a tab stands what
/// `--keep` takes for it, if there is something (`scripts/build/lokma/cut-rules.ts`).
CUT_KEPT CutThrown lokma_cut_throw(JSContext *ctx, void *frame, const char *name)
{
    const char *tab = strchr(name, '\t');
    lk_throw_left_out(ctx, name, (int)(tab ? tab - name : strlen(name)), tab ? tab + 1 : NULL);
    return (CutThrown) { LK_EMPTY, JS_TAG_EXCEPTION };
}

/// In the place of `silentFunctions` (`scripts/build/lokma/cut-rules.ts`): most of them say that a part is there, and whoever
/// asks says the sentence when it is not.
CUT_KEPT int lokma_cut_nothing(void)
{
    return 0;
}

/// Zeros, for data that was left out.
__attribute__((used, retain)) const char lokma_cut_data[16] = { 0 };

/// Compiles what is left of the text of a built-in module, as the build of the runtime compiles the whole. The bytes are
/// for `free`. NULL if the text does not compile: then `error` has the reason, cut off at `error_size`. `text[length]` has
/// to be zero, as `JS_Eval` requires.
uint8_t *lokma_cut_compile(const char *text, size_t length, const char *file, size_t *size, char *error, size_t error_size)
{
    JSRuntime *rt = JS_NewRuntime();
    JSContext *ctx = rt ? JS_NewContext(rt) : NULL;
    uint8_t *copy = NULL;
    if (ctx) {
        JS_SetMaxStackSize(rt, 0);
        uint8_t *bytes = builtin_bytecode(ctx, text, length, file, size);
        if (bytes) {
            copy = malloc(*size);
            if (copy)
                memcpy(copy, bytes, *size);
            js_free(ctx, bytes);
        } else {
            JSValue exception = JS_GetException(ctx);
            const char *reason = JS_ToCString(ctx, exception);
            snprintf(error, error_size, "%s", reason ? reason : "unknown");
            JS_FreeCString(ctx, reason);
            JS_FreeValue(ctx, exception);
        }
        JS_FreeContext(ctx);
    }
    if (rt)
        JS_FreeRuntime(rt);
    return copy;
}
