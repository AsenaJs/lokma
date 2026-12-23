/// What the module loader asks of `glue/bake.c`: the `bake:/` modules of a production build, which only a context
/// with per-thread data has.

/// The key that `specifier`, imported from `referrer`, has in a production build, `JS_UNDEFINED` when it is not
/// Bake's, or `JS_EXCEPTION`. An `import()` of a `bake:/` key is resolved without its referrer, a static import
/// (`is_statement`) keeps it.
JSValue lk_bake_resolve(JSContext *ctx, JSValueConst specifier, JSValueConst referrer, bool is_statement);
/// Whether a production build holds the text of the module `key`. `source` then gets it, and the caller owns it.
bool lk_bake_fetch(JSContext *ctx, const BunString *key, BunString *source);
/// Turns the key of a `bake:/` module that the build does not hold into the path of its file. On failure it returns
/// `false` with the exception pending, and `key` is as before.
bool lk_bake_file_of(JSContext *ctx, BunString *key);
