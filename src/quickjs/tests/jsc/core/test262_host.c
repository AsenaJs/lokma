/// What test262 asks of a host beside `$262` itself, a part of test262.c: agents, each a thread with a runtime of its own, and modules by path and by the attribute `type` (JSON, text, bytes).
#include <pthread.h>
#include <time.h>

typedef struct Agent { struct Agent *next; pthread_t thread; char *script; JSValue receiver; bool isPending, finished, failed; } Agent;
typedef struct Report { struct Report *next; char *text; } Report;
/// One of these for a process: a test has a process of its own. All fields under the lock.
static struct {
    pthread_mutex_t lock;
    pthread_cond_t changed;
    Agent *agents;
    Report *first, *last;
    uint8_t *memory;
    size_t length;
    int32_t value;
} Host = { .lock = PTHREAD_MUTEX_INITIALIZER, .changed = PTHREAD_COND_INITIALIZER };
static __thread Agent *Host_self;

static JSValue Test262_make(JSContext *ctx);

static void *Host_agent(void *opaque)
{
    Agent *self = Host_self = opaque;
    JSRuntime *rt = JS_NewRuntime();
    CHECK(rt);
    JS_SetCanBlock(rt, true);
    JSContext *ctx = JS_NewContext(rt), *whose;
    CHECK(ctx);
    JS_FreeValue(ctx, Test262_make(ctx));
    self->receiver = JS_UNDEFINED;
    JSValue result = JS_Eval(ctx, self->script, strlen(self->script), "<agent>", JS_EVAL_TYPE_GLOBAL);
    self->failed = JS_IsException(result);
    JS_FreeValue(ctx, result);
    while (!self->failed) {
        int pending;
        while ((pending = JS_ExecutePendingJob(rt, &whose)) > 0)
            ;
        if (pending < 0) {
            self->failed = true;
            break;
        }
        if (JS_IsUndefined(self->receiver))
            break;
        pthread_mutex_lock(&Host.lock);
        while (!self->isPending)
            pthread_cond_wait(&Host.changed, &Host.lock);
        self->isPending = false;
        uint8_t *memory = Host.memory;
        size_t length = Host.length;
        int32_t value = Host.value;
        pthread_cond_broadcast(&Host.changed);
        pthread_mutex_unlock(&Host.lock);
        JSValue receiver = self->receiver, args[2] = { JS_NewArrayBuffer(ctx, memory, length, 0, NULL, NULL, true), JS_NewInt32(ctx, value) };
        self->receiver = JS_UNDEFINED;
        result = JS_Call(ctx, receiver, JS_UNDEFINED, 2, args);
        self->failed = JS_IsException(result);
        JS_FreeValue(ctx, result);
        JS_FreeValue(ctx, args[0]);
        JS_FreeValue(ctx, receiver);
    }
    pthread_mutex_lock(&Host.lock);
    self->finished = true;
    self->isPending = false;
    pthread_cond_broadcast(&Host.changed);
    pthread_mutex_unlock(&Host.lock);
    JS_FreeValue(ctx, self->receiver);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
    return NULL;
}
static JSValue Agent_start(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    if (Host_self || !argc)
        return JS_ThrowTypeError(ctx, "start requires a script on the main thread");
    const char *script = JS_ToCString(ctx, argv[0]);
    if (!script)
        return JS_EXCEPTION;
    Agent *a = calloc(1, sizeof *a);
    CHECK(a && (a->script = strdup(script)));
    JS_FreeCString(ctx, script);
    pthread_mutex_lock(&Host.lock);
    a->next = Host.agents;
    Host.agents = a;
    pthread_mutex_unlock(&Host.lock);
    pthread_attr_t attributes;
    pthread_attr_init(&attributes);
    pthread_attr_setstacksize(&attributes, 8 << 20);
    CHECK(!pthread_create(&a->thread, &attributes, Host_agent, a));
    pthread_attr_destroy(&attributes);
    return JS_UNDEFINED;
}
static bool Host_isPending(void)
{
    for (Agent *a = Host.agents; a; a = a->next)
        if (a->isPending)
            return true;
    return false;
}
/// Ends when every agent has taken it.
static JSValue Agent_broadcast(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    if (Host_self || !argc)
        return JS_ThrowTypeError(ctx, "broadcast requires a buffer on the main thread");
    size_t length;
    int32_t value = 0;
    uint8_t *memory = JS_GetArrayBuffer(ctx, &length, argv[0]);
    if (!memory || (argc > 1 && JS_ToInt32(ctx, &value, argv[1])))
        return JS_EXCEPTION;
    JS_DupValue(ctx, argv[0]);
    pthread_mutex_lock(&Host.lock);
    Host.memory = memory, Host.length = length, Host.value = value;
    for (Agent *a = Host.agents; a; a = a->next)
        a->isPending = !a->finished;
    pthread_cond_broadcast(&Host.changed);
    while (Host_isPending())
        pthread_cond_wait(&Host.changed, &Host.lock);
    pthread_mutex_unlock(&Host.lock);
    return JS_UNDEFINED;
}
static JSValue Agent_receiveBroadcast(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    if (!Host_self || !argc || !JS_IsFunction(ctx, argv[0]))
        return JS_ThrowTypeError(ctx, "receiveBroadcast wants an agent and a function");
    JS_FreeValue(ctx, Host_self->receiver);
    Host_self->receiver = JS_DupValue(ctx, argv[0]);
    return JS_UNDEFINED;
}
static JSValue Agent_report(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    const char *text = JS_ToCString(ctx, argv[0]);
    if (!text)
        return JS_EXCEPTION;
    Report *r = calloc(1, sizeof *r);
    CHECK(r && (r->text = strdup(text)));
    JS_FreeCString(ctx, text);
    pthread_mutex_lock(&Host.lock);
    if (Host.last)
        Host.last->next = r;
    else
        Host.first = r;
    Host.last = r;
    pthread_mutex_unlock(&Host.lock);
    return JS_UNDEFINED;
}
static JSValue Agent_getReport(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    pthread_mutex_lock(&Host.lock);
    Report *r = Host.first;
    if (r && !(Host.first = r->next))
        Host.last = NULL;
    pthread_mutex_unlock(&Host.lock);
    if (!r)
        return JS_NULL;
    JSValue text = JS_NewString(ctx, r->text);
    free(r->text);
    free(r);
    return text;
}
static JSValue Agent_sleep(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    uint32_t ms;
    if (JS_ToUint32(ctx, &ms, argv[0]))
        return JS_EXCEPTION;
    nanosleep(&(struct timespec){ ms / 1000, ms % 1000 * 1000000L }, NULL);
    return JS_UNDEFINED;
}
static JSValue Agent_monotonicNow(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return JS_NewFloat64(ctx, t.tv_sec * 1e3 + t.tv_nsec / 1e6);
}
static JSValue Agent_leaving(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    if (Host_self) {
        JS_FreeValue(ctx, Host_self->receiver);
        Host_self->receiver = JS_UNDEFINED;
    }
    return JS_UNDEFINED;
}
static JSValue Host_makeAgent(JSContext *ctx)
{
    static const struct { const char *name; JSCFunction *function; int length; } all[] = {
        { "start", Agent_start, 1 }, { "broadcast", Agent_broadcast, 2 }, { "receiveBroadcast", Agent_receiveBroadcast, 1 }, { "report", Agent_report, 1 }, { "getReport", Agent_getReport, 0 },
        { "sleep", Agent_sleep, 1 }, { "monotonicNow", Agent_monotonicNow, 0 }, { "leaving", Agent_leaving, 0 }
    };
    JSValue agent = JS_NewObject(ctx);
    for (size_t i = 0; i < sizeof all / sizeof *all; i++)
        JS_SetPropertyStr(ctx, agent, all[i].name, JS_NewCFunction(ctx, all[i].function, all[i].name, all[i].length));
    return agent;
}
/// Behind the test, before its runtime ends: the memory that the agents see is its.
static bool Host_end(void)
{
    bool ok = true;
    while (Host.agents) {
        Agent *a = Host.agents;
        CHECK(!pthread_join(a->thread, NULL));
        ok &= !a->failed;
        Host.agents = a->next;
        free(a->script);
        free(a);
    }
    while (Host.first) {
        Report *r = Host.first;
        Host.first = r->next;
        free(r->text);
        free(r);
    }
    return ok;
}

