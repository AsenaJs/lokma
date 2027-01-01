/// `import(name, options)` and `import.defer()` on the new core: the function that bytecode calls as LinkTimeConstant importModule, with the name, the options and the phase. The work itself,
/// js_dynamic_import, is the shared half's. In the unit of the engine; link_time_constants.c takes the function into its table.
static JSWalk js_importing_walk(JSRuntime *rt)
{
    JSWalk walk = js_walk_begin(rt);
    while (walk.frame && !walk.code)
        js_walk_next(&walk);
    return walk;
}
static JSValue linkTime_importModule(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    (void)self;
    (void)argc;
    return js_dynamic_import(ctx, argv[0], argv[1], JS_VALUE_GET_INT(argv[2]));
}
