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

#endif
