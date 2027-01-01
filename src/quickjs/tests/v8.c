#include "harness.h"
#include "../glue/json.c"
#include "../glue/napi.c"
#include "../glue/profiler.c"
#include "../glue/v8.c"
#include "../glue/v8_heap.c"
#include "../glue/v8_profiler.c"
#include "../glue/v8_template.c"
#include "../glue/v8_value.c"
#include "../glue/v8_value_bytes.c"
#include "../glue/v8_value_kind.c"
#include "../glue/v8_value_object.c"
#include "../glue/v8_value_script.c"
#include "../glue/v8_value_system.c"

#include "expected.h"
#include "napi/host.h"

void lk_process_each(JSRuntime *engine, void (*each)(void *opaque, JSValueConst process), void *opaque)
{
}

void lk_bindgen_each_field(JSValueConst value, void (*edge)(void *opaque, const char *name, JSValueConst value), void *opaque)
{
}

void lk_module_each_field(JSRuntime *engine, JSValueConst value, void (*edge)(void *opaque, const char *name, JSValueConst value), void *opaque)
{
}

void lk_module_each_child(JSRuntime *engine, JSValueConst value, void (*child)(void *opaque, JSValueConst value), void *opaque)
{
}

static void *event_loop = &event_loop;

void *Bun__VirtualMachine__uvLoop(void *bun_vm)
{
    return event_loop;
}

void lk_error_remap_position(JSContext *context, BunString *source_url, int32_t *line, int32_t *column)
{
}

size_t JSC__VM__runGC(JSRuntime *unused, bool sync)
{
    if (lk_addon_collection_observer)
        lk_addon_collection_observer(rt, false);
    collect();
    if (lk_addon_collection_observer)
        lk_addon_collection_observer(rt, true);
    return 0;
}

size_t JSC__VM__heapSize(JSRuntime *unused)
{
    return 1000;
}

size_t JSC__VM__extraMemorySize(JSRuntime *unused)
{
    return 0;
}

size_t lk_object_memory(const JSObject *object)
{
    return 0;
}

size_t lk_string_memory(const JSString *string)
{
    return 0;
}

bool Bun__mkdirp(JSContext *context, const char *path)
{
    return false;
}

void Bun__VirtualMachine__setSamplingProfilerDirectory(void *bun_vm, const BunString *directory)
{
}

size_t Bun__Feature__heap_snapshot;

size_t JSC__VM__heapCapacity(JSRuntime *unused)
{
    return 2000;
}

const char *Bun__reported_node_v8_version = "14.6.202.34-node.40";

static JSPromiseData *promise_of(LkValue promise)
{
    return js_promise_of(lk_decode(promise));
}

LkValue JSC__JSPromise__create(JSContext *context)
{
    JSValue functions[2];
    JSValue promise = JS_NewPromiseCapability(context, functions);
    JS_DefinePropertyValueStr(context, promise, "resolve", functions[0], 0);
    JS_DefinePropertyValueStr(context, promise, "reject", functions[1], 0);
    return lk_own(context, promise);
}

static void settle_promise(LkValue promise, JSContext *context, LkValue value, const char *name)
{
    LkValue function = lk_own(context, JS_GetPropertyStr(context, lk_decode(promise), name));
    lk_call(context, function, LK_UNDEFINED, 1, &value);
}

void JSC__JSPromise__resolve(LkValue promise, JSContext *context, LkValue value)
{
    settle_promise(promise, context, value, "resolve");
}

void JSC__JSPromise__reject(LkValue promise, JSContext *context, LkValue reason)
{
    settle_promise(promise, context, reason, "reject");
}

void JSC__JSPromise__setHandled(LkValue promise)
{
    promise_of(promise)->is_handled = true;
}

bool lk_error_throw_site(JSContext *context, JSValueConst error, const JSFunctionBytecode **code, int *line, int *column)
{
    *code = JS_GetFunctionBytecode(lk_decode(js("globalThis.wide")));
    *line = 37;
    *column = 5;
    return true;
}

const char *uv_err_name(int error)
{
    return error == -2 ? "ENOENT" : "EACCES";
}

const char *uv_strerror(int error)
{
    return error == -2 ? "no such file or directory" : "permission denied";
}

static LkEventLoopTask *waiting_task;

LkEventLoopTask *lk_event_loop_task_create(void (*run)(JSContext *context, void *data), void (*destroy)(void *data), void *data)
{
    LkEventLoopTask *task = malloc(sizeof(*task));
    *task = (LkEventLoopTask){ run, destroy, data };
    return task;
}

bool Bun__Bindgen__DomContextNative__postTaskTo(uint32_t identifier, LkEventLoopTask *task)
{
    waiting_task = identifier == 7 ? task : NULL;
    return true;
}