typedef enum ModuleKind { Module_Script, Module_JSON, Module_Text, Module_Bytes, Module_Unknown } ModuleKind;
static ModuleKind Host_kindOf(JSContext *ctx, JSValueConst attributes)
{
    if (!JS_IsObject(attributes))
        return Module_Script;
    JSValue type = JS_GetPropertyStr(ctx, attributes, "type");
    if (JS_IsUndefined(type))
        return Module_Script;
    const char *text = JS_ToCString(ctx, type);
    JS_FreeValue(ctx, type);
    ModuleKind kind = !text ? Module_Unknown : !strcmp(text, "json") ? Module_JSON : !strcmp(text, "text") ? Module_Text : !strcmp(text, "bytes") ? Module_Bytes : Module_Unknown;
    JS_FreeCString(ctx, text);
    return kind;
}
static int Host_initializeValue(JSContext *ctx, JSModuleDef *m) { return JS_SetModuleExport(ctx, m, "default", JS_GetModulePrivateValue(ctx, m)); }
static JSModuleDef *Test262_load(JSContext *ctx, const char *path, void *opaque, JSValueConst attributes)
{
    if (opaque)
        *(bool *)opaque = true;
    ModuleKind kind = Host_kindOf(ctx, attributes);
    if (kind == Module_Unknown)
        return JS_ThrowTypeError(ctx, "a type of module that is not known"), NULL;
    FILE *f = fopen(path, "r");
    if (!f)
        return JS_ThrowReferenceError(ctx, "could not load '%s'", path), NULL;
    fclose(f);
    size_t length;
    char *source = readFile(path, &length);
    JSValue v;
    if (kind == Module_Script)
        v = JS_Eval(ctx, source, length, path, JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
    else if (kind == Module_JSON)
        v = JS_ParseJSON(ctx, source, length, path);
    else if (kind == Module_Text)
        v = JS_NewStringLen(ctx, source, length);
    else {
        v = JS_NewUint8ArrayCopy(ctx, (const uint8_t *)source, length);
        JSValue buffer = v == JS_EXCEPTION ? JS_UNDEFINED : JS_GetTypedArrayBuffer(ctx, v, NULL, NULL, NULL);
        if (JS_IsObject(buffer))
            JS_SetImmutableArrayBuffer(buffer, true);
        JS_FreeValue(ctx, buffer);
    }
    free(source);
    if (v == JS_EXCEPTION)
        return NULL;
    if (kind == Module_Script) {
        JS_FreeValue(ctx, v);
        return JS_VALUE_GET_PTR(v);
    }
    JSModuleDef *m = JS_NewCModule(ctx, path, Host_initializeValue);
    if (!m || JS_AddModuleExport(ctx, m, "default") < 0) {
        JS_FreeValue(ctx, v);
        return NULL;
    }
    JS_SetModulePrivateValue(ctx, m, v);
    return m;
}
