#include "../lokma.h"
#include "../left_out.h"
#include "../builtins/bytecode.h"
#include <stdlib.h>
#include <unistd.h>

/// What a program that was cut (`src/lokma/cut`) has in the place of what was left out. The tables of the runtime name
/// these functions, and no other code does: the linker has to be told to keep them.
#define CUT_KEPT __attribute__((used, retain, noinline))

/// Native code called something that no program of this kind should need. The address leads to the caller.
CUT_KEPT _Noreturn void lokma_cut_call(void)
{
    char text[128];
    int length = snprintf(text, sizeof(text), "lokma: a part that was left out of this executable was called from %p\n", __builtin_return_address(0));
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

/// Releases a value that the program cannot have.
CUT_KEPT void lokma_cut_nothing(void)
{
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