const void *Bun__Bindgen__DomContextNative__ofRealm(JSContext *context)
{
    return context;
}

uint32_t Bun__Bindgen__DomContextNative__identifier(const void *context)
{
    return 7;
}

/// `print(line)`: to the same stream as the addon, in order.
static LkValue print_line(JSContext *context, LkCallFrame *frame)
{
    size_t length;
    const char *text = JS_ToCStringLen(context, &length, lk_decode(frame->argv[0]));
    if (!text)
        return LK_EMPTY;
    fwrite(text, 1, length, stdout);
    putchar('\n');
    fflush(stdout);
    JS_FreeCString(context, text);
    return LK_UNDEFINED;
}

static LkValue collect_garbage(JSContext *context, LkCallFrame *frame)
{
    collect();
    return LK_UNDEFINED;
}

static void give_function(const char *name, int length, LkHostFunction *function)
{
    give(name, lk_own(ctx, lk_new_host_function(ctx, name, length, function, false)));
}

static bool evaluate(const char *source, const char *file)
{
    size_t mark = lk_scope_open(runtime);
    LkValue result = lk_own(ctx, JS_Eval(ctx, source, strlen(source), file, JS_EVAL_TYPE_GLOBAL));
    bool is_done = result != LK_EMPTY;
    if (!is_done) {
        JSValue error = JS_GetException(ctx);
        const char *text = JS_ToCString(ctx, error);
        printf("     threw: %s\n", text);
        JS_FreeCString(ctx, text);
        JS_FreeValue(ctx, error);
    }
    lk_scope_close(runtime, mark);
    return is_done;
}

static const char prelude[] =
    "globalThis.global = globalThis;"
    "globalThis.Buffer = class Buffer extends Uint8Array {"
    " static from(text, encoding) { return new Buffer(encoding === 'hex' ? (text.match(/../g) ?? []).map(it => parseInt(it, 16))"
    " : encoding === 'base64' ? Uint8Array.fromBase64(text) : []); }"
    " toString(encoding) { return encoding === 'hex' ? this.toHex() : String.fromCharCode(...this); } };"
    "globalThis.process = { isBun: true };"
    "globalThis.Bun = { gc: collectGarbage };"
    "globalThis.shown = value => typeof value === 'string' || typeof value === 'symbol' ? String(value)"
    " : Object.is(value, -0) ? '-0'"
    " : typeof value === 'bigint' ? value + 'n'"
    " : value instanceof Number ? `[Number: ${value}]`"
    " : String(value);"
    "globalThis.print = (...values) => printLine(values.map(shown).join(' '));"
    "globalThis.console = { log: print };"
    "globalThis.load = path => { const module = { exports: {} }; dlopen(module, path); return module.exports };"
    "globalThis.nodePath = { basename: file => file.slice(file.lastIndexOf('/') + 1), isAbsolute: file => file[0] === '/' };";

static void loads_the_addons(void)
{
    give_function("dlopen", 2, Process_functionDlopen);
    give_function("printLine", 1, print_line);
    give_function("collectGarbage", 0, collect_garbage);
    CHECK(evaluate(prelude, "prelude.js"));
    give("releasePath", lk_own(ctx, JS_NewString(ctx, V8_TEST_RELEASE)));
    give("debugPath", lk_own(ctx, JS_NewString(ctx, V8_TEST_DEBUG)));
    give("ownPath", lk_own(ctx, JS_NewString(ctx, V8_TEST_OWN)));
    CHECK(program("(globalThis.own = load(ownPath)) && typeof own.Counter === 'function'"));
    CHECK(evaluate(V8_TEST_CASES, "/tests/cases.js"));
    CHECK(evaluate("globalThis.module = { exports: {} };"
                   "globalThis.require = name => name === 'node:path' ? nodePath : load(name.includes('Debug') ? debugPath : releasePath);",
        "prelude.js"));
    CHECK(evaluate("(function (module, require) {" V8_TEST_MODULE "})(module, require)", "/tests/module.js"));
    CHECK(evaluate("globalThis.make = module.exports; delete globalThis.module;", "prelude.js"));
}

/// What `body` writes to the standard output, on a heap block with a zero at its end.
static char *captured(void (*body)(void))
{
    fflush(stdout);
    int terminal = dup(1);
    FILE *file = tmpfile();
    dup2(fileno(file), 1);
    body();
    fflush(stdout);
    dup2(terminal, 1);
    close(terminal);
    long size = lseek(fileno(file), 0, SEEK_END);
    char *text = calloc(size + 1, 1);
    pread(fileno(file), text, size, 0);
    fclose(file);
    return text;
}

static size_t line_length(const char *text)
{
    return strcspn(text, "\n");
}

