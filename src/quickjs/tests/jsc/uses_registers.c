#include "engine.c"
#include "glue/compiled.c"
#include "glue/uses.c"
#include "glue/uses_plain.c"

#define EXPECT_USE(x) do { if (!(x)) { fprintf(stderr, "uses_registers.c:%d: %s\n", __LINE__, #x); exit(1); } } while (0)

typedef struct SeenUse {
    LkUseKind kind;
    char name[80];
    uint32_t line, column;
} SeenUse;

typedef struct SeenUses {
    SeenUse items[128];
    size_t count;
} SeenUses;

static const SeenUse *seenUse(const SeenUses *seen, LkUseKind kind, const char *name)
{
    for (size_t i = 0; i < seen->count; i++)
        if (seen->items[i].kind == kind && !strcmp(name, seen->items[i].name))
            return &seen->items[i];
    return NULL;
}

static void noteUse(void *opaque, LkUseKind kind, const char *name, size_t length, uint32_t line, uint32_t column)
{
    SeenUses *seen = opaque;
    EXPECT_USE(seen->count < countof(seen->items) && length < sizeof(seen->items[0].name));
    EXPECT_USE(!seenUse(seen, kind, name));
    SeenUse *item = &seen->items[seen->count++];
    memcpy(item->name, name, length);
    item->name[length] = 0;
    item->kind = kind;
    item->line = line;
    item->column = column;
}

typedef bool ReadUses(JSContext *, const uint8_t *, size_t, LkUseFunction *, void *);

static void checkRegisterSource(JSContext *ctx, ReadUses *read, const char *source, bool module, SeenUses *seen)
{
    JSValue compiled = JS_Eval(ctx, source, strlen(source), "uses.js", JS_EVAL_FLAG_COMPILE_ONLY | (module ? JS_EVAL_TYPE_MODULE : JS_EVAL_TYPE_GLOBAL));
    EXPECT_USE(!JS_IsException(compiled));
    size_t size;
    uint8_t *bytes = compiled_write(ctx, compiled, module ? COMPILED_MODULE : COMPILED_SCRIPT, (CompiledText){0}, false, &size);
    EXPECT_USE(bytes && size > sizeof(CompiledHeader));
    JS_FreeValue(ctx, compiled);
    seen->count = 0;
    EXPECT_USE(!read(ctx, bytes, sizeof(CompiledHeader) - 1, noteUse, seen));
    EXPECT_USE(JS_HasException(ctx) && !seen->count);
    JS_FreeValue(ctx, JS_GetException(ctx));
    CompiledHeader header;
    memcpy(&header, bytes, sizeof(header));
    size_t offset = sizeof(header) + header.attributes_length;
    EXPECT_USE(offset < size && bytes[offset] == BC_VERSION);
    bytes[offset]--;
    EXPECT_USE(!read(ctx, bytes, size, noteUse, seen));
    EXPECT_USE(JS_HasException(ctx) && !seen->count);
    JS_FreeValue(ctx, JS_GetException(ctx));
    bytes[offset]++;
    header.kind = module ? COMPILED_SCRIPT : COMPILED_MODULE;
    memcpy(bytes, &header, sizeof(header));
    EXPECT_USE(!read(ctx, bytes, size, noteUse, seen));
    EXPECT_USE(JS_HasException(ctx) && !seen->count);
    JS_FreeValue(ctx, JS_GetException(ctx));
    header.kind = module ? COMPILED_MODULE : COMPILED_SCRIPT;
    memcpy(bytes, &header, sizeof(header));
    EXPECT_USE(read(ctx, bytes, size, noteUse, seen));
    EXPECT_USE(!JS_HasException(ctx));
    if (strstr(source, "node:path")) {
        SeenUses separate = {0};
        EXPECT_USE((read == lk_compiled_uses ? lk_uses_of_compiled : lk_uses_of_compiled_plain)(bytes, size, noteUse, &separate));
        EXPECT_USE(separate.count == seen->count && seenUse(&separate, LK_USE_CALL, "Bun.file"));
    }
    free(bytes);
}