/// Compares line by line and names the case, which a line with `###` begins.
static bool is_same_output(const char *found, const char *expected)
{
    int title_length = 0;
    const char *title = "";
    int differences = 0;
    while ((*found || *expected) && differences < 12) {
        size_t a = line_length(found);
        size_t b = line_length(expected);
        if (b > 3 && !strncmp(expected, "### ", 4)) {
            title = expected;
            title_length = b;
        }
        if (a != b || memcmp(found, expected, a)) {
            printf("     %.*s\n       expected: %.*s\n       found:    %.*s\n", title_length, title, (int)b, expected, (int)a, found);
            differences++;
        }
        found += a + (found[a] == '\n');
        expected += b + (expected[b] == '\n');
    }
    return !differences;
}

static void run_cases(void)
{
    evaluate("globalThis.tests = make(debugMode);"
             "for (let i = 0; i < cases.length; i++) run(tests, i)",
        "prelude.js");
}

static void run_checks(void)
{
    evaluate("globalThis.rest = check(own, collectGarbage, print)", "prelude.js");
    evaluate("rest()", "prelude.js");
}

static void answers_as_node(const char *debug_mode)
{
    CHECK(evaluate(debug_mode, "prelude.js"));
    char *found = captured(run_cases);
    CHECK(is_same_output(found, V8_TEST_EXPECTED));
    free(found);
}

static void answers_as_node_in_a_release_build(void)
{
    answers_as_node("globalThis.debugMode = false");
}

static void answers_as_node_in_a_debug_build(void)
{
    answers_as_node("globalThis.debugMode = true");
}

static int works_run;

static void throw_after_call(JSContext *context, LkAfterCall *self)
{
    works_run++;
    JS_ThrowTypeError(context, "after the call");
}

static LkAfterCall throwing_work = { .run = throw_after_call };

static void give_back_lent(void *characters, void *opaque)
{
    CHECK(lk_after_call_add(runtime, &throwing_work));
}

static LkValue lend_text(JSContext *context, LkCallFrame *frame)
{
    static char text[] = "a text that somebody lends";
    return lk_own(context, lk_new_shared_string(context, text, sizeof(text) - 1, false, give_back_lent, NULL));
}

static void a_callback_that_lets_go_of_a_text_hears_of_it(void)
{
    give_function("lend", 0, lend_text);
    js("globalThis.toldBy = f => { try { f(); return 'nothing' } catch (error) { return error.message } }");
    works_run = 0;
    CHECK(program("(() => { const holder = { held: lend() }; return toldBy(() => own.drop(holder)) === 'after the call' })()"));
    CHECK(works_run == 1 && !runtime->after_call);
    CHECK(program("(() => { own.dropper.held = lend(); return toldBy(() => own.dropper.dropped) === 'after the call' })()"));
    CHECK(works_run == 2 && !runtime->after_call);
    CHECK(program("toldBy(() => own.drop({ held: 1 })) === 'nothing'"));
}

static void does_what_the_addon_of_its_own_asks(void)
{
    CHECK(evaluate(V8_TEST_CHECKS, "/tests/checks.js"));
    char *found = captured(run_checks);
    CHECK(is_same_output(found, V8_TEST_CHECKED));
    free(found);
    CHECK(evaluate("delete globalThis.rest", "prelude.js"));
}

static bool finds_node(const V8ProfileNode *node, const char *name, int line)
{
    if (!strcmp(node->name, name) && node->line == line && !strcmp(node->file, "/tests/busy.js"))
        return true;
    for (int i = 0; i < _ZNK2v814CpuProfileNode16GetChildrenCountEv(node); i++) {
        if (finds_node(_ZNK2v814CpuProfileNode8GetChildEi(node, i), name, line))
            return true;
    }
    return false;
}

static unsigned hits_below(const V8ProfileNode *node)
{
    unsigned hits = node->hits;
    for (unsigned i = 0; i < node->child_count; i++)
        hits += hits_below(node->children[i]);
    return hits;
}

/// Two profiles overlap. The first has the samples of both turns of work, the second those of the last.
static void profiles_a_program(void)
{
    V8Isolate *isolate = v8_current();
    size_t mark = v8_open(isolate);
    const char *source = "globalThis.busy = turns => { let sum = 0;\nfunction inner(n) { return own.caught(() => n + 1); }\n"
                         "for (let i = 0; i < turns; i++) sum += inner(i); return sum };";
    CHECK(evaluate(source, "/tests/busy.js"));
    V8Profiler *profiler = _ZN2v811CpuProfiler3NewEPNS_7IsolateENS_22CpuProfilingNamingModeENS_23CpuProfilingLoggingModeE(isolate, 0, 0);
    _ZN2v811CpuProfiler19SetSamplingIntervalEi(profiler, 100);
    V8Local first = v8_local(isolate, JS_NewString(ctx, "first"));
    V8Local second = v8_local(isolate, JS_NewString(ctx, "second"));
    CHECK(_ZN2v811CpuProfiler14StartProfilingENS_5LocalINS_6StringEEEb(profiler, first, true) == V8_PROFILE_STARTED);
    CHECK(evaluate("busy(500)", "/tests/busy.js"));
    CHECK(_ZN2v811CpuProfiler14StartProfilingENS_5LocalINS_6StringEEEb(profiler, second, true) == V8_PROFILE_STARTED);
    CHECK(evaluate("busy(500)", "/tests/busy.js"));
    _ZN2v811CpuProfiler13CollectSampleEPNS_7IsolateESt8optionalImE(isolate);
    V8Profile *a = _ZN2v811CpuProfiler13StopProfilingENS_5LocalINS_6StringEEE(profiler, first);
    V8Profile *b = _ZN2v811CpuProfiler13StopProfilingENS_5LocalINS_6StringEEE(profiler, second);
    CHECK(!strcmp(a->title, "first") && !strcmp(b->title, "second"));
    CHECK(finds_node(a->nodes, "inner", 2) && finds_node(b->nodes, "inner", 2));
    CHECK(hits_below(a->nodes) == a->sample_count && hits_below(b->nodes) == b->sample_count);
    CHECK(a->sample_count > b->sample_count && b->sample_count > 0);
    CHECK(_ZNK2v810CpuProfile18GetSampleTimestampEi(b, 0) >= b->start && b->start > a->start && b->end >= a->end);
    CHECK(_ZNK2v810CpuProfile9GetSampleEi(a, a->sample_count) == NULL);
    CHECK(!lk_sampler && !profiler_state(rt)->logs[PROFILER_V8_LOG].count);
    _ZN2v810CpuProfile6DeleteEv(a);
    _ZN2v810CpuProfile6DeleteEv(b);
    CHECK(_ZN2v811CpuProfiler14StartProfilingENS_5LocalINS_6StringEEENS_16CpuProfilingModeEbj(profiler, first, 0, true, 1)
        == V8_PROFILE_STARTED);
    for (int i = 0; i < 3; i++)
        _ZN2v811CpuProfiler13CollectSampleEPNS_7IsolateESt8optionalImE(isolate);
    V8Profile *limited = _ZN2v811CpuProfiler13StopProfilingENS_5LocalINS_6StringEEE(profiler, first);
    CHECK(limited->sample_count == 1 && hits_below(limited->nodes) >= 3);
    _ZN2v810CpuProfile6DeleteEv(limited);
    CHECK(_ZN2v811CpuProfiler14StartProfilingENS_5LocalINS_6StringEEEb(profiler, first, true) == V8_PROFILE_STARTED);
    _ZN2v811CpuProfiler7DisposeEv(profiler);
    CHECK(!lk_sampler);
    v8_close(isolate, mark);
}

static void shortens_the_interval_for_a_second_profiler(void)
{
    V8Isolate *isolate = v8_current();
    size_t mark = v8_open(isolate);
    V8Profiler *slow = _ZN2v811CpuProfiler3NewEPNS_7IsolateENS_22CpuProfilingNamingModeENS_23CpuProfilingLoggingModeE(isolate, 0, 0);
    V8Profiler *fast = _ZN2v811CpuProfiler3NewEPNS_7IsolateENS_22CpuProfilingNamingModeENS_23CpuProfilingLoggingModeE(isolate, 0, 0);
    _ZN2v811CpuProfiler19SetSamplingIntervalEi(fast, 100);
    V8Local first = v8_local(isolate, JS_NewString(ctx, "first"));
    V8Local second = v8_local(isolate, JS_NewString(ctx, "second"));
    const ProfilerLog *log = &profiler_state(rt)->logs[PROFILER_V8_LOG];
    CHECK(_ZN2v811CpuProfiler14StartProfilingENS_5LocalINS_6StringEEEb(slow, first, true) == V8_PROFILE_STARTED);
    CHECK(log->interval_ns == 1000000);
    CHECK(_ZN2v811CpuProfiler14StartProfilingENS_5LocalINS_6StringEEEb(fast, first, true) == V8_PROFILE_STARTED);
    CHECK(log->interval_ns == 100000);
    CHECK(_ZN2v811CpuProfiler14StartProfilingENS_5LocalINS_6StringEEEb(slow, second, true) == V8_PROFILE_STARTED);
    CHECK(log->interval_ns == 100000);
    _ZN2v811CpuProfiler7DisposeEv(fast);
    _ZN2v811CpuProfiler7DisposeEv(slow);
    CHECK(!lk_sampler);
    v8_close(isolate, mark);
}

#define GIVES_BACK(at, call) CHECK((void *)(call) == (void *)(at))