void checkRegisterUses(JSContext *ctx)
{
    JS_SetModuleLoaderFunc(ctx->rt, compiled_normalize, compiled_load, NULL);
    ReadUses *readers[] = { lk_compiled_uses, lk_compiled_uses_plain };
    for (size_t i = 0; i < countof(readers); i++) {
        SeenUses seen = {0};
        checkRegisterSource(ctx, readers[i], "import 'node:path';\nfunction f(){return Bun.file('data')}\nconst g=()=>Bun.write('/x','data'); f();g();\nfetch('/x'); Bun.file('other')", true, &seen);
        const SeenUse *file = seenUse(&seen, LK_USE_CALL, "Bun.file");
        EXPECT_USE(file && file->line == 2 && file->column);
        const SeenUse *write = seenUse(&seen, LK_USE_CALL, "Bun.write");
        EXPECT_USE(write && write->line == 3 && write->column);
        EXPECT_USE(seenUse(&seen, LK_USE_MODULE, "node:path"));
        EXPECT_USE(seenUse(&seen, LK_USE_CALL, "fetch"));
        EXPECT_USE(seenUse(&seen, LK_USE_TEXT, "data"));
        EXPECT_USE(!seenUse(&seen, LK_USE_PATH, "Bun.serve") && !seenUse(&seen, LK_USE_EVERYTHING, "unresolved register flow"));
        checkRegisterSource(ctx, readers[i], "(function(exports, require, module){const b=Bun; b.serve({port: 80});require('node:fs')})", false, &seen);
        EXPECT_USE(seenUse(&seen, LK_USE_MODULE, "node:fs") && !seenUse(&seen, LK_USE_ANY_MODULE, ""));
        EXPECT_USE(seenUse(&seen, LK_USE_CALL, "Bun.serve") && !seenUse(&seen, LK_USE_ALL_OF, "Bun"));
        EXPECT_USE(!seenUse(&seen, LK_USE_EVERYTHING, "unresolved register flow"));
        checkRegisterSource(ctx, readers[i], "import proc from 'node:process'; proc.env.HOME;import('known');import(key);", true, &seen);
        EXPECT_USE(seenUse(&seen, LK_USE_PATH, "process.env.HOME"));
        EXPECT_USE(seenUse(&seen, LK_USE_MODULE, "known") && seenUse(&seen, LK_USE_ANY_IMPORT, ""));
        checkRegisterSource(ctx, readers[i], "Bun[key](); require(name);", false, &seen);
        EXPECT_USE(seenUse(&seen, LK_USE_ALL_OF, "Bun") && seenUse(&seen, LK_USE_COMPUTED_CALL, ""));
        EXPECT_USE(seenUse(&seen, LK_USE_ANY_MODULE, "") && !seenUse(&seen, LK_USE_MODULE, "name"));
        checkRegisterSource(ctx, readers[i], "const b=require('bun'); b.listen(options);require('node:process').on('message', handler);", true, &seen);
        EXPECT_USE(seenUse(&seen, LK_USE_UNREAD_OPTIONS, "Bun.listen"));
        EXPECT_USE(seenUse(&seen, LK_USE_PATH, "process.channel.handle"));
        checkRegisterSource(ctx, readers[i], "import {serve as start} from 'bun'; start(opts); 'abc'.localeCompare('def','tr');", true, &seen);
        EXPECT_USE(seenUse(&seen, LK_USE_CALL, "Bun.serve") && seenUse(&seen, LK_USE_LOCALE, "tr"));
        checkRegisterSource(ctx, readers[i], "require.bind(null)('hidden');", false, &seen);
        EXPECT_USE(seenUse(&seen, LK_USE_ANY_MODULE, "") && seenUse(&seen, LK_USE_EVERYTHING, "unresolved register flow"));
        checkRegisterSource(ctx, readers[i], "const x = { key: 1 }; Bun.serve(x)", true, &seen);
        EXPECT_USE((seenUse(&seen, LK_USE_KEY, "key") != NULL) == (i == 0));
        EXPECT_USE(!seenUse(&seen, LK_USE_UNREAD_OPTIONS, "Bun.serve"));
        checkRegisterSource(ctx, readers[i], "const x = {}; change(x); Bun.serve(x);fetch(url);", true, &seen);
        EXPECT_USE(seenUse(&seen, LK_USE_UNREAD_OPTIONS, "Bun.serve") && !seenUse(&seen, LK_USE_UNREAD_OPTIONS, "fetch"));
        checkRegisterSource(ctx, readers[i], "process.mainModule.require('net'); log(process.mainModule);", true, &seen);
        EXPECT_USE(seenUse(&seen, LK_USE_MODULE, "net") && seenUse(&seen, LK_USE_ANY_MODULE, ""));
        checkRegisterSource(ctx, readers[i], "export default getConfig()", true, &seen);
        EXPECT_USE((seenUse(&seen, LK_USE_UNREAD_OPTIONS, "export default") != NULL) == (i == 0));
        checkRegisterSource(ctx, readers[i], "import {createRequire as make} from 'node:module'; make(import.meta.url)('node:os')", true, &seen);
        EXPECT_USE(seenUse(&seen, LK_USE_MODULE, "node:os"));
        checkRegisterSource(ctx, readers[i], "export * from 'node:process'", true, &seen);
        EXPECT_USE(seenUse(&seen, LK_USE_ALL_OF, "process"));
        checkRegisterSource(ctx, readers[i], "import data from './d.json' with {type:'json'}; data", true, &seen);
        EXPECT_USE(seenUse(&seen, LK_USE_MODULE, "./d.json"));
        EXPECT_USE((seenUse(&seen, LK_USE_KEY, "with") != NULL) == (i == 0));
        checkRegisterSource(ctx, readers[i], "Function('return this')()", false, &seen);
        EXPECT_USE(seenUse(&seen, LK_USE_RUNS_TEXT, "Function") && seenUse(&seen, LK_USE_EVERYTHING, "unresolved register flow"));
        checkRegisterSource(ctx, readers[i], "new Intl.DateTimeFormat('fr'); value.toLocaleString(lang)", true, &seen);
        EXPECT_USE(seenUse(&seen, LK_USE_LOCALE, "fr") && seenUse(&seen, LK_USE_LOCALE, ""));
        checkRegisterSource(ctx, readers[i], "require.call(null,'fs')", false, &seen);
        EXPECT_USE(seenUse(&seen, LK_USE_ANY_MODULE, ""));
        checkRegisterSource(ctx, readers[i], "(()=>{}).constructor('return true')()", true, &seen);
        EXPECT_USE(seenUse(&seen, LK_USE_RUNS_TEXT, "the constructor of a function"));
        checkRegisterSource(ctx, readers[i], "import {createRequire as make} from 'module'; const r=make('/a'); export default ()=>r('http')", true, &seen);
        EXPECT_USE(seenUse(&seen, LK_USE_MODULE, "http"));
        checkRegisterSource(ctx, readers[i], "(function(exports, require, module){exports.a=module.parent.parent})", false, &seen);
        EXPECT_USE(seenUse(&seen, LK_USE_ANY_MODULE, ""));
        checkRegisterSource(ctx, readers[i], "const o = { get abc() {return 1} }; class C {method(){}}", true, &seen);
        EXPECT_USE((seenUse(&seen, LK_USE_KEY, "abc") != NULL) == (i == 0));
        EXPECT_USE((seenUse(&seen, LK_USE_KEY, "method") != NULL) == (i == 0));
        checkRegisterSource(ctx, readers[i], "process.addListener('exit', fn); process.once('message', fn)", true, &seen);
        EXPECT_USE(!seenUse(&seen, LK_USE_PATH, "process.anyEvent") && seenUse(&seen, LK_USE_PATH, "process.channel.handle"));
        checkRegisterSource(ctx, readers[i], "process.on('message', m => m);process.once('message', () => {})", true, &seen);
        EXPECT_USE(!seenUse(&seen, LK_USE_PATH, "process.channel.handle"));
        checkRegisterSource(ctx, readers[i], "process.on('message', (m, h) => h)", true, &seen);
        EXPECT_USE(seenUse(&seen, LK_USE_PATH, "process.channel") && seenUse(&seen, LK_USE_PATH, "process.channel.handle"));
        checkRegisterSource(ctx, readers[i], "process.once('message', (...all) => all)", true, &seen);
        EXPECT_USE(seenUse(&seen, LK_USE_PATH, "process.channel.handle"));
        checkRegisterSource(ctx, readers[i], "x[y].call(x)", true, &seen);
        EXPECT_USE(seenUse(&seen, LK_USE_COMPUTED_CALL, ""));
        checkRegisterSource(ctx, readers[i], "x[1]();x[y]", true, &seen);
        EXPECT_USE(!seenUse(&seen, LK_USE_COMPUTED_CALL, ""));
        checkRegisterSource(ctx, readers[i], "class C extends A { f(n){super[n](...n)} }", true, &seen);
        EXPECT_USE(seenUse(&seen, LK_USE_COMPUTED_CALL, ""));
        checkRegisterSource(ctx, readers[i], "import('./parts/' + name); require('/tmp/' + file)", true, &seen);
        EXPECT_USE(seenUse(&seen, LK_USE_COMPUTED_FILE, "import") && seenUse(&seen, LK_USE_COMPUTED_FILE, "require"));
        EXPECT_USE(!seenUse(&seen, LK_USE_ANY_IMPORT, "") && !seenUse(&seen, LK_USE_ANY_MODULE, ""));
        checkRegisterSource(ctx, readers[i], "export default { port: 80, fetch() {} }", true, &seen);
        EXPECT_USE(!seenUse(&seen, LK_USE_UNREAD_OPTIONS, "export default"));
        checkRegisterSource(ctx, readers[i], "export default () => 1", true, &seen);
        EXPECT_USE(!seenUse(&seen, LK_USE_UNREAD_OPTIONS, "export default"));
        checkRegisterSource(ctx, readers[i], "process.on(...args); Bun.serve(...args); require(...args)", true, &seen);
        EXPECT_USE(seenUse(&seen, LK_USE_PATH, "process.anyEvent") && seenUse(&seen, LK_USE_ANY_MODULE, ""));
        EXPECT_USE(seenUse(&seen, LK_USE_CALL, "Bun.serve") && seenUse(&seen, LK_USE_UNREAD_OPTIONS, "Bun.serve"));
        checkRegisterSource(ctx, readers[i], "fetch(url, {headers: {a: 'z'}}); const o={}; log({}); Bun.serve(o)", true, &seen);
        EXPECT_USE(!seenUse(&seen, LK_USE_UNREAD_OPTIONS, "fetch") && !seenUse(&seen, LK_USE_UNREAD_OPTIONS, "Bun.serve"));
        checkRegisterSource(ctx, readers[i], "x.toLocaleString(['de','fr']); new Intl.NumberFormat(); Intl.getCanonicalLocales('it'); Intl.supportedValuesOf('unit')", true, &seen);
        EXPECT_USE(seenUse(&seen, LK_USE_LOCALE, "de") && seenUse(&seen, LK_USE_LOCALE, "fr"));
        EXPECT_USE(!seenUse(&seen, LK_USE_LOCALE, "") && !seenUse(&seen, LK_USE_LOCALE, "it") && !seenUse(&seen, LK_USE_LOCALE, "unit"));
        checkRegisterSource(ctx, readers[i], "const a=['en']; f(a); x.toLocaleString(a)", true, &seen);
        EXPECT_USE(seenUse(&seen, LK_USE_LOCALE, ""));
        checkRegisterSource(ctx, readers[i], "const b=Bun; const lang='pt'; export default () => {b.write('a','b'); x.toLocaleString(lang)}", true, &seen);
        EXPECT_USE(seenUse(&seen, LK_USE_CALL, "Bun.write") && seenUse(&seen, LK_USE_LOCALE, "pt"));
        checkRegisterSource(ctx, readers[i], "log(process.on); import {createRequire} from 'module'; createRequire('/a')", true, &seen);
        EXPECT_USE(seenUse(&seen, LK_USE_PATH, "process.anyEvent") && seenUse(&seen, LK_USE_PATH, "module"));
        checkRegisterSource(ctx, readers[i], "function f(){const x=Bun;return ()=>x.file('x')} function g(){x.listen()} f(); g()", true, &seen);
        EXPECT_USE(seenUse(&seen, LK_USE_CALL, "Bun.file"));
        EXPECT_USE(!seenUse(&seen, LK_USE_CALL, "Bun.listen"));
        checkRegisterSource(ctx, readers[i], "new Intl.NumberFormat(...args)", true, &seen);
        EXPECT_USE(seenUse(&seen, LK_USE_LOCALE, ""));
        checkRegisterSource(ctx, readers[i], "require.resolve('pkg'); process.getBuiltinModule('node:util');", false, &seen);
        EXPECT_USE(seenUse(&seen, LK_USE_MODULE, "node:util") && seenUse(&seen, LK_USE_COMPUTED_FILE, "require"));
        checkRegisterSource(ctx, readers[i], "class A {constructor(){this.f=()=>Bun.write('x','y')}}", true, &seen);
        EXPECT_USE(seenUse(&seen, LK_USE_CALL, "Bun.write"));
        checkRegisterSource(ctx, readers[i], "const k = 'serve';globalThis.Bun[k](settings);", true, &seen);
        EXPECT_USE(seenUse(&seen, LK_USE_CALL, "Bun.serve") && !seenUse(&seen, LK_USE_COMPUTED_CALL, ""));
        checkRegisterSource(ctx, readers[i], "globalThis.process.prependListener(event, callback)", false, &seen);
        EXPECT_USE(seenUse(&seen, LK_USE_PATH, "process.anyEvent"));
        checkRegisterSource(ctx, readers[i], "if (maybe) Bun.file('x')", false, &seen);
        EXPECT_USE(seenUse(&seen, LK_USE_EVERYTHING, "unresolved register flow"));
    }
    puts("register uses ok");
}