/// All 24 constructors and destructors give back `this`. Only macOS with arm64 asks for it, so it is asked here, where every system can see it.
static void constructors_give_back_what_they_made(void)
{
    V8Isolate *isolate = v8_current();
    size_t opened = lk_scope_open(runtime);
    size_t mark = v8_open(isolate);
    V8Scope scope;
    GIVES_BACK(&scope, _ZN2v811HandleScopeC1EPNS_7IsolateE(&scope, isolate));
    GIVES_BACK(&scope, _ZN2v811HandleScopeD1Ev(&scope));
    GIVES_BACK(&scope, _ZN2v811HandleScopeC2EPNS_7IsolateE(&scope, isolate));
    GIVES_BACK(&scope, _ZN2v811HandleScopeD2Ev(&scope));
    GIVES_BACK(&scope, _ZN2v824EscapableHandleScopeBaseC1EPNS_7IsolateE(&scope, isolate));
    GIVES_BACK(&scope, _ZN2v811HandleScopeD1Ev(&scope));
    GIVES_BACK(&scope, _ZN2v824EscapableHandleScopeBaseC2EPNS_7IsolateE(&scope, isolate));
    GIVES_BACK(&scope, _ZN2v811HandleScopeD2Ev(&scope));
    GIVES_BACK(&scope, _ZN2v820EscapableHandleScopeC1EPNS_7IsolateE(&scope, isolate));
    GIVES_BACK(&scope, _ZN2v820EscapableHandleScopeD1Ev(&scope));
    GIVES_BACK(&scope, _ZN2v820EscapableHandleScopeC2EPNS_7IsolateE(&scope, isolate));
    GIVES_BACK(&scope, _ZN2v820EscapableHandleScopeD2Ev(&scope));
    V8Scope empty = { 0 };
    GIVES_BACK(&empty, _ZN2v811HandleScopeD1Ev(&empty));

    V8Local value = v8_local(isolate, js_int32(12));
    V8Characters characters;
    GIVES_BACK(&characters, _ZN2v86String9Utf8ValueC1EPNS_7IsolateENS_5LocalINS_5ValueEEE(&characters, isolate, value));
    GIVES_BACK(&characters, _ZN2v86String9Utf8ValueD1Ev(&characters));
    GIVES_BACK(&characters, _ZN2v86String5ValueC1EPNS_7IsolateENS_5LocalINS_5ValueEEE(&characters, isolate, value));
    GIVES_BACK(&characters, _ZN2v86String5ValueD1Ev(&characters));

    V8Descriptor *descriptor;
    GIVES_BACK(&descriptor, _ZN2v818PropertyDescriptorC1Ev(&descriptor));
    GIVES_BACK(&descriptor, _ZN2v818PropertyDescriptorD1Ev(&descriptor));
    GIVES_BACK(&descriptor, _ZN2v818PropertyDescriptorC1ENS_5LocalINS_5ValueEEE(&descriptor, value));
    _ZN2v818PropertyDescriptorD1Ev(&descriptor);
    GIVES_BACK(&descriptor, _ZN2v818PropertyDescriptorC1ENS_5LocalINS_5ValueEEEb(&descriptor, value, true));
    _ZN2v818PropertyDescriptorD1Ev(&descriptor);
    GIVES_BACK(&descriptor, _ZN2v818PropertyDescriptorC1ENS_5LocalINS_5ValueEEES3_(&descriptor, value, value));
    _ZN2v818PropertyDescriptorD1Ev(&descriptor);

    V8TryCatch caught;
    GIVES_BACK(&caught, _ZN2v88TryCatchC1EPNS_7IsolateE(&caught, isolate));
    GIVES_BACK(&caught, _ZN2v88TryCatchD1Ev(&caught));
    V8HeapStatistics heap;
    GIVES_BACK(&heap, _ZN2v814HeapStatisticsC1Ev(&heap));
    V8ObjectStatistics object;
    GIVES_BACK(&object, _ZN2v820HeapObjectStatisticsC1Ev(&object));
    V8Store store = { 0 };
    GIVES_BACK(&store, _ZN2v812BackingStoreD1Ev(&store));
    v8_close(isolate, mark);
    lk_scope_close(runtime, opened);
}

static void count_deletion(void *data, size_t length, void *count)
{
    ++*(int *)count;
}

/// The store keeps the bytes of the addon when the buffer is detached, and they are given back once, when the last store
/// and buffer are gone.
static void keeps_the_bytes_of_a_detached_store(void)
{
    V8Isolate *isolate = v8_current();
    size_t scope = lk_scope_open(runtime);
    size_t mark = v8_open(isolate);
    static uint8_t memory[4];
    int deleted = 0;
    V8SharedStore shared = { 0 };
    V8_INTO(_ZN2v811ArrayBuffer15NewBackingStoreEPvmPFvS1_mS1_ES1_)(&shared.store, memory, sizeof(memory), count_deletion, &deleted);
    int before = untransferable;
    for (int i = 0; i < 3; i++) {
        V8Local buffer = _ZN2v811ArrayBuffer3NewEPNS_7IsolateESt10shared_ptrINS_12BackingStoreEE(isolate, &shared);
        _ZN2v811ArrayBuffer6DetachENS_5LocalINS_5ValueEEE(buffer, NULL);
        CHECK(_ZNK2v812BackingStore4DataEv(shared.store) == memory);
        CHECK(_ZNK2v812BackingStore10ByteLengthEv(shared.store) == sizeof(memory));
    }
    CHECK(untransferable == before + 3);
    v8_close(isolate, mark);
    lk_scope_close(runtime, scope);
    collect_and_finalize();
    CHECK(deleted == 0);
    _ZN2v812BackingStoreD1Ev(shared.store);
    isolate->deallocate(shared.store);
    collect_and_finalize();
    CHECK(deleted == 1);
}

static void run_wide(void)
{
    evaluate("globalThis.rest = wide(load(widePath), printLine)", "prelude.js");
    jobs();
    evaluate("rest()", "prelude.js");
}

static void has_the_rest_of_the_interface(void)
{
    give("widePath", lk_own(ctx, JS_NewString(ctx, V8_TEST_WIDE_ADDON)));
    CHECK(evaluate(V8_TEST_WIDE, "/tests/wide.js"));
    char *found = captured(run_wide);
    CHECK(is_same_output(found, V8_TEST_WIDE_EXPECTED));
    free(found);
    CHECK(evaluate("delete globalThis.rest", "prelude.js"));
}

static void run_weird_receivers(void)
{
    evaluate("tests.native_accessor_holder_for_weird_receivers()", "prelude.js");
}

/// The next file of `bun test --isolate` and a module graph load an addon that is loaded already.
static void loads_an_addon_again(void)
{
    CHECK(program("load(ownPath).Counter !== own.Counter && new (load(ownPath).Counter)(3).add(1) === 4"));
}

static void gives_accessors_a_sloppy_receiver(void)
{
    char *found = captured(run_weird_receivers);
    CHECK(is_same_output(found, "bare getter(): globalThis\ngetter.call(undefined): globalThis\ngetter.call(null): globalThis\n"
                                "getter.call(5): a Number object\ngetter.call(obj): the object\nbare setter(): globalThis\n"
                                "setter.call(undefined): globalThis\nsetter.call(null): globalThis\n"
                                "setter.call(5): a Number object\nsetter.call(obj): the object\n"));
    free(found);
}

static bool refuses_module(int version, const char *message)
{
    const V8Module module = { .version = version, .name = "tried" };
    give("tried", js("({ exports: {} })"));
    size_t mark = lk_scope_open(runtime);
    bool ran = lk_v8_run_module(ctx, &module, lk_decode(js("tried")));
    if (!ran) {
        JSValue error = JS_GetException(ctx);
        JSValue text = JS_GetPropertyStr(ctx, error, "message");
        const char *found = JS_ToCString(ctx, text);
        ran = strcmp(found, message) != 0;
        if (ran)
            printf("     found: %s\n", found);
        JS_FreeCString(ctx, found);
        JS_FreeValue(ctx, text);
        JS_FreeValue(ctx, error);
    }
    lk_scope_close(runtime, mark);
    return !ran;
}

static void refuses_a_module_that_it_cannot_run(void)
{
    CHECK(refuses_module(42,
        "The module 'tried' was compiled against a different Node.js ABI version using NODE_MODULE_VERSION 42. This version of Bun "
        "requires NODE_MODULE_VERSION 147. Please try re-compiling or re-installing the module."));
    CHECK(refuses_module(V8_NODE_ABI, "The module 'tried' has no declared entry point."));
    CHECK(evaluate("delete globalThis.tried", "prelude.js"));
}

static size_t v8_live_globals(const V8Isolate *isolate)
{
    size_t count = 0;
    struct list_head *el;
    list_for_each(el, &isolate->globals)
        count += list_entry(el, V8Global, link)->cell && list_entry(el, V8Global, link)->cell->is_listed;
    return count;
}

/// Handles of a program that only uses Node-API: the scopes of both interfaces are the same.
static void shares_scopes_with_node_api(void)
{
    V8Isolate *isolate = v8_current();
    size_t before = v8_open(isolate);
    void *outer = napi_scope_open(runtime, false);
    v8_local(isolate, JS_NewObject(ctx));
    void *inner = napi_scope_open(runtime, false);
    size_t in_outer = v8_open(isolate);
    for (int i = 0; i < 10; i++)
        v8_local(isolate, JS_NewObject(ctx));
    CHECK(isolate->table_count >= 12);
    napi_scope_close(runtime, inner);
    CHECK(v8_open(isolate) == in_outer);
    napi_scope_close(runtime, outer);
    CHECK(v8_open(isolate) == before);
    CHECK(isolate->table_count == (size_t)1 + v8_live_globals(isolate));
}

static int collections[2];

static void count_collection(V8Isolate *isolate, int type, int flags, void *data)
{
    collections[data == &collections[1]] += type == V8_GC_FULL;
}

static void tells_of_collections(void)
{
    V8Isolate *isolate = v8_current();
    v8_gc_callback_add(isolate, count_collection, &collections[0], V8_GC_FULL, false);
    v8_gc_callback_add(isolate, count_collection, &collections[1], 1, true);
    v8_gc_callback_add(isolate, count_collection, &collections[1], V8_GC_FULL, true);
    _ZN2v87Isolate21LowMemoryNotificationEv(isolate);
    CHECK(collections[0] == 1 && collections[1] == 1);
    v8_gc_callback_remove(isolate, count_collection, &collections[0], false);
    v8_gc_callback_remove(isolate, count_collection, &collections[1], false);
    _ZN2v87Isolate21LowMemoryNotificationEv(isolate);
    CHECK(collections[0] == 1 && collections[1] == 2);
    v8_gc_callback_remove(isolate, count_collection, &collections[1], true);
    v8_gc_callback_remove(isolate, count_collection, &collections[1], true);
    CHECK(!lk_addon_collection_observer);
}

static void count_call(V8Isolate *isolate, int type, int flags, void *data)
{
    ++*(int *)data;
}

static void remove_itself_and_the_next(V8Isolate *isolate, int type, int flags, void *data)
{
    v8_gc_callback_remove(isolate, remove_itself_and_the_next, data, false);
    v8_gc_callback_remove(isolate, count_call, data, false);
}

static void lets_a_callback_remove_callbacks(void)
{
    V8Isolate *isolate = v8_current();
    int calls = 0;
    v8_gc_callback_add(isolate, remove_itself_and_the_next, &calls, V8_GC_FULL, false);
    v8_gc_callback_add(isolate, count_call, &calls, V8_GC_FULL, false);
    _ZN2v87Isolate21LowMemoryNotificationEv(isolate);
    CHECK(calls == 0 && list_empty(&isolate->gc_callbacks) && !lk_addon_collection_observer);
}

static void collect_again(V8Isolate *isolate, int type, int flags, void *data)
{
    if (++*(int *)data < 3)
        _ZN2v87Isolate21LowMemoryNotificationEv(isolate);
}

static void does_not_tell_of_a_collection_that_a_callback_asks_for(void)
{
    V8Isolate *isolate = v8_current();
    int calls = 0;
    v8_gc_callback_add(isolate, collect_again, &calls, V8_GC_FULL, false);
    _ZN2v87Isolate21LowMemoryNotificationEv(isolate);
    CHECK(calls == 1);
    v8_gc_callback_remove(isolate, collect_again, &calls, false);
    CHECK(!lk_addon_collection_observer);
}

static void make_a_handle(V8Isolate *isolate, int type, int flags, void *data)
{
    v8_local(isolate, JS_NewObject(ctx));
}

static void releases_the_handles_of_a_callback(void)
{
    V8Isolate *isolate = v8_current();
    CHECK(v8_open(isolate) == 0);
    v8_gc_callback_add(isolate, make_a_handle, NULL, V8_GC_FULL, false);
    _ZN2v87Isolate21LowMemoryNotificationEv(isolate);
    CHECK(v8_open(isolate) == 0);
    v8_gc_callback_remove(isolate, make_a_handle, NULL, false);
}

static int added_calls;

static void add_a_callback(V8Isolate *isolate, int type, int flags, void *data)
{
    if (!(*(int *)data)++)
        v8_gc_callback_add(isolate, count_call, &added_calls, V8_GC_FULL, false);
}

static void calls_an_added_callback_in_the_next_round(void)
{
    V8Isolate *isolate = v8_current();
    int calls = 0;
    int others = 0;
    v8_gc_callback_add(isolate, add_a_callback, &calls, V8_GC_FULL, false);
    v8_gc_callback_add(isolate, count_call, &others, V8_GC_FULL, false);
    _ZN2v87Isolate21LowMemoryNotificationEv(isolate);
    CHECK(calls == 1 && others == 1 && added_calls == 0);
    _ZN2v87Isolate21LowMemoryNotificationEv(isolate);
    CHECK(calls == 2 && others == 2 && added_calls == 1);
    v8_gc_callback_remove(isolate, add_a_callback, &calls, false);
    v8_gc_callback_remove(isolate, count_call, &others, false);
    v8_gc_callback_remove(isolate, count_call, &added_calls, false);
    CHECK(!lk_addon_collection_observer);
}

static void keep_characters(JSRuntime *rt, void *characters, void *opaque)
{
}

static void tells_of_external_strings(void)
{
    V8Isolate *isolate = v8_current();
    static char narrow[] = "memory of the addon, one byte for each character";
    static char16_t wide[] = u"memory of the addon, two bytes for each character \u015f";
    size_t mark = v8_open(isolate);
    V8Local one = v8_local(isolate, lk_new_external_string(ctx, narrow, sizeof(narrow) - 1, false, keep_characters, NULL));
    V8Local two = v8_local(isolate, lk_new_external_string(ctx, wide, sizeof(wide) / sizeof(*wide) - 1, true, keep_characters, NULL));
    V8Local own = v8_local(isolate, JS_NewString(ctx, narrow));
    CHECK(_ZNK2v86String10IsExternalEv(one) && _ZNK2v86String17IsExternalOneByteEv(one) && !_ZNK2v86String17IsExternalTwoByteEv(one));
    CHECK(_ZNK2v86String10IsExternalEv(two) && !_ZNK2v86String17IsExternalOneByteEv(two) && _ZNK2v86String17IsExternalTwoByteEv(two));
    CHECK(!_ZNK2v86String10IsExternalEv(own) && !_ZNK2v86String17IsExternalOneByteEv(own) && !_ZNK2v86String17IsExternalTwoByteEv(own));
    v8_close(isolate, mark);
}

static void interrupt(V8Isolate *isolate, void *data)
{
    v8_local(isolate, JS_NewObject(ctx));
    *(bool *)data = true;
}

static void runs_an_interrupt_from_the_event_loop(void)
{
    V8Isolate *isolate = v8_current();
    bool ran = false;
    _ZN2v87Isolate16RequestInterruptEPFvPS0_PvES2_(isolate, interrupt, &ran);
    CHECK(!ran && waiting_task);
    waiting_task->run(ctx, waiting_task->data);
    waiting_task->destroy(waiting_task->data);
    free(waiting_task);
    CHECK(ran && v8_open(isolate) == 0);
}

/// A big callback does not keep its memory.
static void gives_many_slots_back(void)
{
    V8Isolate *isolate = v8_current();
    CHECK(v8_open(isolate) == 0);
    for (int i = 0; i < 200000; i++)
        v8_local(isolate, js_int32(i));
    v8_close(isolate, 0);
    CHECK(isolate->slots[150000] == 0);
    CHECK(isolate->high_water == isolate->slots && isolate->top == isolate->slots);
}

static void runs_the_hooks_at_the_end(void)
{
    void *library = dlopen(V8_TEST_OWN, RTLD_LAZY | RTLD_NOLOAD);
    int (*hooks)(void) = (int (*)(void))dlsym(library, "v8_test_hooks");
    CHECK(hooks() == 0);
    for (size_t i = 0; i < environment_count; i++)
        Bun__napi_cleanup_env_cpp(environments[i]);
    CHECK(hooks() == 11);
    CHECK(reported_errors == 0);
    dlclose(library);
}

RUN_TESTS(
    { "loads the addons", loads_the_addons },
    { "answers as Node in a release build", answers_as_node_in_a_release_build },
    { "answers as Node in a debug build", answers_as_node_in_a_debug_build },
    { "a callback that lets go of a text hears of it", a_callback_that_lets_go_of_a_text_hears_of_it },
    { "does what the addon of its own asks", does_what_the_addon_of_its_own_asks },
    { "has the rest of the interface", has_the_rest_of_the_interface },
    { "loads an addon again", loads_an_addon_again },
    { "gives accessors a sloppy receiver", gives_accessors_a_sloppy_receiver },
    { "refuses a module that it cannot run", refuses_a_module_that_it_cannot_run },
    { "shares scopes with Node-API", shares_scopes_with_node_api },
    { "tells of collections", tells_of_collections },
    { "lets a callback remove callbacks", lets_a_callback_remove_callbacks },
    { "does not tell of a collection that a callback asks for", does_not_tell_of_a_collection_that_a_callback_asks_for },
    { "releases the handles of a callback", releases_the_handles_of_a_callback },
    { "calls an added callback in the next round", calls_an_added_callback_in_the_next_round },
    { "tells of external strings", tells_of_external_strings },
    { "runs an interrupt from the event loop", runs_an_interrupt_from_the_event_loop },
    { "profiles a program", profiles_a_program },
    { "shortens the interval for a second profiler", shortens_the_interval_for_a_second_profiler },
    { "constructors give back what they made", constructors_give_back_what_they_made },
    { "keeps the bytes of a detached store", keeps_the_bytes_of_a_detached_store },
    { "gives many slots back", gives_many_slots_back },
    { "runs the hooks at the end", runs_the_hooks_at_the_end })
